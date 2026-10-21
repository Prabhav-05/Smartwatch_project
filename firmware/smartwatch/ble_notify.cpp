#include "ble_notify.h"
#include "battery.h"
#include "config.h"
#include "display.h"
#include "motion.h"
#include "motor.h"
#include "notifications.h"
#include "ota.h"
#include "phone_data.h"
#include "power.h"
#include "protocol_parse.h"
#include "screen.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include <string.h>

// =============================================================================
// ble_notify.cpp — NimBLE GATT peripheral server
// =============================================================================

static NimBLEServer *pServer = nullptr;
static NimBLECharacteristic *pCharRx = nullptr;
static NimBLECharacteristic *pCharTx = nullptr;
static NimBLECharacteristic *pCharOta = nullptr;
static volatile bool connected = false;
static volatile uint16_t connHandle = 0;
static volatile uint16_t connInterval = 0;   // 1.25 ms units, as the phone set it
static volatile uint16_t connLatency = 0;
static volatile bool connParamsChanged = false;
static uint32_t lastTrafficMs = 0;           // last message from the phone

struct BleRxMsg {
  uint16_t len;
  char data[BLE_RX_MAX_LEN + 1];
};
static QueueHandle_t rxQueue = nullptr;

// ---- Callbacks (BLE host task — keep them tiny) ------------------------------

class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *pSvr, NimBLEConnInfo &connInfo) override {
    connHandle = connInfo.getConnHandle();
    connInterval = connInfo.getConnInterval();
    connLatency = connInfo.getConnLatency();
    connected = true;
    powerNotify();
  }

  void onDisconnect(NimBLEServer *pSvr, NimBLEConnInfo &connInfo, int reason) override {
    connected = false;
    NimBLEDevice::startAdvertising();  // let the phone reconnect
    Serial.printf("[BLE] Link down, reason 0x%03X\n", reason);
    powerNotify();
  }

  void onConnParamsUpdate(NimBLEConnInfo &connInfo) override {
    connInterval = connInfo.getConnInterval();
    connLatency = connInfo.getConnLatency();
    connParamsChanged = true;
  }

  // The phone's setup steps after the link comes up, for diagnosing a phone
  // that connects but never sends anything.
  void onMTUChange(uint16_t MTU, NimBLEConnInfo &connInfo) override {
    Serial.printf("[BLE] MTU %u\n", MTU);
  }

  void onAuthenticationComplete(NimBLEConnInfo &connInfo) override {
    Serial.printf("[BLE] Security: encrypted=%d bonded=%d\n", connInfo.isEncrypted(), connInfo.isBonded());
  }
};

class TxCallbacks : public NimBLECharacteristicCallbacks {
  void onSubscribe(NimBLECharacteristic *pCharacteristic, NimBLEConnInfo &connInfo, uint16_t subValue) override {
    Serial.printf("[BLE] Phone %s watch commands\n", subValue ? "subscribed to" : "unsubscribed from");
  }
};

// Firmware update chunks (ota.cpp writes them to flash right here).
class OtaCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *c, NimBLEConnInfo &connInfo) override {
    NimBLEAttValue v = c->getValue();
    uint8_t reply[6];
    const size_t n = otaHandleWrite(v.data(), v.size(), reply);
    if (n) {
      c->setValue(reply, n);
      c->notify();
    }
  }
};

class RxCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *pCharacteristic, NimBLEConnInfo &connInfo) override {
    if (!rxQueue) return;
    std::string raw = pCharacteristic->getValue();
    if (raw.empty()) return;
    BleRxMsg msg;
    msg.len = (uint16_t)(raw.size() > BLE_RX_MAX_LEN ? BLE_RX_MAX_LEN : raw.size());
    memcpy(msg.data, raw.data(), msg.len);
    msg.data[msg.len] = '\0';
    xQueueSend(rxQueue, &msg, 0);  // drop if loop() is badly behind
    powerNotify();                 // loop() may be asleep
  }
};

// ---- Message handlers (main task) ----------------------------------------------

static void sendState();
static void sendPowerStats();

