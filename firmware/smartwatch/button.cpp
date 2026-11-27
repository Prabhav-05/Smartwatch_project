#include "button.h"
#include "battery.h"
#include "config.h"
#include "motion.h"
#include "power.h"
#include <Arduino.h>
#include <atomic>
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"

// =============================================================================
// button.cpp — Two buttons, interrupt driven
// =============================================================================
// The old 100 Hz polling task kept the CPU awake. Now each button is a level
// interrupt that is also a light-sleep wakeup source. The ISR only disables
// its pin and wakes the button task; the task debounces, times holds and then
// re-arms the pin for the opposite level (up → wait for LOW, down → wait for
// HIGH), so a held button doesn't keep the chip awake either. Events reach
// loop() through a queue, as before.

static ButtonEvent pendingSerialEvent = BUTTON_NONE;
static QueueHandle_t buttonEventQueue;
static TaskHandle_t buttonTaskHandle;
static std::atomic<uint32_t> heldState{0};
static uint32_t pressGeneration = 0; // button task owns this counter

// ---- Per-button state ---------------------------------------------------------
struct Button {
  gpio_num_t pin;
  ButtonEvent pressEvent;
  ButtonEvent holdEvent;
  bool pressed;      // debounced
  bool holdEmitted;  // hold fired (or suppressed): the release reports nothing
  uint32_t pressTime;
};

static Button buttons[] = {
  {(gpio_num_t)PIN_BUTTON,  BUTTON_TOP_PRESS,    BUTTON_TOP_HOLD,    false, false, 0},
  {(gpio_num_t)PIN_BUTTON2, BUTTON_BOTTOM_PRESS, BUTTON_BOTTOM_HOLD, false, false, 0},
};

static bool bothEmitted = false;
static uint32_t lastTopReleaseMs = 0;  // for the double press (0 = none pending)

static const uint32_t DEBOUNCE_MS = 20;

static void buttonIsr(void *arg) {
  gpio_intr_disable((gpio_num_t)(uintptr_t)arg);  // level interrupt: stop the repeat
  BaseType_t woken = pdFALSE;
  vTaskNotifyGiveFromISR(buttonTaskHandle, &woken);
  if (woken) portYIELD_FROM_ISR();
}

// Interrupt + light-sleep wakeup on the level that would change the state.
static void arm(Button &b) {
  gpio_wakeup_enable(b.pin, b.pressed ? GPIO_INTR_HIGH_LEVEL : GPIO_INTR_LOW_LEVEL);
  gpio_intr_enable(b.pin);
}

static void emit(ButtonEvent ev) {
  xQueueSend(buttonEventQueue, &ev, 0);
  powerNotify();
}

// Ticks until the next hold deadline, or portMAX_DELAY when nothing is held.
static TickType_t nextDeadline(uint32_t now) {
  uint32_t wait = UINT32_MAX;
  Button &a = buttons[0], &c = buttons[1];
  if (a.pressed && c.pressed) {
    if (!bothEmitted) {
      uint32_t since = now - max(a.pressTime, c.pressTime);
      wait = since >= USB_MODE_HOLD_MS ? 0 : USB_MODE_HOLD_MS - since;
    }
  } else {
    for (Button &b : buttons) {
      if (!b.pressed || b.holdEmitted) continue;
      uint32_t held = now - b.pressTime;
      uint32_t left = held >= BUTTON_LONG_PRESS_MS ? 0 : BUTTON_LONG_PRESS_MS - held;
      if (left < wait) wait = left;
    }
  }
  return wait == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(wait);
}

// ---- FreeRTOS task ---------------------------------------------------------------

static void buttonTask(void *pvParameters) {
  for (Button &b : buttons) arm(b);
  while (true) {
    bool edge = ulTaskNotifyTake(pdTRUE, nextDeadline(millis())) > 0;
    if (edge) vTaskDelay(pdMS_TO_TICKS(DEBOUNCE_MS));  // let the contacts settle

    uint32_t now = millis();
    for (Button &b : buttons) {
      bool down = gpio_get_level(b.pin) == 0;
      if (down != b.pressed) {
        heldState.store(0);
        b.pressed = down;
        if (down) {
          pressGeneration += 4;
          if (!pressGeneration) pressGeneration = 4;
          b.pressTime = now;
          b.holdEmitted = false;
        } else if (!b.holdEmitted) {
          ButtonEvent ev = b.pressEvent;
          // The first press already went out (no waiting for a second one):
          // the second just adds "go home" on top.
          if (ev == BUTTON_TOP_PRESS) {
            if (lastTopReleaseMs && now - lastTopReleaseMs <= DOUBLE_PRESS_MS) {
              ev = BUTTON_TOP_DOUBLE;
              lastTopReleaseMs = 0;
            } else {
              lastTopReleaseMs = now ? now : 1;
            }
          }
          emit(ev);
        }
      }
    }

    if (buttons[0].pressed && buttons[1].pressed) {
      heldState.store(0);
      // Both down: only the two-button hold counts.
      for (Button &b : buttons) b.holdEmitted = true;
      if (!bothEmitted && now - max(buttons[0].pressTime, buttons[1].pressTime) >= USB_MODE_HOLD_MS) {
        bothEmitted = true;
        emit(BUTTON_BOTH_HOLD);
      }
    } else {
      if (!buttons[0].pressed && !buttons[1].pressed) bothEmitted = false;
      for (Button &b : buttons) {
        if (b.pressed && !b.holdEmitted && now - b.pressTime >= BUTTON_LONG_PRESS_MS) {
          b.holdEmitted = true;
          heldState.store(pressGeneration | (b.holdEvent == BUTTON_TOP_HOLD ? 1u : 2u));
          emit(b.holdEvent);
        }
      }
    }

    for (Button &b : buttons) arm(b);
  }
}

