#include "ab_state.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace ab {

static bool keyIs(const char* k, size_t kl, const char* lit) { return strlen(lit) == kl && memcmp(k, lit, kl) == 0; }
static int16_t tenths(float f) { return (int16_t)lroundf(f * 10.0f); }
static uint8_t clampU8(long v) { return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v)); }
static int absDiff(int a, int b) { return a > b ? a - b : b - a; }

void StateTable::setLink(bool up) { abUp_ = up; }

void StateTable::noteCfg(uint8_t bit, bool changed) {
  bool hadAll = haveConfig();
  cfgHave_ |= bit;
  if (changed || !hadAll) cfgChanged_ = true;
  if ((!hadAll && haveConfig()) || (changed && haveConfig())) {   // config complete, or a value changed afterwards
    configDirty_ = true;
    cfgSeq_++;                                                     // restarts the quiet period
  }
}

// Logging aid: what is still missing (only the values the sender actually needs; ThermStep and TempMode have defaults).
const char* StateTable::missingConfig() const {
  static char buf[64];
  buf[0] = 0;
  size_t n = 0;
  auto add = [&](const char* name) {
    int w = snprintf(buf + n, sizeof buf - n, "%s%s", n ? " " : "", name);
    if (w > 0 && (size_t)w < sizeof buf - n) n += (size_t)w;
  };
  if (!(cfgHave_ & CF_THERMOSTAT)) add("Thermostat");
  const bool anyTherm = cfgHave_ & (CF_THERMMIN | CF_THERMMAX), anyTemp = cfgHave_ & (CF_TEMPMIN | CF_TEMPMAX);
  if (!anyTherm && !anyTemp) add("ThermMin/ThermMax (or TempMin/TempMax)");   // one pair or the other, we don't care which
  else if (anyTherm) {                                                       // that pair is clearly in use: name the half missing
    if (!(cfgHave_ & CF_THERMMIN)) add("ThermMin");
    if (!(cfgHave_ & CF_THERMMAX)) add("ThermMax");
  } else {
    if (!(cfgHave_ & CF_TEMPMIN)) add("TempMin");
    if (!(cfgHave_ & CF_TEMPMAX)) add("TempMax");
  }
  return buf;
}

