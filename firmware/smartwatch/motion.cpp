#include "motion.h"
#include "motion_algo.h"
#include "clock.h"
#include "config.h"
#include "display.h"
#include "power.h"
#include "protocol_parse.h"
#include "screen.h"

#include <Arduino.h>
#include <Wire.h>
#include "driver/gpio.h"

// =============================================================================
// motion.cpp — MPU6050 FIFO batches, steps, shake, raise to wake, stillness
// =============================================================================
// Talks to the MPU6050 registers directly: the Adafruit driver polls single
// samples, clocks the chip from a gyro (which keeps part of it running even in
// standby) and has no FIFO support. Register numbers: MPU-6000/6050 Register
// Map, rev 4.2.

#define REG_SMPLRT_DIV    0x19
#define REG_CONFIG        0x1A
#define REG_ACCEL_CONFIG  0x1C
#define REG_MOT_THR       0x1F
#define REG_MOT_DUR       0x20
#define REG_FIFO_EN       0x23
#define REG_INT_PIN_CFG   0x37
#define REG_INT_ENABLE    0x38
#define REG_INT_STATUS    0x3A
#define REG_SIGNAL_RESET  0x68
#define REG_USER_CTRL     0x6A
#define REG_PWR_MGMT_1    0x6B
#define REG_PWR_MGMT_2    0x6C
#define REG_FIFO_COUNT_H  0x72
#define REG_FIFO_R_W      0x74
#define REG_WHO_AM_I      0x75

#define INT_MOT_EN        0x40
#define FIFO_BYTES        1024
#define SAMPLE_BYTES      6        // accel X/Y/Z, big-endian int16
#define SAMPLE_MS         (1000 / MOTION_SAMPLE_HZ)
#define MG_PER_LSB_X1000  122      // ±4 g: 8192 LSB/g → 0.122 mg per LSB
#define READ_CHUNK        20       // samples per I2C read (Wire buffer is 128 B)

static bool     mpuReady           = false;   // don't read a sensor that isn't there
static uint8_t  mpuAddr            = MPU6050_ADDR;  // found by motionSetup()
static volatile bool motionIrq     = false;   // MPU motion interrupt fired
static volatile uint32_t motionIrqCount = 0;  // since boot (serial 'm')
static bool     intUsable          = true;    // false: INT line stuck high, timed reads only
static uint8_t  intStuckCount      = 0;       // interrupts in a row that left INT high
static bool     stillMode          = false;   // slow batches + motion interrupt armed
static uint32_t lastReadMs         = 0;
static uint32_t lastUserActivityMs = 0, lastProbeMs = 0, lastSampleMs = 0;
static uint8_t consecutiveReadFailures = 0;
static bool intHandlerInstalled = false;
static bool gameMode = false, gameSampleValid = false;
static int16_t gameX = 0, gameY = 0;
static uint32_t gameSampleMs = 0;
static uint32_t lastSignificantMotionTime = 0;  // > 200 mg: Smart AOD idle timer
static uint32_t lastWornMotionMs   = 0;         // > WORN_DEVIATION_MG: not-worn timer
static bool     shakeDetectedFlag  = false;   // "just shook" flag (freshness-windowed)
static uint32_t shakeDetectedMs    = 0;       // millis() when the shake fired
static bool     stepGoalCrossed    = false;   // sticky "just hit" flag for caller

static int16_t  stepsDayTag        = -1;      // month*100+day of the current step day

// Step counter and raise to wake live in motion_algo (shared with the PC
// replay tool); this file feeds them and acts on what they report.
static MotionParams  params;
static StepDetector  stepDet(params);
static RaiseDetector raiseDet(params);
static StillnessTracker physicalStillness;
static bool     raisePending       = false;
static uint32_t raiseAtMs          = 0;
static bool     wristDownPending   = false;
static bool     flickPending       = false;

// ---- Register access ---------------------------------------------------------------

