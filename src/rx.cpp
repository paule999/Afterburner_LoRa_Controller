// Afterburner LoRa Controller - receiver (RX) node firmware (PlatformIO env: RX).
//
// ESP32-S3 + SX1276 LoRa radio + SSD1306 OLED. Sits with the heater and reaches
// the Afterburner either over its WiFi (websocket) or over a serial cable to its
// debug UART - the method is a receiver setting ("abLink", changed on the setup
// page). Every JSON frame goes into the state table, which sends the resulting
// snapshots/events/config to the sender node over LoRa (authenticated; see
// lib/ab_proto). Commands arriving over LoRa are validated, forwarded to the
// Afterburner, and the heater's echo is watched (CMD_FAIL if it never answers).
// See README.md for wiring, configuration and build/flash instructions.
//
// Serial keys: v = print every Afterburner frame | x = dump raw serial-link bytes |
//              s = force a fresh snapshot | c = request the config block |
//              z = forget the sender's frame counter | D = clear saved radio settings |
//              R = clean restart (closes the Afterburner link first)
// The button just wakes the OLED (holding it at power-up enters setup mode).

#include <Arduino.h>
#include <WiFi.h>
#include <WebSocketsClient.h>
#include <WebServer.h>
#include <DNSServer.h>
#include <esp_system.h>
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
#if !defined(AB_WIFI_SSID) || !defined(AB_WIFI_PASS)
#error "Add AB_WIFI_SSID and AB_WIFI_PASS (the Afterburner's WiFi) to include/secrets.h - see include/secrets.example.h"
#endif
// Setup mode access point (what you join on a phone to change the receiver's settings). Falls back to the sender's access point password.
#ifndef RX_AP_SSID
#define RX_AP_SSID "AB-Receiver"
#endif
#if !defined(RX_AP_PASS) && defined(TX_AP_PASS)
#define RX_AP_PASS TX_AP_PASS
#endif
#ifndef RX_AP_PASS
#error "Add RX_AP_PASS (at least 8 characters) to include/secrets.h - see include/secrets.example.h"
#endif
#include "ab_frame.h"
#include "ab_session.h"
#include "ab_state.h"
#include "ab_serial.h"
#include "ab_sync.h"
#include "ab_radiocfg.h"
#include "ab_rxsettings.h"
#include "ab_bootguard.h"
#include "rx_setup_page.h"
#include <esp_random.h>

static const uint8_t MY_ID = ab::NODE_RX, PEER_ID = ab::NODE_TX;

// Milliseconds since t, never negative: a timestamp taken later in the same loop pass (e.g. inside a websocket
// callback) can be a few ms newer than the loop's cached "now", which would otherwise wrap to ~4 billion.
static uint32_t since(uint32_t now, uint32_t t) {
  int32_t d = (int32_t)(now - t);
  return d < 0 ? 0 : (uint32_t)d;
}

static SPIClass loraSPI(FSPI);
static SX1276 radio = new Module(PIN_LORA_CS, PIN_LORA_DIO0, PIN_LORA_RST, RADIOLIB_NC, loraSPI);
static U8G2_SSD1306_128X64_NONAME_F_HW_I2C oled(U8G2_R0, U8X8_PIN_NONE);
static Preferences prefs;
static WebSocketsClient ws;
static HardwareSerial& abSer = Serial1;                  // UART to the Afterburner (serial link method); Serial stays the USB console

// ---------- state ----------
static volatile bool radioEvent = false;
static bool transmitting = false;
static uint32_t txStartMs = 0, txTimeoutMs = 0;      // recovery if the 'transmit done' interrupt never comes
static uint32_t badFrames = 0, replayDrops = 0;
static ab::TxCounter txCtr;
static ab::SyncServer syncSrv;
static ab::CmdReceiver cmdRx;
static ab::EventRetry statusRetry, failRetry;
static uint16_t failCmdCtr = 0;
static ab::StateTable table;
// Radio settings: `curRadio` is what is saved and used at boot; `liveRadio` is what the radio is on right now (differs only
// during a trial). Changes arrive from the sender as a confirm-or-revert proposal (ab_radiocfg.h).
static ab::RadioParams curRadio, liveRadio;
static ab::RadioCfgRx radioCfg;
static ab::RadioCfgRx::Act radioAct = ab::RadioCfgRx::ActNone;

// Receiver settings, changed in setup mode and kept in flash as text, one key each (same names as the setup page).
static ab::RxSettings rxs;
// Setup mode: entered by holding the button while the receiver starts, or after a boot loop (which also restores the defaults).
RTC_NOINIT_ATTR static ab::BootState bootState;
static bool setupMode = false, setupDefaults = false;
static uint32_t setupIdleSince = 0;
static ab::BootReason bootReasonNow() {
  switch (esp_reset_reason()) {
    case ESP_RST_DEEPSLEEP: return ab::BootReason::DeepSleepWake;
    case ESP_RST_SW: return ab::BootReason::Software;
    case ESP_RST_PANIC: case ESP_RST_INT_WDT: case ESP_RST_TASK_WDT: case ESP_RST_WDT: case ESP_RST_BROWNOUT: return ab::BootReason::Crash;
    default: return ab::BootReason::PowerOrReset;
  }
}
static uint32_t holdoffMs() { return (uint32_t)rxs.holdoffS * 1000UL; }
static char line2[24] = "-", line3[24] = "-";

static bool wsStarted = false, wsUp = false, verbose = false;
static uint32_t wsUpAtMs = 0, nextRefreshMs = 0, abFrames = 0, abBadFrames = 0, wsDrops = 0, lastDownLogMs = 0, lastAbFrameMs = 0;
static uint32_t lastRefreshSentMs = 0, abFrags = 0;
static uint32_t lastThermStepLogMs = 0;                   // rate limit for the ThermStep guess note
static uint32_t lastConfigProgressMs = 0;                 // last time a config value arrived (restarts the quick tries)
static char fragBuf[4096];
static size_t fragLen = 0;
static bool fragOk = false;
static uint8_t refreshTries = 0;
// Reconnect hold-off. The Afterburner frees a websocket slot only after ~30 s of silence, so a quick retry after
// a reboot or crash of this node is refused and (in the field) kept the slot busy. The library's own retry interval
// (AB_WS_HOLDOFF_MS) therefore applies to every attempt except the "free" ones below, which are made immediately:
// the first attempt after WiFi comes up (also after a WiFi loss: the Afterburner has restarted or was out of range) and
// the first retry after a connection that had been up for AB_WS_STABLE_MS (the socket was closed cleanly).
static bool armImmediate = false;                        // next ws.loop() may attempt at once
static bool attemptPending = false;                      // that loop is running: restore the hold-off afterwards
static bool wifiWasOk = false;
static bool attemptLogDue = false;
static uint32_t holdUntilMs = 0, wsAttempts = 0, attemptAtMs = 0;
static uint32_t cmdsApplied = 0, cmdsRejected = 0;

