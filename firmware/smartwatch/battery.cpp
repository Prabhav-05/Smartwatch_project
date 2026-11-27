#include "battery.h"
#include "ble_notify.h"
#include "config.h"
#include "charge_policy.h"
#include "usb_recovery_policy.h"
#include "display.h"
#include "motor.h"
#include "power.h"
#include "protocol_parse.h"
#include "screen.h"

#include <Arduino.h>
#include "soc/soc_caps.h"
#if SOC_USB_SERIAL_JTAG_SUPPORTED
#include "HWCDC.h"
#endif

// =============================================================================
// battery.cpp — sampling, smoothing, state of charge, alerts, saver
// =============================================================================


static int      emaMv = -1;
static uint32_t lastSampleMs = 0;
static uint32_t lastPlugCheckMs = 0;
static ChargeEstimate chargeEstimate;
static UsbRecoveryDetector usbRecovery;
static bool     lastUsb = false;
static uint8_t  badReads = 0;
// RTC memory: deep sleep must not re-arm alerts already shown this discharge.
RTC_DATA_ATTR static uint8_t alertedAt = 101;  // lowest alert threshold already shown
RTC_DATA_ATTR static bool    saver = false;
static int      reportedPct = -2;
static bool     reportedCharging = false;

bool batterySaverActive() { return saver; }
int  batteryMillivolts()  { return emaMv; }

static bool usbHostPresent() {
#if SOC_USB_SERIAL_JTAG_SUPPORTED
  return HWCDC::isPlugged();  // a computer (not a wall charger) is attached
#else
  return false;
#endif
}

bool batteryUsbHostPresent() { return usbHostPresent(); }

#if PIN_BATTERY_ADC >= 0
static int readPinMv() {
  // analogReadMilliVolts() applies the factory eFuse calibration.
  uint32_t sum = 0;
  for (int i = 0; i < 16; i++) sum += analogReadMilliVolts(PIN_BATTERY_ADC);
  return (int)(sum / 16);
}
#endif

static void alert(const char *msg, bool urgent) {
  wakeDisplay();
  screenToast(msg);
  if (urgent) motorStartPattern(2, 200, 150);
  else        motorPulse();
}

static void observeUsbRecovery(int mv) {
  // Off differs from AOD even if both use the same contrast register.
  const uint16_t load = displayCurrentContrast() | (isDisplayOff() ? 0x100 : 0);
  if (usbRecovery.observe(mv, load, millis()) && !usbHostPresent()) {
    Serial.println("[Battery] Adjacent voltage rise: short USB discovery window (power unconfirmed)");
    powerUsbStayAwake(USB_AWAKE_AFTER_PLUG_MS);
  }
}