static bool writeReg(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(mpuAddr);
  Wire.write(reg);
  Wire.write(val);
  return Wire.endTransmission() == 0;
}

static bool readRegs(uint8_t reg, uint8_t *buf, size_t n) {
  Wire.beginTransmission(mpuAddr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(mpuAddr, (uint8_t)n) != n) return false;
  for (size_t i = 0; i < n; i++) buf[i] = (uint8_t)Wire.read();
  return true;
}

static uint8_t readReg(uint8_t reg) {
  uint8_t v = 0;
  readRegs(reg, &v, 1);
  return v;
}

static void fifoRestart() {
  writeReg(REG_USER_CTRL, 0x04);  // FIFO_RESET
  writeReg(REG_USER_CTRL, 0x40);  // FIFO_EN
  motionRecordMark(REC_MARK_GAP);  // samples were lost
}

// Does D3 follow the MPU's INT output? Flip its polarity with nothing pending:
// active low idles high, active high idles low.
static bool intWireOk(int *idleHigh = nullptr, int *idleLow = nullptr) {
  const uint8_t en = readReg(REG_INT_ENABLE);
  writeReg(REG_INT_ENABLE, 0x00);
  readReg(REG_INT_STATUS);
  writeReg(REG_INT_PIN_CFG, 0xA0);  // active low, latched
  delayMicroseconds(200);
  const int hi = gpio_get_level((gpio_num_t)PIN_MOTION_INT);
  writeReg(REG_INT_PIN_CFG, 0x20);  // active high, latched (normal)
  delayMicroseconds(200);
  const int lo = gpio_get_level((gpio_num_t)PIN_MOTION_INT);
  writeReg(REG_INT_ENABLE, en);
  readReg(REG_INT_STATUS);
  if (idleHigh) *idleHigh = hi;
  if (idleLow) *idleLow = lo;
  return hi == 1 && lo == 0;
}

// Batch period. Still, the motion interrupt says when to look sooner; without
// a working INT wire a raise would wait for the slow batch, so poll faster.
static uint32_t readPeriod() {
  if (gameMode) return SAMPLE_MS;
  if (!stillMode) return MOTION_ACTIVE_READ_MS;
  return intUsable ? MOTION_STILL_READ_MS : MOTION_STILL_READ_NOINT_MS;
}

// Still: the MPU watches for movement and interrupts us. Moving: we read
// often anyway, so the interrupt would only cause extra wakeups.
static void setStillMode(bool still) {
  if (still == stillMode) return;
  stillMode = still;
  readReg(REG_INT_STATUS);  // clear a latched interrupt
  writeReg(REG_INT_ENABLE, still ? INT_MOT_EN : 0x00);
}

static void motionIsr(void *) {
  gpio_intr_disable((gpio_num_t)PIN_MOTION_INT);  // latched level: re-armed in motionTick()
  motionIrq = true;
  motionIrqCount = motionIrqCount + 1;  // (++ on a volatile is deprecated)
  powerNotifyFromIsr();
}

// ---- Setup --------------------------------------------------------------------------

// An MPU6050 answers WHO_AM_I with 0x68 at either address; MPU-6500-family
// parts and common clones answer 0x70-0x73 or 0x98. A DS3231 has no register
// 0x75, so this is also how clock.cpp knows 0x68 isn't an RTC.
bool motionIsMpuAt(uint8_t addr) {
  Wire.beginTransmission(addr);
  Wire.write((uint8_t)REG_WHO_AM_I);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(addr, (uint8_t)1) != 1) return false;
  const uint8_t who = (uint8_t)Wire.read();
  return who == 0x68 || (who >= 0x70 && who <= 0x73) || who == 0x98;
}

