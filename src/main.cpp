// Afterburner LoRa - Step 4 protocol demo (two boards, no heater needed).
//   TX env: sends authenticated commands, shows ACK results, retries on loss.
//   RX env: pretends to be the heater: validates + applies commands, ACKs them, sends STATUS/CONFIG.
// Serial commands, both boards:  d = toggle simulated 30% loss of incoming frames
// Serial commands, TX only:      s start | x stop | + / - desired temp +/-0.5 C | r request state
//                                p replay the last command | f send a forged command (wrong key)
// The button wakes the OLED; on the TX node it also toggles start/stop.

#include <Arduino.h>
#include <SPI.h>
#include <Wire.h>
#include <Preferences.h>
#include <RadioLib.h>
#include <U8g2lib.h>
#include "pins.h"
#include "config.h"
#if __has_include("secrets.h")
#include "secrets.h"
#else
#error "Copy include/secrets.example.h to include/secrets.h and set your own key"
#endif
#include "ab_frame.h"
#include "ab_radiocfg.h"
#include "ab_session.h"
#include "ab_sync.h"
#include <esp_random.h>
#ifdef AB_WEB
#include "web_tx.h"
#endif
#ifdef AB_UI
#include "ab_ui.h"
#include <esp_sleep.h>
#include <esp_system.h>
#include "ab_bootguard.h"
#include <esp_idf_version.h>
#include <driver/rtc_io.h>
#include <time.h>
#endif
#if defined(AB_UI) && !defined(AB_WEB)
#error "AB_UI needs AB_WEB (use the tx_ui env)"
#endif
#define AB_UNUSED __attribute__((unused))

#if defined(ROLE_TX) == defined(ROLE_RX)
#error "Build with exactly one of ROLE_TX / ROLE_RX (use the tx or rx env)"
#endif
#if defined(AB_WEB) && !defined(ROLE_TX)
#error "AB_WEB is only for the TX node (use the tx_web env)"
#endif

#ifdef ROLE_TX
static const char* ROLE_NAME = "TX";
static const uint8_t MY_ID = ab::NODE_TX, PEER_ID = ab::NODE_RX;
#else
static const char* ROLE_NAME = "RX";
static const uint8_t MY_ID = ab::NODE_RX, PEER_ID = ab::NODE_TX;
#endif

static SPIClass loraSPI(FSPI);
static SX1276 radio = new Module(PIN_LORA_CS, PIN_LORA_DIO0, PIN_LORA_RST, RADIOLIB_NC, loraSPI);
static U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
static Preferences prefs;
// Radio settings (Step 7b): `curRadio` is what is saved and used at boot, `liveRadio` what the radio is on right now (they differ
// only during a radio change trial). The sender can change them from the page (confirm-or-revert, ab_radiocfg.h).
static ab::RadioParams curRadio, liveRadio;
static ab::RadioParams defaultRadio() {
  ab::RadioParams p;
  p.freqHz = (uint32_t)(LORA_FREQ_MHZ * 1000.0f + 0.5f) * 1000UL;
  p.bwHz = (uint32_t)(LORA_BW_KHZ * 1000.0f + 0.5f);
  p.sf = LORA_SF; p.cr = LORA_CR; p.powerDbm = LORA_POWER_DBM;
  return p;
}

// ---------- shared state ----------
static volatile bool radioEvent = false;
static bool transmitting = false;
static uint8_t dropPct = 0;                       // simulated receive loss
static uint32_t simDrops = 0, badFrames = 0, replayDrops = 0;
static uint32_t lastRxMs = 0;
static bool anyRx = false;
static ab::TxCounter txCtr;
static char line2[24] = "-", line3[24] = "-";

static bool oledOn = true;
static uint32_t lastButtonMs = 0, lastDrawMs = 0;

// airtime / duty (rolling hour)
static uint32_t bucketUs[60];
static uint32_t lastMinute = 0;
static void rollBuckets() {
  uint32_t m = millis() / 60000;
  if (m - lastMinute >= 60) { memset(bucketUs, 0, sizeof bucketUs); lastMinute = m; }
  while (lastMinute < m) { lastMinute++; bucketUs[lastMinute % 60] = 0; }
}
static void addAirtime(uint32_t us) { rollBuckets(); bucketUs[lastMinute % 60] += us; }
static float dutyPct() {
  rollBuckets();
  uint64_t sum = 0;
  for (uint8_t i = 0; i < 60; i++) sum += bucketUs[i];
  return (float)sum / 36000000.0f;
}

// ---------- outgoing queue ----------
struct Out { uint8_t buf[ab::AB_MAX_FRAME]; uint8_t len; };
static const uint8_t QN = 6;
static Out outQ[QN];
static uint8_t qHead = 0, qCount = 0;

static bool enqueueRaw(const uint8_t* b, size_t n) {
  if (qCount >= QN || n > ab::AB_MAX_FRAME) { Serial.println("# tx queue full, frame dropped"); return false; }
  Out& o = outQ[(qHead + qCount) % QN];
  memcpy(o.buf, b, n);
  o.len = (uint8_t)n;
  qCount++;
  return true;
}
static bool enqueueFrame(const ab::Frame& f) {
  uint8_t b[ab::AB_MAX_FRAME];
  size_t n = ab::encode(f, AB_KEY, sizeof AB_KEY, b, sizeof b);
  return n && enqueueRaw(b, n);
}
static uint16_t nextCtr() {
  uint16_t c = txCtr.next();
  if (txCtr.persistDue()) prefs.putUShort("txctr", txCtr.value());
  return c;
}
// Assigns src/dst/ctr, queues the frame, returns its counter.
static uint16_t sendNew(ab::Frame& f) {
  f.src = MY_ID; f.dst = PEER_ID; f.ctr = nextCtr();
  enqueueFrame(f);
  return f.ctr;
}

static void IRAM_ATTR onRadioEvent() { radioEvent = true; }

static void pumpTx() {
  if (transmitting || qCount == 0) return;
  Out& o = outQ[qHead];
  int st = radio.startTransmit(o.buf, o.len);
  if (st == RADIOLIB_ERR_NONE) {
    transmitting = true;
    addAirtime((uint32_t)radio.getTimeOnAir(o.len));
  } else {
    Serial.printf("# startTransmit failed: %d\n", st);
    radio.startReceive();
  }
  qHead = (uint8_t)((qHead + 1) % QN);
  qCount--;
}

static const char* decodeName(ab::Decode d) {
  switch (d) {
    case ab::Decode::Ok: return "ok";
    case ab::Decode::TooShort: return "too short";
    case ab::Decode::TooLong: return "too long";
    default: return "BAD MAC";
  }
}

// ======================================================================
#ifdef ROLE_TX
// ======================================================================
static ab::CmdSender cmdSender;
static ab::ReplayGuard peerGuard;
static ab::SyncClient syncClient;
static uint32_t lastGoodRxMs = 0;          // last frame from the receiver that passed MAC AND counter checks
static float lastRssi = 0, lastSnr = 0;    // of the last frame with a valid MAC
static uint32_t framesIn = 0;              // frames with a valid MAC that were addressed to us
static uint16_t resyncsDone = 0;
static ab::Status status;
static bool haveStatus = false;
static int16_t desired10 = 165;
static uint8_t lastCmd[ab::AB_MAX_FRAME];
static size_t lastCmdLen = 0;

enum : uint8_t { FB_SENDING = 1, FB_ACKED = 2, FB_REJECTED = 3, FB_UNCONFIRMED = 4, FB_NOECHO = 5 };   // = ab::CmdFeedback::State
static void uiFeedback(uint8_t state);     // OLED progress (defined once the UI exists)
// Step 7: tell the page how its command is going (shown as a short message). Kind: 1 = RunState, 2 = TempDesired.
#ifdef AB_WEB
static int16_t fbValue[3] = {0, 0, 0};   // last value submitted per command id (1, 2)
static uint8_t fbLastId = 0;             // command most recently put on the air
static void pageFeedback(uint8_t cmdId, uint8_t state) {
  uiFeedback(state);
  uint8_t id = (cmdId == ab::CMD_RUNSTATE || cmdId == ab::CMD_TEMPDESIRED) ? cmdId : fbLastId;
  if (id != ab::CMD_RUNSTATE && id != ab::CMD_TEMPDESIRED) return;
  web::cmdFeedback(id == ab::CMD_RUNSTATE ? 1 : 2, state, fbValue[id]);
}
#else
static void pageFeedback(uint8_t, uint8_t state) { uiFeedback(state); }
#endif
static const uint8_t BAD_KEY[16] = { 0xDE, 0xAD, 0xBE, 0xEF, 0xDE, 0xAD, 0xBE, 0xEF, 0xDE, 0xAD, 0xBE, 0xEF, 0xDE, 0xAD, 0xBE, 0xEF };

