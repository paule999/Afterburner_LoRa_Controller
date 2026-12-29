#include "ab_web.h"
#include "ab_json.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <math.h>

namespace ab {

const char* runString(uint8_t rs) {
  switch (rs) {
    case 0: case 1: return "Stopped/Ready";
    case 2: return "Igniting...";
    case 3: return "Ignition retry pause";
    case 4: return "Ignited";
    case 5: return "Running";
    case 6: return "Stopping";
    case 7: return "Shutting down";
    case 8: return "Cooling";
    case 9: return "Heating glow plug";
    case 10: return "Suspended";
    case 11: return "Suspending...";
    case 12: return "Suspend cooling";
    default: return "Unknown";
  }
}

const char* errorString(uint8_t es) {
  static const char* const t[] = {
    "E-00: OK", "E-00: OK", "E-01: Low voltage", "E-02: High voltage", "E-03: Glow plug fault", "E-04: Pump fault",
    "E-05: Overheat", "E-06: Motor fault", "E-07: No heater comms", "E-08: Flame out", "E-09: Temp sense",
    "E-10: Ignition fail", "E-11: Failed 1st ignite", "E-12: Excess fuel shutdown", "E-13: Low voltage cutout",
    "E-14: Body Sensor failure", "E-15: Crazy Pump"
  };
  return es < sizeof t / sizeof t[0] ? t[es] : "E-??: Unknown";
}

// ---------------------------------------------------------------- page -> sender
namespace {
struct ParseCtx { WebCmd* out; size_t max, n; };

bool keyIs(const char* k, size_t kl, const char* name) { return strlen(name) == kl && memcmp(k, name, kl) == 0; }

bool isRadioKey(const char* k, size_t kl) {
  static const char* const names[] = {"RadioFreq", "RadioBW", "RadioSF", "RadioCR", "RadioPower", "RadioApply", "RadioDefaults"};
  for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) if (keyIs(k, kl, names[i])) return true;
  return false;
}

bool isSettingKey(const char* k, size_t kl) {
  for (size_t i = 0; i < kSettingSpecCount; i++) if (keyIs(k, kl, kSettingSpecs[i].key)) return true;
  return false;
}

void add(ParseCtx& c, WebCmd::Kind kind, int16_t value, const char* k, size_t kl) {
  if (kind == WebCmd::Local)
    for (size_t i = 0; i < c.n; i++) if (c.out[i].kind == WebCmd::Local) return;   // one local refresh answers them all
  if (c.n >= c.max) return;
  WebCmd& w = c.out[c.n++];
  w = WebCmd();
  w.kind = kind;
  w.value = value;
  if (kind == WebCmd::Local || kind == WebCmd::Blocked || kind == WebCmd::Setting || kind == WebCmd::Radio) {
    size_t m = kl < sizeof w.key - 1 ? kl : sizeof w.key - 1;
    memcpy(w.key, k, m);
    w.key[m] = 0;
  }
}

void onPair(const char* k, size_t kl, const JsonValue& v, void* ctx) {
  ParseCtx& c = *(ParseCtx*)ctx;
  float f;
  if (keyIs(k, kl, "RunState")) {
    if (v.toFloat(f) && (f == 0.0f || f == 1.0f)) add(c, WebCmd::Run, (int16_t)f, k, kl);
    else add(c, WebCmd::Blocked, 0, k, kl);
  } else if (keyIs(k, kl, "TempDesired")) {
    if (v.toFloat(f) && f > -10.0f && f < 100.0f) add(c, WebCmd::Temp, (int16_t)lroundf(f * 10.0f), k, kl);
    else add(c, WebCmd::Blocked, 0, k, kl);
  } else if (keyIs(k, kl, "PhoneTime")) {
    if (v.toFloat(f) && f >= 0.0f && f < 86400.0f) { add(c, WebCmd::Time, 0, k, kl); c.out[c.n - 1].big = (int32_t)f; }
    else add(c, WebCmd::Blocked, 0, k, kl);
  } else if (kl > 5 && memcmp(k, "Radio", 5) == 0 && isRadioKey(k, kl)) {
    bool ok = v.toFloat(f) && f == floorf(f) && f > -1e7f && f < 1e7f;
    if (ok && keyIs(k, kl, "RadioApply")) ok = (f == 1.0f || f == 2.0f);
    if (ok && keyIs(k, kl, "RadioDefaults")) ok = (f == 1.0f);
    if (ok) { add(c, WebCmd::Radio, 0, k, kl); c.out[c.n - 1].big = (int32_t)f; }
    else add(c, WebCmd::Blocked, 0, k, kl);
  } else if (keyIs(k, kl, "LogQuery")) {
    if (v.toFloat(f) && f == 1.0f) add(c, WebCmd::LogReq, 0, k, kl);
    else add(c, WebCmd::Blocked, 0, k, kl);
  } else if (keyIs(k, kl, "SetDefaults")) {
    if (v.toFloat(f) && f == 1.0f) { add(c, WebCmd::Setting, 0, k, kl); c.out[c.n - 1].big = 1; }
    else add(c, WebCmd::Blocked, 0, k, kl);
  } else if (kl > 3 && memcmp(k, "Set", 3) == 0 && isSettingKey(k, kl)) {
    if (v.toFloat(f) && f == floorf(f) && f > -1e6f && f < 1e6f) { add(c, WebCmd::Setting, 0, k, kl); c.out[c.n - 1].big = (int32_t)f; }
    else add(c, WebCmd::Blocked, 0, k, kl);
  } else if (keyIs(k, kl, "Refresh") || keyIs(k, kl, "SQuery") || keyIs(k, kl, "IQuery") || keyIs(k, kl, "MQuery")) {
    add(c, WebCmd::Local, 0, k, kl);
  } else {
    add(c, WebCmd::Blocked, 0, k, kl);
  }
}
}  // namespace