static void handleNotification(const std::string &app, const std::string &text) {
  static uint32_t lastBuzzMs = 0;
  static bool buzzedOnce = false;
  notifPush(app.c_str(), text.c_str());
  screenShowNotification();
  // Messages arriving in a burst still show, but only the first one buzzes.
  if (!buzzedOnce || millis() - lastBuzzMs >= NOTIF_BUZZ_COOLDOWN_MS) {
    motorPulse();
    displayFlash(2);
    lastBuzzMs = millis();
    buzzedOnce = true;
  }
}

static void handleConfig(const std::string &raw) {
  // 0 lat | 1 lon | 2 timeout | 3 stepGoal | 4 vib | 5 bright | 6 dnd
  // 7 dndStart | 8 dndEnd | 9 units | 10 watchface
  // lat/lon are unused now (the phone fetches weather itself); dndStart/End
  // are enforced by the phone.
  std::vector<std::string> f = splitConfigPayload(raw);
  long v = 0;

  if (parseLong(f[2], v)) {
    if (v < 2000) v = 2000;
    if (v > 60000) v = 60000;
    displayDimTimeoutMs = (int)v;
  }
  if (parseLong(f[3], v) && v > 0) {
    uint16_t sg = clampStepGoal((unsigned long)v);
    if (sg != stepGoal) { stepGoal = sg; markScreenDirty(); }
  }
  if (parseLong(f[4], v) && v >= 0 && v <= 100) vibrationPct = (uint8_t)v;
  if (parseLong(f[5], v) && v >= 0 && v <= 100 && (uint8_t)v != brightnessPct) {
    brightnessPct = (uint8_t)v;
    applyBrightness();  // ignored while dimmed / in AOD
  }
  if (!f[6].empty()) {
    bool d = (f[6][0] == '1');
    if (d != dndEnabled) { dndEnabled = d; markScreenDirty(); }
  }
  if (!f[9].empty()) {
    bool u = (f[9][0] == '1');
    if (u != unitsImperial) { unitsImperial = u; markScreenDirty(); }
  }
  if (parseLong(f[10], v) && v >= 0 && v < WATCHFACE_COUNT && (uint8_t)v != watchfaceStyle) {
    watchfaceStyle = (uint8_t)v;
    markScreenDirty();
  }
  if (parseLong(f[11], v) && v >= 0 && v < AOD_MODE_COUNT) aodMode = (uint8_t)v;
  // The DND window also drives "Smart" AOD: the screen stays off at night.
  int s = parseHHMM(f[7]);
  int e = parseHHMM(f[8]);
  if (s >= 0 && e >= 0) {
    dndStartMin = (int16_t)s;
    dndEndMin = (int16_t)e;
  }
  nvsPersistAll();
}

static void handlePhoneBattery(const std::string &raw) {
  static bool lowAlerted = false;
  std::vector<std::string> f = splitFields(raw, 2);
  long v = 0;
  if (!parseLong(f[0], v) || v < 0 || v > 100) return;
  phoneBatteryLevel = (int)v;
  phoneCharging = (f[1] == "1");
  markScreenDirty();

  if (phoneCharging || phoneBatteryLevel > PHONE_LOW_BATT_PCT + 5) {
    lowAlerted = false;
  } else if (!lowAlerted && phoneBatteryLevel <= PHONE_LOW_BATT_PCT) {
    lowAlerted = true;
    char msg[24];
    snprintf(msg, sizeof(msg), "Phone battery %d%%", phoneBatteryLevel);
    wakeDisplay();
    screenToast(msg);
    motorPulse();
  }
}