#ifdef AB_UI
static ab::UiLogic ui;
static ab::UiConfig uiCfg;
static ab::ButtonDecoder buttons[ab::BTN_COUNT];
static ab::EventLog evLog;
static ab::PhoneClock phoneClock;
static ab::Config lastCfg;
static bool haveCfg = false;
static uint8_t lastSentId = 0, lastSentTries = 0;
static int16_t lastSentValue = 0;
static bool uiHaveVolts = false;           // the supply voltage is only in some STATUS frames: keep the last one
static uint8_t uiVolts10 = 0;
static uint8_t wakeBtn = ab::BTN_COUNT;
static bool fromRtc = false;
// Setup mode (Step 7b): entered by a double reset, ENTER held at power-up, or a boot loop. Access point forced on, never sleeps,
// buttons and heater commands are ignored, captive portal opens the Settings page by itself.
RTC_NOINIT_ATTR static ab::BootState bootState;       // survives a reset (not power-off); the boot guard treats garbage as a first power-up
static bool setupMode = false, setupDefaults = false;
static uint32_t setupIdleSince = 0;
static ab::BootReason bootReasonNow() {
  switch (esp_reset_reason()) {
    case ESP_RST_DEEPSLEEP: return ab::BootReason::DeepSleepWake;
    case ESP_RST_SW: return ab::BootReason::Software;
    case ESP_RST_PANIC: case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: case ESP_RST_BROWNOUT: return ab::BootReason::Crash;
    default: return ab::BootReason::PowerOrReset;     // power-on, the RESET button, USB reset
  }
}
static ab::Settings settings;                 // changeable from the page; stored in flash (NVS namespace "abset", one int per key)
static Preferences setPrefs;
static uint8_t ledLevel = UI_LED_BRIGHTNESS;  // 0..255, from settings.ledPct
static void applyUiConfig();
static void loadSettings() {
  settings = ab::Settings();
  setPrefs.begin("abset", true);
  for (size_t i = 0; i < ab::kSettingSpecCount; i++) {
    const char* k = ab::settingKey(i);
    if (!setPrefs.isKey(k)) continue;
    ab::setSetting(settings, k, strlen(k), setPrefs.getInt(k, ab::getSetting(settings, i)));   // out-of-range stored values are refused: the default stays
  }
  setPrefs.end();
}
static void saveSettings(bool all, const char* onlyKey) {
  setPrefs.begin("abset", false);
  for (size_t i = 0; i < ab::kSettingSpecCount; i++) {
    const char* k = ab::settingKey(i);
    if (all || (onlyKey && !strcmp(k, onlyKey))) setPrefs.putInt(k, ab::getSetting(settings, i));
  }
  setPrefs.end();
}
static void handleSettingCmd(const char* key, int32_t v) {
  if (!strcmp(key, "SetDefaults")) { settings = ab::Settings(); saveSettings(true, nullptr); Serial.println("[WEB] settings restored to defaults"); }
  else if (ab::setSetting(settings, key, strlen(key), v) == ab::SetResult::Ok) { saveSettings(false, key); Serial.printf("[WEB] setting %s = %ld\n", key, (long)v); }
  else { Serial.printf("[WEB] setting %s = %ld refused (out of range)\n", key, (long)v); web::onSettings(settings); return; }
  applyUiConfig();
  web::onSettings(settings);
}
static void logEvent(uint8_t kind, int16_t value, uint8_t result, uint8_t tries) { if (settings.eventLog) evLog.add(kind, value, result, tries, millis() / 1000); }
static uint8_t logKind(uint8_t cmdId) { return cmdId == ab::CMD_RUNSTATE ? ab::LogEntry::Run : ab::LogEntry::Temp; }
static void uiFeedback(uint8_t state) { ui.noteFeedback(state, 0, CMD_MAX_TRIES, millis()); }
#endif
#ifndef AB_UI
static void uiFeedback(uint8_t) {}
#endif


// ---------------------------------------------------------------- radio settings (sender)
static void loadRadio() {
  curRadio = defaultRadio();
  if (!prefs.isKey("rfSF")) return;
  ab::RadioParams p;
  p.freqHz = prefs.getUInt("rfF", 0) * 1000UL; p.bwHz = prefs.getUInt("rfBW", 0);
  p.sf = prefs.getUChar("rfSF", 0); p.cr = prefs.getUChar("rfCR", 0); p.powerDbm = (int8_t)prefs.getInt("rfPW", 99);
  if (ab::radioAllowed(p)) curRadio = p;
  else Serial.println("# saved radio settings are not valid: using the compile-time defaults");
}
static void saveRadio(const ab::RadioParams& p) {
  prefs.putUInt("rfF", p.freqHz / 1000); prefs.putUInt("rfBW", p.bwHz);
  prefs.putUChar("rfSF", p.sf); prefs.putUChar("rfCR", p.cr); prefs.putInt("rfPW", p.powerDbm);
}
static void clearRadio() { prefs.remove("rfF"); prefs.remove("rfBW"); prefs.remove("rfSF"); prefs.remove("rfCR"); prefs.remove("rfPW"); }

#ifdef AB_WEB
static ab::RadioCfgTx radioCfgTx;
#endif
// Timeouts that depend on the airtime: call after every change of the radio settings.
static void radioTimeouts() {
  uint32_t t11 = (uint32_t)(radio.getTimeOnAir(ab::AB_HDR_LEN + 3 + ab::AB_MAC_LEN) / 1000);   // CMD and ACK are both 11 bytes
  cmdSender.setAckTimeoutMs(4 * t11 + 240);
#ifdef AB_WEB
  ab::RadioCfgTx::Timing t;
  uint32_t proposeMs = (uint32_t)(radio.getTimeOnAir(ab::AB_HDR_LEN + 12 + ab::AB_MAC_LEN) / 1000), ackMs = (uint32_t)(radio.getTimeOnAir(ab::AB_HDR_LEN + 2 + ab::AB_MAC_LEN) / 1000);
  t.ackTimeoutMs = 2 * (proposeMs + ackMs) + 600;
  // COMMIT and DONE are 9 bytes each: space the COMMITs so the DONE of one round is over before the next COMMIT starts (the sender cannot receive while it transmits)
  uint32_t commitMs = (uint32_t)(radio.getTimeOnAir(ab::AB_HDR_LEN + 1 + ab::AB_MAC_LEN) / 1000);
  t.commitEveryMs = 2 * commitMs + 300 > 2000 ? 2 * commitMs + 300 : 2000;
  t.windowMs = 8 * t.commitEveryMs > 24000 ? 8 * t.commitEveryMs : 24000;
  if (t.windowMs > 45000) t.windowMs = 45000;
  radioCfgTx.setTiming(t);
#endif
}
static int applyRadio(const ab::RadioParams& p) {            // frequency, bandwidth, SF, coding rate, power; then listen again
  radio.standby();
  int e1 = radio.setFrequency(p.freqHz / 1000000.0f), e2 = radio.setBandwidth(p.bwHz / 1000.0f), e3 = radio.setSpreadingFactor(p.sf);
  int e4 = radio.setCodingRate(p.cr), e5 = radio.setOutputPower(p.powerDbm);
  radio.startReceive();
  liveRadio = p;
  radioTimeouts();
  return e1 ? e1 : e2 ? e2 : e3 ? e3 : e4 ? e4 : e5;
}

#ifdef AB_WEB
// Progress shown on the page (RadioCfgState): 0 none, 1 proposing, 2 waiting to switch, 3 confirming, 4 done on both ends, 5 failed (RadioCfgWhy),
// 6 applied on this sender only, 7 defaults restored. Why: 1 no answer, 2 refused by the receiver, 3 not confirmed so reverted, 4 receiver busy,
// 5 not allowed, 6 wait before trying again.
static ab::RadioParams radioDraft;                            // fields collected from the page until RadioApply
static bool radioDraftInit = false;
static uint8_t radioOverrideState = 0, radioOverrideWhy = 0;  // results the state machine does not know about (local apply, refusals before it started)
static ab::RadioCfgTx::Act radioActPending = ab::RadioCfgTx::ActNone;

static void radioFromPage(const char* key, int32_t v) {
  if (!radioDraftInit) { radioDraft = curRadio; radioDraftInit = true; }
  if (!strcmp(key, "RadioFreq")) radioDraft.freqHz = (uint32_t)v * 1000UL;
  else if (!strcmp(key, "RadioBW")) radioDraft.bwHz = (uint32_t)v * 1000UL;
  else if (!strcmp(key, "RadioSF")) radioDraft.sf = (uint8_t)v;
  else if (!strcmp(key, "RadioCR")) radioDraft.cr = (uint8_t)v;
  else if (!strcmp(key, "RadioPower")) radioDraft.powerDbm = (int8_t)v;
  else if (!strcmp(key, "RadioDefaults")) {
    if (radioCfgTx.busy()) { radioOverrideState = 5; radioOverrideWhy = 6; return; }
    clearRadio(); curRadio = defaultRadio(); applyRadio(curRadio);
    radioOverrideState = 7; radioOverrideWhy = 0;
    snprintf(line3, sizeof line3, "radio defaults");
    Serial.printf("[TX] radio defaults restored on this sender (SF%u): do the same on the receiver (key D on its serial port, or its setup mode: hold its button while it starts, then Radio defaults)\n", curRadio.sf);
  } else if (!strcmp(key, "RadioApply")) {
    if (!ab::radioAllowed(radioDraft)) { radioOverrideState = 5; radioOverrideWhy = 5; Serial.println("[TX] radio change refused: outside the limits or what the module can do"); return; }
    if (v == 2) {                                              // local only: used to recover when the two ends differ
      if (radioCfgTx.busy()) { radioOverrideState = 5; radioOverrideWhy = 6; return; }
      curRadio = radioDraft; saveRadio(curRadio); applyRadio(curRadio);
      radioOverrideState = 6; radioOverrideWhy = 0;
      snprintf(line3, sizeof line3, "radio local SF%u", curRadio.sf);
      Serial.printf("[TX] radio settings applied on this sender ONLY: SF%u BW%lu %lu Hz %d dBm\n", curRadio.sf, (unsigned long)curRadio.bwHz, (unsigned long)curRadio.freqHz, curRadio.powerDbm);
      return;
    }
    if (!radioCfgTx.start(liveRadio, radioDraft, millis())) { radioOverrideState = 5; radioOverrideWhy = 6; Serial.println("[TX] radio change not started (one is running, or wait after a failed attempt)"); return; }
    radioOverrideState = 0; radioOverrideWhy = 0;
    snprintf(line3, sizeof line3, "radio proposing");
    Serial.printf("[TX] radio change started: SF%u BW%lu %lu Hz %d dBm (both ends, confirm-or-revert)\n", radioDraft.sf, (unsigned long)radioDraft.bwHz, (unsigned long)radioDraft.freqHz, radioDraft.powerDbm);
  }
}

