#include "games.h"
#include "game_logic.h"
#include "config.h"
#include "display.h"
#include "gfx.h"
#include "motion.h"
#include "power.h"
#include "screen.h"
#include <Arduino.h>
#include <stdio.h>
#include <stdlib.h>
#ifndef GAME_PREVIEW
#include <Preferences.h>
#endif

namespace {
enum Mode { MENU, READY, CALIBRATING, PLAYING, LEVEL_CLEARED, PAUSED, FINISHED };
Mode mode = MENU;
bool opened = false, loaded = false, sensorMissing = false;
arcade::Kind selected = arcade::MAZE;
arcade::Maze maze;
arcade::Snake snake;
arcade::Flappy bird;
uint32_t best[arcade::COUNT] = {};
uint32_t mazeBest[arcade::Maze::LEVELS] = {};
uint32_t clearedSince = 0;
uint8_t storedMazeLevel = 0;
uint32_t lastTick = 0, lastInput = 0, sessionStart = 0;
uint32_t missingSince = 0;
int16_t neutralX = 0, neutralY = 0;
const char *const names[] = {"Tilt Maze", "Snake", "Flappy Bird"};
const char *const keys[] = {"maze_ms", "snake", "flappy"};

void loadBest() {
  if (loaded) return;
  loaded = true;
#ifndef GAME_PREVIEW
  Preferences prefs;
  if (!prefs.begin("arcade_v1", true)) return;
  for (int i = 0; i < arcade::COUNT; ++i) best[i] = prefs.getULong(keys[i], 0);
  for (int i = 0; i < arcade::Maze::LEVELS; ++i) {
    char key[12]; snprintf(key, sizeof(key), "maze_%02d", i + 1);
    mazeBest[i] = prefs.getULong(key, i == 0 ? best[arcade::MAZE] : 0);
  }
  const uint8_t savedLevel = prefs.getUChar("maze_level", 0);
  maze.level = savedLevel < arcade::Maze::LEVELS ? savedLevel : 0;
  storedMazeLevel = maze.level;
  prefs.end();
#endif
}
void saveBest() {
  uint32_t value = selected == arcade::MAZE ? (maze.outcome == arcade::WON ? maze.elapsed : 0)
                   : (selected == arcade::SNAKE ? snake.score : bird.score);
  uint32_t &record = selected == arcade::MAZE ? mazeBest[maze.level] : best[selected];
  if (!value || (selected == arcade::MAZE ? record && value >= record : value <= record)) return;
  record = value;
#ifndef GAME_PREVIEW
  Preferences prefs;
  if (prefs.begin("arcade_v1", false)) {
    char key[12]; snprintf(key, sizeof(key), "maze_%02u", maze.level + 1);
    prefs.putULong(selected == arcade::MAZE ? key : keys[selected], value); prefs.end();
  }
#endif
}
void rememberMazeLevel() {
  if (storedMazeLevel == maze.level) return;
#ifndef GAME_PREVIEW
  Preferences prefs;
  if (!prefs.begin("arcade_v1", false)) return;
  prefs.putUChar("maze_level", maze.level); prefs.end();
#endif
  storedMazeLevel = maze.level;
}
uint32_t calibrationStarted = 0, stableSince = 0;
int32_t sumX = 0, sumY = 0;
int16_t minX = 0, maxX = 0, minY = 0, maxY = 0;
uint16_t samples = 0;
void beginCalibration() {
  mode = CALIBRATING; sensorMissing = false;
  calibrationStarted = stableSince = millis(); samples = 0; sumX = sumY = 0;
  motionSetGameMode(true);
  Serial.printf("[Games] Maze level %u/%u: hold still to centre\n", maze.level + 1, arcade::Maze::LEVELS);
  markScreenDirty(); powerWakeWithin(0);
}
void start() {
  if (selected == arcade::MAZE) {
    maze.reset(maze.level); rememberMazeLevel(); beginCalibration(); return;
  }
  if (selected == arcade::SNAKE) snake.reset(millis());
  else { bird.reset(millis()); bird.flap(); }
  mode = PLAYING;
  lastTick = lastInput = sessionStart = millis();
  Serial.printf("[Games] Started %s\n", names[selected]);
  motionCancelWristDown();
  markScreenDirty();
}
void tickCalibration(uint32_t now) {
  int16_t x, y;
  sensorMissing = !motionGameSample(x, y);
  if (now - calibrationStarted >= 5000) { mode = PAUSED; markScreenDirty(); return; }
  if (!sensorMissing) {
    if (!samples || x < minX - 100 || x > maxX + 100 || y < minY - 100 || y > maxY + 100 ||
        maxX - minX > 100 || maxY - minY > 100) {
      minX = maxX = x; minY = maxY = y;
      samples = 0; sumX = sumY = 0; stableSince = now;
    }
    if (x < minX) minX = x; if (x > maxX) maxX = x;
    if (y < minY) minY = y; if (y > maxY) maxY = y;
    sumX += x; sumY += y; ++samples;
    if (now - stableSince >= 450 && samples >= 8 && maxX - minX <= 100 && maxY - minY <= 100) {
      neutralX = sumX / samples; neutralY = sumY / samples;
      maze.vx = maze.vy = 0; sensorMissing = false; mode = PLAYING;
      lastTick = lastInput = sessionStart = now;
      Serial.printf("[Games] Tilt centre: %d,%d mg\n", neutralX, neutralY);
    }
  } else { samples = 0; sumX = sumY = 0; stableSince = now; }
  markScreenDirty(); powerWakeWithin(30);
}
void menu() {
  if (mode == PLAYING || mode == LEVEL_CLEARED || mode == PAUSED || mode == FINISHED) saveBest();
  mode = MENU; sensorMissing = false;
  motionSetGameMode(false);
  markScreenDirty();
}
void centered(int y, const char *text) { drawCentered(y, text); }
void bestText(char *text, size_t size) {
  const uint32_t record = selected == arcade::MAZE ? mazeBest[maze.level] : best[selected];
  if (!record) snprintf(text, size, "BEST  --");
  else if (selected == arcade::MAZE) snprintf(text, size, "BEST  %lu.%lus", (unsigned long)(record / 1000), (unsigned long)(record / 100 % 10));
  else snprintf(text, size, "BEST  %lu", (unsigned long)best[selected]);
}
}

