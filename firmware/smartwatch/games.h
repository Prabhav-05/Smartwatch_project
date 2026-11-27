#pragma once
#include "button.h"

void gamesOpen();
void gamesClose();
bool gamesIsOpen();
bool gamesIsPlaying();
void gamesPause(); // notifications, calls, OTA and sleep never consume game time
void gamesHandleButton(ButtonEvent event);
void gamesTick();
void gamesRender(); // drawn inside the screen compositor, before displayFlush()
