#include "ble_notify.h"
#include "battery.h"
#include "brightness.h"
#include "clock.h"
#include "config.h"
#include "display.h"
#include "motion.h"
#include "motor.h"
#include "notifications.h"
#include "ota.h"
#include "phone_data.h"
#include "power.h"
#include "protocol_parse.h"
#include "media_peers.h"
#include "transport_validation.h"
#include "screen.h"

#include <Arduino.h>
#include <Preferences.h>
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include <atomic>
#include <NimBLEDevice.h>
#include <NimBLEHIDDevice.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include <string.h>

// =============================================================================
// HID Consumer Control constants
// =============================================================================
// Standard HID usage page 0x0C, usages for media keys.
#define HID_CC_PLAY_PAUSE  0x00CD
#define HID_CC_NEXT_TRACK  0x00B5
#define HID_CC_PREV_TRACK  0x00B6
#define HID_CC_VOL_UP      0x00E9
#define HID_CC_VOL_DOWN    0x00EA

// Peer state is owned exclusively by loop(); BLE callbacks enqueue events.
static MediaPeers mediaPeers;

// =============================================================================
// ble_notify.cpp — NimBLE GATT peripheral server
// =============================================================================

static NimBLEServer *pServer = nullptr;
static NimBLECharacteristic *pCharRx = nullptr;
static NimBLECharacteristic *pCharTx = nullptr;
static NimBLECharacteristic *pCharOta = nullptr;

// HID device (Consumer Control) — used for Mac media key injection.
static NimBLEHIDDevice      *pHid     = nullptr;
static NimBLECharacteristic *pHidInput = nullptr;  // Consumer Control report

// Connection state — now multi-peer.
// "connected" is true when at least the phone peer is up (legacy callers).
static volatile bool connected = false;
static volatile uint16_t connHandle = 0;     // phone connection handle (first connected phone peer)
static volatile uint16_t connInterval = 0;   // 1.25 ms units, as the phone set it
static volatile uint16_t connLatency = 0;
static volatile bool connParamsChanged = false;
static uint32_t lastTrafficMs = 0;           // last message from any peer

enum BleEvent : uint8_t { RX_MESSAGE, PEER_CONNECT, PEER_DISCONNECT, PEER_PARAMS, HID_SUBSCRIBE, TX_SUBSCRIBE, PEER_SECURITY };
struct BleRxMsg {
  BleEvent event;
  uint16_t handle;
  uint16_t interval;
  uint16_t latency;
  uint16_t len;
  uint32_t epoch;
  bool encrypted, bonded, preBonded;
  char identity[24];
  char data[BLE_RX_MAX_LEN + 1];
};
static QueueHandle_t rxQueue = nullptr;
static QueueHandle_t criticalQueue = nullptr;
static QueueHandle_t lifecycleQueue = nullptr;
static std::atomic<uint32_t> droppedRx{0};
static char phoneOwner[24] = {}, macOwner[24] = {};
static portMUX_TYPE ownerMux = portMUX_INITIALIZER_UNLOCKED;
static bool pairingActive = false;
static uint32_t pairingStartedMs = 0;
static portMUX_TYPE epochMux = portMUX_INITIALIZER_UNLOCKED;
static transport::ConnectionEpochs callbackEpochs;