void motionSetup() {
  lastProbeMs = millis();
  mpuReady = false;
  gameSampleValid = false;
  stillMode = false;
  gpio_intr_disable((gpio_num_t)PIN_MOTION_INT);
  gpio_wakeup_disable((gpio_num_t)PIN_MOTION_INT);
  Serial.println("[Motion] Initializing MPU6050...");

  // Something answers at 0x68 but the ID read fails: a stuck I2C driver (see
  // i2cRestart()). With a DS3231 fitted, 0x68 is the RTC instead.
  if (!USE_DS3231 && !motionIsMpuAt(MPU6050_ADDR)) {
    Wire.beginTransmission(MPU6050_ADDR);
    if (Wire.endTransmission() == 0) i2cRestart();
  }
  // 0x68 with AD0 unconnected; otherwise whatever answers at 0x69 (AD0 high).
  mpuAddr = motionIsMpuAt(MPU6050_ADDR) ? MPU6050_ADDR : MPU6050_ADDR_ALT;
  uint8_t who = 0;
  if (!readRegs(REG_WHO_AM_I, &who, 1)) {
    Serial.println("[Motion] ERROR: no MPU6050 at 0x68 or 0x69 - check its wiring");
    return;
  }
  Serial.printf("[Motion] MPU6050 at 0x%02X\n", mpuAddr);
  if (who != 0x68) Serial.printf("[Motion] WHO_AM_I=0x%02X (expected 0x68), trying anyway\n", who);

  writeReg(REG_PWR_MGMT_1, 0x80);  // device reset
  delay(100);
  writeReg(REG_SIGNAL_RESET, 0x07);
  delay(10);
  // Internal 8 MHz clock and temperature sensor off. (A gyro as clock source,
  // the library default, keeps that gyro's drive running.)
  writeReg(REG_PWR_MGMT_1, 0x08);
  // Only the accelerometer is used (steps, shake, raise). The gyro is the
  // MPU6050's hungriest part (~3.5 mA of its ~3.9 mA), so park it.
  writeReg(REG_PWR_MGMT_2, 0x07);
  writeReg(REG_CONFIG, 0x04);                         // DLPF 21 Hz, 1 kHz base rate
  writeReg(REG_SMPLRT_DIV, 1000 / MOTION_SAMPLE_HZ - 1);
  // ±4 g: at ±2 g the magnitude tops out at 3.46 g, so a shake (baseline + 2 g)
  // could never register. Low bits: 0.63 Hz high-pass for the motion detector.
  writeReg(REG_ACCEL_CONFIG, (1 << 3) | 0x04);
  writeReg(REG_MOT_THR, MOTION_WAKE_THRESHOLD);
  writeReg(REG_MOT_DUR, 1);
  // INT: active high, push-pull, latched until INT_STATUS is read — a level
  // the ESP32 can wake on. (Before, it was active low into a pull-down: that
  // leaked ~70 µA all day and only worked on the rising end of each pulse.)
  writeReg(REG_INT_PIN_CFG, 0x20);
  writeReg(REG_FIFO_EN, 0x08);                        // accelerometer → FIFO
  fifoRestart();
  writeReg(REG_INT_ENABLE, 0x00);
  readReg(REG_INT_STATUS);
  mpuReady = true;
  Serial.println("[Motion] MPU6050 OK (accel only, FIFO batches)");

  gpio_config_t io = {};
  io.pin_bit_mask = 1ULL << PIN_MOTION_INT;
  io.mode = GPIO_MODE_INPUT;
  io.pull_down_en = GPIO_PULLDOWN_ENABLE;  // a disconnected INT must not float high
  io.intr_type = GPIO_INTR_DISABLE;        // handler first, then the level
  gpio_config(&io);
  if (intWireOk()) {
    intUsable = true;
    if (!intHandlerInstalled) {
      gpio_isr_handler_add((gpio_num_t)PIN_MOTION_INT, motionIsr, nullptr);
      intHandlerInstalled = true;
    }
    gpio_wakeup_enable((gpio_num_t)PIN_MOTION_INT, GPIO_INTR_HIGH_LEVEL);  // sets the type
    gpio_intr_enable((gpio_num_t)PIN_MOTION_INT);
  } else {
    intUsable = false;
    Serial.println("[Motion] INT wire (D3) doesn't follow the MPU - interrupt off, polling "
                   "every second while still; no motion wake from deep sleep");
  }

  lastReadMs = millis();
  consecutiveReadFailures = 0;
  lastSignificantMotionTime = lastWornMotionMs = millis();
}