size_t parseWebCommands(const char* s, size_t n, WebCmd* out, size_t maxOut) {
  ParseCtx c{out, maxOut, 0};
  if (!scanFlatJson(s, n, onPair, &c)) return 0;
  return c.n;
}

// ---------------------------------------------------------------- sender -> page
namespace {
struct W {
  char* o; size_t cap, n; bool first, ok;
  W(char* out, size_t c) : o(out), cap(c), n(0), first(true), ok(c > 2) { if (ok) o[n++] = '{'; }
  void pair(const char* key, const char* fmt, ...) __attribute__((format(printf, 3, 4))) {
    if (!ok) return;
    int r = snprintf(o + n, cap - n, "%s\"%s\":", first ? "" : ",", key);
    if (r < 0 || (size_t)r >= cap - n) { ok = false; return; }
    n += (size_t)r;
    va_list ap; va_start(ap, fmt);
    r = vsnprintf(o + n, cap - n, fmt, ap);
    va_end(ap);
    if (r < 0 || (size_t)r >= cap - n) { ok = false; return; }
    n += (size_t)r;
    first = false;
  }
  size_t finish() {
    if (!ok || first || n + 2 > cap) return 0;
    o[n++] = '}'; o[n] = 0;
    return n;
  }
};

struct T10 {                          // a x10 value as "-1.5"
  char b[12];
  explicit T10(int v) { int a = v < 0 ? -v : v; snprintf(b, sizeof b, "%s%d.%d", v < 0 ? "-" : "", a / 10, a % 10); }
};
}  // namespace

void Shadow::onStatus(const Status& s) {
  Status n = s;
  if (!s.hasExt && cur_.hasStatus && cur_.s.hasExt) {
    n.hasExt = true; n.inputV10 = cur_.s.inputV10; n.fanRpm20 = cur_.s.fanRpm20; n.pumpHz10 = cur_.s.pumpHz10; n.tempBody = cur_.s.tempBody;
  }
  cur_.s = n;
  cur_.hasStatus = true;
}

void Shadow::onConfig(const Config& c) { cur_.c = c; cur_.hasConfig = true; }

