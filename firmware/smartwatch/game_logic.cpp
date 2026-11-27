#include "game_logic.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace arcade {
static uint32_t randomNext(uint32_t &state) {
  state = state * 1664525UL + 1013904223UL;
  return state;
}
static float clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }

void Maze::reset(uint8_t selectedLevel) {
  level = selectedLevel < LEVELS ? selectedLevel : 0;
  const Cell corners[] = {{1, 1}, {W - 2, 1}, {W - 2, H - 2}, {1, H - 2}};
  start = corners[level % 4];
  goal = corners[(level + 2) % 4];
  memset(walls, 1, sizeof(walls));
  Cell stack[28]; int depth = 1;
  stack[0] = start; walls[start.y][start.x] = 0;
  // Repeatable, distinct courses; level 1 preserves the original maze.
  uint32_t seed = 0x4d415a45UL + level * 0x9e3779b9UL;
  const int dx[] = {2, 0, -2, 0}, dy[] = {0, 2, 0, -2};
  while (depth) {
    Cell c = stack[depth - 1]; int choices[4], n = 0;
    for (int d = 0; d < 4; ++d) {
      int nx = c.x + dx[d], ny = c.y + dy[d];
      if (nx > 0 && nx < W - 1 && ny > 0 && ny < H - 1 && walls[ny][nx]) choices[n++] = d;
    }
    if (!n) { --depth; continue; }
    int d = choices[randomNext(seed) % n];
    int nx = c.x + dx[d], ny = c.y + dy[d];
    walls[c.y + dy[d] / 2][c.x + dx[d] / 2] = 0;
    walls[ny][nx] = 0; stack[depth++] = {(uint8_t)nx, (uint8_t)ny};
  }
  x = start.x * TILE + TILE / 2.f;
  y = start.y * TILE + TILE / 2.f;
  vx = vy = 0; elapsed = 0; outcome = RUNNING;
}
bool Maze::next() {
  if (outcome != WON || level + 1 >= LEVELS) return false;
  reset(level + 1);
  return true;
}
bool Maze::blocked(float px, float py) const {
  const float r = 2;
  for (int ty = (int)floorf((py - r) / TILE); ty <= (int)floorf((py + r) / TILE); ++ty)
    for (int tx = (int)floorf((px - r) / TILE); tx <= (int)floorf((px + r) / TILE); ++tx) {
      if (tx < 0 || tx >= W || ty < 0 || ty >= H) return true;
      if (!walls[ty][tx]) continue;
      float cx = clamp(px, tx * TILE, (tx + 1) * TILE);
      float cy = clamp(py, ty * TILE, (ty + 1) * TILE);
      if ((px - cx) * (px - cx) + (py - cy) * (py - cy) < r * r) return true;
    }
  return false;
}
void Maze::tick(uint32_t ms, int16_t tiltX, int16_t tiltY) {
  if (outcome != RUNNING) return;
  elapsed += ms;
  if (elapsed >= 90000) { outcome = LOST; return; }
  // Small integration steps prevent jumping through walls after a slow redraw.
  while (ms) {
    uint32_t step = ms > 10 ? 10 : ms; ms -= step;
    float dt = step * .001f;
    // Direct, time-based velocity response: small wrist tilts should move now,
    // not spend most of a corridor overcoming inertia and repeated damping.
    const auto speed = [](int v) {
      if (abs(v) <= 25) return 0.f;
      return clamp((v > 0 ? v - 25 : v + 25) * .24f, -48.f, 48.f);
    };
    const float response = 1.f - expf(-dt / .055f);
    vx += (speed(tiltX) - vx) * response;
    vy += (speed(tiltY) - vy) * response;
    float nx = x + vx * dt;
    if (blocked(nx, y) && fabsf(vx) > fabsf(vy) * 1.8f) {
      // A slight offset at a junction shouldn't pin the ball to its corner.
      // Nudge toward the corridor centre only through collision-free space.
      float centre = floorf(y / TILE) * TILE + TILE / 2.f;
      float aligned = y + clamp(centre - y, -90 * dt, 90 * dt);
      if (fabsf(centre - y) <= TILE / 2.f && !blocked(x, aligned)) y = aligned;
    }
    if (!blocked(nx, y)) x = nx; else vx = 0;
    float ny = y + vy * dt;
    if (blocked(x, ny) && fabsf(vy) > fabsf(vx) * 1.8f) {
      float centre = floorf(x / TILE) * TILE + TILE / 2.f;
      float aligned = x + clamp(centre - x, -90 * dt, 90 * dt);
      if (fabsf(centre - x) <= TILE / 2.f && !blocked(aligned, y)) x = aligned;
    }
    if (!blocked(x, ny)) y = ny; else vy = 0;
    if (fabsf(x - (goal.x * TILE + TILE / 2.f)) < 3 &&
        fabsf(y - (goal.y * TILE + TILE / 2.f)) < 3) { outcome = WON; return; }
  }
}