static void maybeMidnightRollover();

// month*100 + day, or -1 while the clock isn't set yet.
static int currentDayTag() {
  if (!clockValid()) return -1;
  DateTime now = clockNow();
  return now.month() * 100 + now.day();
}

int motionDayTag() { return stepsDayTag; }

void motionSetDayTag(int tag) { stepsDayTag = (int16_t)tag; }

// Run right after the phone sets the clock: if the steps restored at boot
// belong to an earlier day, this resets them.
void motionClockChanged() {
  maybeMidnightRollover();
}

static void maybeMidnightRollover() {
  int tag = currentDayTag();
  if (tag < 0) return;  // no idea what day it is yet
  if (stepsDayTag < 0) {
    stepsDayTag = tag;
    return;
  }
  if (dayRolloverDue(stepsDayTag, tag)) {
    Serial.printf("[Motion] New day (%d vs %d), stepsToday=%lu reset to 0\n",
                  tag, stepsDayTag, (unsigned long)stepsToday);
    stepsToday = 0;
    stepsDayTag = tag;
    stepGoalCrossed = false;
    nvsPersistAll();
    markScreenDirty();
  }
}

void resetStepsToday() {
  stepsToday = 0;
  stepGoalCrossed = false;
  stepsDayTag = currentDayTag();
  nvsPersistAll();
  markScreenDirty();
  Serial.println("[Motion] stepsToday reset");
}

static void countStep() {
  uint32_t prev = stepsToday;
  if (stepsToday < 0xFFFFFFFFUL) stepsToday++;
  if (prev == stepsToday) return;
  // Persist every 50 steps to avoid flash wear on every step.
  if ((stepsToday % 50U) == 0) nvsPersistAll();
  if (prev < stepGoal && stepsToday >= stepGoal && !stepGoalCrossed) stepGoalCrossed = true;
  // Only redraw when steps are on screen.
  if (currentPage == PAGE_STEPS ||
      (currentPage == PAGE_CLOCK &&
       (watchfaceStyle == WATCHFACE_DIGITAL || watchfaceStyle == WATCHFACE_BOLD)))
    markScreenDirty();
}

void motionInjectStep() { countStep(); }

void motionSimulateRaise() {
  lastSignificantMotionTime = lastWornMotionMs = millis();
  if (isDisplayAsleep() || isDisplayDim()) {
    Serial.println("[Motion] Raise to wake (simulated)");
    wakeDisplay();
  }
}

bool stepGoalJustHit() {
  if (stepGoalCrossed) {
    stepGoalCrossed = false;  // consume
    return true;
  }
  return false;
}

// ---- Viewing position / wrist down -----------------------------------------------

void motionLearnViewPose() {
  raiseDet.armWristDown(false);  // a press: the watch is in use, leave the screen on
  if (!mpuReady) return;
  int16_t v[3];
  const bool first = !raiseDet.pose(v);
  if (raiseDet.learnPose() && first) {
    raiseDet.pose(v);
    Serial.printf("[Motion] Viewing position learned: %d,%d,%d\n", v[0], v[1], v[2]);
  }
}

void motionCancelWristDown() { raiseDet.armWristDown(false); }

void motionSetGameMode(bool enabled) {
  if (enabled == gameMode) return;
  gameMode = enabled;
  if (enabled && mpuReady) {
    setStillMode(false);
    raiseDet.armWristDown(false);
    raisePending = wristDownPending = flickPending = false;
    powerWakeWithin(0);
  }
}