static void radioReport() {
  if (radioOverrideState) { web::setRadioCfg(radioOverrideState, radioOverrideWhy); return; }
  uint8_t st = 0, why = 0;
  switch (radioCfgTx.state()) {
    case ab::RadioCfgTx::Proposing: st = 1; break;
    case ab::RadioCfgTx::WaitSwitch: st = 2; break;
    case ab::RadioCfgTx::Committing: st = 3; break;
    case ab::RadioCfgTx::Succeeded: st = 4; break;
    case ab::RadioCfgTx::Failed:
      st = 5;
      why = radioCfgTx.fail() == ab::RadioCfgTx::FailNoAck ? 1 : radioCfgTx.fail() == ab::RadioCfgTx::FailRefused ? 2 : radioCfgTx.fail() == ab::RadioCfgTx::FailBusy ? 4 : 3;
      break;
    default: return;
  }
  web::setRadioCfg(st, why);
}

static void radioCfgPump(uint32_t now) {
  if (radioActPending == ab::RadioCfgTx::ActNone) radioActPending = radioCfgTx.poll(now);
  ab::RadioCfgTx::Act a = radioActPending;
  if (a == ab::RadioCfgTx::ActSendPropose) {
    radioActPending = ab::RadioCfgTx::ActNone;
    ab::Frame f; f.type = ab::T_RADIO_CFG; f.len = (uint8_t)ab::packProposal(radioCfgTx.proposal(), f.payload);
    sendNew(f);
    Serial.printf("[TX] radio proposal %u sent\n", radioCfgTx.id());
  } else if (a == ab::RadioCfgTx::ActSendCommit) {
    radioActPending = ab::RadioCfgTx::ActNone;
    ab::Frame f; f.type = ab::T_RADIO_COMMIT; f.len = (uint8_t)ab::packU8(radioCfgTx.id(), f.payload);
    sendNew(f);
  } else if (a != ab::RadioCfgTx::ActNone && !transmitting && qCount == 0) {   // radio changes wait until nothing is queued or on the air
    radioActPending = ab::RadioCfgTx::ActNone;
    if (a == ab::RadioCfgTx::ActSwitchToNew) {
      int st = applyRadio(radioCfgTx.newParams());
      snprintf(line3, sizeof line3, "radio trial SF%u", liveRadio.sf);
      Serial.printf("[TX] radio change: switched to SF%u BW%lu %lu Hz %d dBm (status %d), committing\n", liveRadio.sf, (unsigned long)liveRadio.bwHz, (unsigned long)liveRadio.freqHz, liveRadio.powerDbm, st);
    } else if (a == ab::RadioCfgTx::ActRevertToOld) {
      int st = applyRadio(radioCfgTx.oldParams());
      snprintf(line3, sizeof line3, "radio reverted");
      Serial.printf("[TX] radio change: not confirmed, back to SF%u (status %d). If the link does not return, the receiver may have saved the new settings: apply them here with 'this sender only'\n", liveRadio.sf, st);
    } else if (a == ab::RadioCfgTx::ActSaveNew) {
      curRadio = radioCfgTx.newParams(); saveRadio(curRadio);
      snprintf(line3, sizeof line3, "radio saved SF%u", curRadio.sf);
      Serial.printf("[TX] radio change confirmed by the receiver and saved: SF%u BW%lu %lu Hz %d dBm\n", curRadio.sf, (unsigned long)curRadio.bwHz, (unsigned long)curRadio.freqHz, curRadio.powerDbm);
    }
  }
  radioReport();
}
#endif

static void sendStateReq(uint8_t mask = 3) {
  ab::Frame f; f.type = ab::T_STATE_REQ; f.len = (uint8_t)ab::packU8(mask, f.payload);   // 1 = config block, 2 = snapshot
  sendNew(f);
}

static void onFrame(const ab::Frame& f, float rssi, float snr) {
  uint32_t nowMs = millis();
  lastRssi = rssi; lastSnr = snr; framesIn++;
  // Resync frames bypass the counters (they are what repairs them); one-time nonces protect them instead.
  if (f.type == ab::T_SYNC_CHAL) {
    ab::SyncChal c; uint16_t newCtr;
    if (ab::unpackSyncChal(f.payload, f.len, c) && syncClient.onChal(nowMs, c, txCtr.value(), &newCtr)) {
      txCtr.jumpTo(newCtr);
      prefs.putUShort("txctr", newCtr);
      peerGuard.restore(f.ctr);                                      // baseline for frames from the receiver
      prefs.putUShort("peerlast", f.ctr);
      Serial.printf("[TX] resync: receiver answered, my counter now %u, receiver baseline %u\n", newCtr, f.ctr);
    }
    return;
  }
  if (f.type == ab::T_SYNC_DONE) {
    uint32_t n;
    if (ab::unpackSyncDone(f.payload, f.len, n) && syncClient.onDone(nowMs, n)) {
      lastGoodRxMs = nowMs;
      snprintf(line3, sizeof line3, "resync done");
      Serial.println("[TX] resync complete");
      resyncsDone++;
#ifdef AB_UI
      logEvent(ab::LogEntry::Resync, 0, ab::LogEntry::Done, 0);
#endif
      sendStateReq();
    }
    return;
  }
  if (f.type == ab::T_SYNC_HELLO) {
    Serial.println("[TX] the receiver asked for a resync");
    syncClient.trigger(nowMs);
    return;
  }

  ab::ReplayGuard::Verdict v = peerGuard.check(f.ctr);
  if (v != ab::ReplayGuard::New) {
    replayDrops++;
    Serial.printf("[TX] ignored duplicate/stale frame type 0x%02X ctr %u\n", f.type, f.ctr);
    if (v == ab::ReplayGuard::Stale) syncClient.trigger(nowMs);       // a valid frame with a far-off counter: counters have drifted
    return;
  }
  lastGoodRxMs = nowMs;
  peerGuard.accept(f.ctr);
  if ((f.ctr & 15) == 0) prefs.putUShort("peerlast", f.ctr);

  switch (f.type) {
    case ab::T_STATUS: {
      ab::Status s;
      if (!ab::unpackStatus(f.payload, f.len, s)) break;
      status = s; haveStatus = true; desired10 = s.tempDesired10;
#ifdef AB_UI
      if (s.hasExt) { uiHaveVolts = true; uiVolts10 = s.inputV10; }
#endif
#ifdef AB_WEB
      web::onStatus(s);
#endif
      Serial.printf("[TX] STATUS ctr %u run %u err %u cur %.1f des %.1f ab=%d low=%d fuel=%u%s  rssi %.0f snr %.1f\n",
                    f.ctr, s.runState, s.errorState, s.tempCurrent10 / 10.0, s.tempDesired10 / 10.0,
                    s.abUp, s.lowBatt, s.fuelAlarm, s.needAck ? " (needs ACK)" : "", rssi, snr);
      if (s.hasExt)
        Serial.printf("[TX]   ext: %.1f V, fan %u rpm, pump %.1f Hz, body %u C\n", s.inputV10 / 10.0,
                      s.fanRpm20 * 20, s.pumpHz10 / 10.0, s.tempBody);
      if (s.needAck) {
        ab::Frame a; a.type = ab::T_ACK_EVT; a.len = (uint8_t)ab::packU16(f.ctr, a.payload);
        sendNew(a);
      }
      break;
    }
    case ab::T_CONFIG: {
      ab::Config c;
      if (!ab::unpackConfig(f.payload, f.len, c)) break;
#ifdef AB_UI
      lastCfg = c; haveCfg = true;
#endif
#ifdef AB_WEB
      web::onConfig(c);
#endif
      Serial.printf("[TX] CONFIG thermostat %u step %u therm %.1f..%.1f ver %s\n", c.thermostat, c.thermStep,
                    c.thermMin10 / 10.0, c.thermMax10 / 10.0, c.sysVer);
      break;
    }
    case ab::T_ACK: {
      ab::Ack a;
      if (!ab::unpackAck(f.payload, f.len, a)) break;
      uint8_t id = 0;
      ab::CmdSender::AckEvent ev = cmdSender.onAck(a.ctr, a.code, &id);
#ifdef AB_UI
      if (ev != ab::CmdSender::AckNone) {
        logEvent(logKind(id), lastSentValue, ev == ab::CmdSender::AckOk ? ab::LogEntry::Acked : ab::LogEntry::Rejected, lastSentTries);
        ui.touch(millis());
      }
#endif
      if (ev == ab::CmdSender::AckOk) pageFeedback(id, FB_ACKED);
      else if (ev == ab::CmdSender::AckRejected) pageFeedback(id, FB_REJECTED);
      if (ev == ab::CmdSender::AckOk) {
        snprintf(line3, sizeof line3, "ACK ok (ctr %u)", a.ctr);
        Serial.printf("[TX] ACK ok for ctr %u\n", a.ctr);
      } else if (ev == ab::CmdSender::AckRejected) {
        snprintf(line3, sizeof line3, "REJECTED code %u", a.code);
        Serial.printf("[TX] command ctr %u REJECTED (code %u)\n", a.ctr, a.code);
      }
      break;
    }
#ifdef AB_WEB
    case ab::T_RADIO_ACK: {
      uint8_t id, st;
      if (ab::unpackRadioAck(f.payload, f.len, id, st)) { radioCfgTx.onAck(id, st, millis()); Serial.printf("[TX] radio proposal %u answered: %s\n", id, st == ab::RADIO_ACCEPTED ? "accepted" : st == ab::RADIO_BUSY ? "receiver busy" : "REFUSED by the receiver"); }
      break;
    }
    case ab::T_RADIO_DONE: {
      uint8_t id;
      if (ab::unpackU8(f.payload, f.len, id)) radioCfgTx.onDone(id, millis());
      break;
    }
#endif
    case ab::T_CMD_FAIL: {
      ab::Ack a;
      if (!ab::unpackAck(f.payload, f.len, a)) break;
#ifdef AB_UI
      logEvent(logKind(lastSentId), lastSentValue, ab::LogEntry::HeaterNoEcho, lastSentTries);
      ui.touch(millis());
#endif
      pageFeedback(0, FB_NOECHO);
      snprintf(line3, sizeof line3, "HEATER NO ECHO %u", a.ctr);
      Serial.printf("[TX] CMD_FAIL for ctr %u reason %u\n", a.ctr, a.code);
      ab::Frame ack; ack.type = ab::T_ACK_EVT; ack.len = (uint8_t)ab::packU16(f.ctr, ack.payload);
      sendNew(ack);
      break;
    }
    default: break;
  }
}