static void handleMessage(const std::string &raw) {
  Serial.printf("[BLE] RX %s\n", raw.c_str());
  const std::string tag = messageTag(raw);
  long v = 0;

  if (tag == "NOTIF") {
    std::vector<std::string> f = splitFields(raw, 2);
    handleNotification(f[0].empty() ? "Notification" : f[0], f[1]);

  } else if (tag == "TIME") {
    long long localEpoch = 0;
    if (parseTimePayload(raw, localEpoch)) {
      timeApplyFromPhone(localEpoch);
      motionClockChanged();  // steps restored at boot may belong to an earlier day
      markScreenDirty();
    }

  } else if (tag == "WX") {
    WeatherData w;
    if (parseWeatherPayload(raw, w)) {
      weatherSet(w);
      screenOnWeatherUpdated();
    }

  } else if (tag == "MEDIA") {
    std::vector<std::string> f = splitFields(raw, 3);
    copyField(mediaArtist, sizeof(mediaArtist), f[0]);
    copyField(mediaTitle, sizeof(mediaTitle), f[1]);
    mediaIsPlaying = (f[2] == "1");
    mediaKnown = true;
    markScreenDirty();

  } else if (tag == "BATT") {
    handlePhoneBattery(raw);

  } else if (tag == "CONFIG") {
    handleConfig(raw);

  } else if (tag == "CAM") {
    std::vector<std::string> f = splitFields(raw, 1);
    if (parseLong(f[0], v) && v >= 0 && v <= 255) {
      camState = (uint8_t)v;
      camStateMs = millis();
      if (camState == CAM_SAVED) motorVibrateDuration(80);
      markScreenDirty();
    }

  } else if (tag == "PHONE") {
    std::vector<std::string> f = splitFields(raw, 1);
    phoneRinging = (f[0] == "1");
    phoneStateMs = millis();
    markScreenDirty();

  } else if (tag == "NAV") {
    // NAV|1|distance|instruction|eta while Maps navigates; NAV|0 when it stops.
    std::vector<std::string> f = splitFields(raw, 4);
    if (f[0] == "1") {
      const bool newTurn = !navActive || f[2] != std::string(navText);
      copyField(navDist, sizeof(navDist), f[1]);
      copyField(navText, sizeof(navText), f[2]);
      copyField(navEta, sizeof(navEta), f[3]);
      navTurn = navTurnFromText(f[2]);
      navActive = true;
      navUpdatedMs = millis();
      if (newTurn) screenNavTurn();  // a new maneuver: show it
      else markScreenDirty();        // just the distance counting down
    } else if (navActive) {
      navActive = false;
      markScreenDirty();
    }

  } else if (tag == "AGENDA") {
    // AGENDA|count, then that many EVT| (count 0 = nothing coming up).
    agendaCount = 0;
    agendaKnown = true;
    markScreenDirty();

  } else if (tag == "EVT") {
    std::vector<std::string> f = splitFields(raw, 6);
    long i = -1, start = 0, end = 0;
    if (parseLong(f[0], i) && i >= 0 && i < AGENDA_MAX && parseLong(f[1], start) &&
        parseLong(f[2], end)) {
      AgendaEvent &e = agenda[i];
      e.start = (uint32_t)start;
      e.end = (uint32_t)end;
      e.allDay = f[3] == "1";
      copyField(e.title, sizeof(e.title), f[4].empty() ? std::string("(no title)") : f[4]);
      copyField(e.place, sizeof(e.place), f[5]);
      if (agendaCount < i + 1) agendaCount = (uint8_t)(i + 1);
      markScreenDirty();
    }

  } else if (tag == "CALL") {
    // CALL|1|caller|app while it rings; CALL|0 once answered, declined or over.
    std::vector<std::string> f = splitFields(raw, 3);
    if (f[0] == "1") {
      copyField(callName, sizeof(callName), f[1].empty() ? std::string("Unknown caller") : f[1]);
      copyField(callApp, sizeof(callApp), f[2].empty() ? std::string("Phone") : f[2]);
      callActive = true;
      callStartMs = millis();
      screenShowCall();
      motorStartPattern(10, 400, 600);  // silent while MOTOR_ENABLED is 0
    } else {
      callActive = false;
      screenEndCall();
      motorStop();
    }

  } else if (tag == "FIND") {
    wakeDisplay();
    screenToast("Here I am!");
    motorStartPattern(6, 300, 200);

  } else if (tag == "VIB") {
    std::vector<std::string> f = splitFields(raw, 1);
    long ms = MOTOR_PULSE_MS;
    if (parseLong(f[0], v)) ms = v < 20 ? 20 : (v > 10000 ? 10000 : v);
    motorVibrateDuration((uint32_t)ms);

  } else if (tag == "FINDBADGE") {
    motorStartPattern(5, 120, 120);

  } else if (tag == "STEPS_RESET") {
    resetStepsToday();
    screenToast("Steps reset");

  } else if (tag == "REQ") {
    sendState();

  } else if (tag == "PWR") {
    sendPowerStats();

  } else if (tag == "SIM") {
    // Bench testing: the PC acts out a wearer (docs/POWER.md).
    std::vector<std::string> f = splitFields(raw, 2);
    if (f[0] == "raise") {
      motionSimulateRaise();
    } else if (f[0] == "press" || f[0] == "hold") {
      const bool top = (f[1] != "bottom");
      handleButtonPress(f[0] == "press" ? (top ? BUTTON_TOP_PRESS : BUTTON_BOTTOM_PRESS)
                                        : (top ? BUTTON_TOP_HOLD : BUTTON_BOTTOM_HOLD));
    } else if (f[0] == "steps" && parseLong(f[1], v) && v > 0 && v <= 10000) {
      for (long i = 0; i < v; i++) motionInjectStep();
    }

  } else if (tag == "WEATHER") {
    // Legacy "WEATHER|lat|lon" from older app builds — the phone now sends
    // finished weather (WX|) instead, so there is nothing to do.

  } else {
    // Legacy "App|Message" from older app builds, or a bare string.
    size_t pipe = raw.find('|');
    if (pipe != std::string::npos) handleNotification(raw.substr(0, pipe), raw.substr(pipe + 1));
    else                           handleNotification("Notification", raw);
  }
}