void gamesOpen() { loadBest(); opened = true; menu(); }
void gamesClose() { menu(); opened = false; }
bool gamesIsOpen() { return opened; }
bool gamesIsPlaying() { return opened && mode == PLAYING; }
void gamesPause() {
  motionSetGameMode(false);
  if (!opened || (mode != PLAYING && mode != CALIBRATING && mode != LEVEL_CLEARED)) return;
  mode = PAUSED;
  markScreenDirty();
}

void gamesHandleButton(ButtonEvent event) {
  // A final gameplay tap (especially a flap) must never dismiss the result
  // or start another round. Both result actions require deliberate holds.
  if (mode == FINISHED && event != BUTTON_TOP_HOLD && event != BUTTON_BOTTOM_HOLD) return;
  if (event == BUTTON_TOP_DOUBLE) event = BUTTON_TOP_PRESS;
  lastInput = millis();
  if (mode == MENU) {
    if (event == BUTTON_TOP_PRESS) selected = (arcade::Kind)((selected + 1) % arcade::COUNT);
    else if (event == BUTTON_BOTTOM_PRESS) selected = (arcade::Kind)((selected + arcade::COUNT - 1) % arcade::COUNT);
    else if (event == BUTTON_BOTTOM_HOLD) gamesClose();
    else if (event == BUTTON_TOP_HOLD) {
      mode = READY; sensorMissing = false;
      motionSetGameMode(selected == arcade::MAZE);
    }
  } else if (mode == READY || mode == FINISHED) {
    if (mode == READY && selected == arcade::MAZE && event == BUTTON_BOTTOM_PRESS) {
      maze.reset((maze.level + 1) % arcade::Maze::LEVELS);
    } else if (event == BUTTON_BOTTOM_PRESS || event == BUTTON_BOTTOM_HOLD) menu();
    else if (event == BUTTON_TOP_PRESS || event == BUTTON_TOP_HOLD) {
      if (selected == arcade::MAZE && mode == FINISHED && maze.outcome == arcade::WON)
        maze.reset(0); // completed all ten: play again from the first course
      mode = READY; // a stale sample on retry leaves a live calibration screen
      motionSetGameMode(selected == arcade::MAZE);
      start();
    }
  } else if (mode == LEVEL_CLEARED) {
    if (event == BUTTON_BOTTOM_HOLD) menu();
    else if (event == BUTTON_TOP_HOLD) gamesPause();
  } else if (mode == CALIBRATING) {
    if (event == BUTTON_BOTTOM_PRESS || event == BUTTON_BOTTOM_HOLD) menu();
    else if (event == BUTTON_TOP_HOLD) gamesPause();
  } else if (mode == PAUSED) {
    if (event == BUTTON_BOTTOM_PRESS || event == BUTTON_BOTTOM_HOLD) menu();
    else if (event == BUTTON_TOP_PRESS || event == BUTTON_TOP_HOLD) {
      // Preserve the course and score, but reset time so a pause never catches up.
      if (selected == arcade::MAZE) {
        if (maze.outcome == arcade::WON && maze.next()) rememberMazeLevel();
        beginCalibration();
      }
      else mode = PLAYING;
      lastTick = sessionStart = millis();
      sensorMissing = false;
      motionCancelWristDown();
    }
  } else if (event == BUTTON_BOTTOM_HOLD) menu();
  else if (event == BUTTON_TOP_HOLD) gamesPause();
  else if (selected == arcade::SNAKE) {
    if (event == BUTTON_TOP_PRESS) snake.turn(-1);
    if (event == BUTTON_BOTTOM_PRESS) snake.turn(1);
  } else if (selected == arcade::FLAPPY) {
    if (event == BUTTON_TOP_PRESS) bird.flap();
    if (event == BUTTON_BOTTOM_PRESS) bird.flap();
  } else if (event == BUTTON_TOP_PRESS) {
    beginCalibration();
  } else if (event == BUTTON_BOTTOM_PRESS) maze.vx = maze.vy = 0;
  markScreenDirty();
}