static void submitCmd(uint8_t id, int16_t value) {
  cmdSender.submit(id, value);
#ifdef AB_WEB
  if (id <= 2) fbValue[id] = value;
#endif
  pageFeedback(id, FB_SENDING);
#ifdef AB_UI
  ui.noteCommandSent(millis());
#endif
  Serial.printf("[TX] queued %s = %d\n", id == ab::CMD_RUNSTATE ? "RunState" : "TempDesired", value);
}

#ifdef AB_UI
static bool sleepNow = false;
#endif
static void roleSerial(char ch) {
  switch (ch) {
    case 's': submitCmd(ab::CMD_RUNSTATE, 1); break;
    case 'x': submitCmd(ab::CMD_RUNSTATE, 0); break;
    case '+': desired10 = (int16_t)(desired10 + 5); submitCmd(ab::CMD_TEMPDESIRED, desired10); break;
    case '-': desired10 = (int16_t)(desired10 - 5); submitCmd(ab::CMD_TEMPDESIRED, desired10); break;
#ifdef AB_WEB
    case 'w': web::apToggle(); break;
#endif
#ifdef AB_UI
    case 'q': if (setupMode) Serial.println("# not sleeping: setup mode"); else { Serial.println("# sleep now requested"); sleepNow = true; } break;
#endif
    case 'y': syncClient.trigger(millis()); Serial.println("# resync requested"); break;
    case 'D': clearRadio(); curRadio = defaultRadio(); applyRadio(curRadio); Serial.printf("# radio defaults restored on this sender (SF%u); do the same on the receiver\n", curRadio.sf); break;
    case 'r': {
      ab::Frame f; f.type = ab::T_STATE_REQ; f.len = (uint8_t)ab::packU8(3, f.payload);
      sendNew(f);
      Serial.println("[TX] state request sent");
      break;
    }
    case 'p':
      if (lastCmdLen) { enqueueRaw(lastCmd, lastCmdLen); Serial.println("[TX] replaying the last command frame (should NOT be applied again)"); }
      break;
    case 'f': {
      ab::Frame f; f.type = ab::T_CMD; f.src = MY_ID; f.dst = PEER_ID; f.ctr = (uint16_t)(txCtr.value() + 1);
      ab::Cmd c; c.id = ab::CMD_RUNSTATE; c.value = 1;
      f.len = (uint8_t)ab::packCmd(c, f.payload);
      uint8_t b[ab::AB_MAX_FRAME];
      size_t n = ab::encode(f, BAD_KEY, sizeof BAD_KEY, b, sizeof b);
      if (n) { enqueueRaw(b, n); Serial.println("[TX] sent a forged command (wrong key): the receiver must reject it"); }
      break;
    }
    default: break;
  }
}

// Drives the resync handshake: starts it when the link has been silent too long, sends its frames, retries them.
static void syncPump(uint32_t now) {
  if ((uint32_t)(now - lastGoodRxMs) > SYNC_SILENCE_MS) syncClient.trigger(now);
  ab::SyncClient::Action a = syncClient.poll(now, esp_random());
  if (a.kind == ab::SyncClient::SendReq) {
    ab::Frame f; f.type = ab::T_SYNC_REQ; f.len = (uint8_t)ab::packSyncReq(a.nonceT, f.payload);
    sendNew(f);
    snprintf(line3, sizeof line3, "resync request");
    Serial.println("[TX] resync: asking the receiver");
  } else if (a.kind == ab::SyncClient::SendAck) {
    ab::SyncAck k; k.nonceR = a.nonceR; k.txCtr = a.txCtr;
    ab::Frame f; f.type = ab::T_SYNC_ACK; f.len = (uint8_t)ab::packSyncAck(k, f.payload);
    sendNew(f);
    Serial.printf("[TX] resync: confirming counter %u\n", a.txCtr);
  }
}

#ifdef AB_WEB
// Tell the page what the sender itself knows: radio settings (static) and the state of the links (about once a second).
static void webLink(uint32_t now) {
  static bool radioSent = false;
  static uint32_t last = 0;
  if (!radioSent) {
    radioSent = true;
  }
  {                                                      // what the radio is on right now (changes during and after a radio change)
    ab::RadioInfo r; r.sf = liveRadio.sf; r.bwKHz = (uint16_t)(liveRadio.bwHz / 1000); r.freqKHz = liveRadio.freqHz / 1000;
    r.powerDbm = liveRadio.powerDbm; r.cr = liveRadio.cr;
    web::setRadio(r);
  }
  if ((uint32_t)(now - last) < 1000) return;
  last = now;
  ab::LinkInfo l;
  l.heard = anyRx && (uint32_t)(now - lastRxMs) < LINK_LOST_MS;
  l.ageSec = anyRx ? ((now - lastRxMs) / 1000 / 5) * 5 : 0;             // steps of 5 s
  l.rssi = anyRx ? (int16_t)lastRssi : 0;
  l.snr10 = anyRx ? (int16_t)(lastSnr * 10.0f) : 0;
  l.frames = framesIn; l.bad = badFrames; l.dropped = replayDrops;
  l.syncing = syncClient.busy(); l.resyncs = resyncsDone;
  web::setLink(l);
}

// Page commands in, page updates out. Runs in the main loop only.
static void webPump(uint32_t now) {
  ab::WebCmd c;
  while (web::next(c)) {
    switch (c.kind) {
#ifdef AB_UI
      case ab::WebCmd::Run:
      case ab::WebCmd::Temp:
        if (setupMode) { web::cmdFeedback(c.kind == ab::WebCmd::Run ? 1 : 2, 6, c.value); Serial.println("[WEB] heater command ignored: setup mode"); break; }
        if (radioCfgTx.busy()) { web::cmdFeedback(c.kind == ab::WebCmd::Run ? 1 : 2, 7, c.value); Serial.println("[WEB] heater command ignored: radio settings are being changed"); break; }
        if (c.kind == ab::WebCmd::Run) submitCmd(ab::CMD_RUNSTATE, c.value);
        else { submitCmd(ab::CMD_TEMPDESIRED, c.value); desired10 = c.value; }
        break;
#else
      case ab::WebCmd::Run:     submitCmd(ab::CMD_RUNSTATE, c.value); break;
      case ab::WebCmd::Temp:    submitCmd(ab::CMD_TEMPDESIRED, c.value); desired10 = c.value; break;
#endif
      case ab::WebCmd::Local:   web::sendFull(c.client); break;
#ifdef AB_UI
      case ab::WebCmd::Setting: handleSettingCmd(c.key, c.big); ui.touch(now); break;
      case ab::WebCmd::Radio: radioFromPage(c.key, c.big); ui.touch(now); break;
      case ab::WebCmd::LogReq: { char lb[800]; size_t ln = ab::logJson(evLog, lb, sizeof lb); if (ln) web::sendText(c.client, lb, ln); break; }
      case ab::WebCmd::Time:    phoneClock.set((uint32_t)c.big, (uint32_t)time(nullptr)); ui.touch(now); Serial.printf("[WEB] phone time %ld s since midnight\n", (long)c.big); break;
#endif
      case ab::WebCmd::Blocked: Serial.printf("[WEB] blocked page command '%s'\n", c.key); break;
      default: break;
    }
  }
  webLink(now);
  web::loop(now);
  // The shadow starts empty after a boot: ask the receiver for the config block and a snapshot until both have arrived.
  // Back off (each request uses a counter value), but keep asking for ever and only ever ask for what is still missing:
  // if the heater never sends a limit pair the config block cannot be forwarded, so STATUS alone must still be polled.
  static uint32_t nextReq = 3000, reqGap = 15000;
  if (web::haveAll()) reqGap = 15000;
  else if ((int32_t)(now - nextReq) >= 0) {
    nextReq = now + reqGap;
    if (reqGap < 30000) reqGap = 30000; else if (reqGap < 120000) reqGap *= 2;
    uint8_t mask = (uint8_t)((web::haveConfig() ? 0 : 1) | (web::haveStatus() ? 0 : 2));
    if (!mask) mask = 3;
    sendStateReq(mask);
    Serial.printf("[TX] asking the receiver for %s%s%s\n", (mask & 1) ? "config" : "", mask == 3 ? " + " : "", (mask & 2) ? "status" : "");
  }
}
#endif

static void roleLoop() {
  uint32_t now = millis();
  syncPump(now);
#ifdef AB_WEB
  webPump(now);
#endif
  ab::CmdSender::Action a = cmdSender.poll(now);
  if (a.kind == ab::CmdSender::Send || a.kind == ab::CmdSender::Resend) {
    ab::Frame f; f.type = ab::T_CMD;
    ab::Cmd c; c.id = a.cmdId; c.value = a.value;
    f.len = (uint8_t)ab::packCmd(c, f.payload);
    uint16_t ctr;
    if (a.kind == ab::CmdSender::Send) {
      ctr = sendNew(f);
    } else {
      f.src = MY_ID; f.dst = PEER_ID; f.ctr = a.ctr; ctr = a.ctr;   // retries reuse the same counter
      enqueueFrame(f);
    }
    cmdSender.markSent(ctr, now);
#ifdef AB_WEB
    fbLastId = a.cmdId;
#endif
#ifdef AB_UI
    lastSentId = a.cmdId; lastSentValue = a.value; lastSentTries = a.attempt;
    ui.noteFeedback(FB_SENDING, a.attempt, CMD_MAX_TRIES, millis());   // "Sending..." / "Retry n/N" on the OLED
#endif
    lastCmdLen = ab::encode(f, AB_KEY, sizeof AB_KEY, lastCmd, sizeof lastCmd);
    snprintf(line2, sizeof line2, "%s=%d try %u/%u", a.cmdId == ab::CMD_RUNSTATE ? "RUN" : "TMP", a.value, a.attempt, CMD_MAX_TRIES);
    snprintf(line3, sizeof line3, "waiting for ACK...");
    Serial.printf("[TX] CMD ctr %u %s=%d attempt %u/%u\n", ctr, a.cmdId == ab::CMD_RUNSTATE ? "RunState" : "TempDesired", a.value, a.attempt, CMD_MAX_TRIES);
  } else if (a.kind == ab::CmdSender::GaveUp) {
    pageFeedback(a.cmdId, FB_UNCONFIRMED);
    snprintf(line3, sizeof line3, "NO ACK - unconfirmed");
    Serial.printf("[TX] no ACK after %u tries for ctr %u: UNCONFIRMED (the heater may still have applied it; check STATUS)\n", a.attempt, a.ctr);
#ifdef AB_UI
    logEvent(logKind(lastSentId), lastSentValue, ab::LogEntry::Unconfirmed, a.attempt);
#endif
    syncClient.trigger(now);                                         // maybe the counters drifted: check
  }
}

