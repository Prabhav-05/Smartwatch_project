#pragma once
#include <stdint.h>

// Hardware-independent rules. Board coordinates are relative to the playfield.
namespace arcade {
enum Kind : uint8_t { MAZE, SNAKE, FLAPPY, COUNT };
enum Outcome : uint8_t { RUNNING, LOST, WON };
struct Cell { uint8_t x, y; };

struct Maze {
  static constexpr int W = 15, H = 9, TILE = 8;
  static constexpr uint8_t LEVELS = 10;
  uint8_t walls[H][W];
  uint8_t level;
  Cell start, goal;
  float x, y, vx, vy;
  uint32_t elapsed;
  Outcome outcome;
  void reset(uint8_t selectedLevel = 0);
  bool next(); // only advances a completed level; false after the final level
  void tick(uint32_t ms, int16_t tiltX, int16_t tiltY);
  bool blocked(float px, float py) const;
};

struct Snake {
  static constexpr int W = 16, H = 9, CAPACITY = W * H;
  Cell body[CAPACITY], food;
  uint16_t length, score;
  uint8_t direction;
  int8_t pendingTurn;
  uint32_t accumulator, randomState;
  Outcome outcome;
  void reset(uint32_t seed);
  void turn(int8_t relative); // -1 left, +1 right relative to travel; one turn per step
  void tick(uint32_t ms);
  void step();
  void placeFood();
  uint32_t interval() const;
};

struct Flappy {
  static constexpr int W = 128, H = 72, BIRD_X = 29, RADIUS = 3;
  static constexpr int PIPE_W = 15, GAP = 31, SPACING = 76, PIPE_COUNT = 3;
  struct Pipe { float x; uint8_t gapY; bool scored; } pipes[PIPE_COUNT];
  float y, vy;
  uint16_t score;
  uint32_t randomState;
  Outcome outcome;
  void reset(uint32_t seed);
  void flap();
  void tick(uint32_t ms);
  uint8_t nextGap();
};
}
