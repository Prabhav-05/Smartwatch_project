#pragma once
#include "brightness_policy.h"
extern oled::BrightnessSettings brightnessSettings;
void brightnessSetup();
void brightnessAdjust(int step);
void brightnessStartHold(int step);
void brightnessTick(bool allowed);
void brightnessStopHold();
bool brightnessApplyRemote(uint32_t revision, uint8_t base, bool automatic);
uint8_t brightnessEffectivePercent();
const char *brightnessPeriodName();
