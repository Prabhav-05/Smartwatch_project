#include "../smartwatch/game_logic.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <initializer_list>
using namespace arcade;

static void solveMaze(Maze &m) {
  int parent[Maze::W * Maze::H];
  for (auto &v : parent) v = -1;
  int queue[Maze::W * Maze::H], head = 0, tail = 0;
  const int first = m.start.y * Maze::W + m.start.x;
  queue[tail++] = first; parent[first] = first;
  const int dx[] = {1, 0, -1, 0}, dy[] = {0, 1, 0, -1};
  while (head < tail) {
    int v = queue[head++], x = v % Maze::W, y = v / Maze::W;
    for (int d = 0; d < 4; ++d) {
      int nx = x + dx[d], ny = y + dy[d], next = ny * Maze::W + nx;
      if (nx < 0 || nx >= Maze::W || ny < 0 || ny >= Maze::H || m.walls[ny][nx] || parent[next] != -1) continue;
      parent[next] = v; queue[tail++] = next;
    }
  }
  const int goal = m.goal.y * Maze::W + m.goal.x;
  assert(parent[goal] >= 0);
  int path[Maze::W * Maze::H], n = 0;
  for (int v = goal; v != first; v = parent[v]) path[n++] = v;
  for (int i = n - 1; i >= 0 && m.outcome == RUNNING; --i) {
    float tx = (path[i] % Maze::W) * 8 + 4, ty = (path[i] / Maze::W) * 8 + 4;
    for (int step = 0; step < 200 && m.outcome == RUNNING; ++step) {
      if (fabsf(m.x - tx) < 1 && fabsf(m.y - ty) < 1) break;
      m.tick(20, fabsf(tx - m.x) < 1 ? 0 : tx > m.x ? 500 : -500,
                 fabsf(ty - m.y) < 1 ? 0 : ty > m.y ? 500 : -500);
    }
    m.vx = m.vy = 0;
    assert(!m.blocked(m.x, m.y));
  }
  assert(m.outcome == WON && m.elapsed < 90000);
}

static void testMaze() {
  Maze m; m.reset();
  assert(!m.blocked(m.x, m.y) && m.blocked(0, 0) && m.blocked(-10, 12));
  assert(!m.next()); // cannot skip an unfinished level
  uint8_t courses[Maze::LEVELS][Maze::H][Maze::W];
  for (int level = 0; level < Maze::LEVELS; ++level) {
    assert(m.level == level && m.elapsed == 0 && m.outcome == RUNNING);
    assert(!m.blocked(m.x, m.y));
    assert(!m.blocked(m.goal.x * Maze::TILE + 4, m.goal.y * Maze::TILE + 4));
    memcpy(courses[level], m.walls, sizeof(m.walls));
    for (int previous = 0; previous < level; ++previous)
      assert(memcmp(courses[previous], m.walls, sizeof(m.walls)) != 0);
    Maze replay; replay.reset(level);
    assert(memcmp(replay.walls, m.walls, sizeof(m.walls)) == 0);
    solveMaze(m); // each course is physically traversable, not just connected
    if (level + 1 < Maze::LEVELS) assert(m.next());
    else { assert(!m.next() && m.level == Maze::LEVELS - 1 && m.outcome == WON); }
  }
  m.reset(255); assert(m.level == 0); // invalid saved/selected value is safe
  m.reset(); m.tick(90000, 0, 0); assert(m.outcome == LOST);
  m.reset();
  for (int i = 0; i < 100; ++i) m.tick(150, -600, -600);
  assert(!m.blocked(m.x, m.y)); // sustained tilt cannot tunnel through walls
  m.reset(); memset(m.walls, 0, sizeof(m.walls));
  m.tick(200, 100, 0); assert(m.x > 14 && fabsf(m.y - 12) < .01f); // small tilts respond promptly
  // Turn slightly off-centre into an L-shaped corridor: slide clear of the
  // junction corner instead of staying wedged there, without crossing walls.
  m.reset(); memset(m.walls, 1, sizeof(m.walls));
  for (int x = 1; x <= 3; ++x) m.walls[1][x] = 0;
  for (int y = 1; y <= 3; ++y) m.walls[y][3] = 0;
  m.x = 25.5f; m.y = 14; m.tick(200, 0, 300);
  assert(m.y > 16 && m.x >= 26 && !m.blocked(m.x, m.y));
}

