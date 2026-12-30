#pragma once
// Afterburner state table + transmit rules. Hardware independent: time is passed in.
// Feed it the Afterburner's JSON frames; ask poll() what, if anything, should go over LoRa now.
#include <stdint.h>
#include "ab_frame.h"
#include "ab_session.h"
#include "ab_json.h"

namespace ab {

// Fallbacks for the fixed-Hz limits when the heater never sends any (only used in fixed-Hz mode; the Afterburner's defaults).
static const int DEFAULT_TEMP_MIN_C = 8;
static const int DEFAULT_TEMP_MAX_C = 35;

struct RulesCfg {
  uint32_t heartbeatMs = 60000;       // snapshot at least this often
  uint32_t p1DebounceMs = 1000;       // batch TempDesired/fuel/frost/low-battery/link changes
  int16_t tempDeadband10 = 2;         // TempCurrent: 0.2 C ...
  uint32_t tempMinIntervalMs = 30000; // ... and at least this long since the last snapshot
  bool sendExt = true;                // tier-C fields (volts, fan, pump, body temp) piggyback on snapshots
  uint32_t extMinIntervalMs = 30000;
  uint8_t voltDeadband10 = 3;         // 0.3 V
  uint16_t fanDeadbandRpm = 200;
  uint8_t pumpDeadband10 = 5;         // 0.5 Hz
  uint8_t bodyDeadband = 5;           // degrees C
  uint32_t lowBattHoldMs = 10000;     // condition must hold this long before the flag changes
  float lowBattHystV = 0.2f;          // extra margin needed to clear the flag
  uint32_t echoTimeoutMs = 3000;      // heater must echo a command within this time
  uint32_t cfgQuietMs = 2000;         // send the config block only after it has been quiet this long (it arrives in several frames)
  uint32_t eventHoldMs = 500;         // merge RunState/ErrorState changes that follow each other closely into one event
  uint8_t blipErrorState = 8;         // ErrorState 8 (E-07 'no heater comms') flashes briefly in normal operation: ...
  uint32_t errorBlipHoldMs = 5000;    // ... it is only reported once it has lasted this long (0 = report at once). Leaving it is never delayed.
};

class StateTable {
 public:
  enum Kind : uint8_t { None, Config, Event, Snapshot, NoData };
  enum Echo : uint8_t { EchoNone, EchoOk, EchoResync, EchoTimeout };   // EchoResync: ask the Afterburner to resend everything, then keep waiting

  StateTable() {}
  explicit StateTable(const RulesCfg& c) : r_(c) {}
  RulesCfg& rules() { return r_; }

  void setLink(bool up);                                        // websocket to the Afterburner up/down
  void setWifi(bool up) { wifiUp_ = up; }                       // WiFi link to the Afterburner up/down
  void onPair(const char* key, size_t keyLen, const JsonValue& v);
  bool onFrame(const char* s, size_t n);                        // scan one JSON frame; false if malformed
  void requestConfig() { configDirty_ = true; configUrgent_ = true; }   // TX asked for the config block: no quiet period
  void requestStatus() { forceSnapshot_ = true; }               // TX asked for a fresh snapshot
  // True once, when a config value changed (so the caller can forward it and re-ask for the parts still missing).
  bool takeConfigChange() { bool c = cfgChanged_; cfgChanged_ = false; return c; }

  // Decide what to transmit now. Marks it as sent. Config: send fillConfig(). Event/Snapshot: send fillStatus().
  Kind poll(uint32_t nowMs);
  void fillStatus(Status& s, bool needAck) const;
  void fillConfig(ab::Config& c) const;
  Limits limits() const;                                        // valid only while the link is up and config is known

  // Wait for the heater to echo a command we forwarded.
  void expectEcho(uint32_t nowMs, uint16_t cmdCtr, uint8_t cmdId, int16_t value);
  Echo pollEcho(uint32_t nowMs, uint16_t* cmdCtrOut);

  bool abUp() const { return abUp_; }
  bool wifiUp() const { return wifiUp_; }
  bool haveA() const { return haveRun_ && haveErr_ && haveCur_ && haveDes_; }
  // The sender needs the limits and nothing else from the config block (see the comment at CFG_REQUIRED).
  bool haveConfig() const { return (cfgHave_ & CF_THERMOSTAT) && haveTempLimits(); }
  bool haveTempLimits() const { return limitsKnown(cfgHave_); }
  bool haveThermPair() const { return (cfgHave_ & (CF_THERMMIN | CF_THERMMAX)) == (CF_THERMMIN | CF_THERMMAX); }   // x0.1 C pair
  bool haveTempPair() const { return (cfgHave_ & (CF_TEMPMIN | CF_TEMPMAX)) == (CF_TEMPMIN | CF_TEMPMAX); }       // whole C pair
  // Which config values are still missing, for the log ("looking for ThermMin ThermMax ...").
  const char* missingConfig() const;
  bool lowBatt() const { return lowBatt_; }
  int runState() const { return runState_; }
  int errorState() const { return errorState_; }            // as reported (brief blips of blipErrorState filtered out)
  int errorStateRaw() const { return errRaw_; }               // what the Afterburner last said
  int tempCurrent10() const { return tempCur10_; }
  int tempDesired10() const { return tempDes10_; }