// Serial link to the Afterburner (rxs.abLink == AB_LINK_SERIAL). "Up" means valid JSON arrived within AB_SERIAL_SILENCE_MS.
static ab::JsonFrameScanner serScan(AB_SERIAL_GAP_MS, AB_SERIAL_LINE_MODE != 0);
static bool serStarted = false, serUp = false, rawDump = false;
static uint32_t serBytes = 0, serUpAtMs = 0, serNextRefreshMs = 0, serLastLogMs = 0;
static bool useSerial() { return rxs.abLink == ab::AB_LINK_SERIAL; }

// The Afterburner only sends what changes, so a value can go missing for good. Keep asking for a full dump while
// something the sender needs is missing: three quick tries (10 s apart), then one a minute - a heater that never
// sends a key (e.g. ThermMin/ThermMax on some firmware) must not turn into a burst of Refresh frames for ever.
static bool configStillMissing(uint32_t now) {
  if (!table.haveConfig() && (int32_t)(now - lastConfigProgressMs) >= 60000) {   // nothing new for a minute: start over
    lastConfigProgressMs = now;                                                  // (a slow or partial dump must not use up
    refreshTries = 0;                                                            // the quick tries for good)
  }
  if (table.haveConfig() && table.haveA()) return false;
  if ((int32_t)(now - nextRefreshMs) < 0) return false;
  if (refreshTries < 255) refreshTries++;
  nextRefreshMs = now + (refreshTries < 3 ? 10000UL : 60000UL);
  if (refreshTries == 3) Serial.printf("[AB] still missing: %s%s%s - asking once a minute from now on\n",
                                       table.haveConfig() ? "" : table.missingConfig(),
                                       (!table.haveConfig() && !table.haveA()) ? " " : "",
                                       table.haveA() ? "" : "RunState/ErrorState/TempCurrent/TempDesired");
  return true;
}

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

// ---------- LoRa outgoing queue ----------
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
static uint16_t nextCtr() {
  uint16_t c = txCtr.next();
  if (txCtr.persistDue()) prefs.putUShort("txctr", txCtr.value());
  return c;
}
static uint16_t sendNew(ab::Frame& f) {
  f.src = MY_ID; f.dst = PEER_ID; f.ctr = nextCtr();
  uint8_t b[ab::AB_MAX_FRAME];
  size_t n = ab::encode(f, AB_KEY, sizeof AB_KEY, b, sizeof b);
  if (n) enqueueRaw(b, n);
  return f.ctr;
}

static void IRAM_ATTR onRadioEvent() { radioEvent = true; }

// ---------- radio settings: defaults, flash, apply ----------
static ab::RadioParams defaultRadio() {
  ab::RadioParams p;
  p.freqHz = (uint32_t)(LORA_FREQ_MHZ * 1000.0f + 0.5f) * 1000UL;
  p.bwHz = (uint32_t)(LORA_BW_KHZ * 1000.0f + 0.5f);
  p.sf = LORA_SF; p.cr = LORA_CR; p.powerDbm = LORA_POWER_DBM;
  return p;
}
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
static void rxDefaultsInit() { ab::rxDefaults(rxs, AB_WS_HOST, AB_WS_PORT, AB_WS_PATH, (uint16_t)(AB_WS_HOLDOFF_MS / 1000), (uint16_t)(OLED_SLEEP_MS / 1000),
                                                                  (uint8_t)(AB_LINK_DEFAULT ? ab::AB_LINK_SERIAL : ab::AB_LINK_WIFI), (uint32_t)AB_SERIAL_BAUD); }
static void loadRxSettings() {
  rxDefaultsInit();
  for (size_t i = 0; i < ab::kRxKeyCount; i++) {
    const char* k = ab::rxKey(i);
    if (!prefs.isKey(k)) continue;
    String v = prefs.getString(k, "");
    ab::RxSettings t = rxs;
    if (ab::rxSet(t, k, v.c_str()) == ab::RxSetResult::Ok) rxs = t;                 // an invalid stored value is ignored: the default stays
    else Serial.printf("# saved receiver setting %s is not valid: using the default\n", k);
  }
}
static void saveRxSetting(size_t i) { char t[48]; if (ab::rxValueText(rxs, i, t, sizeof t)) prefs.putString(ab::rxKey(i), t); }
static void saveRxAll() { for (size_t i = 0; i < ab::kRxKeyCount; i++) saveRxSetting(i); }
static void clearRxSettings() { for (size_t i = 0; i < ab::kRxKeyCount; i++) prefs.remove(ab::rxKey(i)); }
static void clearRadio() { prefs.remove("rfF"); prefs.remove("rfBW"); prefs.remove("rfSF"); prefs.remove("rfCR"); prefs.remove("rfPW"); }
static int applyRadio(const ab::RadioParams& p) {            // frequency, bandwidth, SF, coding rate, power; then listen again
  radio.standby();
  int e1 = radio.setFrequency(p.freqHz / 1000000.0f), e2 = radio.setBandwidth(p.bwHz / 1000.0f), e3 = radio.setSpreadingFactor(p.sf);
  int e4 = radio.setCodingRate(p.cr), e5 = radio.setOutputPower(p.powerDbm);
  radio.startReceive();
  liveRadio = p;
  return e1 ? e1 : e2 ? e2 : e3 ? e3 : e4 ? e4 : e5;
}
static void radioCfgLoop(uint32_t now) {
  if (radioAct == ab::RadioCfgRx::ActNone) radioAct = radioCfg.poll(now);
  if (radioAct == ab::RadioCfgRx::ActNone || transmitting || qCount) return;     // wait until nothing is on its way out (the ACK, a DONE)
  ab::RadioCfgRx::Act a = radioAct; radioAct = ab::RadioCfgRx::ActNone;
  switch (a) {
    case ab::RadioCfgRx::ActSwitchToNew: {
      int st = applyRadio(radioCfg.pending());
      snprintf(line3, sizeof line3, "RADIO TRIAL SF%u", liveRadio.sf);
      Serial.printf("[RX] radio change: switched to SF%u BW%lu %lu Hz %d dBm for the trial (status %d); reverts in %lu s unless the sender commits\n", liveRadio.sf,
                    (unsigned long)liveRadio.bwHz, (unsigned long)liveRadio.freqHz, liveRadio.powerDbm, st, (unsigned long)(ab::kRadioTrialMs / 1000));
      break;
    }
    case ab::RadioCfgRx::ActRevertToOld: {
      int st = applyRadio(curRadio);
      snprintf(line3, sizeof line3, "radio reverted");
      Serial.printf("[RX] radio change: no commit, back to SF%u (status %d)\n", liveRadio.sf, st);
      break;
    }
    case ab::RadioCfgRx::ActSaveNew:
      curRadio = radioCfg.pending(); saveRadio(curRadio);
      snprintf(line3, sizeof line3, "radio saved SF%u", curRadio.sf);
      Serial.printf("[RX] radio change committed and saved: SF%u BW%lu %lu Hz %d dBm\n", curRadio.sf, (unsigned long)curRadio.bwHz, (unsigned long)curRadio.freqHz, curRadio.powerDbm);
      break;
    default: break;
  }
}