bool motionGameSample(int16_t &x, int16_t &y) {
  if (!mpuReady || !gameSampleValid || millis() - gameSampleMs > 250) return false;
  x = gameX; y = gameY;
  return true;
}

bool motionGetViewPose(int16_t v[3]) { return raiseDet.pose(v); }

void motionSetViewPose(const int16_t v[3]) { raiseDet.setPose(v); }

// ---- Recorder (serial r / x / y) --------------------------------------------------
// Raw samples for tuning the step and raise detectors on a PC
// (firmware/test/motion_replay.cpp, tools/motion_tune.py). Start it on USB,
// unplug, do the session, replug and dump: replugging doesn't reboot.

#define REC_MAX_SAMPLES 10000  // 60 KB, ~6.7 min at 25 Hz
#define REC_MAX_MARKS   64

struct RecMark {
  uint16_t sample;
  uint8_t  event;
};
static int16_t *recBuf = nullptr;  // ax, ay, az per sample (mg)
static uint16_t recCount = 0;
static bool     recOn = false;
static RecMark  recMarks[REC_MAX_MARKS];
static uint8_t  recMarkCount = 0;

void motionRecordStart() {
  free(recBuf);
  recBuf = (int16_t *)malloc(REC_MAX_SAMPLES * 3 * sizeof(int16_t));
  recCount = 0;
  recMarkCount = 0;
  recOn = recBuf != nullptr;
  if (recOn)
    Serial.printf("[Rec] Recording, up to %u s. x stops, y dumps\n", REC_MAX_SAMPLES / MOTION_SAMPLE_HZ);
  else
    Serial.println("[Rec] Not enough memory");
}

void motionRecordStop() {
  if (!recOn) return;
  recOn = false;
  Serial.printf("[Rec] Stopped: %u samples (%u s)\n", recCount, recCount / MOTION_SAMPLE_HZ);
}

void motionRecordMark(uint8_t event) {
  if (recOn && recMarkCount < REC_MAX_MARKS) recMarks[recMarkCount++] = {recCount, event};
}

static void recordSample(int32_t ax, int32_t ay, int32_t az) {
  if (!recOn) return;
  int16_t *p = recBuf + (size_t)recCount * 3;
  p[0] = (int16_t)ax;
  p[1] = (int16_t)ay;
  p[2] = (int16_t)az;
  if (++recCount >= REC_MAX_SAMPLES) motionRecordStop();
}

void motionRecordDump() {
  motionRecordStop();
  if (!recBuf) {
    Serial.println("[Rec] Nothing recorded");
    return;
  }
  // Serial normally drops whatever the computer doesn't take at once (it must
  // never block on battery); every line of a dump matters.
  Serial.setTxTimeoutMs(200);
  Serial.printf("# motion recording: %u samples, %d Hz, mg\n", recCount, MOTION_SAMPLE_HZ);
  int16_t pose[3];
  const bool learned = raiseDet.pose(pose);
  Serial.printf("# pose %d %d %d %d\n", pose[0], pose[1], pose[2], learned ? 1 : 0);
  for (uint8_t i = 0; i < recMarkCount; i++)
    Serial.printf("# mark %u %u\n", recMarks[i].sample, recMarks[i].event);
  Serial.println("t_ms,ax,ay,az");
  for (uint16_t i = 0; i < recCount; i++) {
    const int16_t *p = recBuf + (size_t)i * 3;
    Serial.printf("%lu,%d,%d,%d\n", (unsigned long)i * SAMPLE_MS, p[0], p[1], p[2]);
  }
  Serial.println("# end");
  Serial.flush();
  Serial.setTxTimeoutMs(0);
  free(recBuf);
  recBuf = nullptr;
  recCount = 0;
}

// ---- Per-sample processing --------------------------------------------------------

