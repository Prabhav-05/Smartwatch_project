#pragma once
#include <stdint.h>

// =============================================================================
// button.h — Two-button input (top + bottom, both on the 3 o'clock side)
// =============================================================================
// Each button is connected between its pin and GND (PIN_BUTTON = top,
// PIN_BUTTON2 = bottom). Internal pull-ups enabled → LOW = pressed.
//
// Detects, per button:
//   - Press (reported on release, straight away; there is no double-press)
//   - Hold  (held for BUTTON_LONG_PRESS_MS; fires while still held, and the
//            release afterwards reports nothing)
// and both buttons held for USB_MODE_HOLD_MS (the individual events are then
// suppressed).
//
// Interrupt driven: nothing runs while no button is touched, and a press
// wakes the chip from light sleep.

enum ButtonEvent {
    BUTTON_NONE = 0,
    BUTTON_TOP_PRESS,
    BUTTON_TOP_HOLD,
    BUTTON_BOTTOM_PRESS,
    BUTTON_BOTTOM_HOLD,
    BUTTON_BOTH_HOLD,
    BUTTON_TOP_DOUBLE   // second top press within DOUBLE_PRESS_MS (the first one went out as a press)
};

void buttonSetup();

// Next queued event, or BUTTON_NONE. Call every loop().
ButtonEvent buttonTick();

// Nonzero only for a currently held, debounced single-button long press.
// Low bits identify top (1) / bottom (2); upper bits identify this press, so
// releasing/repressing cannot continue an earlier hold. Raw release cancels it.
uint32_t buttonHoldToken();