AB_UNUSED static void buttonAction() {
  static bool next = true;
  submitCmd(ab::CMD_RUNSTATE, next ? 1 : 0);
  next = !next;
}

AB_UNUSED static void statusLine(char* out, size_t n) {
  if (haveStatus) snprintf(out, n, "St%u e%u %.1f>%.1f", status.runState, status.errorState, status.tempCurrent10 / 10.0, status.tempDesired10 / 10.0);
  else snprintf(out, n, "No status yet");
}

#ifdef AB_UI
// ======================================================================
// Step 8: buttons, OLED wake page, RGB LED, deep sleep (logic in lib/ab_ui, tested on the PC)
// NOT yet compiled or run on hardware: see the plan for what to check first.
// ======================================================================
// What survives deep sleep: plain data only (no constructors run on wake). Lost on power-up: then the flash copies are used.
struct RtcState {
  uint32_t magic;
  uint16_t txCtr, peerLast;
  uint8_t cfgValid;
  uint8_t cfgBlob[sizeof(ab::Config)];
  uint8_t clockBlob[sizeof(ab::PhoneClock)];
  uint8_t logBlob[sizeof(ab::EventLog)];
};
RTC_DATA_ATTR static RtcState rtcState;
static const uint32_t RTC_MAGIC = 0xAB10C0DE;
static const uint8_t BTN_PINS[ab::BTN_COUNT] = { PIN_BTN_ENTER, PIN_BTN_UP, PIN_BTN_DOWN };

// Called from setup() before the counters are restored. Returns true if the counters etc. came from RTC memory.
static bool uiRestoreFromRtc() {
  esp_sleep_wakeup_cause_t cause = esp_sleep_get_wakeup_cause();
  if (cause == ESP_SLEEP_WAKEUP_EXT0) wakeBtn = ab::BTN_ENTER;     // IDF 4.4 fallback: only ENTER can wake (see goToSleep)
  if (cause == ESP_SLEEP_WAKEUP_EXT1) {
    uint64_t m = esp_sleep_get_ext1_wakeup_status();
    for (uint8_t i = 0; i < ab::BTN_COUNT; i++) if (m & (1ULL << BTN_PINS[i])) { wakeBtn = i; break; }
  }
  for (uint8_t i = 0; i < ab::BTN_COUNT; i++) { rtc_gpio_deinit((gpio_num_t)BTN_PINS[i]); pinMode(BTN_PINS[i], INPUT_PULLUP); }
  if (cause == ESP_SLEEP_WAKEUP_UNDEFINED || rtcState.magic != RTC_MAGIC) return false;
  txCtr.jumpTo(rtcState.txCtr);
  if (rtcState.cfgValid) { memcpy(&lastCfg, rtcState.cfgBlob, sizeof lastCfg); haveCfg = true; web::onConfig(lastCfg); }
  memcpy(&phoneClock, rtcState.clockBlob, sizeof phoneClock);
  memcpy(&evLog, rtcState.logBlob, sizeof evLog);
  return true;
}

static void applyUiConfig() {
  uiCfg.longPressMs = settings.longPressMs; uiCfg.sessionMs = (uint32_t)settings.sessionS * 1000UL; uiCfg.confirmMs = (uint32_t)settings.confirmS * 1000UL;
  uiCfg.apIdleOffMs = settings.apIdleMin ? (uint32_t)settings.apIdleMin * 60000UL : 0xFFFFFFFFUL;   // 0 = never switch off by itself
  if (setupMode) { uiCfg.apIdleOffMs = 0xFFFFFFFFUL; uiCfg.sessionMs = 0xFFFFFFFFUL; }   // setup mode: access point stays on, no session timeout
#ifdef AB_TEST_AP_FOREVER
  uiCfg.apIdleOffMs = 0xFFFFFFFFUL;                // test build: access point never switches itself off (overrides the saved setting); while it is on the sender never sleeps
#endif
#ifdef AB_TEST_NEVER_SLEEP
  uiCfg.sessionMs = 0xFFFFFFFFUL;                  // test build: no session timeout either, so UP/DOWN can be tried at leisure
#endif
  ledLevel = (uint8_t)((uint32_t)settings.ledPct * 255 / 100);
  ui.configure(uiCfg);
  for (uint8_t i = 0; i < ab::BTN_COUNT; i++) buttons[i].setLongMs(uiCfg.longPressMs);
}

static void uiBegin() {
  loadSettings();
  if (setupDefaults) { settings = ab::Settings(); saveSettings(true, nullptr); Serial.println("# boot loop: settings restored to defaults"); }
  web::onSettings(settings);
  applyUiConfig();
  uint32_t now = millis();
  bool held = wakeBtn < ab::BTN_COUNT && digitalRead(BTN_PINS[wakeBtn]) == LOW;
  if (held) buttons[wakeBtn].primeHeld(now);       // the hold is measured from boot (the press began a little earlier)
  ui.begin(now, wakeBtn, held);
  if (!phoneClock.valid && !fromRtc) phoneClock = ab::PhoneClock();
  if (setupMode) { web::setCaptive(true); web::setSetupMode(true); if (!web::apActive()) web::apStart(); setupIdleSince = now; }
  sendStateReq(haveCfg ? 2 : 3);                   // ask the receiver at once; the config block only if it is not remembered
  Serial.printf("# UI: woke by %s%s, %s\n", wakeBtn == ab::BTN_ENTER ? "ENTER" : wakeBtn == ab::BTN_UP ? "UP" : wakeBtn == ab::BTN_DOWN ? "DOWN" : "power-up/reset",
                held ? " (still held)" : "", fromRtc ? "state restored from RTC memory" : "state from flash");
}

static ab::UiInputs buildInputs(uint32_t now) {
  ab::UiInputs in;
  in.haveStatus = haveStatus;
  in.haveConfig = haveCfg;
  if (haveStatus) {
    in.runState = status.runState; in.errorState = status.errorState;
    in.tempCurrent10 = status.tempCurrent10; in.tempDesired10 = status.tempDesired10;
    in.abUp = status.abUp; in.abWifi = status.abWifi;
  }
  in.hasVolts = uiHaveVolts; in.inputV10 = uiVolts10;
  if (haveCfg) {
    in.thermStep = lastCfg.thermStep ? lastCfg.thermStep : 1;
    if (lastCfg.thermostat) { in.thermMin10 = lastCfg.thermMin10; in.thermMax10 = lastCfg.thermMax10; }
    else { in.thermMin10 = (int16_t)(lastCfg.tempMin * 10); in.thermMax10 = (int16_t)(lastCfg.tempMax * 10); }
  }
  in.heardRx = anyRx && (uint32_t)(now - lastRxMs) < LINK_LOST_MS;
  in.lastRxAgeSec = anyRx ? (now - lastRxMs) / 1000 : 0;
  in.rssi = (int16_t)lastRssi; in.snr10 = (int16_t)(lastSnr * 10.0f);
  in.frames = framesIn; in.bad = badFrames; in.dropped = replayDrops; in.resyncs = resyncsDone;
  in.syncing = syncClient.busy();
  in.logCount = (uint8_t)evLog.count();
  in.apOn = web::apActive(); in.apClients = (uint8_t)web::clients();
  in.cmdBusy = cmdSender.busy();
  in.setupMode = setupMode;
  in.clockSecOfDay = phoneClock.secOfDay((uint32_t)time(nullptr));
  return in;
}

static void applyAction(const ab::UiAction& a) {
  if (setupMode || radioCfgTx.busy()) return;      // setup mode, or the radio is being changed: nothing the UI logic asks for is carried out
  switch (a.kind) {
    case ab::UiAction::SendRun:  submitCmd(ab::CMD_RUNSTATE, a.value); break;
    case ab::UiAction::SendTemp: desired10 = a.value; submitCmd(ab::CMD_TEMPDESIRED, a.value); break;
    case ab::UiAction::ApOn:  web::apStart(); logEvent(ab::LogEntry::AccessPoint, 1, ab::LogEntry::Started, 0); break;
    case ab::UiAction::ApOff: web::apStop();  logEvent(ab::LogEntry::AccessPoint, 0, ab::LogEntry::Done, 0); break;
    default: break;
  }
}

// ---- LED
static void ledWrite(uint8_t r, uint8_t g, uint8_t b) {
#if defined(ESP_ARDUINO_VERSION_MAJOR) && ESP_ARDUINO_VERSION_MAJOR >= 3
  rgbLedWrite(PIN_LED_RGB, r, g, b);
#else
  neopixelWrite(PIN_LED_RGB, r, g, b);
#endif
}
static void ledUpdate(const ab::UiInputs& in, uint32_t now) {
  static uint32_t last = 0;
  if ((uint32_t)(now - last) < 40) return;
  last = now;
  ab::LedState s = ui.led(in, now);
  uint32_t k = ledLevel;                                           // 0..255, from the LED brightness setting
  if (s.mode == ab::LED_BREATHE) { uint32_t ph = now % 2000, tri = ph < 1000 ? ph : 2000 - ph; k = k * (150 + tri * 850 / 1000) / 1000; }
  ledWrite((uint8_t)(s.r * k / 255), (uint8_t)(s.g * k / 255), (uint8_t)(s.b * k / 255));
}