static void testSnake() {
  Snake s; s.reset(1);
  s.food = {7, 4}; s.tick(s.interval());
  assert(s.length == 4 && s.score == 10 && s.body[0].x == 7);
  for (int i = 0; i < s.length; ++i) assert(s.food.x != s.body[i].x || s.food.y != s.body[i].y);
  s.turn(-1); s.turn(-1); s.turn(1);
  s.step(); assert(s.direction == 3 && s.body[0].y == 3);
  s.step(); assert(s.direction == 3); // repeated taps cannot queue an accidental reversal
  // All four screen edges wrap to the opposite edge, without dying.
  const Cell edge[] = {{15,4},{8,8},{0,4},{8,0}};
  const Cell wrapped[] = {{0,4},{8,0},{15,4},{8,8}};
  for (int d = 0; d < 4; ++d) {
    s.reset(5); s.length = 1; s.direction = d; s.body[0] = edge[d]; s.food = {6,6};
    s.step(); assert(s.outcome == RUNNING && s.body[0].x == wrapped[d].x && s.body[0].y == wrapped[d].y);
  }
  // Restore the original relative controls at every heading.
  for (int heading = 0; heading < 4; ++heading) {
    s.reset(1); s.length = 1; s.direction = heading; s.turn(-1); s.step();
    assert(s.direction == (heading + 3) % 4);
    s.reset(1); s.length = 1; s.direction = heading; s.turn(1); s.step();
    assert(s.direction == (heading + 1) % 4);
  }
  // Wrapping still collides with the body, except for a vacating tail cell.
  s.reset(1); s.body[0] = {15,4}; s.body[1] = {0,4}; s.body[2] = {1,4};
  s.step(); assert(s.outcome == LOST);
  s.reset(7);
  s.length = 4; s.body[0] = {1, 1}; s.body[1] = {1, 2}; s.body[2] = {0, 2}; s.body[3] = {0, 1};
  s.food = {5, 5}; s.direction = 2; s.step();
  assert(s.outcome == RUNNING); // entering a tail cell vacated this tick is legal
  s.reset(9); s.direction = 2; s.step(); assert(s.outcome == LOST);
  s.reset(9); s.length = Snake::CAPACITY - 1;
  int i = 0;
  for (int y = 0; y < Snake::H; ++y) for (int x = 0; x < Snake::W; ++x)
    if (x != 15 || y != 8) s.body[i++] = {(uint8_t)x, (uint8_t)y};
  s.placeFood(); assert(s.food.x == 15 && s.food.y == 8);
  s.length = Snake::CAPACITY; s.placeFood(); assert(s.outcome == WON);
}

static void testFlappy() {
  Flappy b; b.reset(1); b.flap();
  float start = b.y; b.tick(100); assert(b.y < start && b.vy < 0);
  b.y = 3; b.flap(); b.tick(100); assert(b.y >= 3 && b.outcome == RUNNING);
  b.reset(1); b.y = 69; b.tick(8); assert(b.outcome == LOST);
  b.reset(1); b.pipes[0] = {29, 36, false}; b.y = 36; b.tick(8); assert(b.outcome == RUNNING);
  b.y = 12; b.tick(8); assert(b.outcome == LOST);
  b.reset(1); b.pipes[0] = {9, 36, false}; b.tick(8); assert(b.score == 1);
  b.tick(8); assert(b.score == 1); // one point per passed pipe
  b.pipes[0].x = -16; b.tick(8);
  assert(b.pipes[0].x > b.pipes[2].x && !b.pipes[0].scored);
  // Human-scale control loop at both normal and slow OLED frame rates.
  for (int frame : {33, 150}) for (int seed = 1; seed <= 10; ++seed) {
    b.reset(seed); b.flap();
    for (int t = 0; t < 90000 && b.outcome == RUNNING && b.score < 20; t += frame) {
      const Flappy::Pipe *next = nullptr;
      for (const auto &pipe : b.pipes)
        if (pipe.x + Flappy::PIPE_W >= Flappy::BIRD_X - Flappy::RADIUS && (!next || pipe.x < next->x)) next = &pipe;
      float target = next ? next->gapY : 36;
      if (b.y > target + 2 && b.vy >= 0) b.flap();
      b.tick(frame);
      assert(isfinite(b.y) && isfinite(b.vy));
    }
    if (b.score < 20 || b.outcome != RUNNING)
      fprintf(stderr, "Flappy replay failed: frame=%d seed=%d score=%u y=%.2f vy=%.2f\n", frame, seed, b.score, b.y, b.vy);
    assert(b.score >= 20 && b.outcome == RUNNING);
  }
}
int main() {
  testMaze(); testSnake(); testFlappy();
  puts("All game rules tests passed (maze, wrapping snake, flappy bird).");
}