static void processSample(int32_t ax, int32_t ay, int32_t az, uint32_t t) {
  lastSampleMs = t;
  physicalStillness.feed(ax, ay, az, t);
  const int32_t rawX = GAME_TILT_SWAP_XY ? ay : ax;
  const int32_t rawY = GAME_TILT_SWAP_XY ? ax : ay;
  // Smooth hand tremor; the first sample must not drift up from zero.
  const int weight = gameMode ? 1 : 2; // less filter lag while actively steering
  gameX = gameSampleValid ? (gameX * weight + (GAME_TILT_INVERT_X ? -rawX : rawX)) / (weight + 1) : (GAME_TILT_INVERT_X ? -rawX : rawX);
  gameY = gameSampleValid ? (gameY * weight + (GAME_TILT_INVERT_Y ? -rawY : rawY)) / (weight + 1) : (GAME_TILT_INVERT_Y ? -rawY : rawY);
  gameSampleValid = true;
  gameSampleMs = t;
  recordSample(ax, ay, az);
  const int32_t magMG = motionIsqrt(ax * ax + ay * ay + az * az);
  uint32_t steps = stepDet.feed(magMG, t);
  const int32_t deviation = stepDet.deviation();  // |a| minus the gravity baseline
  const int32_t absDev = deviation < 0 ? -deviation : deviation;

#ifdef MOTION_TUNE
  Serial.printf("[Tune] mag=%ld dev=%ld walking=%d steps=%lu\n", (long)magMG, (long)deviation,
                (int)stepDet.walking(), (unsigned long)stepsToday);
#endif

  if (absDev > 200) lastSignificantMotionTime = t;   // Smart AOD
  if (absDev > WORN_DEVIATION_MG) lastWornMotionMs = t;

  // Shake detection (violent spike)
  if (absDev > SHAKE_DEVIATION_MG && !shakeDetectedFlag) {
    Serial.println("[Motion] Shake detected!");
    shakeDetectedFlag = true;
    shakeDetectedMs = t;
  }

  if (!gameMode) while (steps--) countStep();

  switch (raiseDet.feed(ax, ay, az, magMG, t, stepDet.walking())) {
    case RaiseDetector::RAISE:
      raisePending = true;
      raiseAtMs = t;
      break;
    case RaiseDetector::WRIST_DOWN:
      wristDownPending = true;
      break;
    case RaiseDetector::FLICK:
      flickPending = true;
      break;
    default:
      break;
  }
#ifdef RAISE_TUNE
  Serial.printf("[Raise] g=%ld,%ld,%ld cos=%ld\n", (long)raiseDet.gx(), (long)raiseDet.gy(),
                (long)raiseDet.gz(), (long)raiseDet.viewCosPct());
#endif
}

// Read everything the FIFO collected. Samples are SAMPLE_MS apart and the
// newest one is (about) now, which gives every sample its timestamp.
static bool drainFifo(uint32_t now) {
  uint8_t c[2];
  if (!readRegs(REG_FIFO_COUNT_H, c, 2)) return false;
  uint16_t count = (uint16_t)((c[0] << 8) | c[1]);
  if (count >= FIFO_BYTES - SAMPLE_BYTES) {
    // Overflowed: the MPU dropped bytes and the sample boundaries are lost.
    fifoRestart();
    return true;
  }
  uint16_t samples = count / SAMPLE_BYTES;
  uint32_t t = now - (uint32_t)(samples ? samples - 1 : 0) * SAMPLE_MS;
  uint8_t buf[READ_CHUNK * SAMPLE_BYTES];
  while (samples) {
    uint16_t n = samples > READ_CHUNK ? READ_CHUNK : samples;
    if (!readRegs(REG_FIFO_R_W, buf, (size_t)n * SAMPLE_BYTES)) {
      fifoRestart();
      return false;
    }
    for (uint16_t i = 0; i < n; i++, t += SAMPLE_MS) {
      const uint8_t *p = buf + i * SAMPLE_BYTES;
      int32_t ax = (int16_t)((p[0] << 8) | p[1]) * MG_PER_LSB_X1000 / 1000;
      int32_t ay = (int16_t)((p[2] << 8) | p[3]) * MG_PER_LSB_X1000 / 1000;
      int32_t az = (int16_t)((p[4] << 8) | p[5]) * MG_PER_LSB_X1000 / 1000;
      processSample(ax, ay, az, t);
    }
    samples -= n;
  }
  return true;
}