static uint32_t pairingRemainingMs() {
  portENTER_CRITICAL(&ownerMux);
  const uint32_t elapsed = millis() - pairingStartedMs;
  if (pairingActive && elapsed >= 120000) pairingActive = false;
  const uint32_t remaining = pairingActive ? 120000 - elapsed : 0;
  portEXIT_CRITICAL(&ownerMux);
  return remaining;
}
bool blePairingWindowOpen() { return pairingRemainingMs() > 0; }
void bleOpenPairingWindow() {
  const uint32_t now = millis();
  portENTER_CRITICAL(&ownerMux);
  pairingStartedMs = now; pairingActive = true;
  portEXIT_CRITICAL(&ownerMux);
  Serial.println("[BLE] Physical pairing window open for two minutes");
  powerNotify();
}
static void loadOwners() {
  Preferences prefs;
  if (prefs.begin("ble_owner_v2", true)) {
    snprintf(phoneOwner, sizeof(phoneOwner), "%s", prefs.getString("phone", "").c_str());
    snprintf(macOwner, sizeof(macOwner), "%s", prefs.getString("mac", "").c_str());
    prefs.end();
  }
  if (!phoneOwner[0] && !macOwner[0]) bleOpenPairingWindow();
}
static bool ownerMatches(const char *identity, PeerKind role) {
  if (!identity[0] || role == PEER_UNKNOWN) return false;
  bool match;
  portENTER_CRITICAL(&ownerMux);
  match = strcmp(identity, role == PEER_PHONE ? phoneOwner : macOwner) == 0;
  portEXIT_CRITICAL(&ownerMux);
  return match;
}
static bool anyOwnerMatches(const char *identity) {
  return ownerMatches(identity, PEER_PHONE) || ownerMatches(identity, PEER_MAC);
}
static bool enroll(MediaPeer &peer, PeerKind role) {
  if (!peer.encrypted || !peer.bonded || peer.identity.empty()) return false;
  if (ownerMatches(peer.identity.c_str(), role)) { peer.kind = role; return true; }
  bool empty;
  portENTER_CRITICAL(&ownerMux);
  empty = !(role == PEER_PHONE ? phoneOwner[0] : macOwner[0]);
  portEXIT_CRITICAL(&ownerMux);
  // Existing bonds migrate once into an empty role; replacement needs the buttons.
  if (!transport::canEnrollOwner(peer.encrypted, peer.bonded, false, empty, peer.preBonded, blePairingWindowOpen())) return false;
  Preferences prefs;
  if (!prefs.begin("ble_owner_v2", false)) return false;
  size_t saved = prefs.putString(role == PEER_PHONE ? "phone" : "mac", peer.identity.c_str());
  prefs.end();
  if (!saved) return false;
  portENTER_CRITICAL(&ownerMux);
  snprintf(role == PEER_PHONE ? phoneOwner : macOwner, sizeof(phoneOwner), "%s", peer.identity.c_str());
  portEXIT_CRITICAL(&ownerMux);
  peer.kind = role;
  // Replacing an owner revokes its live connection and routing immediately.
  for (auto &old : mediaPeers.peers) {
    if (!old.active || old.handle == peer.handle || old.kind != role) continue;
    old.kind = PEER_UNKNOWN; old.known = old.playing = old.hid = false;
    otaPeerDisconnected(old.handle);
    if (pServer) pServer->disconnect(old.handle);
  }
  return true;
}
static bool callbackAuthorized(NimBLEConnInfo &info) {
  return info.isEncrypted() && info.isBonded() && anyOwnerMatches(info.getIdAddress().toString().c_str());
}
static void notifyText(uint16_t handle, const std::string &text) {
  if (pCharTx) pCharTx->notify((const uint8_t *)text.data(), text.size(), handle);
}
static void sendReceipt(uint16_t handle, uint32_t id, const char *status) {
  char reply[24]; snprintf(reply, sizeof(reply), "ACK|%lu|%s", (unsigned long)id, status);
  notifyText(handle, reply);
}
static void sendInfo(uint16_t handle) {
  const esp_app_desc_t *app = esp_app_get_description();
  const uint8_t *hash = app->app_elf_sha256;
  char reply[24];
  const unsigned caps = 1 | 2 | 8 | 16 | 32 | (otaBootHealthy() ? 4 : 0);
  snprintf(reply, sizeof(reply), "INFO|2|%02x%02x%02x%02x|%u", hash[0], hash[1], hash[2], hash[3], caps);
  notifyText(handle, reply);
}
static void fillPeer(BleRxMsg &msg, NimBLEConnInfo &info) {
  msg.handle = info.getConnHandle();
  portENTER_CRITICAL(&epochMux);
  msg.epoch = callbackEpochs.current(msg.handle);
  portEXIT_CRITICAL(&epochMux);
  msg.interval = info.getConnInterval(); msg.latency = info.getConnLatency();
  msg.encrypted = info.isEncrypted(); msg.bonded = info.isBonded();
  msg.preBonded = NimBLEDevice::isBonded(info.getIdAddress());
  snprintf(msg.identity, sizeof(msg.identity), "%s", info.getIdAddress().toString().c_str());
}
// Lifecycle events have a separate queue, so data bursts cannot hide a disconnect.
static void queueEvent(BleEvent event, NimBLEConnInfo &info, uint16_t value = 0) {
  if (!lifecycleQueue) return;
  BleRxMsg msg{}; msg.event = event; msg.len = value; fillPeer(msg, info);
  if (xQueueSend(lifecycleQueue, &msg, 0) != pdTRUE) {
    droppedRx.fetch_add(1);
    if (event != PEER_DISCONNECT && pServer) pServer->disconnect(info.getConnHandle());
  }
  powerNotify();
}