void StateTable::onPair(const char* k, size_t kl, const JsonValue& v) {
  float f = 0;
  int32_t iv = 0;
  bool num = (v.type == JsonValue::Number) && v.toFloat(f);
  if (num) iv = (int32_t)lroundf(f);

  if (keyIs(k, kl, "RunState")) {
    if (num) {
      if (haveRun_ && runState_ != iv && echoActive_) echoChanged_ = true;
      runState_ = (int16_t)iv; haveRun_ = true;
    }
  } else if (keyIs(k, kl, "RunString")) {
    if (v.type == JsonValue::String) {
      char buf[24];
      size_t n = v.n > sizeof buf - 1 ? sizeof buf - 1 : v.n;
      memcpy(buf, v.p, n);
      buf[n] = 0;
      if (strcmp(buf, runString_) != 0) {
        if (echoActive_) echoChanged_ = true;
        memcpy(runString_, buf, n + 1);
      }
    }
  } else if (keyIs(k, kl, "ErrorState")) {
    if (num) { errRaw_ = (int16_t)iv; if (!haveErr_) errorState_ = errRaw_; haveErr_ = true; }
  } else if (keyIs(k, kl, "TempCurrent")) {
    if (num) { tempCur10_ = tenths(f); haveCur_ = true; }
  } else if (keyIs(k, kl, "TempDesired")) {
    if (num) { tempDes10_ = tenths(f); haveDes_ = true; }
  } else if (keyIs(k, kl, "InputVoltage")) {
    if (num) { inputV_ = f; haveInV_ = true; }
  } else if (keyIs(k, kl, "GlowCurrent")) {
    if (num) glowA_ = f;
  } else if (keyIs(k, kl, "LowVoltCutout")) {
    if (num) {
      uint8_t nv = clampU8(tenths(f));
      bool ch = !(cfgHave_ & CF_LVC) || cfg_.lowVolt10 != nv;
      cfg_.lowVolt10 = nv; lvc_ = f; haveLvc_ = true;
      noteCfg(CF_LVC, ch);
    }
  } else if (keyIs(k, kl, "FanRPM")) {
    if (num) fanRpm_ = iv;
  } else if (keyIs(k, kl, "PumpActual")) {
    if (num) pumpHz_ = f;
  } else if (keyIs(k, kl, "TempBody")) {
    if (num) body_ = iv;
  } else if (keyIs(k, kl, "FuelAlarm")) {
    if (num) fuel_ = (uint8_t)(iv < 0 ? 0 : (iv > 3 ? 3 : iv));
  } else if (keyIs(k, kl, "FrostRun")) {
    if (num) frost_ = iv != 0;
  } else if (keyIs(k, kl, "Thermostat")) {
    if (num) { uint8_t nv = clampU8(iv); bool ch = !(cfgHave_ & CF_THERMOSTAT) || cfg_.thermostat != nv; cfg_.thermostat = nv; noteCfg(CF_THERMOSTAT, ch); }
  } else if (keyIs(k, kl, "TempMode")) {
    if (num) { uint8_t nv = clampU8(iv); bool ch = !(cfgHave_ & CF_TEMPMODE) || cfg_.tempMode != nv; cfg_.tempMode = nv; noteCfg(CF_TEMPMODE, ch); }
  } else if (keyIs(k, kl, "ThermMin")) {
    if (num) { int16_t nv = tenths(f); bool ch = !(cfgHave_ & CF_THERMMIN) || cfg_.thermMin10 != nv; cfg_.thermMin10 = nv; noteCfg(CF_THERMMIN, ch); }
  } else if (keyIs(k, kl, "ThermMax")) {
    if (num) { int16_t nv = tenths(f); bool ch = !(cfgHave_ & CF_THERMMAX) || cfg_.thermMax10 != nv; cfg_.thermMax10 = nv; noteCfg(CF_THERMMAX, ch); }
  } else if (keyIs(k, kl, "ThermStep")) {
    if (num) { uint8_t nv = clampU8(iv); bool ch = !(cfgHave_ & CF_THERMSTEP) || cfg_.thermStep != nv; cfg_.thermStep = nv; noteCfg(CF_THERMSTEP, ch); }
  } else if (keyIs(k, kl, "TempMin")) {
    if (num) { uint8_t nv = clampU8(iv); bool ch = !(cfgHave_ & CF_TEMPMIN) || cfg_.tempMin != nv; cfg_.tempMin = nv; noteCfg(CF_TEMPMIN, ch); }
  } else if (keyIs(k, kl, "TempMax")) {
    if (num) { uint8_t nv = clampU8(iv); bool ch = !(cfgHave_ & CF_TEMPMAX) || cfg_.tempMax != nv; cfg_.tempMax = nv; noteCfg(CF_TEMPMAX, ch); }
  } else if (keyIs(k, kl, "SysVer")) {
    if (v.type == JsonValue::String || v.type == JsonValue::Number) {
      size_t n = v.n > sizeof cfg_.sysVer - 1 ? sizeof cfg_.sysVer - 1 : v.n;
      char buf[sizeof cfg_.sysVer];
      memcpy(buf, v.p, n);
      buf[n] = 0;
      bool ch = strcmp(buf, cfg_.sysVer) != 0;
      memcpy(cfg_.sysVer, buf, n + 1);
      if (ch && haveConfig()) configDirty_ = true;
    }
  }
}

namespace {
struct ScanCtx { StateTable* t; };
void pairThunk(const char* k, size_t kl, const JsonValue& v, void* ctx) { static_cast<ScanCtx*>(ctx)->t->onPair(k, kl, v); }
}