// ---- OLED pages (layout follows docs/ab_controller_display.jpg; fonts and positions to be tuned on the real display)
static void drawLinkIcon(int x, int y, const ab::WakeModel& m) {      // four rising bars, base line at y
  for (int b = 0; b < 4; b++) {
    int h = 3 + b * 2, bx = x + b * 4;
    if (!m.linkLost && b < m.linkBars) oled.drawBox(bx, y - h, 3, h);
    else oled.drawFrame(bx, y - h, 3, h);
  }
  if (m.linkLost) oled.drawLine(x - 1, y + 1, x + 15, y - 11);        // crossed out
}
static void drawApIcon(int x, int y) {                                  // small wifi arcs + "AP"
  for (int r = 2; r <= 6; r += 2) oled.drawCircle(x + 6, y, r, U8G2_DRAW_UPPER_LEFT | U8G2_DRAW_UPPER_RIGHT);
  oled.drawPixel(x + 6, y);
  oled.setFont(u8g2_font_4x6_tf);
  oled.drawStr(x + 14, y, "AP");
}
static void drawBattery(int x, const ab::WakeModel& m) {
  oled.drawFrame(x, 0, 18, 9); oled.drawBox(x + 18, 2, 2, 5);
  for (int i = 0; i < m.battBars; i++) oled.drawBox(x + 2 + i * 4, 2, 3, 5);
  oled.setFont(u8g2_font_5x7_tf);
  oled.drawStr(x + 10 - (int)oled.getStrWidth(m.volts) / 2, 15, m.volts);   // was 19
}
// While the heater's limits are unknown the wake page says so, once per visit: the +/- buttons work, but the step and the
// clamp are guesses, and this is the one place to see it without a serial console.
static void drawWarn(const ab::UiInputs& in) {
  if (!in.haveStatus || in.haveConfig) return;
  oled.setFont(u8g2_font_4x6_tf);
  oled.drawStr(128 - (int)oled.getStrWidth("no cfg"), 8, "no cfg");
}
static void drawWake(const ab::WakeModel& m, const ab::UiInputs& in) {
  drawLinkIcon(1, 10, m);
  drawWarn(in);
  if (m.apIcon) drawApIcon(20, 10);
  if (m.clock[0]) {
    oled.setFont(u8g2_font_7x13B_tf);
    int cx = 46; oled.drawStr(cx, 11, m.clock);
    oled.setFont(u8g2_font_4x6_tf); oled.drawStr(cx + (int)strlen(m.clock) * 7 + 1, 5, m.ampm);
  }
  drawBattery(104, m);
  // desired temperature: small "SET" column on the right (inverted while a +/- press is being shown)
  oled.setFont(u8g2_font_7x13B_tf);
  const int setW = (int)oled.getStrWidth(m.setTemp);
  const int setX = 128 - setW - 1;
  if (m.showSet) { oled.drawBox(setX - 2, 18, setW + 4, 29); oled.setDrawColor(0); }
  oled.setFont(u8g2_font_4x6_tf); oled.drawStr(setX + (setW - 12) / 2, 27, "SET");
  oled.setFont(u8g2_font_7x13B_tf); oled.drawStr(setX, 42, m.setTemp);
  oled.setDrawColor(1);
  const int areaW = setX - 4;                                           // big temperature gets the space left of the column

  // big temperature + degree sign and unit, centred as a group
  oled.setFont(u8g2_font_logisoso28_tn);
  int tw = oled.getStrWidth(m.temp);
  char unit[6]; unit[0] = (char)0xb0; strncpy(unit + 1, m.unit, sizeof unit - 2); unit[sizeof unit - 1] = 0;   // degree sign + "C" (8-bit font encoding)
  oled.setFont(u8g2_font_helvB14_tf);
  int uw = oled.getStrWidth(unit) + 2;
  int x0 = (areaW - (tw + uw)) / 2; if (x0 < 0) x0 = 0;
  oled.setFont(u8g2_font_logisoso28_tn); oled.drawStr(x0, 52, m.temp);
  oled.setFont(u8g2_font_helvB14_tf);
  oled.drawStr(x0 + tw + 2, 38, unit);
  if (m.prompt[0]) {                                                    // confirmation prompt, inverted bar along the bottom
    oled.drawBox(0, 53, 128, 11); oled.setDrawColor(0);
    oled.setFont(u8g2_font_7x13B_tf); oled.drawStr((128 - (int)oled.getStrWidth(m.prompt)) / 2, 63, m.prompt);
    oled.setDrawColor(1);
  } else if (m.fb[0]) {                                                 // command progress replaces the run state for a moment
    if (m.fbBad) { oled.drawBox(0, 53, 128, 11); oled.setDrawColor(0); }
    oled.setFont(u8g2_font_7x13B_tf); oled.drawStr((128 - (int)oled.getStrWidth(m.fb)) / 2, 63, m.fb);
    oled.setDrawColor(1);
  } else {
    oled.setFont(u8g2_font_6x12_tf);                                    // biggest font that fits the 128 px width (long error texts need the smaller ones)
    if (oled.getStrWidth(m.status) > 128) oled.setFont(u8g2_font_5x7_tf);
    if (oled.getStrWidth(m.status) > 128) oled.setFont(u8g2_font_4x6_tf);
    oled.drawStr((128 - (int)oled.getStrWidth(m.status)) / 2, 63, m.status);
  }
}
static void drawMenu() {
  oled.setFont(u8g2_font_6x12_tf);
  for (uint8_t i = 0; i < ab::UiLogic::MENU_N; i++) {
    oled.drawStr(0, 12 + i * 14, i == ui.menuIndex() ? ">" : " ");
    oled.drawStr(12, 12 + i * 14, ab::UiLogic::menuLabel(i));
  }
}
static void drawLinkInfo(const ab::UiInputs& in) {
  char l[28]; oled.setFont(u8g2_font_6x10_tf);
  snprintf(l, sizeof l, "RSSI %d SNR %.1f", in.rssi, in.snr10 / 10.0);                oled.drawStr(0, 10, l);
  snprintf(l, sizeof l, "last rx %lus ago", (unsigned long)in.lastRxAgeSec);          oled.drawStr(0, 22, l);
  snprintf(l, sizeof l, "ok %lu bad %lu dup %lu", (unsigned long)in.frames, (unsigned long)in.bad, (unsigned long)in.dropped); oled.drawStr(0, 34, l);
  snprintf(l, sizeof l, "resync %u  AB %s/%s", in.resyncs, in.abWifi ? "wifi" : "-", in.abUp ? "ws" : "-"); oled.drawStr(0, 46, l);
  snprintf(l, sizeof l, "SF%d %luk %.3fM %ddBm", liveRadio.sf, (unsigned long)(liveRadio.bwHz / 1000), liveRadio.freqHz / 1e6, liveRadio.powerDbm); oled.drawStr(0, 58, l);
}
static void drawLog() {
  char l[28]; oled.setFont(u8g2_font_6x10_tf);
  snprintf(l, sizeof l, "Commands %u/%u", evLog.count() ? ui.logScroll() + 1 : 0, (unsigned)evLog.count()); oled.drawStr(0, 10, l);
  static const char* const res[] = { "queued", "ACK", "REJECTED", "NO ACK", "no echo", "on", "done" };
  for (uint8_t i = 0; i < 4 && (size_t)(ui.logScroll() + i) < evLog.count(); i++) {
    const ab::LogEntry& e = evLog.fromNewest(ui.logScroll() + i);
    char what[12];
    if (e.kind == ab::LogEntry::Run) snprintf(what, sizeof what, "RUN=%d", e.value);
    else if (e.kind == ab::LogEntry::Temp) snprintf(what, sizeof what, "SET %d.%d", e.value / 10, (e.value < 0 ? -e.value : e.value) % 10);
    else if (e.kind == ab::LogEntry::Resync) snprintf(what, sizeof what, "RESYNC");
    else snprintf(what, sizeof what, "AP %s", e.value ? "on" : "off");
    snprintf(l, sizeof l, "%lus %s %s%s%u", (unsigned long)e.tSec, what, e.result < 7 ? res[e.result] : "?", e.tries ? " x" : "", e.tries);
    if (!e.tries) l[strlen(l) - 1] = 0;                                  // no "x0" suffix when there is no try count
    oled.drawStr(0, 22 + i * 12, l);
  }
}
static void drawAbout() {
  char l[28]; oled.setFont(u8g2_font_6x10_tf);
  oled.drawStr(0, 10, "Afterburner LoRa sender");
  snprintf(l, sizeof l, "version %s", AB_VERSION);  oled.drawStr(0, 22, l);
  oled.drawStr(0, 34, __DATE__);
  oled.drawStr(0, 46, __TIME__);
  snprintf(l, sizeof l, "counter %u", txCtr.value()); oled.drawStr(0, 58, l);
}
static void drawSetup() {
  char l[28]; oled.setFont(u8g2_font_6x10_tf);
  oled.drawStr(0, 10, "SETUP MODE");
  snprintf(l, sizeof l, "WiFi: %s", TX_AP_SSID); oled.drawStr(0, 24, l);
  oled.drawStr(0, 36, "Page: 192.168.5.1");
  snprintf(l, sizeof l, "Pages connected: %u", (unsigned)web::clients()); oled.drawStr(0, 48, l);
  oled.drawStr(0, 60, "Press RESET to leave");
}
static void drawUi(const ab::UiInputs& in, uint32_t now) {
  oled.setFlipMode(0);          // re-assert 0xA1/0xC8 in case a TX glitch reset it
  oled.clearBuffer();
  if (setupMode) drawSetup(); else
  switch (ui.screen()) {
    case ab::SCR_MENU:  drawMenu(); break;
    case ab::SCR_LINK:  drawLinkInfo(in); break;
    case ab::SCR_LOG:   drawLog(); break;
    case ab::SCR_ABOUT: drawAbout(); break;
    default: { ab::WakeModel m; ui.wakeModel(in, now, m); drawWake(m, in); break; }
  }
  oled.sendBuffer();
}

