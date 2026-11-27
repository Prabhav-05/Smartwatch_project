#include "brightness.h"
#include "ble_notify.h"
#include "brightness_hold.h"
#include "button.h"
#include "clock.h"
#include "config.h"
#include "display.h"
#include "power.h"
#include "screen.h"
#ifndef GAME_PREVIEW
#include <Preferences.h>
#endif

oled::BrightnessSettings brightnessSettings;
static oled::BrightnessHold hold;
static bool savePending = false;
static void save() {
#ifndef GAME_PREVIEW
  Preferences p;
  if (!p.begin("brightness_v2", false)) return;
  p.putUChar("base", brightnessSettings.base);
  p.putBool("auto", brightnessSettings.automatic);
  p.putBool("pending", brightnessSettings.pending);
  p.putUInt("rev", brightnessSettings.revision); p.end();
#endif
}
void brightnessSetup() {
  brightnessSettings.base = brightnessPct;
#ifndef GAME_PREVIEW
  Preferences p;
  if (p.begin("brightness_v2", true)) {
    brightnessSettings.base = p.getUChar("base", brightnessPct);
    if (brightnessSettings.base > 100) brightnessSettings.base = 100;
    brightnessSettings.automatic = p.getBool("auto", true);
    brightnessSettings.pending = p.getBool("pending", false);
    brightnessSettings.revision = p.getUInt("rev", 0); p.end();
  }
#endif
  brightnessPct = brightnessSettings.base; applyBrightness();
}
void brightnessAdjust(int step) {
  brightnessSettings.base = brightnessPct;
  if (!brightnessSettings.adjust(step)) return;
  brightnessPct = brightnessSettings.base;
  applyBrightness(); markScreenDirty();
  if (hold.active()) savePending = true;
  else { save(); bleSendBrightness(); }
}
void brightnessStopHold() {
  hold.stop();
  if (savePending) {
    savePending = false;
    save(); bleSendBrightness();
  }
}
void brightnessStartHold(int step) {
  brightnessStopHold();
  hold.begin(step, buttonHoldToken(), millis());
  brightnessAdjust(step);
  if (hold.active()) powerWakeWithin(oled::BrightnessHold::INTERVAL_MS);
}
void brightnessTick(bool allowed) {
  if (!hold.active()) { brightnessStopHold(); return; }
  const uint32_t now = millis();
  const int step = hold.tick(allowed, buttonHoldToken(), now);
  if (step) brightnessAdjust(step);
  if (hold.active()) {
    displayKeepAwake();
    powerWakeWithin(hold.nextMs(now));
  } else brightnessStopHold();
}
bool brightnessApplyRemote(uint32_t revision, uint8_t base, bool automatic) {
  const bool changed = brightnessSettings.base != base || brightnessSettings.automatic != automatic || brightnessSettings.pending;
  if (!brightnessSettings.remote(revision, base, automatic)) return false;
  brightnessPct = brightnessSettings.base;
  if (changed) {
    if (hold.active()) savePending = true;
    else save();
  }
  applyBrightness(); markScreenDirty(); return true;
}
uint8_t brightnessEffectivePercent() {
  DateTime t = clockNow();
  return oled::scheduledPercent(brightnessPct, brightnessSettings.automatic, clockValid(), t.hour() * 60 + t.minute());
}
const char *brightnessPeriodName() {
  if (!brightnessSettings.automatic) return "Manual";
  if (!clockValid()) return "Waiting for time";
  DateTime t = clockNow(); int minute = t.hour() * 60 + t.minute();
  return minute >= 1140 || minute < 420 ? "Evening -20%" : minute >= 660 && minute < 900 ? "Noon +15%" : "Daytime";
}