static void sample() {
#if PIN_BATTERY_ADC >= 0
  lastUsb = usbHostPresent();
  int mv = readPinMv() * BATTERY_DIVIDER_RATIO;
  observeUsbRecovery(mv);

  // A floating or miswired pin reads nonsense — never show it as a percentage.
  if (mv < 2800 || mv > 4500) {
    if (badReads < 255) badReads++;
    if (badReads == 3) {
      Serial.printf("[Battery] %d mV doesn't look like a LiPo — check the divider on D1\n", mv);
      watchBatteryPct = -1;
      watchCharging = false;
      markScreenDirty();
    }
    return;
  }
  badReads = 0;
  emaMv = (emaMv < 0) ? mv : (emaMv * 3 + mv) / 4;

  // This estimate expires instead of treating a flat full-charge plateau as
  // permanent external power. There is no physical charger-status input.
  bool charging = chargeEstimate.observe(mv, lastUsb, millis());

  int pct = lipoPercentFromMv(emaMv);
  // While discharging, ignore small upward wobbles (voltage recovers a little
  // after the screen dims), so the number doesn't bounce 61→62→61.
  // Only suppress when we're confident we're NOT charging (both USB and trend
  // are false) to avoid locking the number during the slow CV charge phase.
  if (!charging && watchBatteryPct >= 0 && pct > watchBatteryPct && pct - watchBatteryPct < 3)
    pct = watchBatteryPct;

  if (pct != watchBatteryPct || charging != watchCharging) {
    // Voltage recovery after dimming can look like charging. Status changes
    // refresh an existing AOD without waking a powered-down panel.
    markScreenDirty(true);
  }
  watchBatteryPct = pct;
  watchCharging = charging;

  if (pct != reportedPct || charging != reportedCharging) {
    bleSendBattery((uint8_t)pct, charging);
    reportedPct = pct;
    reportedCharging = charging;
    Serial.printf("[Battery] %d mV -> %d%%%s\n", emaMv, pct, charging ? " (charging)" : "");
  }

  // Battery saver with hysteresis.
  if (saver && (charging || pct >= BATTERY_SAVER_OFF_PCT)) {
    saver = false;
    Serial.println("[Battery] Saver off");
  } else if (!saver && !charging && pct <= BATTERY_SAVER_ON_PCT) {
    saver = true;
    Serial.println("[Battery] Saver on (AOD off, short screen time)");
    alert("Battery saver on", false);
  }

  // One alert per threshold per discharge.
  if (charging) {
    alertedAt = 101;
  } else if (pct <= 5 && alertedAt > 5) {
    alertedAt = 5;
    alert("Battery 5% - charge me", true);
  } else if (pct <= 10 && alertedAt > 10) {
    alertedAt = 10;
    alert("Watch battery 10%", true);
  } else if (pct <= 20 && alertedAt > 20) {
    alertedAt = 20;
    alert("Watch battery 20%", false);
  }
#endif
}

void batteryPrintDiagnostics() {
#if PIN_BATTERY_ADC >= 0
  const int pin = readPinMv();
  const int mv = pin * BATTERY_DIVIDER_RATIO;
  Serial.printf("[Battery] D1 pin %d mV x%d = %d mV (%s) | shown %d%% | USB host %d\n", pin,
                BATTERY_DIVIDER_RATIO, mv,
                mv < 2800 ? (pin < 100 ? "D1 at GND: divider's top leg open?" : "too low for a LiPo")
                : mv > 4500 ? "too high: divider's bottom leg (to GND) open?" : "ok",
                watchBatteryPct, usbHostPresent() ? 1 : 0);
#else
  Serial.println("[Battery] No battery pin configured");
#endif
}

void batterySetup() {
#if PIN_BATTERY_ADC >= 0
  analogReadResolution(12);
  analogReadMilliVolts(PIN_BATTERY_ADC);  // makes it an analog pin; attenuation needs that first
  analogSetPinAttenuation(PIN_BATTERY_ADC, ADC_11db);
  sample();
  lastSampleMs = millis();
#else
  watchBatteryPct = -1;
#endif
}

static uint32_t msUntil(uint32_t now, uint32_t since, uint32_t period) {
  uint32_t el = now - since;
  return el >= period ? 0 : period - el;
}

void batteryTick() {
#if PIN_BATTERY_ADC >= 0
  uint32_t now = millis();
  uint32_t interval = (now < 60000UL) ? BATTERY_FAST_SAMPLE_MS : BATTERY_SAMPLE_MS;
  // Plugging into a computer shows up immediately, not on the next sample.
  if (now - lastSampleMs >= interval || usbHostPresent() != lastUsb) {
    lastSampleMs = lastPlugCheckMs = now;
    sample();
  } else if (now - lastPlugCheckMs >= BATTERY_PLUG_CHECK_MS) {
    // A charger shows up as a sudden voltage step. The USB port only works
    // while the chip is awake, so stay up long enough for a computer to see it.
    lastPlugCheckMs = now;
    int mv = readPinMv() * BATTERY_DIVIDER_RATIO;
    observeUsbRecovery(mv);
  }
  uint32_t next = msUntil(now, lastSampleMs, interval);
  uint32_t plug = msUntil(now, lastPlugCheckMs, BATTERY_PLUG_CHECK_MS);
  powerWakeWithin(plug < next ? plug : next);
#endif
}