// Heater firmware >= 3.405 sends one pair of limits (ThermMin/ThermMax, x0.1 C); older ones send the other (TempMin/TempMax,
// whole C). The Afterburner's own page keeps both in step, so derive the missing pair instead of waiting for it for ever.
static int16_t wholeC(int16_t tenths) { return (int16_t)((tenths + (tenths < 0 ? -5 : 5)) / 10); }

bool StateTable::onFrame(const char* s, size_t n) {
  ScanCtx c = { this };
  if (!scanFlatJson(s, n, pairThunk, &c)) return false;
  if (haveThermPair() && !haveTempPair()) {
    bool ch = !(cfgHave_ & CF_TEMPMIN) || cfg_.tempMin != wholeC(cfg_.thermMin10);
    ch = ch || !(cfgHave_ & CF_TEMPMAX) || cfg_.tempMax != wholeC(cfg_.thermMax10);
    cfg_.tempMin = (uint8_t)wholeC(cfg_.thermMin10); cfg_.tempMax = (uint8_t)wholeC(cfg_.thermMax10);
    noteCfg(CF_TEMPMIN | CF_TEMPMAX, ch);
  } else if (haveTempPair() && !haveThermPair()) {
    bool ch = !(cfgHave_ & CF_THERMMIN) || cfg_.thermMin10 != (int16_t)cfg_.tempMin * 10;
    ch = ch || !(cfgHave_ & CF_THERMMAX) || cfg_.thermMax10 != (int16_t)cfg_.tempMax * 10;
    cfg_.thermMin10 = (int16_t)cfg_.tempMin * 10; cfg_.thermMax10 = (int16_t)cfg_.tempMax * 10;
    noteCfg(CF_THERMMIN | CF_THERMMAX, ch);
  }
  return true;
}

uint8_t StateTable::inV10() const { return clampU8(tenths(inputV_)); }
uint8_t StateTable::fan20() const { return clampU8(fanRpm_ / 20); }
uint8_t StateTable::pump10() const { return clampU8(tenths(pumpHz_)); }
uint8_t StateTable::body() const { return clampU8(body_); }

// Same idea as the web page's check (cutoff + 0.5 V, eased by glow-plug current), with a hold time and hysteresis.
void StateTable::evalLowBatt(uint32_t now) {
  bool enabled = haveLvc_ && lvc_ > 0 && haveInV_ && inputV_ != 0;
  if (!enabled) { lowBatt_ = false; lowCand_ = false; return; }
  float compare = lvc_ + 0.5f - glowA_ / 10.0f;
  bool want = lowBatt_ ? (inputV_ < compare + r_.lowBattHystV) : (inputV_ < compare);
  if (want == lowBatt_) { lowCand_ = false; return; }
  if (!lowCand_) { lowCand_ = true; lowSince_ = now; }
  else if ((uint32_t)(now - lowSince_) >= r_.lowBattHoldMs) { lowBatt_ = want; lowCand_ = false; }
}

bool StateTable::extDue(uint32_t now) const {
  if ((uint32_t)(now - lastExtSendMs_) < r_.extMinIntervalMs) return false;
  return absDiff(inV10(), sent_.inV10) >= r_.voltDeadband10 ||
         absDiff(fan20() * 20, sent_.fan20 * 20) >= r_.fanDeadbandRpm ||
         absDiff(pump10(), sent_.pump10) >= r_.pumpDeadband10 ||
         absDiff(body(), sent_.body) >= r_.bodyDeadband;
}

StateTable::Kind StateTable::send(Kind k, uint32_t now, bool ext) {
  sent_.run = runState_; sent_.err = errorState_; sent_.cur10 = tempCur10_; sent_.des10 = tempDes10_;
  sent_.fuel = fuel_; sent_.frost = frost_; sent_.low = lowBatt_; sent_.abUp = abUp_; sent_.wifi = wifiUp_;
  if (ext) {
    sent_.inV10 = inV10(); sent_.fan20 = fan20(); sent_.pump10 = pump10(); sent_.body = body();
    lastExtSendMs_ = now;
  }
  lastWithExt_ = ext;
  evPending_ = false;
  everSent_ = true;
  lastSendMs_ = now;
  lastCurSendMs_ = now;
  forceSnapshot_ = false;
  p1Pending_ = false;
  return k;
}