void bleProcessIncoming() {
  if (!rxQueue) return;
  BleRxMsg msg;
  // Bounded per loop so a burst can't starve the button or the display.
  for (int i = 0; i < 4 && xQueueReceive(rxQueue, &msg, 0) == pdTRUE; i++) {
    lastTrafficMs = millis();
    handleMessage(std::string(msg.data, msg.len));
  }
  if (uxQueueMessagesWaiting(rxQueue)) powerWakeWithin(0);  // more to do: come straight back
}

// ---- Outgoing -----------------------------------------------------------------

static void sendBytes(const uint8_t *data, size_t len) {
  if (!connected || !pCharTx) return;
  pCharTx->setValue(data, len);
  pCharTx->notify();
}

void bleSendCommand(uint8_t cmd) {
  sendBytes(&cmd, 1);
  Serial.printf("[BLE] TX cmd %u\n", cmd);
}

void bleSendBattery(uint8_t pct, bool charging) {
  uint8_t p[3] = {CMD_BATTERY, pct, (uint8_t)(charging ? 1 : 0)};
  sendBytes(p, 3);
}

void bleSendSteps(uint32_t steps) {
  uint8_t p[5] = {CMD_STEPS, (uint8_t)(steps & 0xFF), (uint8_t)((steps >> 8) & 0xFF),
                  (uint8_t)((steps >> 16) & 0xFF), (uint8_t)((steps >> 24) & 0xFF)};
  sendBytes(p, 5);
}

void bleSendWatchface(uint8_t style) {
  uint8_t p[2] = {CMD_WATCHFACE, style};
  sendBytes(p, 2);
}

static uint32_t lastStepReportMs = 0;
static uint32_t lastReportedSteps = 0xFFFFFFFFUL;

static void sendState() {
  bleSendSteps(stepsToday);
  bleSendWatchface(watchfaceStyle);
  if (watchBatteryPct >= 0) bleSendBattery((uint8_t)watchBatteryPct, watchCharging);
  lastReportedSteps = stepsToday;
  lastStepReportMs = millis();
}