bool motionHealthy() {
  return mpuReady && gameSampleValid && millis() - lastSampleMs < 5000;
}

void motionPrintDiagnostics() {
  if (!mpuReady) {
    Serial.println("[Motion] No MPU6050");
    return;
  }
  gpio_intr_disable((gpio_num_t)PIN_MOTION_INT);
  int idleHigh = 0, idleLow = 0;
  intWireOk(&idleHigh, &idleLow);
  if (intUsable) gpio_intr_enable((gpio_num_t)PIN_MOTION_INT);
  Serial.printf("[Motion] INT wire (D3): %s\n",
                idleHigh == 1 && idleLow == 0 ? "ok, follows the MPU"
                : idleHigh == idleLow ? (idleLow ? "stays HIGH whatever the MPU drives - not on INT (XCL/XDA? 3.3V?)"
                                                 : "stays LOW whatever the MPU drives - not connected")
                                      : "inverted?");

  uint8_t fc[2] = {0, 0};
  readRegs(REG_FIFO_COUNT_H, fc, 2);
  int16_t pose[3];
  Serial.printf("[Motion] 0x%02X | INT pin %d, %lu interrupts%s | %s%s | gravity %ld %ld %ld mg | "
                "FIFO %u B | steps %lu | still %lu s | view pose %s, cos %ld\n",
                mpuAddr, gpio_get_level((gpio_num_t)PIN_MOTION_INT), (unsigned long)motionIrqCount,
                intUsable ? "" : " (interrupt off)",
                stillMode ? "still (slow reads)" : "moving (fast reads)",
                stepDet.walking() ? ", walking" : "", (long)raiseDet.gx(), (long)raiseDet.gy(),
                (long)raiseDet.gz(), (unsigned)((fc[0] << 8) | fc[1]), (unsigned long)stepsToday,
                (unsigned long)(motionStillMs() / 1000), raiseDet.pose(pose) ? "learned" : "not learned",
                (long)raiseDet.viewCosPct());
}