void StateTable::evalErr(uint32_t now) {
  if (!haveErr_ || errRaw_ == errorState_) { errPending_ = false; return; }
  if (errRaw_ != r_.blipErrorState || r_.errorBlipHoldMs == 0) { errorState_ = errRaw_; errPending_ = false; return; }
  if (!errPending_) { errPending_ = true; errSince_ = now; }
  if ((uint32_t)(now - errSince_) >= r_.errorBlipHoldMs) { errorState_ = errRaw_; errPending_ = false; }
}

StateTable::Kind StateTable::poll(uint32_t now) {
  evalLowBatt(now);
  evalErr(now);
  if (configDirty_ && haveConfig()) {
    if (cfgSeq_ != cfgSeqSeen_) { cfgSeqSeen_ = cfgSeq_; cfgQuietSince_ = now; }
    if (configUrgent_ || (uint32_t)(now - cfgQuietSince_) >= r_.cfgQuietMs) {
      configDirty_ = false;
      configUrgent_ = false;
      return Config;
    }
  }
  if (!haveA()) {
    // Nothing to report about the heater, but say that LoRa works: at once, on a link change, when asked, and as a heartbeat.
    bool changed = abUp_ != noDataUp_ || wifiUp_ != noDataWifi_;
    uint32_t age = now - lastSendMs_;
    if (noDataSent_ && !forceSnapshot_ && !(changed && age >= r_.p1DebounceMs) && age < r_.heartbeatMs) return None;
    noDataSent_ = true; noDataUp_ = abUp_; noDataWifi_ = wifiUp_;
    forceSnapshot_ = false;
    lastSendMs_ = now;
    return NoData;
  }
  if (!everSent_ && configDirty_ && haveConfig()) return None;   // first snapshot waits so the config block goes out first

  bool first = !everSent_;
  bool ev = everSent_ && (runState_ != sent_.run || errorState_ != sent_.err);
  if (ev) { if (!evPending_) { evPending_ = true; evSince_ = now; } } else evPending_ = false;
  bool evDue = ev && (uint32_t)(now - evSince_) >= r_.eventHoldMs;

  bool p1 = everSent_ && (tempDes10_ != sent_.des10 || fuel_ != sent_.fuel || frost_ != sent_.frost ||
                          lowBatt_ != sent_.low || abUp_ != sent_.abUp || wifiUp_ != sent_.wifi);
  if (p1) { if (!p1Pending_) { p1Pending_ = true; p1Since_ = now; } } else p1Pending_ = false;
  bool p1Due = p1Pending_ && (uint32_t)(now - p1Since_) >= r_.p1DebounceMs;

  bool heartbeat = everSent_ && (uint32_t)(now - lastSendMs_) >= r_.heartbeatMs;
  bool tempDue = everSent_ && absDiff(tempCur10_, sent_.cur10) >= r_.tempDeadband10 &&
                 (uint32_t)(now - lastCurSendMs_) >= r_.tempMinIntervalMs;
  bool wantSnap = first || forceSnapshot_ || heartbeat || p1Due || tempDue;

  if (evDue || (ev && wantSnap)) return send(Event, now, false);   // a pending event always goes out as an acknowledged event
  if (wantSnap) {
    bool ext = r_.sendExt && (first || forceSnapshot_ || heartbeat || extDue(now));
    return send(Snapshot, now, ext);
  }
  return None;
}