static void updateConnected() {
  const MediaPeer *phone = mediaPeers.phone();
  connected = phone && phone->encrypted && phone->bonded;
  if (phone) connHandle = phone->handle;
}

static void refreshMedia() {
  const MediaPeer *source = mediaPeers.source();
  mediaKnown = source && source->known;
  copyField(mediaArtist, sizeof(mediaArtist), source ? source->artist : "");
  copyField(mediaTitle, sizeof(mediaTitle), source ? source->title : "");
  mediaIsPlaying = source && source->playing;
  markScreenDirty();  // AOD compares media state and ignores duplicate packets
}

class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer *pSvr, NimBLEConnInfo &connInfo) override {
    const bool known = NimBLEDevice::isBonded(connInfo.getIdAddress());
    if (!known && !blePairingWindowOpen()) { pSvr->disconnect(connInfo.getConnHandle()); return; }
    portENTER_CRITICAL(&epochMux);
    const uint32_t epoch = callbackEpochs.begin(connInfo.getConnHandle());
    portEXIT_CRITICAL(&epochMux);
    if (!epoch) { pSvr->disconnect(connInfo.getConnHandle()); return; }
    queueEvent(PEER_CONNECT, connInfo);
    NimBLEDevice::startSecurity(connInfo.getConnHandle());
    if (pSvr->getConnectedCount() < MediaPeers::CAPACITY) NimBLEDevice::startAdvertising();
  }

  void onDisconnect(NimBLEServer *pSvr, NimBLEConnInfo &connInfo, int reason) override {
    otaPeerDisconnected(connInfo.getConnHandle());
    queueEvent(PEER_DISCONNECT, connInfo);
    portENTER_CRITICAL(&epochMux);
    callbackEpochs.clear(connInfo.getConnHandle());
    portEXIT_CRITICAL(&epochMux);
    NimBLEDevice::startAdvertising();
  }

  void onConnParamsUpdate(NimBLEConnInfo &connInfo) override {
    queueEvent(PEER_PARAMS, connInfo);
  }

  void onMTUChange(uint16_t MTU, NimBLEConnInfo &connInfo) override {
    Serial.printf("[BLE] MTU %u handle=%u\n", MTU, connInfo.getConnHandle());
  }

  void onAuthenticationComplete(NimBLEConnInfo &connInfo) override {
    if (!connInfo.isEncrypted() || !connInfo.isBonded()) { pServer->disconnect(connInfo.getConnHandle()); return; }
    queueEvent(PEER_SECURITY, connInfo);
    Serial.printf("[BLE] Security: encrypted=%d bonded=%d handle=%u\n",
                  connInfo.isEncrypted(), connInfo.isBonded(), connInfo.getConnHandle());
  }
};

class TxCallbacks : public NimBLECharacteristicCallbacks {
  void onSubscribe(NimBLECharacteristic *pCharacteristic, NimBLEConnInfo &connInfo, uint16_t subValue) override {
    queueEvent(TX_SUBSCRIBE, connInfo, subValue);
  }
};

class HidCallbacks : public NimBLECharacteristicCallbacks {
  void onSubscribe(NimBLECharacteristic *, NimBLEConnInfo &info, uint16_t value) override {
    queueEvent(HID_SUBSCRIBE, info, value);
  }
};

// Firmware update chunks (ota.cpp writes them to flash right here).
class OtaCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *c, NimBLEConnInfo &connInfo) override {
    NimBLEAttValue v = c->getValue();
    uint8_t reply[6];
    if (!callbackAuthorized(connInfo) || !ownerMatches(connInfo.getIdAddress().toString().c_str(), PEER_PHONE)) {
      uint8_t denied[6] = {v.size() ? v.data()[0] : uint8_t(0), OTA_ERR_OWNER, 0, 0, 0, 0};
      c->notify(denied, sizeof(denied), connInfo.getConnHandle());
      return;
    }
    const size_t n = otaHandleWrite(connInfo.getConnHandle(), v.data(), v.size(), reply);
    if (n) {
      c->setValue(reply, n);
      c->notify(connInfo.getConnHandle());
    }
  }
};

class RxCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic *characteristic, NimBLEConnInfo &info) override {
    if (!rxQueue) return;
    const std::string raw = characteristic->getValue();
    if (raw.empty()) return;
    uint32_t id = 0; std::string payload;
    const bool sequenced = transport::sequence(raw, id, payload);
    // Pairing is initiated by encrypted attribute access; writes remain refused
    // until the negotiated link is actually bonded and encrypted.
    if (!info.isEncrypted() || !info.isBonded()) {
      if (sequenced) sendReceipt(info.getConnHandle(), id, "AUTH");
      return;
    }
    if (raw.size() > BLE_RX_MAX_LEN) {
      if (sequenced) sendReceipt(info.getConnHandle(), id, "ERR");
      else notifyText(info.getConnHandle(), "ERR|SIZE");
      return;
    }
    BleRxMsg msg{}; msg.event = RX_MESSAGE; fillPeer(msg, info);
    msg.len = raw.size(); memcpy(msg.data, raw.data(), msg.len); msg.data[msg.len] = 0;
    const std::string tag = messageTag(sequenced ? payload : raw);
    const bool critical = sequenced || tag == "HELLO" || tag == "CALL" || tag == "CONFIG" || tag == "TIME" || tag == "STEPS_RESET";
    if (xQueueSend(critical ? criticalQueue : rxQueue, &msg, 0) != pdTRUE) {
      droppedRx.fetch_add(1);
      // Busy is explicit, not a false application ACK. A v2 sender retries the
      // same ID; already-applied IDs are acknowledged without replaying actions.
      if (sequenced) sendReceipt(info.getConnHandle(), id, "BUSY");
      else { notifyText(info.getConnHandle(), "ERR|BUSY"); pServer->disconnect(info.getConnHandle()); }
    }
    powerNotify();
  }
};

// ---- Message handlers (main task) ----------------------------------------------

static void sendState();
static void sendPowerStats();