void gamesTick() {
  if (!opened) return;
  motionSetGameMode(selected == arcade::MAZE && (mode == PLAYING || mode == READY || mode == CALIBRATING));
  const uint32_t now = millis();
  if (mode == LEVEL_CLEARED) {
    displayKeepAwake();
    const uint32_t elapsed = now - clearedSince;
    if (elapsed >= 1500) {
      if (maze.next()) {
        rememberMazeLevel(); mode = PLAYING;
        lastTick = lastInput = sessionStart = now;
        Serial.printf("[Games] Maze level %u/%u\n", maze.level + 1, arcade::Maze::LEVELS);
      } else mode = FINISHED;
      markScreenDirty(); powerWakeWithin(0);
    } else powerWakeWithin(1500 - elapsed);
    return;
  }
  if (mode == CALIBRATING) { displayKeepAwake(); tickCalibration(now); return; }
  if (mode != PLAYING) return;
  displayKeepAwake();
  motionCancelWristDown();
  motionResetIdleTime();
  if (now - lastInput >= 30000 || now - sessionStart >= 180000) { gamesPause(); return; }
  const uint32_t period = selected == arcade::SNAKE ? 30 : 33;
  uint32_t dt = now - lastTick;
  if (dt < period) { powerWakeWithin(period - dt); return; }
  lastTick = now;
  // Bound physics catch-up after slow I2C transfers; no blocking animation loops.
  const uint32_t elapsed = dt;
  if (dt > 180) dt = 180;
  arcade::Outcome outcome;
  if (selected == arcade::MAZE) {
    int16_t x, y;
    if (!motionGameSample(x, y)) {
      if (!sensorMissing) missingSince = now;
      sensorMissing = true;
      if (now - missingSince >= 1000) gamesPause();
      else powerWakeWithin(20); // tolerate one slow frame; never run stale physics
      return;
    }
    sensorMissing = false;
    int dx = x - neutralX, dy = y - neutralY;
    if (abs(dx) > 80 || abs(dy) > 80) lastInput = now;
    // Best times and the countdown use wall time even if physics is capped.
    maze.elapsed += elapsed - dt;
    maze.tick(dt, dx, dy); outcome = maze.outcome;
  } else if (selected == arcade::SNAKE) { snake.tick(dt); outcome = snake.outcome; }
  else { bird.tick(dt); outcome = bird.outcome; }
  if (outcome != arcade::RUNNING) {
    mode = FINISHED; saveBest(); motionSetGameMode(false);
    if (selected == arcade::MAZE && outcome == arcade::WON && maze.level + 1 < arcade::Maze::LEVELS) {
      mode = LEVEL_CLEARED; clearedSince = now;
    }
    if (mode == FINISHED) Serial.printf("[Games] Finished %s\n", names[selected]);
  }
  markScreenDirty();
  powerWakeWithin(period);
}