size_t Shadow::render(const Snap& cur, const Snap* prev, char* out, size_t cap) {
  W w(out, cap);
  if (cur.hasStatus) {
    const Status& s = cur.s;
    const Status* p = (prev && prev->hasStatus) ? &prev->s : nullptr;
    if (!p || p->runState != s.runState) { w.pair("RunState", "%u", s.runState); w.pair("RunString", "\"%s\"", runString(s.runState)); }
    if (!p || p->errorState != s.errorState) { w.pair("ErrorState", "%u", s.errorState); w.pair("ErrorString", "\"%s\"", errorString(s.errorState)); }
    if (!p || p->tempCurrent10 != s.tempCurrent10) { T10 t(s.tempCurrent10); w.pair("TempCurrent", "%s", t.b); w.pair("Temp1Current", "%s", t.b); }
    if (!p || p->tempDesired10 != s.tempDesired10) { T10 t(s.tempDesired10); w.pair("TempDesired", "%s", t.b); }
    if (!p || p->fuelAlarm != s.fuelAlarm) w.pair("FuelAlarm", "%u", s.fuelAlarm);
    if (!p || p->abUp != s.abUp) w.pair("LinkAB", "%u", s.abUp ? 1u : 0u);
    if (!p || p->abWifi != s.abWifi) w.pair("LinkWiFi", "%u", s.abWifi ? 1u : 0u);
    if (!p || p->frost != s.frost) w.pair("FrostRun", "%u", s.frost ? 1u : 0u);
    if (!p || p->lowBatt != s.lowBatt) w.pair("LowBatt", "%u", s.lowBatt ? 1u : 0u);   // the receiver's own low-battery decision (hold-off + hysteresis)
    if (s.hasExt) {
      bool pe = p && p->hasExt;
      if (!pe || p->inputV10 != s.inputV10) { T10 t(s.inputV10); w.pair("InputVoltage", "%s", t.b); }
      if (!pe || p->fanRpm20 != s.fanRpm20) w.pair("FanRPM", "%u", (unsigned)s.fanRpm20 * 20u);
      if (!pe || p->pumpHz10 != s.pumpHz10) { T10 t(s.pumpHz10); w.pair("PumpActual", "%s", t.b); }
      if (!pe || p->tempBody != s.tempBody) w.pair("TempBody", "%u", s.tempBody);
    }
  }
  if (prev && cur.cmd.seq != prev->cmd.seq) {     // live updates only
    w.pair("CmdKind", "%u", cur.cmd.kind); w.pair("CmdValue", "%d", cur.cmd.value);
    w.pair("CmdState", "%u", cur.cmd.state); w.pair("CmdSeq", "%u", cur.cmd.seq);
  }
  if (cur.rcState != (prev ? prev->rcState : 0) || cur.rcWhy != (prev ? prev->rcWhy : 0)) { w.pair("RadioCfgState", "%u", cur.rcState); w.pair("RadioCfgWhy", "%u", cur.rcWhy); }
  if (cur.setup != (prev ? prev->setup : false)) w.pair("SetupMode", "%u", cur.setup ? 1u : 0u);   // only ever sent when on (the mode is fixed for a boot)
  if (cur.hasSettings) {
    for (size_t i = 0; i < kSettingSpecCount; i++) {
      int32_t v = getSetting(cur.st, i);
      if (!prev || !prev->hasSettings || getSetting(prev->st, i) != v) w.pair(settingKey(i), "%ld", (long)v);
    }
  }
  if (cur.hasRadio) {
    const RadioInfo& r = cur.r;
    const RadioInfo* p = (prev && prev->hasRadio) ? &prev->r : nullptr;
    if (!p || p->sf != r.sf) w.pair("LoRaSF", "%u", r.sf);
    if (!p || p->bwKHz != r.bwKHz) w.pair("LoRaBW", "%u", r.bwKHz);
    if (!p || p->freqKHz != r.freqKHz) w.pair("LoRaFreq", "%u.%03u", (unsigned)(r.freqKHz / 1000), (unsigned)(r.freqKHz % 1000));
    if (!p || p->powerDbm != r.powerDbm) w.pair("LoRaPower", "%d", r.powerDbm);
    if (!p || p->cr != r.cr) w.pair("LoRaCR", "%u", r.cr);
    if (!p || p->sf != r.sf || p->bwKHz != r.bwKHz || p->freqKHz != r.freqKHz || p->powerDbm != r.powerDbm || p->cr != r.cr) {
      RadioParams rp; rp.freqHz = r.freqKHz * 1000UL; rp.bwHz = r.bwKHz * 1000UL; rp.sf = r.sf; rp.cr = r.cr; rp.powerDbm = r.powerDbm;
      LimitResult lr = checkLimits(rp);
      uint32_t at = airtimeMs(r.sf, rp.bwHz, r.cr, 48);   // the longest frame the protocol allows (AB_MAX_FRAME)
      w.pair("RlOk", "%u", lr == LimitResult::Ok ? 1u : 0u);
      w.pair("RlText", "\"%s\"", limitText(lr));
      w.pair("RlAirtime", "%lu", (unsigned long)at);
      w.pair("RlFramesHour", "%lu", (unsigned long)framesPerHourAtLaw(at));
    }
  }
  if (cur.hasLink) {
    const LinkInfo& l = cur.l;
    const LinkInfo* p = (prev && prev->hasLink) ? &prev->l : nullptr;
    if (!p || p->heard != l.heard) w.pair("LinkLoRa", "%u", l.heard ? 1u : 0u);
    if (!p || p->ageSec != l.ageSec) w.pair("LinkAge", "%lu", (unsigned long)l.ageSec);
    if (!p || p->rssi != l.rssi) w.pair("LinkRSSI", "%d", l.rssi);
    if (!p || p->snr10 != l.snr10) { T10 t(l.snr10); w.pair("LinkSNR", "%s", t.b); }
    if (!p || p->frames != l.frames) w.pair("LinkFrames", "%lu", (unsigned long)l.frames);
    if (!p || p->bad != l.bad) w.pair("LinkBad", "%lu", (unsigned long)l.bad);
    if (!p || p->dropped != l.dropped) w.pair("LinkDropped", "%lu", (unsigned long)l.dropped);
    if (!p || p->syncing != l.syncing) w.pair("LinkSync", "%u", l.syncing ? 1u : 0u);
    if (!p || p->resyncs != l.resyncs) w.pair("LinkResyncs", "%u", l.resyncs);
  }
  if (cur.hasConfig) {
    const Config& c = cur.c;
    const Config* p = (prev && prev->hasConfig) ? &prev->c : nullptr;
    if (!p || p->thermostat != c.thermostat) w.pair("Thermostat", "%u", c.thermostat);
    if (!p || p->tempMode != c.tempMode) w.pair("TempMode", "%u", c.tempMode);
    if (!p || p->thermMin10 != c.thermMin10) { T10 t(c.thermMin10); w.pair("ThermMin", "%s", t.b); }
    if (!p || p->thermMax10 != c.thermMax10) { T10 t(c.thermMax10); w.pair("ThermMax", "%s", t.b); }
    if (!p || p->thermStep != c.thermStep) w.pair("ThermStep", "%u", c.thermStep);
    if (!p || p->tempMin != c.tempMin) w.pair("TempMin", "%u", c.tempMin);
    if (!p || p->tempMax != c.tempMax) w.pair("TempMax", "%u", c.tempMax);
    if (!p || p->lowVolt10 != c.lowVolt10) { T10 t(c.lowVolt10); w.pair("LowVoltCutout", "%s", t.b); }
    if (!p || strncmp(p->sysVer, c.sysVer, sizeof c.sysVer) != 0) {
      char v[sizeof c.sysVer];
      size_t i = 0;
      for (; i < sizeof v - 1 && c.sysVer[i]; i++) v[i] = (c.sysVer[i] == '"' || c.sysVer[i] == '\\' || (unsigned char)c.sysVer[i] < 32) ? '_' : c.sysVer[i];
      v[i] = 0;
      w.pair("SysVer", "\"%s\"", v);
    }
  }
  return w.finish();
}

size_t Shadow::fullJson(char* out, size_t cap) const { return render(cur_, nullptr, out, cap); }

size_t Shadow::diffJson(char* out, size_t cap) {
  size_t n = render(cur_, &sent_, out, cap);
  if (n) sent_ = cur_;
  return n;
}

size_t logJson(const EventLog& log, char* out, size_t cap) {
  size_t n = 0;
  int w = snprintf(out, cap, "{\"LogN\":%u,\"Log\":\"", (unsigned)log.count());
  if (w < 0 || (size_t)w >= cap) return 0;
  n = (size_t)w;
  for (size_t i = 0; i < log.count(); i++) {
    const LogEntry& e = log.fromNewest(i);
    w = snprintf(out + n, cap - n, "%s%lu,%u,%d,%u,%u", i ? ";" : "", (unsigned long)e.tSec, (unsigned)e.kind, (int)e.value, (unsigned)e.result, (unsigned)e.tries);
    if (w < 0 || (size_t)w >= cap - n) return 0;
    n += (size_t)w;
  }
  w = snprintf(out + n, cap - n, "\"}");
  if (w < 0 || (size_t)w >= cap - n) return 0;
  return n + (size_t)w;
}

}  // namespace ab