static void handleNotification(const std::string &app, const std::string &text) {
  notifPush(app.c_str(), text.c_str());
  screenShowNotification();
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
  if (!brightnessSettings.pending && parseLong(f[5], v) && v >= 0 && v <= 100 && (uint8_t)v != brightnessPct) {
    brightnessApplyRemote(brightnessSettings.revision, (uint8_t)v, brightnessSettings.automatic);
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
    markScreenDirty(true); // deliberate face selection also updates AOD immediately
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
  const bool batteryChanged = phoneBatteryLevel != (int)v;
  phoneBatteryLevel = (int)v;
  const bool chargingChanged = phoneCharging != (f[1] == "1");
  phoneCharging = (f[1] == "1");
  markScreenDirty(batteryChanged || chargingChanged);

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

static void handleMessage(const std::string &raw, uint16_t sender) {
  const std::string tag = messageTag(raw);
  Serial.printf("[BLE] RX tag=%s bytes=%u\n", tag.c_str(), (unsigned)raw.size());
  long v = 0;
  MediaPeer *peer = mediaPeers.find(sender);
  if (!peer || !peer->encrypted || !peer->bonded || peer->kind == PEER_UNKNOWN) return;
  if (peer->kind == PEER_MAC && tag != "MEDIA") return;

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
    mediaPeers.setMedia(sender, f[0], f[1], f[2] == "1");
    refreshMedia();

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
      else markScreenDirty(true);    // distance also appears on AOD
    } else if (navActive) {
      navActive = false;
      markScreenDirty(true);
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
      const bool newCall = !callActive;
      copyField(callName, sizeof(callName), f[1].empty() ? std::string("Unknown caller") : f[1]);
      copyField(callApp, sizeof(callApp), f[2].empty() ? std::string("Phone") : f[2]);
      callActive = true;
      if (newCall) {
        callStartMs = millis();
        screenShowCall();
        motorStartPattern(10, 400, 600);  // silent while MOTOR_ENABLED is 0
      } else markScreenDirty(); // metadata refresh must not restart a dismissed alert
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

  } else if (tag == "TIME") {
    // Duplicate TIME branch — should not be reached (handled above). Kept as
    // a safety net for future refactors; behaves identically.

  } else if (tag == "REQ") {
    sendState();

  } else if (tag == "PWR") {
    sendPowerStats();

  } else if (tag == "SIM") {
#if defined(SMARTWATCH_ENABLE_BENCH_COMMANDS) && SMARTWATCH_ENABLE_BENCH_COMMANDS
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

#endif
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

static void processMessage(BleRxMsg &msg) {
  MediaPeer *peer = mediaPeers.find(msg.handle);
  if (!peer || !msg.epoch || peer->epoch != msg.epoch) return;
  peer->encrypted = msg.encrypted; peer->bonded = msg.bonded;
  if (msg.identity[0]) peer->identity = msg.identity;
  const std::string wire(msg.data, msg.len);
  uint32_t id = 0; std::string raw;
  bool sequenced = transport::sequence(wire, id, raw);
  if (!sequenced) raw = wire;
  if (raw.compare(0, 4, "SEQ|") == 0) { notifyText(msg.handle, "ERR|SEQ"); return; }
  const std::string tag = messageTag(raw);
  if (tag == "HELLO") {
    const auto fields = splitFields(raw, 2);
    const PeerKind role = fields[0] == "mac" ? PEER_MAC : fields[0] == "phone" ? PEER_PHONE : PEER_UNKNOWN;
    if (!fields[1].empty() && fields[1] != "2") { notifyText(msg.handle, "ERR|VERSION"); return; }
    if (sequenced || role == PEER_UNKNOWN || !enroll(*peer, role)) { notifyText(msg.handle, "ERR|AUTH"); return; }
    if (role == PEER_PHONE && !peer->identified) agendaStore.resetTransfers();
    peer->identified = true;
    peer->trafficMs = millis();
    updateConnected(); sendInfo(msg.handle); refreshMedia();
    return;
  }
  // Migration path for the previous Android build, restricted to an authorized
  // encrypted bond. Unknown string tags cannot manufacture a phone identity.
  if (peer->kind == PEER_UNKNOWN && transport::phoneCommand(tag) && tag != "MEDIA") {
    if (!enroll(*peer, PEER_PHONE)) { if (sequenced) sendReceipt(msg.handle, id, "AUTH"); return; }
  }
  if (!peer->encrypted || !peer->bonded || peer->kind == PEER_UNKNOWN ||
      !ownerMatches(peer->identity.c_str(), peer->kind) ||
      (peer->kind == PEER_MAC && tag != "MEDIA")) {
    if (sequenced) sendReceipt(msg.handle, id, "AUTH");
    return;
  }
  if (sequenced) {
    const int prior = peer->receipts.lookup(id, raw);
    if (prior) { sendReceipt(msg.handle, id, prior > 0 ? "OK" : "ERR"); return; }
    if (!transport::receiptPayloadValid(raw)) { sendReceipt(msg.handle, id, "ERR"); return; }
  }
  peer->trafficMs = millis();
  lastTrafficMs = millis();
  int extended = calendar::apply(agendaStore, raw, clockEpochNow());
  if (tag == "BGET") { bleSendBrightness(); extended = 1; }
  else if (tag == "BRIGHT") {
    auto f = splitFields(raw, 3); uint32_t revision, base, automatic;
    extended = calendar::number(f[0], revision) && calendar::number(f[1], base) && base <= 100 &&
      calendar::number(f[2], automatic) && automatic <= 1 && brightnessApplyRemote(revision, base, automatic) ? 1 : 0;
    if (!extended) bleSendBrightness(); // conflict: report the pending physical edit
  }
  if (extended == 0) { if (sequenced) sendReceipt(msg.handle, id, "ERR"); return; }
  if (extended > 0) markScreenDirty();
  else handleMessage(raw, msg.handle);
  if (sequenced) { peer->receipts.remember(id, raw); sendReceipt(msg.handle, id, "OK"); }
}

void bleProcessIncoming() {
  if (!rxQueue || !criticalQueue || !lifecycleQueue) return;
  BleRxMsg msg;
  while (xQueueReceive(lifecycleQueue, &msg, 0) == pdTRUE) {
    if (msg.event == PEER_CONNECT) {
      mediaPeers.disconnect(msg.handle);
      mediaPeers.connect(msg.handle);
      if (auto *p = mediaPeers.find(msg.handle)) { p->epoch = msg.epoch; p->preBonded = msg.preBonded; p->connectedMs = millis(); }
    } else if (msg.event == PEER_DISCONNECT) {
      auto *p = mediaPeers.find(msg.handle);
      if (p && p->epoch == msg.epoch) { mediaPeers.disconnect(msg.handle); refreshMedia(); }
    }
    if (auto *p = mediaPeers.find(msg.handle)) {
      if (p->epoch != msg.epoch) continue;
      p->identity = msg.identity; p->encrypted = msg.encrypted; p->bonded = msg.bonded;
      if (p->encrypted && p->bonded) {
        if (ownerMatches(msg.identity, PEER_PHONE)) p->kind = PEER_PHONE;
        else if (ownerMatches(msg.identity, PEER_MAC)) p->kind = PEER_MAC;
      }
      if (msg.event == PEER_CONNECT || msg.event == PEER_PARAMS) {
        p->interval = msg.interval; p->latency = msg.latency;
        if (p->kind == PEER_PHONE) { connInterval = msg.interval; connLatency = msg.latency; connParamsChanged = true; }
      }
      if (msg.event == TX_SUBSCRIBE) {
        p->tx = (msg.len & 1) != 0;
        if (!p->tx && p->kind == PEER_MAC) { p->known = p->playing = false; refreshMedia(); }
      }
      if (msg.event == HID_SUBSCRIBE) p->hid = (msg.len & 1) != 0;
    }
  }
  // Lifecycle and critical state always precede ordinary metadata/notifications.
  for (int i = 0; i < 8 && xQueueReceive(criticalQueue, &msg, 0) == pdTRUE; ++i) processMessage(msg);
  for (int i = 0; i < 4 && xQueueReceive(rxQueue, &msg, 0) == pdTRUE; ++i) processMessage(msg);
  updateConnected();
  if (uxQueueMessagesWaiting(rxQueue) || uxQueueMessagesWaiting(criticalQueue) || uxQueueMessagesWaiting(lifecycleQueue)) powerWakeWithin(0);
}

// HID-only hosts identify themselves by subscribing to the Consumer Control report.
static void hidSendConsumerKey(uint16_t handle, uint16_t key) {
  if (!pHidInput) return;
  const uint8_t down[] = {uint8_t(key & 0xff), uint8_t(key >> 8)};
  const uint8_t up[] = {0, 0};
  if (pHidInput->notify(down, sizeof(down), handle)) {
    delay(10);
    pHidInput->notify(up, sizeof(up), handle);
  }
}

// ---- Outgoing -----------------------------------------------------------------

static void sendBytes(const uint8_t *data, size_t len) {
  if (!connected || !pCharTx) return;
  pCharTx->setValue(data, len);
  pCharTx->notify(connHandle);
}

void bleSendCommand(uint8_t cmd) {
  const bool media = cmd == CMD_PLAY_PAUSE || cmd == CMD_NEXT_TRACK || cmd == CMD_PREV_TRACK;
  if (!media) { sendBytes(&cmd, 1); return; }
  const MediaPeer *target = mediaPeers.commandTarget();
  if (!target || !ownerMatches(target->identity.c_str(), target->kind)) return;
  // One destination and one transport: never toggle twice or skip two tracks.
  if (target->tx && (target->kind == PEER_PHONE || target->kind == PEER_MAC)) {
    if (pCharTx) pCharTx->notify(&cmd, 1, target->handle);
  } else if (target->hid) {
    const uint16_t key = cmd == CMD_PLAY_PAUSE ? HID_CC_PLAY_PAUSE
                       : cmd == CMD_NEXT_TRACK ? HID_CC_NEXT_TRACK : HID_CC_PREV_TRACK;
    hidSendConsumerKey(target->handle, key);
  }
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

void bleSendBrightness() {
  const auto &s = brightnessSettings;
  uint8_t p[8] = {CMD_BRIGHTNESS, s.base, (uint8_t)s.automatic, (uint8_t)s.pending,
    (uint8_t)s.revision, (uint8_t)(s.revision >> 8), (uint8_t)(s.revision >> 16), (uint8_t)(s.revision >> 24)};
  sendBytes(p, sizeof(p));
}
void bleRequestAgenda(uint8_t day, uint16_t cursor, uint32_t identity, uint32_t start, bool fetch) {
  uint8_t p[13] = {CMD_AGENDA_WINDOW, day, (uint8_t)cursor, (uint8_t)(cursor >> 8)};
  for (int i = 0; i < 4; ++i) { p[4+i] = identity >> (8*i); p[8+i] = start >> (8*i); }
  p[12] = fetch;
  sendBytes(p, sizeof(p));
}
static void sendState() {
  bleSendSteps(stepsToday);
  bleSendWatchface(watchfaceStyle);
  bleSendBrightness();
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
  if (wasOn || !connected || !bleConnectedMac()) NimBLEDevice::startAdvertising();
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
  for (auto &peer : mediaPeers.peers) {
    if (!peer.active || !peer.encrypted || !peer.bonded || peer.kind == PEER_UNKNOWN) continue;
    const uint32_t quiet = now - peer.trafficMs;
    if (quiet < BLE_IDLE_AFTER_MS) { powerWakeWithin(BLE_IDLE_AFTER_MS - quiet); continue; }
    const uint32_t effective = (uint32_t)peer.interval * (peer.latency + 1);
    if (effective >= (uint32_t)BLE_IDLE_MIN_UNITS * (BLE_IDLE_LATENCY + 1)) continue;
    if (peer.paramRequested && now - peer.lastParamRequestMs < 60000UL) continue;
    peer.paramRequested = true; peer.lastParamRequestMs = now;
    pServer->updateConnParams(peer.handle, BLE_IDLE_MIN_UNITS, BLE_IDLE_MAX_UNITS,
                              BLE_IDLE_LATENCY, BLE_IDLE_TIMEOUT_UNITS);
  }
}

void bleTick() {
  if (!pServer) return;
  static bool wasConnected = false;
  static uint32_t connectedAt = 0;
  static uint32_t disconnectedAt = 0;
  static bool helloSent = false;
  const uint32_t now = millis();
  if (const uint32_t pairingLeft = pairingRemainingMs()) powerWakeWithin(pairingLeft);
  static bool healthPublished = false;
  static uint32_t lastReconcile = 0, reportedDrops = 0;
  // Recover even if a lifecycle queue filled during a rapid connect/disconnect storm.
  if (now - lastReconcile >= 2000) {
    lastReconcile = now;
    const auto live = pServer->getPeerDevices();
    for (auto &peer : mediaPeers.peers) {
      if (!peer.active) continue;
      bool found = false;
      for (uint16_t handle : live) if (handle == peer.handle) found = true;
      if (!found) { otaPeerDisconnected(peer.handle); mediaPeers.disconnect(peer.handle); refreshMedia(); }
    }
    updateConnected();
    const uint32_t dropped = droppedRx.load();
    if (dropped != reportedDrops) {
      Serial.printf("[BLE] Transport busy/rejected count=%lu\n", (unsigned long)dropped);
      reportedDrops = dropped;
    }
  }
  // A HID-only Mac is enrolled after a short grace period in which Android's
  // companion can identify itself as phone first.
  for (auto &peer : mediaPeers.peers) {
    if (!peer.active || peer.kind != PEER_UNKNOWN || !peer.encrypted || !peer.bonded) continue;
    const uint32_t age = now - peer.connectedMs;
    if (peer.hid) {
      if (age >= 3000) { if (enroll(peer, PEER_MAC)) markScreenDirty(); }
      else powerWakeWithin(3000 - age);
    }
    if (peer.kind == PEER_UNKNOWN) {
      if (age >= 30000) pServer->disconnect(peer.handle);
      else powerWakeWithin(30000 - age);
    }
  }
  if (!otaBootHealthy()) powerWakeWithin(500);
  if (otaBootHealthy() && !healthPublished) {
    healthPublished = true;
    for (auto &peer : mediaPeers.peers) if (peer.active && peer.identified && peer.tx) sendInfo(peer.handle);
  }
  maybeRequestIdleParams(now);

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

}

void bleShutdown() {
  NimBLEDevice::stopAdvertising();
  if (pServer) {
    for (auto &p : mediaPeers.peers) {
      if (p.active) {
        pServer->disconnect(p.handle);
        p.active = false;
      }
    }
    delay(100);  // let the terminate packets go out
  }
  connected = false;
}

bool bleConnected()    { return connected; }
bool bleConnectedMac() { return mediaPeers.hasMac(); }
bool bleConnectedAny() { for (auto &p : mediaPeers.peers) if (p.active && p.encrypted && p.bonded && p.kind != PEER_UNKNOWN) return true; return false; }

void bleSetup() {
  otaSetup(); loadOwners();
  rxQueue = xQueueCreate(BLE_RX_QUEUE_DEPTH + 8, sizeof(BleRxMsg));
  criticalQueue = xQueueCreate(12, sizeof(BleRxMsg));
  lifecycleQueue = xQueueCreate(12, sizeof(BleRxMsg));
  if (!rxQueue || !criticalQueue || !lifecycleQueue) {
    Serial.println("[BLE] ERROR: cannot allocate transport queues"); return;
  }

  NimBLEDevice::init(BLE_DEVICE_NAME);
  NimBLEDevice::setPower(BLE_TX_POWER_DBM);  // default +9 dBm is overkill for a pocket
  NimBLEDevice::setMTU(BLE_MTU);
  NimBLEDevice::setSecurityAuth(true, false, true);
  NimBLEDevice::setSecurityIOCap(BLE_HS_IO_NO_INPUT_OUTPUT);

  pServer = NimBLEDevice::createServer();
  pServer->setCallbacks(new ServerCallbacks());

  // ---- Custom GATT service (phone + Mac companion app) -----------------------
  NimBLEService *pService = pServer->createService(BLE_SERVICE_UUID);
  pCharRx = pService->createCharacteristic(BLE_CHAR_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_ENC);
  pCharRx->setCallbacks(new RxCallbacks());
  pCharOta = pService->createCharacteristic(
      BLE_CHAR_OTA_UUID,
      NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_ENC | NIMBLE_PROPERTY::NOTIFY);
  pCharOta->setCallbacks(new OtaCallbacks());
  pCharTx = pService->createCharacteristic(BLE_CHAR_MEDIA_UUID, NIMBLE_PROPERTY::NOTIFY);
  pCharTx->setCallbacks(new TxCallbacks());
  // (NimBLE 2.x starts services together with the server; no start() needed.)

  // ---- HID Consumer Control service (Mac keyboard-media-keys path) -----------
  // Descriptor: Report ID 1, Consumer Control (usage page 0x0C), 2-byte input.
  // This is a minimal but standards-compliant HID report descriptor.
  static const uint8_t hidReportDescriptor[] = {
    0x05, 0x0C,        // Usage Page (Consumer)
    0x09, 0x01,        // Usage (Consumer Control)
    0xA1, 0x01,        // Collection (Application)
    0x85, 0x01,        //   Report ID (1)
    0x15, 0x00,        //   Logical Minimum (0)
    0x26, 0xFF, 0x03,  //   Logical Maximum (1023)
    0x19, 0x00,        //   Usage Minimum (0)
    0x2A, 0xFF, 0x03,  //   Usage Maximum (1023)
    0x75, 0x10,        //   Report Size (16)
    0x95, 0x01,        //   Report Count (1)
    0x81, 0x00,        //   Input (Data, Array)
    0xC0               // End Collection
  };

  pHid = new NimBLEHIDDevice(pServer);
  pHid->setManufacturer("DIY");
  pHid->setPnp(0x02, 0x045E, 0x0000, 0x0110);  // USB-IF vendor, any product
  pHid->setHidInfo(0x00, 0x01);                 // country=0, remotewake+normally connectable
  pHid->setReportMap((uint8_t*)hidReportDescriptor, sizeof(hidReportDescriptor));
  pHidInput = pHid->getInputReport(1);             // Report ID 1 = Consumer Control
  pHidInput->setCallbacks(new HidCallbacks());
  // NimBLE 2.x: services are started automatically by the server; no startServices() call needed.

  // ---- Advertising -----------------------------------------------------------
  // Advertise the custom GATT UUID so both the Android app and Mac app find it.
  // The HID service is discoverable once connected (Mac will pair for HID).
  NimBLEAdvertising *pAdv = NimBLEDevice::getAdvertising();
  // Enable the response before setting the name: both UUIDs fill the primary
  // packet, so NimBLE must put the complete local name in the scan response.
  pAdv->enableScanResponse(true);
  pAdv->addServiceUUID(BLE_SERVICE_UUID);
  pAdv->addServiceUUID((uint16_t)0x1812);
  static_assert(sizeof(BLE_DEVICE_NAME) - 1 <= 29, "Complete BLE name must fit the scan response");
  if (!pAdv->setName(BLE_DEVICE_NAME)) {
    Serial.println("[BLE] ERROR: complete device name did not fit advertising data");
    return;
  }
  pAdv->setMinInterval(BLE_ADV_FAST_UNITS);
  pAdv->setMaxInterval(BLE_ADV_FAST_UNITS + BLE_ADV_FAST_UNITS / 8);
  NimBLEDevice::startAdvertising();

  Serial.println("[BLE] Peripheral started (GATT + HID), advertising as: " BLE_DEVICE_NAME);
}