static void pumpTx() {
  if (transmitting && (uint32_t)(millis() - txStartMs) > txTimeoutMs) {
    Serial.println("# transmit timed out: back to receive");
    radio.finishTransmit();
    transmitting = false;
    radio.startReceive();
  }
  if (transmitting || qCount == 0) return;
  Out& o = outQ[qHead];
  int st = radio.startTransmit(o.buf, o.len);
  if (st == RADIOLIB_ERR_NONE) {
    transmitting = true;
    uint32_t airUs = (uint32_t)radio.getTimeOnAir(o.len);
    txStartMs = millis();
    txTimeoutMs = 2 * (airUs / 1000) + 1000;            // follows the radio settings
    addAirtime(airUs);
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

// ---------- frames we send ----------
static void sendAck(uint16_t ctr, uint8_t code) {
  ab::Frame f; f.type = ab::T_ACK;
  ab::Ack a; a.ctr = ctr; a.code = code;
  f.len = (uint8_t)ab::packAck(a, f.payload);
  sendNew(f);
}

static uint16_t sendStatus(bool needAck) {
  ab::Status s;
  table.fillStatus(s, needAck);
  ab::Frame f; f.type = ab::T_STATUS;
  f.len = (uint8_t)ab::packStatus(s, f.payload);
  uint16_t c = sendNew(f);
  Serial.printf("[RX] -> LoRa %s ctr %u: run %u err %u cur %.1f des %.1f ab=%d low=%d fuel=%u%s\n", needAck ? "EVENT" : "STATUS", c,
                s.runState, s.errorState, s.tempCurrent10 / 10.0, s.tempDesired10 / 10.0, s.abUp, s.lowBatt, s.fuelAlarm,
                s.hasExt ? " +ext" : "");
  return c;
}

static void sendNoData() {
  ab::Frame f; f.type = ab::T_LINK;
  uint8_t fl = (table.abUp() ? ab::LINK_AB_UP : 0) | (table.wifiUp() ? ab::LINK_AB_WIFI : 0);
  f.len = (uint8_t)ab::packU8(fl, f.payload);
  uint16_t c = sendNew(f);
  Serial.printf("[RX] -> LoRa LINK ctr %u: no heater data yet, ab=%d wifi=%d\n", c, table.abUp(), table.wifiUp());
}

static void sendConfig() {
  ab::Config c;
  table.fillConfig(c);
  ab::Frame f; f.type = ab::T_CONFIG;
  f.len = (uint8_t)ab::packConfig(c, f.payload);
  uint16_t ctr = sendNew(f);
  Serial.printf("[RX] -> LoRa CONFIG ctr %u: thermostat %u step %u therm %.1f..%.1f ver %s\n", ctr, c.thermostat, c.thermStep,
                c.thermMin10 / 10.0, c.thermMax10 / 10.0, c.sysVer);
}

static uint16_t sendCmdFail(uint16_t cmdCtr) {
  ab::Frame f; f.type = ab::T_CMD_FAIL;
  ab::Ack a; a.ctr = cmdCtr; a.code = 1;                 // reason 1 = no heater echo
  f.len = (uint8_t)ab::packAck(a, f.payload);
  return sendNew(f);
}

// ---------- Afterburner side ----------
// One place that knows how to talk to the heater: a websocket text frame, or a line on the serial cable.
static bool abSend(const char* json) {
  if (useSerial()) {
    if (!serStarted) return false;
    char line[64];
    int n = snprintf(line, sizeof line, "%s%s", json, AB_SERIAL_EOL);          // one write: the command and its line end stay together
    if (n <= 0 || (size_t)n >= sizeof line) return false;
    return abSer.write((const uint8_t*)line, (size_t)n) == (size_t)n;
  }
  return ws.sendTXT(json);
}
static void abRequestRefresh() { abSend("{\"Refresh\":1}"); }

static void sendToAfterburner(const ab::Cmd& c) {
  char buf[48];
  if (c.id == ab::CMD_RUNSTATE) snprintf(buf, sizeof buf, "{\"%s\":%d}", AB_KEY_RUNSTATE, (int)c.value);
  else snprintf(buf, sizeof buf, "{\"TempDesired\":%d.%d}", c.value / 10, abs(c.value % 10));
  bool ok = abSend(buf);
  Serial.printf("[AB] sent %s%s\n", buf, ok ? "" : "  (SEND FAILED)");
}

static void fragAppend(const uint8_t* p, size_t n) {
  if (fragOk && fragLen + n < sizeof fragBuf) { memcpy(fragBuf + fragLen, p, n); fragLen += n; }
  else fragOk = false;                                   // too long or no start seen: drop this message
}

// Log every change the Afterburner reports, whatever caused it (our command, MQTT, the web page, the heater's own controls).
static void logAbChanges() {
  static int lastRun = -999, lastErr = -999, lastDes = -999;
  if (!table.haveA()) return;
  int run = table.runState(), err = table.errorState(), des = table.tempDesired10();
  if (lastRun == -999) Serial.printf("[AB] state: RunState %d, ErrorState %d, TempDesired %.1f, TempCurrent %.1f\n", run, err, des / 10.0, table.tempCurrent10() / 10.0);
  else {
    if (run != lastRun) Serial.printf("[AB] RunState %d -> %d\n", lastRun, run);
    if (err != lastErr) Serial.printf("[AB] ErrorState %d -> %d\n", lastErr, err);
    if (des != lastDes) Serial.printf("[AB] TempDesired %.1f -> %.1f\n", lastDes / 10.0, des / 10.0);
  }
  lastRun = run; lastErr = err; lastDes = des;
}

static void handleAbText(const char* s, size_t n) {
  abFrames++;
  lastAbFrameMs = millis();
  if (verbose) { Serial.print("[AB] "); Serial.write((const uint8_t*)s, n > 160 ? 160 : n); Serial.println(); }
  if (!table.onFrame(s, n)) abBadFrames++;
  logAbChanges();
  // No ThermStep anywhere in the dump. Rather than leave the sender's step unknown, guess 0.5 C and say so once a minute:
  // any other value would make every + or - press a guess of a different size, and the heater rounds to its own grid anyway.
  if (!table.haveTempLimits() && (uint32_t)(millis() - lastThermStepLogMs) >= 60000) {
    lastThermStepLogMs = millis();
    Serial.printf("[AB] no ThermStep yet (missing: %s): the sender assumes 0.5 C steps until it arrives\n", table.missingConfig());
  }
}

static void onWsEvent(WStype_t type, uint8_t* payload, size_t length) {
  switch (type) {
    case WStype_CONNECTED:
      wsUp = true;
      table.setLink(true);
      wsUpAtMs = millis();
      lastAbFrameMs = wsUpAtMs;
      lastRefreshSentMs = wsUpAtMs;
      nextRefreshMs = wsUpAtMs + 4000;                   // retry the refresh if the dump still doesn't arrive
      refreshTries = 1;
      ws.sendTXT("{\"Refresh\":1}");                      // like the web page: ask for a complete update on every connect
      Serial.println("[AB] websocket connected, full refresh requested");
      break;
    case WStype_DISCONNECTED: {
      bool wasUp = wsUp;
      if (wsUp) {
        wsDrops++;
        Serial.printf("[AB] websocket disconnected (drop #%lu, was up for %lu s, WiFi rssi %d dBm)\n", (unsigned long)wsDrops,
                      (unsigned long)((millis() - wsUpAtMs) / 1000), WiFi.RSSI());
      }
      if (wasUp && (millis() - wsUpAtMs) >= AB_WS_STABLE_MS) armImmediate = true;   // closed cleanly after a stable run: one free retry
      wsUp = false;
      table.setLink(false);
      break;
    }
    case WStype_TEXT:
      handleAbText((const char*)payload, length);
      break;
    case WStype_FRAGMENT_TEXT_START:                     // the library does not reassemble multi-frame messages: do it here
      fragLen = 0;
      fragOk = true;
      abFrags++;
      fragAppend(payload, length);
      break;
    case WStype_FRAGMENT:
      fragAppend(payload, length);
      break;
    case WStype_FRAGMENT_FIN:
      fragAppend(payload, length);
      if (fragOk) handleAbText(fragBuf, fragLen); else abBadFrames++;
      fragLen = 0;
      fragOk = false;
      break;
    default:
      break;
  }
}

static void abWifiLoop(uint32_t now) {
  bool wifiOk = WiFi.status() == WL_CONNECTED;
  table.setWifi(wifiOk);
  if (wifiOk && !wsStarted) {
    ws.begin(rxs.wsHost, rxs.wsPort, rxs.wsPath);
    ws.onEvent(onWsEvent);
    ws.setReconnectInterval(holdoffMs());            // no ping/heartbeat: older Afterburners don't answer pings
    wsStarted = true;
    armImmediate = true;                                  // the very first attempt after a reboot is immediate
    Serial.printf("[AB] WiFi up (%s), websocket starting\n", WiFi.localIP().toString().c_str());
  }
  if (wifiOk && !wifiWasOk && wsStarted) armImmediate = true;     // WiFi came back: the Afterburner restarted, its old sockets are gone
  wifiWasOk = wifiOk;
  if (wsStarted && wifiOk && !wsUp && armImmediate) {
    armImmediate = false;
    attemptPending = true;
    ws.setReconnectInterval(0);                           // lets exactly this ws.loop() attempt at once
  }
  if (wsStarted) ws.loop();
  now = millis();                                        // callbacks inside ws.loop() may have stamped newer times
  if (attemptPending) {
    attemptPending = false;
    ws.setReconnectInterval(holdoffMs());            // any retry after this one waits out the hold-off
  }
  if (wsStarted && wifiOk && !wsUp) {
    if (!armImmediate && !attemptLogDue && (int32_t)(now - holdUntilMs) >= 0) {   // an attempt was just made inside ws.loop()
      attemptLogDue = true;                               // the websocket handshake finishes a few hundred ms later: judge it after 2 s
      attemptAtMs = now;
      holdUntilMs = now + holdoffMs();
    }
    if (attemptLogDue && since(now, attemptAtMs) >= 2000) {
      attemptLogDue = false;
      wsAttempts++;
      Serial.printf("[AB] websocket not connected (attempt #%lu): next attempt in %lu s\n", (unsigned long)wsAttempts,
                    (unsigned long)rxs.holdoffS);
    }
  } else {
    holdUntilMs = 0;
    attemptLogDue = false;
  }
  if (wsUp && !ws.isConnected()) {                       // the library already knows it is closed
    wsUp = false;
    wsDrops++;
    table.setLink(false);
    Serial.printf("[AB] websocket closed (drop #%lu)\n", (unsigned long)wsDrops);
  }
  if (wsUp && AB_RESYNC_MS && since(now, lastRefreshSentMs) >= AB_RESYNC_MS) {
    lastRefreshSentMs = now;                             // the Afterburner only sends changes: repair any frame lost on a weak link
    ws.sendTXT("{\"Refresh\":1}");
    Serial.printf("[AB] resync: WiFi %d dBm, %lu frames (%lu bad, %lu fragmented), %lu drops, last frame %lu s ago\n", WiFi.RSSI(),
                  (unsigned long)abFrames, (unsigned long)abBadFrames, (unsigned long)abFrags, (unsigned long)wsDrops,
                  (unsigned long)(since(now, lastAbFrameMs) / 1000));
  }
  if (wsUp && since(now, lastAbFrameMs) >= AB_SILENCE_RECONNECT_MS) {
    Serial.printf("[AB] no data for %lu s even after resyncs: forcing a reconnect\n", (unsigned long)(since(now, lastAbFrameMs) / 1000));
    lastAbFrameMs = now;
    ws.disconnect();                                     // the library then reconnects by itself (this fires the disconnect event)
    if (wsUp) { wsUp = false; wsDrops++; table.setLink(false); }
  }
  if (!wifiOk && wsUp) {
    wsUp = false;
    table.setLink(false);
    wsDrops++;
    Serial.printf("[AB] WiFi lost (drop #%lu, was up for %lu s)\n", (unsigned long)wsDrops, (unsigned long)(since(now, wsUpAtMs) / 1000));
  }
  if (!wsUp && since(now, lastDownLogMs) >= 10000) {
    lastDownLogMs = now;
    Serial.printf("[AB] link down: WiFi %s, websocket %s\n", wifiOk ? "up" : "DOWN", wsStarted ? "reconnecting" : "not started yet");
  }
  if (wsUp && configStillMissing(now)) {
    ws.sendTXT("{\"Refresh\":1}");
    Serial.println("[AB] asked for a refresh");
  }
}

// ---------- Afterburner side, serial link ----------
static void serialLinkDown(uint32_t now, const char* why) {
  if (serUp) {
    wsDrops++;
    Serial.printf("[AB] serial link down (%s, drop #%lu, was up for %lu s)\n", why, (unsigned long)wsDrops, (unsigned long)(since(now, serUpAtMs) / 1000));
  }
  serUp = false;
  table.setLink(false);
  table.setWifi(false);
}

static void abSerialLoop(uint32_t now) {
  if (!serStarted) {
    abSer.setRxBufferSize(2048);                                  // must come before begin()
    abSer.begin(rxs.serBaud, SERIAL_8N1, PIN_AB_RX, PIN_AB_TX);
    serStarted = true;
    lastAbFrameMs = now;
    serNextRefreshMs = now + 500;                                 // first full-update request right away
    Serial.printf("[AB] serial link starting: %lu baud 8N1, RX GPIO%d TX GPIO%d\n", (unsigned long)rxs.serBaud, PIN_AB_RX, PIN_AB_TX);
  }
  uint16_t budget = 1024;                                         // bytes per pass: keeps the LoRa side responsive even on a chatty port
  while (budget-- && abSer.available()) {
    uint8_t c = (uint8_t)abSer.read();
    serBytes++;
    if (rawDump) Serial.write(c);
    if (serScan.feed(c, millis())) {
      if (!serUp) {                                               // first valid JSON after silence: link is up (set before the table sees the frame)
        serUp = true;
        serUpAtMs = millis();
        table.setLink(true);
        table.setWifi(true);                                      // the sender's page shows this as the Afterburner link; there is no WiFi hop in serial mode
        refreshTries = 1;
        nextRefreshMs = serUpAtMs + 4000;
        Serial.println("[AB] serial link up, full refresh requested");
        abRequestRefresh();
        lastRefreshSentMs = serUpAtMs;
      }
      handleAbText(serScan.frame(), serScan.frameLen());
    }
  }
  now = millis();
  if ((int32_t)(now - serNextRefreshMs) >= 0) {                   // the Afterburner only sends changes: ask for everything now and then.
    serNextRefreshMs = now + AB_SERIAL_REFRESH_MS;                // This is also how a heater that was powered up later is noticed.
    lastRefreshSentMs = now;
    abRequestRefresh();
    if (serUp) Serial.printf("[AB] resync: %lu bytes, %lu frames (%lu bad, %lu framing resyncs), %lu drops, last frame %lu s ago\n", (unsigned long)serBytes,
                             (unsigned long)abFrames, (unsigned long)abBadFrames, (unsigned long)serScan.resyncs(), (unsigned long)wsDrops,
                             (unsigned long)(since(now, lastAbFrameMs) / 1000));
  }
  if (serUp && since(now, lastAbFrameMs) >= AB_SERIAL_SILENCE_MS) serialLinkDown(now, "no JSON received");
  if (!serUp && since(now, serLastLogMs) >= 10000) {
    serLastLogMs = now;
    Serial.printf("[AB] link down: serial %lu baud, %lu bytes received, %lu frames, %lu framing resyncs%s\n", (unsigned long)rxs.serBaud, (unsigned long)serBytes,
                  (unsigned long)serScan.frames(), (unsigned long)serScan.resyncs(),
                  serBytes == 0 ? " - nothing on the wire: check wiring, common ground, RX/TX not swapped, heater powered" :
                  serScan.frames() == 0 ? " - bytes but no JSON: check baud rate, or press x to see the raw bytes" : "");
  }
  if (serUp && configStillMissing(now)) {
    abRequestRefresh();
    Serial.println("[AB] asked for a refresh");
  }
}

static void abLoop(uint32_t now) { if (useSerial()) abSerialLoop(now); else abWifiLoop(now); }

// ---------- LoRa side ----------
// A frame with a valid MAC but a far-off counter: the sender has drifted. Invite it to resync (rate-limited).
static void inviteResync(uint32_t now) {
  if (!syncSrv.helloDue(now)) return;
  ab::Frame h; h.type = ab::T_SYNC_HELLO; h.len = 0;
  sendNew(h);
  Serial.println("[RX] sender's counter is out of step: invited it to resync");
}

static void onFrame(const ab::Frame& f) {
  uint32_t now = millis();
  // Resync frames bypass the replay counters (they repair them); one-time nonces protect them instead.
  if (f.type == ab::T_SYNC_REQ) {
    uint32_t nT; ab::SyncChal c;
    ab::ReplayGuard& g0 = cmdRx.guard();
    if (ab::unpackSyncReq(f.payload, f.len, nT) && syncSrv.onReq(now, nT, esp_random(), g0.primed() ? g0.last() : 0, c)) {
      ab::Frame r; r.type = ab::T_SYNC_CHAL; r.len = (uint8_t)ab::packSyncChal(c, r.payload);
      sendNew(r);
      Serial.println("[RX] resync request from the sender: challenge sent");
    }
    return;
  }
  if (f.type == ab::T_SYNC_ACK) {
    ab::SyncAck a; uint16_t base = 0;
    if (!ab::unpackSyncAck(f.payload, f.len, a)) return;
    ab::ReplayGuard& g0 = cmdRx.guard();
    ab::SyncServer::AckResult res = syncSrv.onAck(now, a, g0.primed(), g0.last(), &base);
    if (res == ab::SyncServer::Accepted) {
      g0.restore(base);
      prefs.putUShort("peerlast", base);
      snprintf(line3, sizeof line3, "resync -> %u", base);
      Serial.printf("[RX] resync accepted: sender counter baseline now %u\n", base);
    }
    if (res != ab::SyncServer::Reject) {
      ab::Frame r; r.type = ab::T_SYNC_DONE; r.len = (uint8_t)ab::packSyncDone(a.nonceR, r.payload);
      sendNew(r);
    } else {
      Serial.println("[RX] resync ACK refused (unknown/expired nonce or not forward)");
    }
    return;
  }
  if (f.type == ab::T_CMD) {
    uint8_t res = 0;
    ab::Cmd c;
    ab::CmdReceiver::Outcome o = cmdRx.onCmd(f, table.limits(), res, c);
    // Saved on EVERY new command, before it is forwarded, so a recorded one stays dead after a power cut.
    // guard().last(), not f.ctr: a late command must not move the stored counter backwards.
    if (o == ab::CmdReceiver::Apply || o == ab::CmdReceiver::Reject) prefs.putUShort("peerlast", cmdRx.guard().last());
    switch (o) {
      case ab::CmdReceiver::Drop:
        replayDrops++;
        snprintf(line3, sizeof line3, "stale CMD dropped");
        Serial.printf("[RX] dropped stale/unknown CMD ctr %u\n", f.ctr);
        if (cmdRx.guard().check(f.ctr) == ab::ReplayGuard::Stale) inviteResync(now);
        return;
      case ab::CmdReceiver::Resend:
        snprintf(line3, sizeof line3, "dup CMD %u re-ACK", f.ctr);
        Serial.printf("[RX] duplicate CMD ctr %u: re-ACK (code %u), NOT applied again\n", f.ctr, res);
        sendAck(f.ctr, res);
        return;
      case ab::CmdReceiver::Reject:
        cmdsRejected++;
        snprintf(line2, sizeof line2, "CMD %u rejected %u", f.ctr, res);
        if (useSerial()) Serial.printf("[RX] CMD ctr %u rejected (code %u): serial link %s, config %s\n", f.ctr, res, serUp ? "up" : "DOWN", table.haveConfig() ? "known" : "NOT known");
        else Serial.printf("[RX] CMD ctr %u rejected (code %u): WiFi %s, websocket %s, config %s\n", f.ctr, res,
                           WiFi.status() == WL_CONNECTED ? "up" : "DOWN", wsUp ? "up" : "DOWN", table.haveConfig() ? "known" : "NOT known");
        sendAck(f.ctr, res);
        return;
      case ab::CmdReceiver::Apply:
        cmdsApplied++;
        snprintf(line2, sizeof line2, "CMD %u %s=%d", f.ctr, c.id == ab::CMD_RUNSTATE ? "RUN" : "TMP", c.value);
        snprintf(line3, sizeof line3, "sent, waiting echo");
        Serial.printf("[RX] CMD ctr %u %s=%d accepted, forwarding\n", f.ctr, c.id == ab::CMD_RUNSTATE ? "RunState" : "TempDesired", c.value);
        sendAck(f.ctr, res);
        sendToAfterburner(c);
        table.expectEcho(now, f.ctr, c.id, c.value);
        return;
    }
    return;
  }

  ab::ReplayGuard& g = cmdRx.guard();                     // same counter stream as the commands
  ab::ReplayGuard::Verdict verdict = g.check(f.ctr);
  if (verdict != ab::ReplayGuard::New) {
    replayDrops++;
    if (verdict == ab::ReplayGuard::Stale) inviteResync(now);
    static uint32_t lastStaleLogMs = 0;
    if (lastStaleLogMs == 0 || millis() - lastStaleLogMs > 10000) {   // rate-limited: a desynchronised sender repeats every few seconds
      lastStaleLogMs = millis();
      Serial.printf("[RX] dropped duplicate/stale frame type 0x%02X ctr %u (newest accepted %u)\n", f.type, f.ctr, g.last());
    }
    return;
  }
  g.accept(f.ctr);
  if ((f.ctr & 15) == 0) prefs.putUShort("peerlast", f.ctr);
  switch (f.type) {
    case ab::T_ACK_EVT: {
      uint16_t c;
      if (!ab::unpackU16(f.payload, f.len, c)) break;
      bool a = statusRetry.onAck(c), b = failRetry.onAck(c);
      if (a || b) Serial.printf("[RX] event acknowledged (ctr %u)\n", c);
      break;
    }
    case ab::T_STATE_REQ: {
      uint8_t m;
      if (!ab::unpackU8(f.payload, f.len, m)) break;
      Serial.printf("[RX] state request (mask %u)\n", m);
      if (m & 1) {
        table.requestConfig();
        // The sender has no config yet. If the Afterburner has not given us all of it either, asking it again is the
        // only thing that can help (its Refresh reply is the only place the missing keys can come from).
        if (!table.haveConfig()) {
          nextRefreshMs = millis();
          Serial.printf("[RX] config requested but not complete: still missing %s - asking the Afterburner again\n", table.missingConfig());
        }
      }
      if (m & 2) table.requestStatus();
      break;
    }
    case ab::T_RADIO_CFG: {
      ab::RadioProposal pr;
      if (!ab::unpackProposal(f.payload, f.len, pr)) { Serial.println("[RX] radio proposal malformed"); break; }
      uint8_t st = radioCfg.onPropose(pr, ab::radioAllowed(pr.p), now);
      Serial.printf("[RX] radio proposal %u: SF%u BW%lu %lu Hz %d dBm, switch in %u ms -> %s\n", pr.id, pr.p.sf, (unsigned long)pr.p.bwHz, (unsigned long)pr.p.freqHz,
                    pr.p.powerDbm, pr.delayMs, st == ab::RADIO_ACCEPTED ? "accepted" : st == ab::RADIO_BUSY ? "busy" : "REFUSED");
      ab::Frame a; a.type = ab::T_RADIO_ACK; a.len = (uint8_t)ab::packRadioAck(pr.id, st, a.payload);
      sendNew(a);
      if (st == ab::RADIO_ACCEPTED) { radioCfg.onAckSent(now); snprintf(line3, sizeof line3, "radio change %u...", pr.id); }
      break;
    }
    case ab::T_RADIO_COMMIT: {
      uint8_t id;
      if (!ab::unpackU8(f.payload, f.len, id)) break;
      if (radioCfg.onCommit(id, now)) {
        ab::Frame d; d.type = ab::T_RADIO_DONE; d.len = (uint8_t)ab::packU8(id, d.payload);
        sendNew(d);
      }
      break;
    }
    default: break;
  }
}

static void handleRx() {
  uint8_t buf[ab::AB_MAX_FRAME + 8];
  size_t n = radio.getPacketLength();
  if (n > sizeof buf) n = sizeof buf;
  int st = radio.readData(buf, n);
  radio.startReceive();
  if (st != RADIOLIB_ERR_NONE) return;                    // includes CRC mismatches
  ab::Frame f;
  ab::Decode d = ab::decode(buf, n, AB_KEY, sizeof AB_KEY, f);
  if (d != ab::Decode::Ok) {
    badFrames++;
    snprintf(line3, sizeof line3, "REJECTED: %s", decodeName(d));
    Serial.printf("[RX] rejected frame (%s, %u bytes)\n", decodeName(d), (unsigned)n);
    return;
  }
  if (!ab::addressedTo(f, MY_ID, PEER_ID)) { badFrames++; Serial.println("[RX] frame not addressed to me"); return; }
  onFrame(f);
}

// ---------- bridge: state table -> LoRa ----------
static void bridgeLoop(uint32_t now) {
  if (table.takeConfigChange() && !table.haveConfig()) {        // the heater sent settings, but not all of them:
    refreshTries = 0; nextRefreshMs = now;                      // ask again at once and say what is still missing
    lastConfigProgressMs = now;
    Serial.printf("[RX] config so far; still missing %s\n", table.missingConfig());
  }
  ab::StateTable::Kind k = table.poll(now);
  if (k == ab::StateTable::Config) {
    sendConfig();
  } else if (k == ab::StateTable::NoData) {
    sendNoData();
  } else if (k == ab::StateTable::Snapshot || k == ab::StateTable::Event) {
    uint16_t c = sendStatus(k == ab::StateTable::Event);
    if (k == ab::StateTable::Event) statusRetry.start(c, now, (uint32_t)random(500));
  }

  switch (statusRetry.poll(now)) {
    case ab::EventRetry::Resend: {
      uint16_t c = sendStatus(true);                      // fresh snapshot, new counter
      statusRetry.markResent(c, now, (uint32_t)random(500));
      Serial.printf("[RX] no ACK_EVT yet: retried as ctr %u\n", c);
      break;
    }
    case ab::EventRetry::GaveUp:
      Serial.println("[RX] event not acknowledged: gave up (the next heartbeat carries the state)");
      break;
    default: break;
  }

  uint16_t ectr = 0;
  ab::StateTable::Echo e = table.pollEcho(now, &ectr);
  if (e == ab::StateTable::EchoResync) {
    Serial.printf("[RX] no echo yet for command ctr %u: asking the Afterburner to resend everything\n", ectr);
    abRequestRefresh();
    lastRefreshSentMs = now;
  } else if (e == ab::StateTable::EchoOk) {
    snprintf(line3, sizeof line3, "echo ok (%u)", ectr);
    Serial.printf("[RX] heater echoed command ctr %u\n", ectr);
  } else if (e == ab::StateTable::EchoTimeout) {
    snprintf(line3, sizeof line3, "NO ECHO (%u)", ectr);
    failCmdCtr = ectr;
    uint16_t c = sendCmdFail(ectr);
    failRetry.start(c, now, (uint32_t)random(500));
    Serial.printf("[RX] heater did NOT echo command ctr %u: CMD_FAIL sent (ctr %u). Last Afterburner frame %lu ms ago, %lu frames received so far\n",
                  ectr, c, (unsigned long)since(now, lastAbFrameMs), (unsigned long)abFrames);
  }
  switch (failRetry.poll(now)) {
    case ab::EventRetry::Resend: {
      uint16_t c = sendCmdFail(failCmdCtr);
      failRetry.markResent(c, now, (uint32_t)random(500));
      Serial.printf("[RX] CMD_FAIL not acknowledged: retried as ctr %u\n", c);
      break;
    }
    case ab::EventRetry::GaveUp:
      Serial.println("[RX] CMD_FAIL not acknowledged: gave up");
      break;
    default: break;
  }
}

// ---------- UI ----------
static void drawOled() {
  char l[28];
  oled.clearBuffer();
  oled.setFont(u8g2_font_6x10_tf);
  if (setupMode) {
    oled.drawStr(0, 10, "SETUP MODE");
    snprintf(l, sizeof l, "WiFi: %s", RX_AP_SSID); oled.drawStr(0, 24, l);
    oled.drawStr(0, 36, "Page: 192.168.5.1");
    snprintf(l, sizeof l, "Pages connected: %d", (int)WiFi.softAPgetStationNum()); oled.drawStr(0, 48, l);
    oled.drawStr(0, 60, "Button = leave");
    oled.sendBuffer();
    return;
  }
  snprintf(l, sizeof l, "RX SF%d c%u %.2f%%", liveRadio.sf, txCtr.value(), dutyPct());
  oled.drawStr(0, 10, l);
  char linkBuf[16];
  const char* link = linkBuf;
  if (useSerial()) link = serUp ? "ser linked" : (serBytes ? "ser no JSON" : "ser silent");
  else if (WiFi.status() != WL_CONNECTED) link = "no WiFi";
  else if (wsUp) link = "linked";
  else if (!attemptLogDue && (int32_t)(holdUntilMs - millis()) > 0) snprintf(linkBuf, sizeof linkBuf, "ws in %lus", (unsigned long)((holdUntilMs - millis() + 999) / 1000));
  else link = "WiFi, no ws";
  snprintf(l, sizeof l, "AB %s d%lu", link, (unsigned long)wsDrops);
  oled.drawStr(0, 22, l);
  if (table.haveA()) snprintf(l, sizeof l, "St%d e%d %.1f>%.1f%s", table.runState(), table.errorState(), table.tempCurrent10() / 10.0,
                              table.tempDesired10() / 10.0, table.lowBatt() ? " LOW" : "");
  else snprintf(l, sizeof l, "waiting for data");
  oled.drawStr(0, 34, l);
  oled.drawStr(0, 46, line2);
  oled.drawStr(0, 58, line3);
  oled.sendBuffer();
}

static void showMsg(const char* msg) {
  oled.clearBuffer();
  oled.setFont(u8g2_font_6x10_tf);
  oled.drawStr(0, 10, msg);
  oled.sendBuffer();
}

static void forgetSender() {                            // serial 'z', a long hold of the button, or the setup page
  prefs.remove("peerlast");
  cmdRx.guard() = ab::ReplayGuard();
  Serial.println("# sender counter forgotten: the next authenticated frame from the sender is accepted as the new baseline");
}

static void pollButton() {
  static bool prev = digitalRead(PIN_BUTTON);            // the button may still be held from start-up (setup mode): that release must not count
  static bool armed = false;
  static bool done = false;                              // the long hold acts once per press
  static uint32_t t = 0;
  bool now = digitalRead(PIN_BUTTON);
  if (now != prev && millis() - t > 40) {
    t = millis(); prev = now;
    if (!now) {
      lastButtonMs = millis();
      if (!oledOn) { oledOn = true; oled.setPowerSave(0); }
      armed = true;
      done = false;
      drawOled();
    } else if (setupMode && armed) {                      // a press and release while in setup mode: leave it
      Serial.println("# button: leaving setup mode"); Serial.flush(); delay(100); ESP.restart();
    }
  }
  // Held for 5 s while running (a press that started after boot): forget the sender's counter.
  if (!setupMode && armed && !done && !now && !prev && millis() - t >= 5000) {
    done = true;
    forgetSender();
    lastButtonMs = millis();                             // keep the OLED on to show it
    if (!oledOn) { oledOn = true; oled.setPowerSave(0); }
    snprintf(line2, sizeof line2, "Sender counter");
    snprintf(line3, sizeof line3, "FORGOTTEN");
    drawOled();
  }
}

// Close the websocket and leave the Afterburner's WiFi before a planned restart, so its slot is free at once.
// (Cannot help after a crash, a watchdog reset or a power cut: the hold-off covers those.)
static void abShutdownAndRestart() {
  Serial.println("# clean restart: closing the Afterburner link");
  if (wsStarted) {
    ws.disconnect();
    for (int i = 0; i < 10; i++) { ws.loop(); delay(20); }
  }
  if (serStarted) { abSer.flush(); abSer.end(); }
  WiFi.disconnect(true);
  delay(300);
  ESP.restart();
}

static void handleSerial() {
  while (Serial.available()) {
    char ch = (char)Serial.read();
    switch (ch) {
      case 'x': rawDump = !rawDump; Serial.printf("\n# raw serial-link dump: %s\n", rawDump ? "on (bytes from the Afterburner are echoed here as received)" : "off"); break;
      case 'v': verbose = !verbose; Serial.printf("# verbose Afterburner frames: %s\n", verbose ? "on" : "off"); break;
      case 'z':   // forget the sender's counter: the next valid frame from it is accepted and sets the new baseline
        forgetSender();
        break;
      case 'D': clearRadio(); Serial.println("# saved radio settings cleared: restart to use the compile-time defaults"); break;
      case 'R': abShutdownAndRestart(); break;
      case 's': table.requestStatus(); break;
      case 'c':   // ask the Afterburner for a full dump, then say exactly what is still missing
        table.requestConfig();
        abRequestRefresh();
        nextRefreshMs = millis() + 2000;
        Serial.printf("# asked the Afterburner for a full dump; config %s, live values %s; missing config: %s\n",
                      table.haveConfig() ? "complete" : "INCOMPLETE", table.haveA() ? "complete" : "INCOMPLETE",
                      table.haveConfig() ? "none" : table.missingConfig());
        break;
      default: break;
    }
  }
}

// ---------------------------------------------------------------- setup mode: access point, captive portal, settings page
static WebServer httpd(80);
static DNSServer dnsSrv;
static void jsonSafe(const char* in, char* out, size_t cap) {          // copy for a JSON string: anything that needs escaping becomes '_'
  size_t n = 0;
  for (; *in && n + 1 < cap; in++) out[n++] = (*in == '"' || *in == '\\' || (uint8_t)*in < 32) ? '_' : *in;
  out[n] = 0;
}
static void sendState() {
  char fields[260], wifi[40], b[760];
  ab::rxJsonFields(rxs, fields, sizeof fields);
  jsonSafe(AB_WIFI_SSID, wifi, sizeof wifi);
  const ab::RadioParams& r = liveRadio;
  bool allowed = ab::radioAllowed(r);
  const char* txt = allowed ? ab::limitText(ab::LimitResult::Ok) : (ab::checkLimits(r) != ab::LimitResult::Ok ? ab::limitText(ab::checkLimits(r)) : "Not supported by this module");
  const ab::ReplayGuard& g = cmdRx.guard();
  snprintf(b, sizeof b, "{\"fw\":\"RX\",\"setup\":%u,\"wifi\":\"%s\",%s,\"sf\":%u,\"bw\":%lu,\"freq\":%lu,\"power\":%d,\"cr\":%u,\"rlOk\":%u,\"rlText\":\"%s\",\"airtime\":%lu,\"clients\":%d,\"serRx\":%d,\"serTx\":%d,\"peerPrimed\":%u,\"peerCtr\":%u}",
           setupMode ? 1u : 0u, wifi, fields, r.sf, (unsigned long)(r.bwHz / 1000), (unsigned long)(r.freqHz / 1000), r.powerDbm, r.cr, allowed ? 1u : 0u, txt,
           (unsigned long)ab::airtimeMs(r.sf, r.bwHz, r.cr, (uint8_t)ab::AB_MAX_FRAME), (int)WiFi.softAPgetStationNum(), PIN_AB_RX, PIN_AB_TX,
           g.primed() ? 1u : 0u, (unsigned)g.last());
  httpd.send(200, "application/json", b);
}
static void setupRoutes() {
  httpd.on("/", HTTP_GET, []() { httpd.send_P(200, "text/html", RX_SETUP_PAGE); });
  httpd.on("/api/state", HTTP_GET, []() { sendState(); });
  httpd.on("/api/set", HTTP_POST, []() {
    String k = httpd.arg("key"), v = httpd.arg("value");
    ab::RxSettings t = rxs;
    ab::RxSetResult res = ab::rxSet(t, k.c_str(), v.c_str());
    if (res == ab::RxSetResult::Ok) {
      rxs = t;
      for (size_t i = 0; i < ab::kRxKeyCount; i++) if (k == ab::rxKey(i)) saveRxSetting(i);
      Serial.printf("[SETUP] %s = %s\n", k.c_str(), v.c_str());
      httpd.send(200, "application/json", "{\"ok\":1}");
    } else {
      Serial.printf("[SETUP] %s refused\n", k.c_str());
      httpd.send(res == ab::RxSetResult::Unknown ? 404 : 400, "application/json", "{\"ok\":0,\"error\":\"invalid\"}");
    }
  });
  httpd.on("/api/defaults", HTTP_POST, []() { rxDefaultsInit(); saveRxAll(); Serial.println("[SETUP] receiver settings restored to defaults"); httpd.send(200, "application/json", "{\"ok\":1}"); });
  httpd.on("/api/radiodefaults", HTTP_POST, []() {
    clearRadio(); curRadio = defaultRadio(); applyRadio(curRadio);
    Serial.printf("[SETUP] radio defaults restored (SF%u): do the same on the sender\n", curRadio.sf);
    httpd.send(200, "application/json", "{\"ok\":1}");
  });
  httpd.on("/api/forgetsender", HTTP_POST, []() {
    forgetSender();
    httpd.send(200, "application/json", "{\"ok\":1}");
  });
  httpd.on("/api/restart", HTTP_POST, []() { httpd.send(200, "application/json", "{\"ok\":1}"); delay(300); Serial.println("[SETUP] restarting"); Serial.flush(); ESP.restart(); });
  httpd.onNotFound([]() { httpd.sendHeader("Location", "http://192.168.5.1/"); httpd.send(302, "text/plain", ""); });   // captive portal: any other name or check page comes here
}
static void setupStart() {
  WiFi.mode(!setupMode && !useSerial() ? WIFI_AP_STA : WIFI_AP);
  IPAddress ip(192, 168, 5, 1), mask(255, 255, 255, 0);
  WiFi.softAPConfig(ip, ip, mask);
  WiFi.softAP(RX_AP_SSID, RX_AP_PASS);
  if (setupMode) {
    dnsSrv.setErrorReplyCode(DNSReplyCode::NoError);
    dnsSrv.start(53, "*", ip);
  }
  setupRoutes();
  httpd.begin();
  setupIdleSince = millis();
  if (setupMode) Serial.printf("# SETUP MODE: join WiFi \"%s\" and open http://192.168.5.1/ (the Afterburner connection is off; press the button to leave)\n", RX_AP_SSID);
  else Serial.printf("# receiver setup page: join WiFi \"%s\" and open http://192.168.5.1/\n", RX_AP_SSID);
}
static void setupStep(uint32_t now) {
  if (setupMode) dnsSrv.processNextRequest();
  httpd.handleClient();
  if (!setupMode) return;
  if (WiFi.softAPgetStationNum()) setupIdleSince = now;
  else if ((uint32_t)(now - setupIdleSince) > 600000UL) { Serial.println("# setup mode timed out, restarting"); Serial.flush(); ESP.restart(); }   // a restart is not counted as a reset
}

void setup() {
  Serial.begin(115200);
  delay(1000);
  pinMode(PIN_BUTTON, INPUT_PULLUP);
  Wire.begin(PIN_OLED_SDA, PIN_OLED_SCL);
  oled.setBusClock(400000);
  oled.begin();
  showMsg("Starting radio...");

  prefs.begin("abproto", false);
  {
    ab::BootDecision bd = ab::bootDecide(bootState, bootReasonNow(), digitalRead(PIN_BUTTON) == LOW);
    setupMode = bd != ab::BootDecision::Normal;
    setupDefaults = bd == ab::BootDecision::SetupBootLoop;
    if (setupMode) Serial.printf("# SETUP MODE: %s\n", ab::bootDecisionText(bd));
  }
  if (setupDefaults) { clearRadio(); clearRxSettings(); Serial.println("# boot loop: saved radio and receiver settings cleared"); }
  loadRadio();
  loadRxSettings();
  liveRadio = curRadio;
  loraSPI.begin(PIN_LORA_SCK, PIN_LORA_MISO, PIN_LORA_MOSI, PIN_LORA_CS);
  int st = radio.begin(curRadio.freqHz / 1000000.0f, curRadio.bwHz / 1000.0f, curRadio.sf, curRadio.cr, LORA_SYNC_WORD, curRadio.powerDbm, LORA_PREAMBLE);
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

  txCtr.restore(prefs.getUShort("txctr", 0));
  prefs.putUShort("txctr", txCtr.value());
  if (prefs.isKey("peerlast")) cmdRx.guard().restore(prefs.getUShort("peerlast", 0));

  setupStart();
  if (!setupMode && !useSerial()) {
    WiFi.setAutoReconnect(true);
    WiFi.setSleep(false);                                 // modem sleep can delay or lose incoming websocket frames
    WiFi.begin(AB_WIFI_SSID, AB_WIFI_PASS);
  }

  Serial.printf("# role=RX sf=%d bw=%lu freq=%lu Hz power=%d dBm counter starts at %u; Afterburner link: %s\n", curRadio.sf, (unsigned long)curRadio.bwHz, (unsigned long)curRadio.freqHz,
                curRadio.powerDbm, txCtr.value(), setupMode ? "none (setup mode)" : useSerial() ? "serial cable" : "WiFi websocket");
  if (!setupMode && !useSerial()) Serial.printf("# joining WiFi \"%s\"\n", AB_WIFI_SSID);
  Serial.println("# keys: v verbose Afterburner frames | x raw serial bytes | s force snapshot | c resend config | z forget sender counter | D radio defaults (then restart) | R clean restart");
  lastButtonMs = millis();
  drawOled();
}

void loop() {
  uint32_t now = millis();
  if (radioEvent) {
    radioEvent = false;
    if (transmitting) { radio.finishTransmit(); transmitting = false; radio.startReceive(); }
    else handleRx();
  }
  pumpTx();
  radioCfgLoop(now);
  setupStep(now);
  if (!setupMode) { abLoop(now); bridgeLoop(now); }
  ab::bootTick(bootState, millis());
  handleSerial();
  pollButton();
  uint32_t t2 = millis();                                 // pollButton() may have just stamped lastButtonMs
  if (!setupMode && oledOn && rxs.oledSleepS && since(t2, lastButtonMs) > (uint32_t)rxs.oledSleepS * 1000UL) { oled.setPowerSave(1); oledOn = false; }
  if (oledOn && since(t2, lastDrawMs) >= 500) { lastDrawMs = t2; drawOled(); }
}