// ---- Setup ------------------------------------------------------------------

void buttonSetup() {
  buttonEventQueue = xQueueCreate(5, sizeof(ButtonEvent));
  if (!buttonEventQueue) {
    Serial.println("[BTN] ERROR: Failed to create event queue!");
    return;
  }

  // No interrupt type yet: a level interrupt enabled before its handler
  // exists re-fires forever if the button is already down (as it is when the
  // wake button just woke the watch from deep sleep). The task arms them.
  gpio_config_t io = {};
  io.pin_bit_mask = (1ULL << PIN_BUTTON) | (1ULL << PIN_BUTTON2);
  io.mode = GPIO_MODE_INPUT;
  io.pull_up_en = GPIO_PULLUP_ENABLE;
  io.pull_down_en = GPIO_PULLDOWN_DISABLE;
  io.intr_type = GPIO_INTR_DISABLE;
  gpio_config(&io);
  for (Button &b : buttons) {
    b.pressed = gpio_get_level(b.pin) == 0;
    b.holdEmitted = b.pressed;  // held through boot: ignore until released
    gpio_isr_handler_add(b.pin, buttonIsr, (void *)(uintptr_t)b.pin);  // service: powerSetup()
  }

  // Priority 2 = above loop(), so presses are timed even during display pushes.
  xTaskCreate(buttonTask, "buttonTask", 2048, NULL, 2, &buttonTaskHandle);
  // GPIO2 is a strapping pin, but that only matters at reset — as a light- or
  // deep-sleep wakeup source it's fine.
}

// ---- Tick -------------------------------------------------------------------

uint32_t buttonHoldToken() {
  const uint8_t pressed = (gpio_get_level((gpio_num_t)PIN_BUTTON) == 0 ? 1 : 0) |
                         (gpio_get_level((gpio_num_t)PIN_BUTTON2) == 0 ? 2 : 0);
  const uint32_t state = heldState.load();
  return (state & 3) == pressed ? state : 0;
}

ButtonEvent buttonTick() {
  // Serial monitor shortcuts for testing without touching the hardware:
  //   s / n = top press (next)      l = top hold (page action)
  //   d / p = bottom press (prev)   h = bottom hold (home / next track)
  //   u     = both held (USB mode)  P = print power stats
  //   z     = light-sleep test (60 s, serial drops)   Z = deep sleep now
  //   i     = rescan I2C and log the SDA/SCL levels   m = motion sensor state
  //   b     = battery: raw D1 reading
  //   r / x / y = motion recorder: start / stop / dump CSV
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    switch (c) {
      case 's': case 'S': case 'n': case 'N': pendingSerialEvent = BUTTON_TOP_PRESS; break;
      case 'l': case 'L':                     pendingSerialEvent = BUTTON_TOP_HOLD; break;
      case 'd': case 'D': case 'p':           pendingSerialEvent = BUTTON_BOTTOM_PRESS; break;
      case 'h': case 'H':                     pendingSerialEvent = BUTTON_BOTTOM_HOLD; break;
      case 'u': case 'U':                     pendingSerialEvent = BUTTON_BOTH_HOLD; break;
      case 'P':                               powerPrintStats(); break;
      case 'z':                               powerSleepTest(60000); break;
      case 'Z':                               powerDeepSleepNow(); break;
      case 'i':                               i2cDiagnostics(); break;
      case 'm':                               motionPrintDiagnostics(); break;
      case 'b':                               batteryPrintDiagnostics(); break;
      case 'r':                               motionRecordStart(); break;
      case 'x':                               motionRecordStop(); break;
      case 'y':                               motionRecordDump(); break;
      default: break;
    }
  }

  if (pendingSerialEvent != BUTTON_NONE) {
    ButtonEvent e = pendingSerialEvent;
    pendingSerialEvent = BUTTON_NONE;
    return e;
  }

  ButtonEvent queuedEvent = BUTTON_NONE;
  if (buttonEventQueue && xQueueReceive(buttonEventQueue, &queuedEvent, 0) == pdTRUE) {
    static const char *const names[] = {"", "top press", "top hold", "bottom press",
                                        "bottom hold", "both held", "top double"};
    if (queuedEvent < sizeof(names) / sizeof(names[0]))
      Serial.printf("[BTN] %s\n", names[queuedEvent]);
    motionRecordMark((uint8_t)queuedEvent);
    return queuedEvent;
  }
  return BUTTON_NONE;
}