// ---- deep sleep
static bool anyButtonDown() { for (uint8_t i = 0; i < ab::BTN_COUNT; i++) if (digitalRead(BTN_PINS[i]) == LOW) return true; return false; }

static void goToSleep() {
  Serial.println("# going to deep sleep (ENTER wakes it; on IDF 5.x any button)"); Serial.flush();
  radio.sleep();
  oled.clearBuffer(); oled.sendBuffer(); oled.setPowerSave(1);
  ledWrite(0, 0, 0);
  rtcState.magic = RTC_MAGIC;
  rtcState.txCtr = txCtr.value();
  rtcState.peerLast = peerGuard.last();
  rtcState.cfgValid = haveCfg ? 1 : 0;
  memcpy(rtcState.cfgBlob, &lastCfg, sizeof lastCfg);
  memcpy(rtcState.clockBlob, &phoneClock, sizeof phoneClock);
  memcpy(rtcState.logBlob, &evLog, sizeof evLog);
  uint64_t mask = 0;
  for (uint8_t i = 0; i < ab::BTN_COUNT; i++) mask |= 1ULL << BTN_PINS[i];
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
  esp_sleep_enable_ext1_wakeup(mask, ESP_EXT1_WAKEUP_ANY_LOW);        // buttons go low when pressed: any of the three wakes
#else
  // IDF 4.4 (Arduino-ESP32 2.x): the S3 only offers ext1 "ALL low" / "ANY high", so only ENTER (ext0, level low) can wake.
  // To let all three buttons wake, move to a newer core (pioarduino) or wire the buttons to 3V3 and use ANY_HIGH.
  esp_sleep_enable_ext0_wakeup((gpio_num_t)PIN_BTN_ENTER, 0);
  (void)mask;
#endif
  for (uint8_t i = 0; i < ab::BTN_COUNT; i++) { rtc_gpio_pullup_en((gpio_num_t)BTN_PINS[i]); rtc_gpio_pulldown_dis((gpio_num_t)BTN_PINS[i]); }
  esp_deep_sleep_start();
}

static void uiLoop(uint32_t now) {
  if (setupMode) {                                 // leave by itself after 10 minutes with no page connected (a restart is not counted as a reset)
    if (web::clients()) setupIdleSince = now;
    else if ((uint32_t)(now - setupIdleSince) > 600000UL) { Serial.println("# setup mode timed out, restarting"); Serial.flush(); ESP.restart(); }
  }
  for (uint8_t i = 0; !setupMode && i < ab::BTN_COUNT; i++) {
    ab::ButtonDecoder::Event ev = buttons[i].update(digitalRead(BTN_PINS[i]) == LOW, now);
    if (ev != ab::ButtonDecoder::None) applyAction(ui.onButton(i, ev, buildInputs(now), now));
  }
  ab::UiInputs in = buildInputs(now);
  applyAction(ui.tick(in, now));
  ledUpdate(in, now);
  if ((int32_t)(now - lastDrawMs) >= 200) { lastDrawMs = now; drawUi(in, now); }
  bool idleRadio = qCount == 0 && !transmitting && !radioCfgTx.busy();                        // let queued ACK_EVT etc. go out before sleeping
  if (!setupMode && (ui.shouldSleep(in, now) || sleepNow) && idleRadio && !anyButtonDown()) goToSleep();   // a held button would wake it again at once
}
#endif  // AB_UI

// ======================================================================
#else  // ROLE_RX
// ======================================================================
static ab::CmdReceiver cmdRx;
static ab::EventRetry eventRetry;
static ab::Limits limits;
static ab::Config cfg;
static uint32_t lastStatusMs = 0;

struct Heater {
  uint8_t runState = 0, errorState = 1;
  int16_t cur10 = 180, des10 = 165;
  uint32_t since = 0;
};
static Heater heater;

static uint16_t sendStatus(bool needAck, bool ext) {
  ab::Status s;
  s.runState = heater.runState; s.errorState = heater.errorState;
  s.tempCurrent10 = heater.cur10; s.tempDesired10 = heater.des10;
  s.abUp = true; s.needAck = needAck; s.hasExt = ext;
  if (ext) { s.inputV10 = 124; s.fanRpm20 = (heater.runState == 5) ? 120 : 0; s.pumpHz10 = (heater.runState == 5) ? 22 : 0; s.tempBody = (heater.runState == 5) ? 95 : 20; }
  ab::Frame f; f.type = ab::T_STATUS;
  f.len = (uint8_t)ab::packStatus(s, f.payload);
  lastStatusMs = millis();
  return sendNew(f);
}

static void sendConfig() {
  ab::Frame f; f.type = ab::T_CONFIG;
  f.len = (uint8_t)ab::packConfig(cfg, f.payload);
  sendNew(f);
}

static void sendAck(uint16_t ctr, uint8_t code) {
  ab::Frame f; f.type = ab::T_ACK;
  ab::Ack a; a.ctr = ctr; a.code = code;
  f.len = (uint8_t)ab::packAck(a, f.payload);
  sendNew(f);
}

static void setRun(uint8_t st, uint32_t now) {
  heater.runState = st;
  heater.since = now;
  uint16_t c = sendStatus(true, false);                 // important event: needs an ACK, retried if lost
  eventRetry.start(c, now, (uint32_t)random(500));
  Serial.printf("[RX] heater RunState -> %u (STATUS ctr %u, waiting for ACK_EVT)\n", st, c);
}

static void heaterTick(uint32_t now) {                  // accelerated fake start-up / shut-down sequence
  uint32_t dt = now - heater.since;
  switch (heater.runState) {
    case 1: if (dt > 2000) setRun(9, now); break;
    case 9: if (dt > 4000) setRun(2, now); break;
    case 2: if (dt > 4000) setRun(4, now); break;
    case 4: if (dt > 4000) setRun(5, now); break;
    case 7: if (dt > 5000) setRun(8, now); break;
    case 8: if (dt > 7000) setRun(0, now); break;
    default: break;
  }
}

static void onFrame(const ab::Frame& f, float rssi, float snr) {
  uint32_t now = millis();
  (void)rssi; (void)snr;
  if (f.type == ab::T_CMD) {
    uint8_t res = 0;
    ab::Cmd c;
    ab::CmdReceiver::Outcome o = cmdRx.onCmd(f, limits, res, c);
    if ((o == ab::CmdReceiver::Apply || o == ab::CmdReceiver::Reject) && (f.ctr & 15) == 0) prefs.putUShort("peerlast", f.ctr);
    switch (o) {
      case ab::CmdReceiver::Drop:
        replayDrops++;
        snprintf(line3, sizeof line3, "stale CMD dropped");
        Serial.printf("[RX] dropped stale/unknown CMD ctr %u\n", f.ctr);
        return;
      case ab::CmdReceiver::Resend:
        snprintf(line3, sizeof line3, "dup CMD %u re-ACK", f.ctr);
        Serial.printf("[RX] duplicate CMD ctr %u: re-ACK (code %u), NOT applied again\n", f.ctr, res);
        sendAck(f.ctr, res);
        return;
      case ab::CmdReceiver::Reject:
        snprintf(line2, sizeof line2, "CMD %u rejected %u", f.ctr, res);
        Serial.printf("[RX] CMD ctr %u rejected (code %u)\n", f.ctr, res);
        sendAck(f.ctr, res);
        return;
      case ab::CmdReceiver::Apply:
        snprintf(line2, sizeof line2, "CMD %u %s=%d", f.ctr, c.id == ab::CMD_RUNSTATE ? "RUN" : "TMP", c.value);
        snprintf(line3, sizeof line3, "applied, ACK sent");
        Serial.printf("[RX] CMD ctr %u %s=%d accepted\n", f.ctr, c.id == ab::CMD_RUNSTATE ? "RunState" : "TempDesired", c.value);
        sendAck(f.ctr, res);
        if (c.id == ab::CMD_RUNSTATE) {
          if (c.value == 1 && heater.runState == 0) setRun(1, now);
          else if (c.value == 0 && heater.runState != 0 && heater.runState != 7 && heater.runState != 8) setRun(7, now);
        } else if (c.id == ab::CMD_TEMPDESIRED) {
          heater.des10 = c.value;
          sendStatus(false, false);                    // the heater's echo, as the page would see it
        }
        return;
    }
    return;
  }

  ab::ReplayGuard& g = cmdRx.guard();                   // same counter stream as the commands
  if (g.check(f.ctr) != ab::ReplayGuard::New) { replayDrops++; return; }
  g.accept(f.ctr);
  if ((f.ctr & 15) == 0) prefs.putUShort("peerlast", f.ctr);
  switch (f.type) {
    case ab::T_ACK_EVT: {
      uint16_t c;
      if (ab::unpackU16(f.payload, f.len, c) && eventRetry.onAck(c)) Serial.printf("[RX] event acknowledged (ctr %u)\n", c);
      break;
    }
    case ab::T_STATE_REQ: {
      uint8_t m;
      if (!ab::unpackU8(f.payload, f.len, m)) break;
      Serial.printf("[RX] state request (mask %u)\n", m);
      if (m & 1) sendConfig();
      if (m & 2) sendStatus(false, true);
      break;
    }
    default: break;
  }
}

static void roleSerial(char) {}