// Reply to PWR| (bench testing). 20 bytes, little-endian, fits the default MTU:
//   [0] CMD_POWER_STATS  [1-2] battery mV  [3] battery % (255 = unknown)
//   [4-7] uptime s  [8-9] screen on (bright + dim) s  [10-11] AOD min
//   [12-13] panel off min  [14-17] loop() passes
//   [18-19] effective connection interval, interval x (latency + 1), 1.25 ms units
static void sendPowerStats() {
  uint32_t st[4];
  displayGetStateMs(st);
  uint8_t p[20];
  auto put16 = [&](int i, uint32_t x) {
    if (x > 0xFFFF) x = 0xFFFF;
    p[i] = (uint8_t)(x & 0xFF);
    p[i + 1] = (uint8_t)(x >> 8);
  };
  auto put32 = [&](int i, uint32_t x) {
    for (int k = 0; k < 4; k++) p[i + k] = (uint8_t)(x >> (8 * k));
  };
  const int mv = batteryMillivolts();
  p[0] = CMD_POWER_STATS;
  put16(1, mv > 0 ? (uint32_t)mv : 0);
  p[3] = watchBatteryPct >= 0 ? (uint8_t)watchBatteryPct : 255;
  put32(4, millis() / 1000);
  put16(8, (st[0] + st[1]) / 1000);
  put16(10, st[2] / 60000);
  put16(12, st[3] / 60000);
  put32(14, powerLoopWakes());
  put16(18, (uint32_t)connInterval * (connLatency + 1));
  sendBytes(p, sizeof(p));
}

// Advertise fast right after a disconnect (quick reconnect), slower once the
// phone has been gone a minute, and slowest once it's clearly away. Every
// advert wakes the radio.
enum AdvSpeed : uint8_t { ADV_FAST, ADV_SLOW, ADV_IDLE };
static AdvSpeed advSpeed = ADV_FAST;

static void setAdvertisingSpeed(AdvSpeed speed) {
  NimBLEAdvertising *adv = NimBLEDevice::getAdvertising();
  bool wasOn = adv->isAdvertising();
  if (wasOn) NimBLEDevice::stopAdvertising();
  const uint16_t units = speed == ADV_FAST ? BLE_ADV_FAST_UNITS
                       : speed == ADV_SLOW ? BLE_ADV_SLOW_UNITS : BLE_ADV_IDLE_UNITS;
  adv->setMinInterval(units);
  adv->setMaxInterval(units + units / 8);
  if (wasOn || !connected) NimBLEDevice::startAdvertising();
  advSpeed = speed;
  Serial.printf("[BLE] Advertising every %u ms\n", (unsigned)(units * 5 / 8));
}

static uint32_t msLeft(uint32_t now, uint32_t since, uint32_t period) {
  uint32_t el = now - since;
  return el >= period ? 0 : period - el;
}

// Once the phone has sent nothing for a while, ask it for a slow connection:
// the radio then wakes every ~0.8 s instead of every ~0.1-0.3 s. The phone
// speeds it up again on its own when it has a burst to send.
static void maybeRequestIdleParams(uint32_t now) {
  static uint32_t lastRequestMs = 0;
  static bool requested = false;
  const uint32_t effective = (uint32_t)connInterval * (connLatency + 1);  // 1.25 ms units
  if (effective >= (uint32_t)BLE_IDLE_MIN_UNITS * (BLE_IDLE_LATENCY + 1)) return;  // already slow
  uint32_t quiet = now - lastTrafficMs;
  if (quiet < BLE_IDLE_AFTER_MS) {
    powerWakeWithin(BLE_IDLE_AFTER_MS - quiet);
    return;
  }
  if (requested && now - lastRequestMs < 60000UL) return;  // the phone said no recently
  requested = true;
  lastRequestMs = now;
  pServer->updateConnParams(connHandle, BLE_IDLE_MIN_UNITS, BLE_IDLE_MAX_UNITS,
                            BLE_IDLE_LATENCY, BLE_IDLE_TIMEOUT_UNITS);
}