void Snake::reset(uint32_t seed) {
  length = 3; score = 0; direction = 0; pendingTurn = 0;
  accumulator = 0; randomState = seed; outcome = RUNNING;
  body[0] = {6, 4}; body[1] = {5, 4}; body[2] = {4, 4}; placeFood();
}
void Snake::turn(int8_t relative) {
  if (outcome == RUNNING && !pendingTurn && relative)
    pendingTurn = relative < 0 ? -1 : 1;
}
uint32_t Snake::interval() const { return score >= 130 ? 130 : 260 - score; }
void Snake::placeFood() {
  uint16_t free = CAPACITY - length;
  if (!free) { outcome = WON; return; }
  uint16_t choice = randomNext(randomState) % free;
  for (uint8_t y = 0; y < H; ++y) for (uint8_t x = 0; x < W; ++x) {
    bool occupied = false;
    for (uint16_t i = 0; i < length; ++i) if (body[i].x == x && body[i].y == y) { occupied = true; break; }
    if (!occupied && choice-- == 0) { food = {x, y}; return; }
  }
}
void Snake::step() {
  if (outcome != RUNNING) return;
  direction = (direction + pendingTurn + 4) % 4;
  pendingTurn = 0;
  const int dx[] = {1, 0, -1, 0}, dy[] = {0, 1, 0, -1};
  int x = body[0].x + dx[direction], y = body[0].y + dy[direction];
  x = (x + W) % W; y = (y + H) % H;
  bool grow = x == food.x && y == food.y;
  for (uint16_t i = 0; i < length - (grow ? 0 : 1); ++i)
    if (body[i].x == x && body[i].y == y) { outcome = LOST; return; }
  if (grow) { ++length; score += 10; }
  for (uint16_t i = length - 1; i; --i) body[i] = body[i - 1];
  body[0] = {(uint8_t)x, (uint8_t)y};
  if (grow) placeFood();
}
void Snake::tick(uint32_t ms) {
  if (outcome != RUNNING) return;
  accumulator += ms;
  while (outcome == RUNNING && accumulator >= interval()) { accumulator -= interval(); step(); }
}

uint8_t Flappy::nextGap() {
  // Gap centres change gently so consecutive pipes always remain reachable.
  return 10 + GAP / 2 + randomNext(randomState) % (H - GAP - 19);
}
void Flappy::reset(uint32_t seed) {
  y = H / 2.f; vy = 0; score = 0; randomState = seed; outcome = RUNNING;
  for (int i = 0; i < PIPE_COUNT; ++i)
    pipes[i] = {float(148 + i * SPACING), nextGap(), false};
}
void Flappy::flap() { if (outcome == RUNNING) vy = -47; }
void Flappy::tick(uint32_t ms) {
  while (ms && outcome == RUNNING) {
    uint32_t step = ms > 8 ? 8 : ms; ms -= step;
    float dt = step * .001f;
    vy = clamp(vy + 125 * dt, -60, 65);
    y += vy * dt;
    // Ceiling is forgiving; the floor still ends the round.
    if (y < RADIUS) { y = RADIUS; vy = 0; }
    if (y + RADIUS >= H) { outcome = LOST; return; }
    const float speed = 24 + (score < 20 ? score * .4f : 8);
    for (auto &pipe : pipes) {
      pipe.x -= speed * dt;
      if (pipe.x <= BIRD_X + RADIUS && pipe.x + PIPE_W >= BIRD_X - RADIUS &&
          (y - RADIUS < pipe.gapY - GAP / 2.f || y + RADIUS > pipe.gapY + GAP / 2.f)) {
        outcome = LOST; return;
      }
      if (!pipe.scored && pipe.x + PIPE_W < BIRD_X - RADIUS) {
        pipe.scored = true; if (score < 65535) ++score;
      }
    }
    for (auto &pipe : pipes) if (pipe.x + PIPE_W < 0) {
      float farthest = 0;
      for (const auto &other : pipes) if (other.x > farthest) farthest = other.x;
      pipe = {farthest + SPACING, nextGap(), false};
    }
  }
}
}