bool motionTick() {
  uint32_t now = millis();
  bool woken = false;

  if (!mpuReady) {
    const uint32_t elapsed = now - lastProbeMs;
    if (elapsed >= 5000) motionSetup();
    powerWakeWithin(elapsed >= 5000 ? 5000 : 5000 - elapsed);
    now = millis(); // initialization performs timed I2C/reset work
  }

  if (mpuReady) {
    bool irq = motionIrq;
    if (irq) {
      motionIrq = false;
      lastSignificantMotionTime = lastWornMotionMs = now;
      readReg(REG_INT_STATUS);  // clears the latched INT line
      setStillMode(false);      // (and disables the MPU's interrupt)
      // Still high with nothing pending: D3 isn't getting the MPU's INT (a
      // wiring fault). Re-arming would wake us nonstop and the watch would
      // never sleep, so give up on the interrupt and use timed reads only.
      if (!gpio_get_level((gpio_num_t)PIN_MOTION_INT)) {
        intStuckCount = 0;
        gpio_intr_enable((gpio_num_t)PIN_MOTION_INT);
      } else if (++intStuckCount < 20) {
        gpio_intr_enable((gpio_num_t)PIN_MOTION_INT);
      } else {
        intUsable = false;
        gpio_wakeup_disable((gpio_num_t)PIN_MOTION_INT);
        Serial.println("[Motion] INT (D3) stays high with nothing pending - check its wire. "
                       "Interrupt off: timed reads only, no motion wake from deep sleep");
      }
    }
    uint32_t period = readPeriod();
    if (irq || now - lastReadMs >= period) {
      lastReadMs = now;
      const bool readOk = drainFifo(now);
      now = millis(); // I2C reads may advance the clock
      if (!readOk || now - lastSampleMs > 6000) {
        if (++consecutiveReadFailures >= 3) {
          mpuReady = false; gameSampleValid = false; lastProbeMs = now;
          gpio_intr_disable((gpio_num_t)PIN_MOTION_INT);
          gpio_wakeup_disable((gpio_num_t)PIN_MOTION_INT);
          Serial.println("[Motion] Sensor unavailable - retrying in 5 seconds");
        }
      } else consecutiveReadFailures = 0;
      if (!mpuReady) { powerWakeWithin(5000); return false; }
      // Back to slow batches once nothing has moved for a while (and the
      // screen is asleep: shake-to-dismiss needs fresh samples).
      if (!stillMode && isDisplayAsleep() && now - lastWornMotionMs >= MOTION_STILL_AFTER_MS)
        setStillMode(true);
      else if (stillMode && now - lastWornMotionMs < MOTION_STILL_AFTER_MS)
        setStillMode(false);
    }
    uint32_t since = now - lastReadMs;
    period = readPeriod();
    powerWakeWithin(since >= period ? 0 : period - since);

    if (raisePending) {
      raisePending = false;
      // Only act on a raise from this batch, not one buried in an old one.
      if (!gameMode && now - raiseAtMs < 1000 && (isDisplayAsleep() || isDisplayDim())) {
        Serial.println("[Motion] Raise to wake");
        wakeDisplay();
        raiseDet.armWristDown(true);  // lowering the wrist again ends it early
        woken = true;
      }
    }
    if (wristDownPending) {
      wristDownPending = false;
      if (!gameMode && !isDisplayAsleep()) {
        Serial.println("[Motion] Wrist down");
        displaySleepNow();
      }
    }
    if (flickPending) {
      flickPending = false;
      if (!gameMode) screenOnFlick();  // ignored while the screen is asleep
    }
    // Asleep by timeout instead: nothing left to end early.
    if (isDisplayAsleep() && raiseDet.wristDownArmed()) raiseDet.armWristDown(false);
  }

  // Midnight rollover check — once a minute
  static uint32_t lastMidnightCheck = 0;
  if (now - lastMidnightCheck > 60000U) {
    lastMidnightCheck = now;
    maybeMidnightRollover();
  }

  return woken;
}

bool motionCheckForShake() {
  if (!shakeDetectedFlag)
    return false;
  // Always consume, even when stale, so an old jolt can never dismiss a
  // later notification. Only honor shakes within the freshness window.
  shakeDetectedFlag = false;
  return shakeIsFresh(millis(), shakeDetectedMs, SHAKE_MAX_AGE_MS);
}

uint32_t motionGetIdleTimeMs() {
  return physicalStillness.idleMs(millis());
}

void motionResetIdleTime() {
  lastUserActivityMs = millis(); // explicit interaction only; notification wake is separate
}

uint32_t motionStillMs() {
  if (!mpuReady) return 0;
  uint32_t physical = physicalStillness.idleMs(millis());
  uint32_t interaction = millis() - lastUserActivityMs;
  return physical < interaction ? physical : interaction;
}

bool motionPrepareDeepSleep() {
  if (!mpuReady || !intUsable) return false;  // no working INT line: button wake only
  // The accelerometer keeps measuring (~0.5 mA) so its motion detector can
  // wake the ESP32; the FIFO isn't needed while the ESP32 is off.
  writeReg(REG_FIFO_EN, 0x00);
  writeReg(REG_USER_CTRL, 0x00);
  writeReg(REG_MOT_THR, MOTION_WAKE_THRESHOLD);
  writeReg(REG_INT_ENABLE, INT_MOT_EN);
  readReg(REG_INT_STATUS);  // INT low before we sleep, or we'd wake at once
  return true;
}