 private:
  enum : uint8_t { CF_THERMOSTAT = 1, CF_THERMMIN = 2, CF_THERMMAX = 4, CF_THERMSTEP = 8, CF_TEMPMIN = 16, CF_TEMPMAX = 32,
                   CF_TEMPMODE = 64, CF_LVC = 128 };
  // What the config block must contain for the sender to work - deliberately less than "everything":
  //  - Thermostat: tells us which pair of limits applies to TempDesired.
  //  - ONE pair of limits. Heater firmware >= 3.405 sends ThermMin/ThermMax (x0.1 C) instead of TempMin/TempMax (whole C);
  //    the Afterburner's own page accepts either and derives the other pair, so requiring both left this node waiting for
  //    a CONFIG frame that could never become complete - and the sender's UP/DOWN buttons dead with it.
  //  - ThermStep defaults to 0.5 C and TempMode to Celsius (display only), so they are never waited for.

  struct Sent {
    int16_t run = -1, err = -1, cur10 = 0, des10 = 0;
    uint8_t fuel = 0;
    bool frost = false, low = false, abUp = false, wifi = false;
    uint8_t inV10 = 0, fan20 = 0, pump10 = 0, body = 0;
  };

  static bool limitsKnown(uint8_t haveBits) {
    return ((haveBits & (CF_THERMMIN | CF_THERMMAX)) == (CF_THERMMIN | CF_THERMMAX)) ||
           ((haveBits & (CF_TEMPMIN | CF_TEMPMAX)) == (CF_TEMPMIN | CF_TEMPMAX));
  }
  void noteCfg(uint8_t bit, bool changed);
  void evalLowBatt(uint32_t now);
  bool extDue(uint32_t now) const;
  Kind send(Kind k, uint32_t now, bool ext);
  uint8_t inV10() const;
  uint8_t fan20() const;
  uint8_t pump10() const;
  uint8_t body() const;

  RulesCfg r_;
  bool abUp_ = false, wifiUp_ = false;

  // live values
  bool haveRun_ = false, haveErr_ = false, haveCur_ = false, haveDes_ = false;
  int16_t runState_ = 0, errorState_ = 0, tempCur10_ = 0, tempDes10_ = 0;
  int16_t errRaw_ = 0;
  bool errPending_ = false;
  uint32_t errSince_ = 0;
  void evalErr(uint32_t now);
  char runString_[24] = {0};
  float inputV_ = 0, glowA_ = 0, lvc_ = 0, pumpHz_ = 0;
  bool haveInV_ = false, haveLvc_ = false;
  int32_t fanRpm_ = 0, body_ = 0;
  uint8_t fuel_ = 0;
  bool frost_ = false;

  // config (tier B)
  ab::Config cfg_;
  uint8_t cfgHave_ = 0;
  bool configDirty_ = false, configUrgent_ = false, cfgChanged_ = false;
  uint16_t cfgSeq_ = 0, cfgSeqSeen_ = 0;
  uint32_t cfgQuietSince_ = 0;

  // derived low-battery flag
  bool lowBatt_ = false, lowCand_ = false;
  uint32_t lowSince_ = 0;

  // transmit bookkeeping
  Sent sent_;
  bool everSent_ = false, lastWithExt_ = false, forceSnapshot_ = false, p1Pending_ = false, evPending_ = false;
  bool noDataSent_ = false, noDataUp_ = false, noDataWifi_ = false;   // what the last NoData heartbeat said
  uint32_t lastSendMs_ = 0, lastCurSendMs_ = 0, lastExtSendMs_ = 0, p1Since_ = 0, evSince_ = 0;

  // echo watch
  bool echoActive_ = false, echoChanged_ = false, echoResynced_ = false;
  uint16_t echoCtr_ = 0;
  uint8_t echoCmd_ = 0;
  int16_t echoVal_ = 0, echoRunAtIssue_ = 0;
  uint32_t echoDeadline_ = 0;
};

}  // namespace ab