void bleTick() {
  static bool wasConnected = false;
  static uint32_t connectedAt = 0;
  static uint32_t disconnectedAt = 0;
  static bool helloSent = false;
  const uint32_t now = millis();

  bool c = connected;
  if (c != wasConnected) {
    wasConnected = c;
    markScreenDirty();
    Serial.println(c ? "[BLE] Phone connected" : "[BLE] Phone disconnected — advertising");
    if (c) {
      connectedAt = lastTrafficMs = now;
      helloSent = false;
    } else {
      disconnectedAt = now;
      phoneRinging = false;
      if (callActive) {  // CALL|0 can't arrive any more
        callActive = false;
        screenEndCall();
      }
      navActive = false;  // nor NAV|0
      camState = CAM_UNKNOWN;
      if (advSpeed != ADV_FAST) setAdvertisingSpeed(ADV_FAST);
    }
  }
  if (!c) {
    if (advSpeed == ADV_FAST && now - disconnectedAt >= BLE_ADV_FAST_MS) setAdvertisingSpeed(ADV_SLOW);
    if (advSpeed == ADV_SLOW && now - disconnectedAt >= BLE_ADV_IDLE_MS) setAdvertisingSpeed(ADV_IDLE);
    if (advSpeed == ADV_FAST)      powerWakeWithin(msLeft(now, disconnectedAt, BLE_ADV_FAST_MS));
    else if (advSpeed == ADV_SLOW) powerWakeWithin(msLeft(now, disconnectedAt, BLE_ADV_IDLE_MS));
    return;
  }

  if (connParamsChanged) {
    connParamsChanged = false;
    Serial.printf("[BLE] Connection: interval %u ms, latency %u\n",
                  (unsigned)(connInterval * 5 / 4), (unsigned)connLatency);
  }

  // Give the phone time to subscribe to TX before the first report.
  if (!helloSent) {
    if (now - connectedAt >= BLE_HELLO_DELAY_MS) {
      helloSent = true;
      sendState();
    } else {
      powerWakeWithin(msLeft(now, connectedAt, BLE_HELLO_DELAY_MS));
    }
  }
  if (helloSent && stepsToday != lastReportedSteps) {
    if (now - lastStepReportMs >= STEP_REPORT_MIN_MS) {
      bleSendSteps(stepsToday);
      lastReportedSteps = stepsToday;
      lastStepReportMs = now;
    } else {
      powerWakeWithin(msLeft(now, lastStepReportMs, STEP_REPORT_MIN_MS));
    }
  }
  if (helloSent) maybeRequestIdleParams(now);
}

void bleShutdown() {
  NimBLEDevice::stopAdvertising();
  if (connected && pServer) {
    pServer->disconnect(connHandle);
    delay(100);  // let the terminate packet go out
  }
}

bool bleConnected() { return connected; }

void bleSetup() {
  rxQueue = xQueueCreate(BLE_RX_QUEUE_DEPTH, sizeof(BleRxMsg));

  NimBLEDevice::init(BLE_DEVICE_NAME);
  NimBLEDevice::setPower(BLE_TX_POWER_DBM);  // default +9 dBm is overkill for a pocket
  NimBLEDevice::setMTU(BLE_MTU);
  NimBLEDevice::setSecurityAuth(true, true, true);
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);

  pServer = NimBLEDevice::createServer();
  pServer->setCallbacks(new ServerCallbacks());

  NimBLEService *pService = pServer->createService(BLE_SERVICE_UUID);
  pCharRx = pService->createCharacteristic(BLE_CHAR_UUID, NIMBLE_PROPERTY::WRITE);
  pCharRx->setCallbacks(new RxCallbacks());
  pCharOta = pService->createCharacteristic(
      BLE_CHAR_OTA_UUID,
      NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_ENC | NIMBLE_PROPERTY::NOTIFY);
  pCharOta->setCallbacks(new OtaCallbacks());
  pCharTx = pService->createCharacteristic(BLE_CHAR_MEDIA_UUID, NIMBLE_PROPERTY::NOTIFY);
  pCharTx->setCallbacks(new TxCallbacks());
  // (NimBLE 2.x starts services together with the server; no start() needed.)

  // Service UUID + name so the app (and system Bluetooth settings) can find it.
  NimBLEAdvertising *pAdv = NimBLEDevice::getAdvertising();
  pAdv->addServiceUUID(BLE_SERVICE_UUID);
  pAdv->setName(BLE_DEVICE_NAME);
  pAdv->enableScanResponse(true);
  pAdv->setMinInterval(BLE_ADV_FAST_UNITS);
  pAdv->setMaxInterval(BLE_ADV_FAST_UNITS + BLE_ADV_FAST_UNITS / 8);
  NimBLEDevice::startAdvertising();

  Serial.println("[BLE] Peripheral started, advertising as: " BLE_DEVICE_NAME);
}