void gamesRender() {
  char text[32];
  if (opened && selected == arcade::MAZE && mode != MENU) snprintf(text, sizeof(text), "Maze %u/%u", maze.level + 1, arcade::Maze::LEVELS);
  else snprintf(text, sizeof(text), "%s", opened ? names[selected] : "Games");
  gfxLayer(GRAY_HI, [&] { setFontBold(); u8g2.drawStr(2, 9, text); });
  gfxLayer(GRAY_DIM, [&] { u8g2.drawHLine(0, 12, 128); });
  if (!opened) {
    gfxLayer(GRAY_HI, [&] { setFontMed(); centered(36, "Tiny arcade"); });
    gfxLayer(GRAY_MID, [&] {
      setFontTiny(); centered(51, "Tilt Maze / Snake"); centered(63, "Flappy Bird"); centered(86, "Hold top to open");
    });
    return;
  }
  if (mode == MENU) {
    // Each game gets a recognizable miniature illustration.
    gfxLayer(GRAY_MID, [&] {
      if (selected == arcade::MAZE) {
        u8g2.drawFrame(46, 22, 36, 27); u8g2.drawVLine(57, 22, 17); u8g2.drawVLine(70, 32, 17); u8g2.drawDisc(52, 43, 2);
      } else if (selected == arcade::SNAKE) {
        u8g2.drawBox(44, 29, 25, 6); u8g2.drawBox(63, 29, 6, 17); u8g2.drawBox(63, 40, 18, 6); u8g2.drawDisc(84, 24, 2);
      } else {
        u8g2.drawBox(43, 36, 12, 8); u8g2.drawBox(55, 39, 4, 3);
        u8g2.drawBox(73, 22, 10, 13); u8g2.drawBox(73, 46, 10, 9);
      }
    });
    gfxLayer(GRAY_HI, [&] { setFontMed(); centered(66, names[selected]); });
    if (selected == arcade::MAZE) {
      char record[20]; bestText(record, sizeof(record));
      snprintf(text, sizeof(text), "L%u/%u %s", maze.level + 1, arcade::Maze::LEVELS, record);
    } else bestText(text, sizeof(text));
    gfxLayer(GRAY_MID, [&] { setFontTiny(); centered(78, text); centered(94, "tap:choose  hold top:play"); });
    return;
  }
  if (mode == CALIBRATING) {
    gfxLayer(GRAY_HI, [&] { setFontMed(); centered(37, "Hold still..."); });
    gfxLayer(GRAY_MID, [&] {
      setFontTiny(); centered(54, "Comfortable wrist angle");
      centered(67, sensorMissing ? "Waiting for sensor" : "Setting tilt centre");
      centered(93, "Bottom:cancel");
    });
    return;
  }
  if (mode == LEVEL_CLEARED) {
    gfxLayer(GRAY_HI, [&] { setFontMed(); centered(34, "Level cleared!"); });
    gfxLayer(GRAY_MID, [&] {
      setFontTiny();
      snprintf(text, sizeof(text), "TIME %lu.%lus", (unsigned long)(maze.elapsed / 1000), (unsigned long)(maze.elapsed / 100 % 10));
      centered(50, text); bestText(text, sizeof(text)); centered(62, text);
      snprintf(text, sizeof(text), "Next: level %u", maze.level + 2); centered(77, text);
      centered(94, "Hold top:pause");
    });
    return;
  }
  if (mode == READY || mode == PAUSED || mode == FINISHED) {
    const bool won = selected == arcade::MAZE ? maze.outcome == arcade::WON : selected == arcade::SNAKE ? snake.outcome == arcade::WON : bird.outcome == arcade::WON;
    const char *title = mode == READY ? "How to play" : mode == PAUSED ? "Paused" : won ?
      (selected == arcade::MAZE ? "All 10 cleared!" : "You win!") : "Game over";
    gfxLayer(GRAY_HI, [&] { setFontMed(); centered(33, title); });
    gfxLayer(GRAY_MID, [&] {
      setFontTiny();
      if (mode == READY) {
        if (selected == arcade::MAZE) {
          centered(48, "10 different courses"); centered(59, "Bottom:choose level");
          centered(70, "Top:centre + start"); centered(81, "Hold wrist comfortably");
        }
        else if (selected == arcade::SNAKE) { centered(48, "Top:turn left"); centered(59, "Bottom:turn right"); centered(70, "Walls wrap. Avoid self."); }
        else { centered(48, "Tap either button:flap"); centered(59, "Fly through pipe gaps"); centered(70, "One point per pipe"); }
      } else if (mode == PAUSED) {
        centered(49, sensorMissing ? "Motion sensor not ready" : "Your game is on hold");
        centered(64, selected == arcade::MAZE && maze.outcome == arcade::WON ? "Top:next  bottom:menu" : "Top:resume  bottom:menu");
      } else {
        if (selected == arcade::MAZE) snprintf(text, sizeof(text), "TIME %lu.%lus", (unsigned long)(maze.elapsed / 1000), (unsigned long)(maze.elapsed / 100 % 10));
        else snprintf(text, sizeof(text), "SCORE %u", selected == arcade::SNAKE ? snake.score : bird.score);
        centered(49, text); bestText(text, sizeof(text)); centered(63, text);
        centered(79, selected == arcade::MAZE && won ? "Hold top:play again" : "Hold top:retry");
      }
      if (sensorMissing && mode == READY) centered(80, "Waiting for sensor...");
      centered(94, mode == FINISHED || mode == PAUSED || (mode == READY && selected == arcade::MAZE) ? "Hold bottom:menu" : "Top:start  bottom:menu");
    });
    return;
  }
  gfxLayer(GRAY_MID, [&] {
    setFontTiny();
    if (selected == arcade::MAZE) snprintf(text, sizeof(text), "%lus", (unsigned long)((90000 - maze.elapsed + 999) / 1000));
    else if (selected == arcade::SNAKE) snprintf(text, sizeof(text), "%u", snake.score);
    else snprintf(text, sizeof(text), "%u", bird.score);
    drawRightAligned(126, 9, text);
    centered(95, "hold top:pause btm:menu");
  });
  if (selected == arcade::MAZE) {
    gfxLayer(GRAY_DIM, [&] {
      for (int y = 0; y < arcade::Maze::H; ++y) for (int x = 0; x < arcade::Maze::W; ++x)
        if (maze.walls[y][x]) u8g2.drawBox(4 + x * 8, 16 + y * 8, 8, 8);
    });
    gfxLayer(GRAY_MID, [&] { u8g2.drawCircle(4 + maze.goal.x * arcade::Maze::TILE + arcade::Maze::TILE / 2,
                                               16 + maze.goal.y * arcade::Maze::TILE + arcade::Maze::TILE / 2, 3); });
    gfxLayer(GRAY_HI, [&] { u8g2.drawDisc(4 + (int)maze.x, 16 + (int)maze.y, 2); });
  } else if (selected == arcade::SNAKE) {
    gfxLayer(GRAY_MID, [&] { for (int i = 1; i < snake.length; ++i) u8g2.drawBox(snake.body[i].x * 8 + 1, snake.body[i].y * 8 + 17, 6, 6); });
    gfxLayer(GRAY_HI, [&] {
      u8g2.drawRBox(snake.body[0].x * 8, snake.body[0].y * 8 + 16, 8, 8, 2);
      u8g2.drawDisc(snake.food.x * 8 + 4, snake.food.y * 8 + 20, 2);
    });
  } else {
    gfxLayer(GRAY_MID, [&] {
      for (const auto &pipe : bird.pipes) {
        int x = (int)pipe.x;
        if (x >= 128 || x + arcade::Flappy::PIPE_W <= 0) continue;
        int left = x < 0 ? 0 : x;
        int right = x + arcade::Flappy::PIPE_W > 128 ? 128 : x + arcade::Flappy::PIPE_W;
        int top = pipe.gapY - arcade::Flappy::GAP / 2;
        int bottom = pipe.gapY + arcade::Flappy::GAP / 2;
        u8g2.drawBox(left, 16, right - left, top);
        u8g2.drawBox(left, 16 + bottom, right - left, arcade::Flappy::H - bottom);
      }
      u8g2.drawHLine(0, 88, 128);
    });
    gfxLayer(GRAY_HI, [&] {
      int y = 16 + (int)bird.y;
      u8g2.drawRBox(arcade::Flappy::BIRD_X - 4, y - 3, 8, 7, 2);
      u8g2.drawBox(arcade::Flappy::BIRD_X + 4, y, 3, 2);
    });
    gfxLayer(GRAY_OFF, [&] { u8g2.drawPixel(arcade::Flappy::BIRD_X + 2, 16 + (int)bird.y - 1); });
  }
}