static void roleLoop() {
  uint32_t now = millis();
  heaterTick(now);
  switch (eventRetry.poll(now)) {
    case ab::EventRetry::Resend: {
      uint16_t c = sendStatus(true, false);             // fresh snapshot, new counter
      eventRetry.markResent(c, now, (uint32_t)random(500));
      Serial.printf("[RX] no ACK_EVT yet: retry STATUS ctr %u\n", c);
      break;
    }
    case ab::EventRetry::GaveUp:
      Serial.println("[RX] event not acknowledged: gave up (next heartbeat carries the state)");
      break;
    default: break;
  }
  if ((int32_t)(now - lastStatusMs) >= (int32_t)STATUS_HEARTBEAT_MS) {   // signed: lastStatusMs may be a few ms newer than 'now'
    heater.cur10 = (int16_t)constrain(heater.cur10 + (int16_t)random(-1, 2), 150, 220);
    sendStatus(false, true);
    Serial.println("[RX] heartbeat STATUS");
  }
}

static void buttonAction() {}

static void statusLine(char* out, size_t n) {
  snprintf(out, n, "Ht st%u e%u %.1f>%.1f", heater.runState, heater.errorState, heater.cur10 / 10.0, heater.des10 / 10.0);
}
#endif

// ======================================================================
// receive / UI / main loop
// ======================================================================
static void handleRx() {
  uint8_t buf[ab::AB_MAX_FRAME + 8];
  size_t n = radio.getPacketLength();
  if (n > sizeof buf) n = sizeof buf;
  int st = radio.readData(buf, n);
  float rssi = radio.getRSSI(), snr = radio.getSNR();
  radio.startReceive();
  if (st != RADIOLIB_ERR_NONE) return;                  // includes CRC mismatches
  if (dropPct && (uint8_t)random(100) < dropPct) { simDrops++; Serial.println("# [sim] dropped an incoming frame"); return; }
  ab::Frame f;
  ab::Decode d = ab::decode(buf, n, AB_KEY, sizeof AB_KEY, f);
  if (d != ab::Decode::Ok) {
    badFrames++;
    snprintf(line3, sizeof line3, "REJECTED: %s", decodeName(d));
    Serial.printf("[%s] rejected frame (%s, %u bytes)\n", ROLE_NAME, decodeName(d), (unsigned)n);
    return;
  }
  if (!ab::addressedTo(f, MY_ID, PEER_ID)) { badFrames++; Serial.printf("[%s] frame not addressed to me\n", ROLE_NAME); return; }
  lastRxMs = millis();
  anyRx = true;
  onFrame(f, rssi, snr);
}

AB_UNUSED static void drawOled() {
  char l[28];
  oled.clearBuffer();
  oled.setFont(u8g2_font_6x10_tf);
  char ago[10];
  if (anyRx) snprintf(ago, sizeof ago, "%lus", (unsigned long)((millis() - lastRxMs) / 1000)); else snprintf(ago, sizeof ago, "--");
  snprintf(l, sizeof l, "%s SF%d c%u rx %s", ROLE_NAME, liveRadio.sf, txCtr.value(), ago);
  oled.drawStr(0, 10, l);
  oled.drawStr(0, 22, line2);
  oled.drawStr(0, 34, line3);
  statusLine(l, sizeof l);
  oled.drawStr(0, 46, l);
  snprintf(l, sizeof l, "bad%lu rep%lu sim%lu", (unsigned long)badFrames, (unsigned long)replayDrops, (unsigned long)simDrops);
  oled.drawStr(0, 58, l);
  oled.sendBuffer();
}

static void showMsg(const char* msg) {
  oled.clearBuffer();
  oled.setFont(u8g2_font_6x10_tf);
  oled.drawStr(0, 10, msg);
  oled.sendBuffer();
}

AB_UNUSED static void pollButton() {
  static bool prev = true;
  static uint32_t t = 0;
  bool now = digitalRead(PIN_BUTTON);
  if (now != prev && millis() - t > 40) {
    t = millis(); prev = now;
    if (!now) {
      lastButtonMs = millis();
      if (!oledOn) { oledOn = true; oled.setPowerSave(0); }
      else buttonAction();
      drawOled();
    }
  }
}

static void handleSerial() {
  while (Serial.available()) {
    char ch = (char)Serial.read();
    if (ch == 'd') {
      dropPct = dropPct ? 0 : 30;
      Serial.printf("# simulated incoming loss: %u%%\n", dropPct);
    } else {
      roleSerial(ch);
    }
  }
}

void setup() {
  Serial.begin(115200);
#ifdef AB_UI
  { uint32_t t0 = millis(); while (!Serial && millis() - t0 < 300) delay(10); }   // no 1 s boot delay: every wake costs battery
#else
  delay(1000);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
#endif
#if defined(ROLE_TX) && defined(AB_UI)
  {
    pinMode(PIN_BTN_ENTER, INPUT_PULLUP); delay(2);
    ab::BootDecision bd = ab::bootDecide(bootState, bootReasonNow(), digitalRead(PIN_BTN_ENTER) == LOW);
    setupMode = bd != ab::BootDecision::Normal;
    setupDefaults = bd == ab::BootDecision::SetupBootLoop;
    if (setupMode) Serial.printf("# SETUP MODE: %s\n", ab::bootDecisionText(bd));
  }
#endif
  Wire.begin(PIN_OLED_SDA, PIN_OLED_SCL);
  oled.setBusClock(400000);
  oled.begin();
  showMsg("Starting radio...");

  loraSPI.begin(PIN_LORA_SCK, PIN_LORA_MISO, PIN_LORA_MOSI, PIN_LORA_CS);
  prefs.begin("abproto", false);
  curRadio = defaultRadio();
#ifdef ROLE_TX
  loadRadio();
#endif
  liveRadio = curRadio;
  int st = radio.begin(liveRadio.freqHz / 1000000.0f, liveRadio.bwHz / 1000.0f, liveRadio.sf, liveRadio.cr, LORA_SYNC_WORD, liveRadio.powerDbm, LORA_PREAMBLE);
  if (st != RADIOLIB_ERR_NONE) {
    char m[28];
    snprintf(m, sizeof m, "Radio init fail: %d", st);
    showMsg(m);
    Serial.printf("# %s (check wiring/pins.h and that the module is powered)\n", m);
    while (true) delay(1000);
  }
  radio.setCRC(true);
  radio.setPacketReceivedAction(onRadioEvent);
  radio.setPacketSentAction(onRadioEvent);
  radio.startReceive();

#ifdef AB_UI
  fromRtc = uiRestoreFromRtc();                         // after a deep sleep the counters come from RTC memory (no flash write per wake)
  if (!fromRtc) { txCtr.restore(prefs.getUShort("txctr", 0)); prefs.putUShort("txctr", txCtr.value()); }
#else
  txCtr.restore(prefs.getUShort("txctr", 0));
  prefs.putUShort("txctr", txCtr.value());
#endif
  bool havePeer = prefs.isKey("peerlast");
#ifdef ROLE_TX
#ifdef AB_UI
  if (fromRtc) peerGuard.restore(rtcState.peerLast);
  else
#endif
  if (havePeer) peerGuard.restore(prefs.getUShort("peerlast", 0));
  uint32_t t11 = (uint32_t)(radio.getTimeOnAir(ab::AB_HDR_LEN + 3 + ab::AB_MAC_LEN) / 1000);   // CMD and ACK are both 11 bytes
  cmdSender.setAckTimeoutMs(4 * t11 + 240);             // 2 x (CMD + ACK airtime) + 200 ms + receiver delay
  cmdSender.setMaxTries(CMD_MAX_TRIES);
  cmdSender.setTempMinIntervalMs(TEMP_MIN_INTERVAL_MS);
  radioTimeouts();                                       // also sets the radio-change timing from the airtime
  Serial.printf("# ACK timeout %lu ms\n", (unsigned long)(4 * t11 + 240));
#ifdef AB_WEB
  web::begin();
#endif
#else
  if (havePeer) cmdRx.guard().restore(prefs.getUShort("peerlast", 0));
  limits.valid = true; limits.thermostat = true;
  limits.thermMin10 = 30; limits.thermMax10 = 345;
  limits.tempMin10 = 80; limits.tempMax10 = 350;
  limits.thermStep = 1;
  cfg.thermostat = 1; cfg.tempMode = 0; cfg.thermMin10 = 30; cfg.thermMax10 = 345; cfg.thermStep = 1;
  cfg.tempMin = 8; cfg.tempMax = 35; cfg.lowVolt10 = 115; strcpy(cfg.sysVer, "DEMO");
  lastStatusMs = millis();
#endif
  Serial.printf("# role=%s sf=%d bw=%lu freq=%lu Hz power=%d dBm counter starts at %u\n", ROLE_NAME, liveRadio.sf, (unsigned long)liveRadio.bwHz, (unsigned long)liveRadio.freqHz, liveRadio.powerDbm, txCtr.value());
#ifdef ROLE_TX
  Serial.println("# keys: s start | x stop | + / - temp | r state request | p replay | f forged | d sim loss"
#ifdef AB_WEB
                 " | w AP on/off"
#endif
#ifdef AB_UI
                 " | q sleep now"
#endif
  );
#else
  Serial.println("# keys: d sim loss (RX acts as a fake heater)");
#endif
  lastButtonMs = millis();
#ifdef AB_UI
  uiBegin();
#else
  drawOled();
#endif
}

void loop() {
  if (radioEvent) {
    radioEvent = false;
    if (transmitting) { radio.finishTransmit(); oled.initDisplay(); oled.setPowerSave(0); transmitting = false; radio.startReceive(); }
    else handleRx();
  }
  pumpTx();
  roleLoop();
#if defined(ROLE_TX) && defined(AB_WEB)
  radioCfgPump(millis());
#endif
  handleSerial();
#ifdef AB_UI
#ifdef ROLE_TX
  ab::bootTick(bootState, millis());
#endif
  uiLoop(millis());
#else
  pollButton();
  if (oledOn && millis() - lastButtonMs > OLED_SLEEP_MS) { oled.setPowerSave(1); oledOn = false; }
  if (oledOn && millis() - lastDrawMs >= 500) { lastDrawMs = millis(); drawOled(); }
#endif
}