void StateTable::fillStatus(Status& s, bool needAck) const {
  s = Status();
  s.runState = (uint8_t)runState_;
  s.errorState = (uint8_t)errorState_;
  s.tempCurrent10 = tempCur10_;
  s.tempDesired10 = tempDes10_;
  s.abUp = abUp_;
  s.abWifi = wifiUp_;
  s.lowBatt = lowBatt_;
  s.fuelAlarm = fuel_;
  s.frost = frost_;
  s.needAck = needAck;
  s.hasExt = lastWithExt_;
  if (lastWithExt_) { s.inputV10 = inV10(); s.fanRpm20 = fan20(); s.pumpHz10 = pump10(); s.tempBody = body(); }
}

void StateTable::fillConfig(ab::Config& c) const {
  c = cfg_;
  if (c.thermStep != 1 && c.thermStep != 2) c.thermStep = 1;     // ThermStep absent: 0.5 C, as the Afterburner's page assumes
  if (!haveThermPair() && !haveTempPair()) {                     // no limits at all: the Afterburner's own defaults
    c.thermMin10 = DEFAULT_TEMP_MIN_C * 10; c.thermMax10 = DEFAULT_TEMP_MAX_C * 10;
    c.tempMin = DEFAULT_TEMP_MIN_C; c.tempMax = DEFAULT_TEMP_MAX_C;
  }                                                              // otherwise onFrame() has already derived the other pair
}

Limits StateTable::limits() const {
  Limits l;
  l.linkUp = abUp_;
  l.valid = abUp_ && haveConfig();
  l.thermostat = cfg_.thermostat != 0;
  const bool any = haveThermPair() || haveTempPair();
  l.thermMin10 = any ? cfg_.thermMin10 : (int16_t)DEFAULT_TEMP_MIN_C * 10;
  l.thermMax10 = any ? cfg_.thermMax10 : (int16_t)DEFAULT_TEMP_MAX_C * 10;
  l.tempMin10 = any ? (int16_t)cfg_.tempMin * 10 : (int16_t)DEFAULT_TEMP_MIN_C * 10;
  l.tempMax10 = any ? (int16_t)cfg_.tempMax * 10 : (int16_t)DEFAULT_TEMP_MAX_C * 10;
  l.thermStep = (cfg_.thermStep == 2) ? 2 : 1;                   // ThermStep absent: 0.5 C (validateCmd's default too)
  return l;
}

void StateTable::expectEcho(uint32_t now, uint16_t cmdCtr, uint8_t cmdId, int16_t value) {
  echoActive_ = true;
  echoChanged_ = false;
  echoResynced_ = false;
  echoCtr_ = cmdCtr;
  echoCmd_ = cmdId;
  echoVal_ = value;
  echoRunAtIssue_ = runState_;
  echoDeadline_ = now + r_.echoTimeoutMs;
}

StateTable::Echo StateTable::pollEcho(uint32_t now, uint16_t* cmdCtrOut) {
  if (!echoActive_) return EchoNone;
  bool ok = false;
  if (echoCmd_ == CMD_RUNSTATE) {
    bool started = runState_ == 2 || runState_ == 3 || runState_ == 4 || runState_ == 5 || runState_ == 9;
    bool stopped = runState_ == 0 || runState_ == 1 || runState_ == 6 || runState_ == 7 || runState_ == 8 ||
                   (runState_ >= 10 && runState_ <= 12);
    ok = echoChanged_ || runState_ != echoRunAtIssue_ || (echoVal_ == 1 ? started : stopped);
  } else if (echoCmd_ == CMD_TEMPDESIRED) {
    ok = (tempDes10_ == echoVal_);
  }
  if (ok) { echoActive_ = false; if (cmdCtrOut) *cmdCtrOut = echoCtr_; return EchoOk; }
  if ((int32_t)(now - echoDeadline_) >= 0) {
    if (!echoResynced_) {                              // updates can be lost on a weak link: ask for a full resend once, then wait again
      echoResynced_ = true;
      echoDeadline_ = now + r_.echoTimeoutMs;
      return EchoResync;
    }
    echoActive_ = false;
    if (cmdCtrOut) *cmdCtrOut = echoCtr_;
    return EchoTimeout;
  }
  return EchoNone;
}

}  // namespace ab
