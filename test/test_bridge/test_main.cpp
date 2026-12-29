// Host-side tests for ab_bridge. Run with:  pio test -e native
#include <unity.h>
#include <string.h>
#include <string>
#include <vector>
#include "ab_json.h"
#include "ab_state.h"

using namespace ab;

void setUp(void) {}
void tearDown(void) {}

// ---------- helpers ----------
static void collect(const char* k, size_t kl, const JsonValue& v, void* ctx) {
  std::vector<std::string>* out = static_cast<std::vector<std::string>*>(ctx);
  const char* t = v.type == JsonValue::Number ? "N" : (v.type == JsonValue::String ? "S" : "O");
  out->push_back(std::string(k, kl) + "=" + std::string(v.p, v.n) + ":" + t);
}

static void feed(StateTable& t, const char* json) { TEST_ASSERT_TRUE(t.onFrame(json, strlen(json))); }

// What the Afterburner sends to a new client (config + live values), as separate frames.
static void bringUp(StateTable& t) {
  t.setLink(true);
  feed(t, "{\"SysVer\":\"V4.0.0.22\",\"Thermostat\":1,\"TempMode\":0,\"ThermMin\":3,\"ThermMax\":34.5,\"ThermStep\":1,"
          "\"TempMin\":8,\"TempMax\":35,\"LowVoltCutout\":11.5,\"events\":[{\"a\":1},{\"b\":\"]\"}]}");
  feed(t, "{\"RunState\":0,\"RunString\":\"Stopped\",\"ErrorState\":1,\"TempCurrent\":17.4,\"TempDesired\":16.5}");
  feed(t, "{\"InputVoltage\":12.4,\"FanRPM\":0,\"PumpActual\":0,\"TempBody\":20,\"FuelAlarm\":0,\"FrostRun\":0}");
}

// Consumes the initial Config + Snapshot at t = 0.
static void settle(StateTable& t) {
  TEST_ASSERT_TRUE(t.poll(0) == StateTable::Config);
  TEST_ASSERT_TRUE(t.poll(0) == StateTable::Snapshot);
  TEST_ASSERT_TRUE(t.poll(0) == StateTable::None);
}

// ---------- JSON scanner ----------
void test_json_flat_and_nested() {
  std::vector<std::string> out;
  const char* j = " { \"RunState\" : 5 , \"RunString\":\"Run,ning \\\"x\\\"\", \"events\":[1,[2,3],{\"k\":\"]}\"}], \"TempCurrent\":-17.4,\"flag\":true }";
  TEST_ASSERT_TRUE(scanFlatJson(j, strlen(j), collect, &out));
  TEST_ASSERT_EQUAL_INT(5, (int)out.size());
  TEST_ASSERT_EQUAL_STRING("RunState=5:N", out[0].c_str());
  TEST_ASSERT_EQUAL_STRING("RunString=Run,ning \\\"x\\\":S", out[1].c_str());
  TEST_ASSERT_EQUAL_STRING("events=[1,[2,3],{\"k\":\"]}\"}]:O", out[2].c_str());
  TEST_ASSERT_EQUAL_STRING("TempCurrent=-17.4:N", out[3].c_str());
  TEST_ASSERT_EQUAL_STRING("flag=true:O", out[4].c_str());

  JsonValue v; v.type = JsonValue::Number; v.p = "17.4"; v.n = 4;
  float f = 0; int32_t i = 0;
  TEST_ASSERT_TRUE(v.toFloat(f));
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 17.4f, f);
  TEST_ASSERT_TRUE(v.toInt(i));
  TEST_ASSERT_EQUAL_INT(17, i);
}

void test_json_empty_and_malformed() {
  std::vector<std::string> out;
  TEST_ASSERT_TRUE(scanFlatJson("{}", 2, collect, &out));
  TEST_ASSERT_EQUAL_INT(0, (int)out.size());
  const char* bad[] = { "", "[1,2]", "{\"a\":1", "{\"a\" 1}", "{\"a\":}", "{\"a\":\"unterminated}", "{\"a\":1,}", "{\"a\":[1,2}" };
  for (size_t k = 0; k < sizeof bad / sizeof bad[0]; k++) {
    out.clear();
    TEST_ASSERT_FALSE(scanFlatJson(bad[k], strlen(bad[k]), collect, &out));
  }
  out.clear();                                                  // pairs before the error are still reported
  const char* part = "{\"a\":1,\"b\":2,\"c\"";
  TEST_ASSERT_FALSE(scanFlatJson(part, strlen(part), collect, &out));
  TEST_ASSERT_EQUAL_INT(2, (int)out.size());
}

// ---------- state table ----------
void test_initial_config_then_snapshot() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  TEST_ASSERT_TRUE(t.poll(0) == StateTable::None);              // nothing known yet
  bringUp(t);
  TEST_ASSERT_TRUE(t.poll(0) == StateTable::Config);
  ab::Config c;
  t.fillConfig(c);
  TEST_ASSERT_EQUAL_UINT8(1, c.thermostat);
  TEST_ASSERT_EQUAL_INT16(30, c.thermMin10);
  TEST_ASSERT_EQUAL_INT16(345, c.thermMax10);
  TEST_ASSERT_EQUAL_UINT8(1, c.thermStep);
  TEST_ASSERT_EQUAL_UINT8(8, c.tempMin);
  TEST_ASSERT_EQUAL_UINT8(35, c.tempMax);
  TEST_ASSERT_EQUAL_UINT8(115, c.lowVolt10);
  TEST_ASSERT_EQUAL_STRING("V4.0.0.22", c.sysVer);

  TEST_ASSERT_TRUE(t.poll(0) == StateTable::Snapshot);
  Status s;
  t.fillStatus(s, false);
  TEST_ASSERT_EQUAL_UINT8(0, s.runState);
  TEST_ASSERT_EQUAL_UINT8(1, s.errorState);
  TEST_ASSERT_EQUAL_INT16(174, s.tempCurrent10);
  TEST_ASSERT_EQUAL_INT16(165, s.tempDesired10);
  TEST_ASSERT_TRUE(s.abUp);
  TEST_ASSERT_TRUE(s.hasExt);
  TEST_ASSERT_EQUAL_UINT8(124, s.inputV10);
  TEST_ASSERT_EQUAL_UINT8(20, s.tempBody);
  TEST_ASSERT_TRUE(t.poll(0) == StateTable::None);
  TEST_ASSERT_TRUE(t.poll(30000) == StateTable::None);

  Limits l = t.limits();
  TEST_ASSERT_TRUE(l.valid);
  TEST_ASSERT_TRUE(l.thermostat);
  TEST_ASSERT_EQUAL_INT16(30, l.thermMin10);
  TEST_ASSERT_EQUAL_INT16(350, l.tempMax10);
  t.setLink(false);
  TEST_ASSERT_FALSE(t.limits().valid);                          // commands are refused while the heater link is down
}

void test_replayed_dump_causes_no_traffic() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  bringUp(t);
  settle(t);
  bringUp(t);                                                   // Afterburner "global reset" replays everything
  for (uint32_t now = 1000; now < 59000; now += 1000) TEST_ASSERT_TRUE(t.poll(now) == StateTable::None);
}

void test_run_state_change_is_an_event() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  bringUp(t);
  settle(t);
  feed(t, "{\"RunString\":\"Starting...\"}");
  feed(t, "{\"RunState\":1}");
  TEST_ASSERT_TRUE(t.poll(100) == StateTable::Event);
  Status s;
  t.fillStatus(s, true);
  TEST_ASSERT_EQUAL_UINT8(1, s.runState);
  TEST_ASSERT_TRUE(s.needAck);
  TEST_ASSERT_FALSE(s.hasExt);                                  // events stay short
  TEST_ASSERT_TRUE(t.poll(100) == StateTable::None);
  feed(t, "{\"RunState\":9}");
  TEST_ASSERT_TRUE(t.poll(200) == StateTable::Event);
  feed(t, "{\"ErrorState\":5}");                                // a fault
  TEST_ASSERT_TRUE(t.poll(300) == StateTable::Event);
  t.fillStatus(s, true);
  TEST_ASSERT_EQUAL_UINT8(5, s.errorState);
}

void test_temp_current_deadband_and_min_interval() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  bringUp(t);
  settle(t);
  feed(t, "{\"TempCurrent\":17.5}");                            // 0.1 C: below the deadband
  TEST_ASSERT_TRUE(t.poll(31000) == StateTable::None);
  feed(t, "{\"TempCurrent\":17.6}");                            // 0.2 C: enough, but too soon after the last packet
  TEST_ASSERT_TRUE(t.poll(5000) == StateTable::None);
  TEST_ASSERT_TRUE(t.poll(30000) == StateTable::Snapshot);
  Status s;
  t.fillStatus(s, false);
  TEST_ASSERT_EQUAL_INT16(176, s.tempCurrent10);
  TEST_ASSERT_FALSE(s.hasExt);                                  // nothing in tier C moved
}

void test_desired_temp_change_is_debounced_and_batched() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  bringUp(t);
  settle(t);
  feed(t, "{\"TempDesired\":17}");
  TEST_ASSERT_TRUE(t.poll(1000) == StateTable::None);
  TEST_ASSERT_TRUE(t.poll(1999) == StateTable::None);
  feed(t, "{\"TempDesired\":17.5}");
  TEST_ASSERT_TRUE(t.poll(2000) == StateTable::Snapshot);       // one packet with the latest value
  Status s;
  t.fillStatus(s, false);
  TEST_ASSERT_EQUAL_INT16(175, s.tempDesired10);
  TEST_ASSERT_TRUE(t.poll(2001) == StateTable::None);
}

void test_heartbeat_carries_tier_c() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  bringUp(t);
  settle(t);
  TEST_ASSERT_TRUE(t.poll(59999) == StateTable::None);
  TEST_ASSERT_TRUE(t.poll(60000) == StateTable::Snapshot);
  Status s;
  t.fillStatus(s, false);
  TEST_ASSERT_TRUE(s.hasExt);
}

void test_tier_c_piggybacks_and_never_triggers() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  bringUp(t);
  settle(t);
  feed(t, "{\"FanRPM\":2400,\"PumpActual\":2.2,\"TempBody\":95}");
  TEST_ASSERT_TRUE(t.poll(40000) == StateTable::None);          // moved a lot, but tier C alone sends nothing
  feed(t, "{\"TempCurrent\":17.9}");
  TEST_ASSERT_TRUE(t.poll(40000) == StateTable::Snapshot);      // a snapshot goes out anyway: tier C rides along
  Status s;
  t.fillStatus(s, false);
  TEST_ASSERT_TRUE(s.hasExt);
  TEST_ASSERT_EQUAL_UINT8(120, s.fanRpm20);
  TEST_ASSERT_EQUAL_UINT8(22, s.pumpHz10);
  TEST_ASSERT_EQUAL_UINT8(95, s.tempBody);

  StateTable off;
  off.rules().cfgQuietMs = 0; off.rules().eventHoldMs = 0;                                               // tier C can be switched off entirely
  off.rules().sendExt = false;
  bringUp(off);
  TEST_ASSERT_TRUE(off.poll(0) == StateTable::Config);
  TEST_ASSERT_TRUE(off.poll(0) == StateTable::Snapshot);
  Status s2;
  off.fillStatus(s2, false);
  TEST_ASSERT_FALSE(s2.hasExt);
}

void test_noisy_keys_never_send_anything_but_the_heartbeat() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  bringUp(t);
  int configs = 0, snaps = 0, events = 0;
  for (uint32_t now = 0; now <= 180000; now += 1000) {
    feed(t, (now / 1000) % 2 ? "{\"GlowCurrent\":0.07}" : "{\"GlowCurrent\":0}");
    if (now % 3000 == 0) feed(t, "{\"IP_STARSSI\":-88}");
    if (now % 5000 == 0) feed(t, "{\"PumpCount\":12345,\"SysTotalFuel\":99.5}");
    switch (t.poll(now)) {
      case StateTable::Config: configs++; break;
      case StateTable::Snapshot: snaps++; break;
      case StateTable::Event: events++; break;
      default: break;
    }
  }
  TEST_ASSERT_EQUAL_INT(1, configs);
  TEST_ASSERT_EQUAL_INT(0, events);
  TEST_ASSERT_EQUAL_INT(3, snaps);                              // t = 1 s (after the Config packet), then heartbeats at 61 s and 121 s
}

void test_low_battery_hold_hysteresis_and_glow_compensation() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  bringUp(t);
  settle(t);                                                    // cutoff 11.5 V: threshold 12.0 V with no glow current
  feed(t, "{\"InputVoltage\":11.0}");
  TEST_ASSERT_TRUE(t.poll(1000) == StateTable::None);
  TEST_ASSERT_TRUE(t.poll(10999) == StateTable::None);
  TEST_ASSERT_FALSE(t.lowBatt());                               // must hold for 10 s first
  TEST_ASSERT_TRUE(t.poll(11000) == StateTable::None);
  TEST_ASSERT_TRUE(t.lowBatt());
  TEST_ASSERT_TRUE(t.poll(12000) == StateTable::Snapshot);      // flag change goes out after the debounce
  Status s;
  t.fillStatus(s, false);
  TEST_ASSERT_TRUE(s.lowBatt);

  feed(t, "{\"InputVoltage\":12.1}");                           // above 12.0 but inside the 0.2 V hysteresis
  TEST_ASSERT_TRUE(t.poll(30000) == StateTable::None);
  TEST_ASSERT_TRUE(t.poll(50000) == StateTable::None);
  TEST_ASSERT_TRUE(t.lowBatt());
  feed(t, "{\"InputVoltage\":12.4}");
  t.poll(60000);
  t.poll(70000);
  TEST_ASSERT_FALSE(t.lowBatt());

  StateTable g;
  g.rules().cfgQuietMs = 0; g.rules().eventHoldMs = 0;                                                 // glow-plug current lowers the threshold
  bringUp(g);
  settle(g);
  feed(g, "{\"GlowCurrent\":5,\"InputVoltage\":11.6}");
  for (uint32_t now = 1000; now < 40000; now += 1000) g.poll(now);
  TEST_ASSERT_FALSE(g.lowBatt());
}

void test_link_state_is_reported() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  bringUp(t);
  settle(t);
  t.setLink(false);
  TEST_ASSERT_TRUE(t.poll(5000) == StateTable::None);
  TEST_ASSERT_TRUE(t.poll(6000) == StateTable::Snapshot);
  Status s;
  t.fillStatus(s, false);
  TEST_ASSERT_FALSE(s.abUp);
  t.setLink(true);
  TEST_ASSERT_TRUE(t.poll(7000) == StateTable::None);
  TEST_ASSERT_TRUE(t.poll(8000) == StateTable::Snapshot);
  t.fillStatus(s, false);
  TEST_ASSERT_TRUE(s.abUp);
}

void test_config_changes_and_requests() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  bringUp(t);
  settle(t);
  feed(t, "{\"ThermStep\":2}");
  TEST_ASSERT_TRUE(t.poll(100) == StateTable::Config);
  ab::Config c;
  t.fillConfig(c);
  TEST_ASSERT_EQUAL_UINT8(2, c.thermStep);
  TEST_ASSERT_TRUE(t.poll(100) == StateTable::None);
  feed(t, "{\"ThermStep\":2}");                                 // same value again: nothing
  TEST_ASSERT_TRUE(t.poll(200) == StateTable::None);
  t.requestConfig();
  TEST_ASSERT_TRUE(t.poll(300) == StateTable::Config);
  t.requestStatus();
  TEST_ASSERT_TRUE(t.poll(400) == StateTable::Snapshot);
  Status s;
  t.fillStatus(s, false);
  TEST_ASSERT_TRUE(s.hasExt);
}

// The field case this protects: heater firmware >= 3.405 sends ThermMin/ThermMax and never TempMin/TempMax. Demanding both
// pairs left the CONFIG block permanently incomplete, so it was never sent and the sender's UP/DOWN buttons never worked.
void test_newer_heater_limits_alone_are_a_complete_config() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  t.setLink(true);
  feed(t, "{\"Thermostat\":1,\"ThermMin\":3,\"ThermMax\":34.5}");   // no TempMin/TempMax, no ThermStep, no SysVer
  TEST_ASSERT_TRUE(t.haveThermPair());
  TEST_ASSERT_TRUE(t.haveTempPair());                            // derived from the pair the heater does send
  TEST_ASSERT_TRUE(t.haveConfig());
  TEST_ASSERT_TRUE(t.haveTempLimits());
  TEST_ASSERT_EQUAL_STRING("", t.missingConfig());
  ab::Config c;
  t.fillConfig(c);
  TEST_ASSERT_EQUAL_INT16(30, c.thermMin10);
  TEST_ASSERT_EQUAL_INT16(345, c.thermMax10);
  TEST_ASSERT_EQUAL_UINT8(3, c.tempMin);                         // rounded degrees, as the page keeps them
  TEST_ASSERT_EQUAL_UINT8(35, c.tempMax);
  TEST_ASSERT_EQUAL_UINT8(1, c.thermStep);                       // absent: 0.5 C, never 0
  Limits l = t.limits();
  TEST_ASSERT_TRUE(l.valid);
  TEST_ASSERT_EQUAL_INT16(345, l.thermMax10);
  TEST_ASSERT_EQUAL_UINT8(1, l.thermStep);
  TEST_ASSERT_TRUE(t.poll(0) == StateTable::Config);              // the sender gets its config now
}

void test_older_heater_limits_are_complete_too() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  t.setLink(true);
  feed(t, "{\"Thermostat\":0,\"TempMin\":8,\"TempMax\":35}");     // heater firmware < 3.405
  TEST_ASSERT_TRUE(t.haveConfig());
  TEST_ASSERT_TRUE(t.haveThermPair());                            // derived the other way for the fixed-Hz checks
  ab::Config c;
  t.fillConfig(c);
  TEST_ASSERT_EQUAL_INT16(80, c.thermMin10);
  TEST_ASSERT_EQUAL_INT16(350, c.thermMax10);
  TEST_ASSERT_EQUAL_UINT8(1, c.thermStep);
  Limits l = t.limits();
  TEST_ASSERT_FALSE(l.thermostat);
  TEST_ASSERT_EQUAL_INT16(80, l.tempMin10);
  TEST_ASSERT_EQUAL_INT16(350, l.tempMax10);
}

// Nothing that can be used as a limit pair: no CONFIG frame (the sender would take a zeroed one for real limits), but the
// STATUS side keeps working and the log names what is missing.
void test_no_limits_sends_no_config_and_names_what_is_missing() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  t.setLink(true);
  feed(t, "{\"Thermostat\":1,\"TempMode\":0,\"LowVoltCutout\":11.5}");
  TEST_ASSERT_TRUE(t.takeConfigChange());                        // a config value arrived: the caller re-asks for the rest
  TEST_ASSERT_FALSE(t.takeConfigChange());                       // ...and only once
  TEST_ASSERT_FALSE(t.haveConfig());
  TEST_ASSERT_FALSE(t.haveTempLimits());
  TEST_ASSERT_EQUAL_STRING("ThermMin/ThermMax (or TempMin/TempMax)", t.missingConfig());
  feed(t, "{\"RunState\":0,\"ErrorState\":1,\"TempCurrent\":17.4,\"TempDesired\":16.5}");
  TEST_ASSERT_TRUE(t.haveA());
  TEST_ASSERT_TRUE(t.poll(0) == StateTable::Snapshot);            // the STATUS side keeps working...
  TEST_ASSERT_TRUE(t.poll(1001) == StateTable::None);             // ...and no CONFIG frame goes out
  feed(t, "{\"ThermMin\":3}");                                    // half a pair is still nothing
  TEST_ASSERT_FALSE(t.haveConfig());
  TEST_ASSERT_EQUAL_STRING("ThermMax", t.missingConfig());
  TEST_ASSERT_TRUE(t.poll(2000) == StateTable::None);
  feed(t, "{\"ThermMax\":34.5,\"ThermStep\":1}");                // the rest turns up later (after a heater config change)
  TEST_ASSERT_TRUE(t.haveConfig());
  TEST_ASSERT_EQUAL_STRING("", t.missingConfig());
  TEST_ASSERT_TRUE(t.poll(3000) == StateTable::Config);
}

// A heater that sends no limits at all: the buttons work with guessed limits, and the receiver must still accept commands
// (using the Afterburner's defaults) rather than reject everything as "config not read".
void test_no_limits_at_all_falls_back_to_the_afterburner_defaults() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  t.setLink(true);
  feed(t, "{\"Thermostat\":1}");
  TEST_ASSERT_FALSE(t.haveConfig());
  Limits l = t.limits();
  TEST_ASSERT_FALSE(l.valid);                                    // still nothing it can safely forward a config for
  ab::Config c;
  t.fillConfig(c);
  TEST_ASSERT_EQUAL_INT16(80, c.thermMin10);
  TEST_ASSERT_EQUAL_INT16(350, c.thermMax10);
  TEST_ASSERT_EQUAL_UINT8(8, c.tempMin);
  TEST_ASSERT_EQUAL_UINT8(35, c.tempMax);
}

void test_command_echo_watch() {
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  bringUp(t);
  settle(t);
  uint16_t ctr = 0;

  t.expectEcho(1000, 33, CMD_RUNSTATE, 1);                      // start: the heater reacts with a new RunString
  TEST_ASSERT_TRUE(t.pollEcho(1100, &ctr) == StateTable::EchoNone);
  feed(t, "{\"RunString\":\"Starting...\"}");
  TEST_ASSERT_TRUE(t.pollEcho(1200, &ctr) == StateTable::EchoOk);
  TEST_ASSERT_EQUAL_UINT16(33, ctr);
  TEST_ASSERT_TRUE(t.pollEcho(1300, &ctr) == StateTable::EchoNone);

  t.expectEcho(5000, 34, CMD_RUNSTATE, 1);                      // nothing happens: resync first, then timeout
  TEST_ASSERT_TRUE(t.pollEcho(7999, &ctr) == StateTable::EchoNone);
  TEST_ASSERT_TRUE(t.pollEcho(8000, &ctr) == StateTable::EchoResync);
  TEST_ASSERT_TRUE(t.pollEcho(10999, &ctr) == StateTable::EchoNone);
  TEST_ASSERT_TRUE(t.pollEcho(11000, &ctr) == StateTable::EchoTimeout);
  TEST_ASSERT_EQUAL_UINT16(34, ctr);

  t.expectEcho(9000, 35, CMD_RUNSTATE, 0);                      // stop when already stopped: nothing to wait for
  TEST_ASSERT_TRUE(t.pollEcho(9000, &ctr) == StateTable::EchoOk);

  feed(t, "{\"RunState\":5}");
  t.expectEcho(10000, 36, CMD_RUNSTATE, 1);                     // start when already running
  TEST_ASSERT_TRUE(t.pollEcho(10000, &ctr) == StateTable::EchoOk);
  t.expectEcho(11000, 37, CMD_RUNSTATE, 0);                     // stop while running: RunState changes
  TEST_ASSERT_TRUE(t.pollEcho(11100, &ctr) == StateTable::EchoNone);
  feed(t, "{\"RunState\":7}");
  TEST_ASSERT_TRUE(t.pollEcho(11200, &ctr) == StateTable::EchoOk);

  t.expectEcho(12000, 38, CMD_TEMPDESIRED, 170);
  TEST_ASSERT_TRUE(t.pollEcho(12100, &ctr) == StateTable::EchoNone);
  feed(t, "{\"TempDesired\":17}");
  TEST_ASSERT_TRUE(t.pollEcho(12200, &ctr) == StateTable::EchoOk);
  t.expectEcho(13000, 39, CMD_TEMPDESIRED, 180);
  TEST_ASSERT_TRUE(t.pollEcho(16000, &ctr) == StateTable::EchoResync);
  TEST_ASSERT_TRUE(t.pollEcho(19000, &ctr) == StateTable::EchoTimeout);
}

void test_late_echo_is_rescued_by_the_resync() {
  // A single TempDesired press whose echo frame was lost or delayed: the refresh dump supplies the truth.
  StateTable t;
  t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  bringUp(t);
  settle(t);
  uint16_t ctr = 0;
  t.expectEcho(1000, 50, CMD_TEMPDESIRED, 195);
  TEST_ASSERT_TRUE(t.pollEcho(4000, &ctr) == StateTable::EchoResync);   // no echo after 3 s: ask for a full resend
  feed(t, "{\"TempDesired\":19.5,\"RunString\":\"Stopped\"}");        // the dump shows the heater did apply it
  TEST_ASSERT_TRUE(t.pollEcho(4500, &ctr) == StateTable::EchoOk);
  TEST_ASSERT_EQUAL_UINT16(50, ctr);

  t.expectEcho(5000, 51, CMD_RUNSTATE, 1);                      // a start that really was lost: the dump changes nothing
  TEST_ASSERT_TRUE(t.pollEcho(8000, &ctr) == StateTable::EchoResync);
  feed(t, "{\"RunState\":0,\"RunString\":\"Stopped\"}");
  TEST_ASSERT_TRUE(t.pollEcho(8500, &ctr) == StateTable::EchoNone);
  TEST_ASSERT_TRUE(t.pollEcho(11000, &ctr) == StateTable::EchoTimeout);
}


void test_config_arriving_in_pieces_is_sent_once() {
  StateTable t;                                                 // default rules: 2 s quiet period for config
  t.setLink(true);
  feed(t, "{\"Thermostat\":1,\"ThermMin\":3,\"ThermMax\":34.5,\"ThermStep\":1,\"TempMin\":8,\"TempMax\":35}");
  feed(t, "{\"RunState\":0,\"ErrorState\":1,\"TempCurrent\":17.4,\"TempDesired\":16.5}");
  TEST_ASSERT_TRUE(t.poll(0) == StateTable::None);              // complete, but wait: more config may follow
  feed(t, "{\"SysVer\":\"V4.0.0.22\",\"LowVoltCutout\":11.5}");
  TEST_ASSERT_TRUE(t.poll(1500) == StateTable::None);
  TEST_ASSERT_TRUE(t.poll(3499) == StateTable::None);
  TEST_ASSERT_TRUE(t.poll(3500) == StateTable::Config);         // 2 s after the last config value
  ab::Config c;
  t.fillConfig(c);
  TEST_ASSERT_EQUAL_STRING("V4.0.0.22", c.sysVer);
  TEST_ASSERT_EQUAL_UINT8(115, c.lowVolt10);
  TEST_ASSERT_TRUE(t.poll(3500) == StateTable::Snapshot);
  TEST_ASSERT_TRUE(t.poll(3501) == StateTable::None);
  t.requestConfig();                                            // a request from the sender skips the quiet period
  TEST_ASSERT_TRUE(t.poll(3600) == StateTable::Config);
}

void test_close_events_are_merged_and_always_acknowledged() {
  StateTable t;
  bringUp(t);
  t.rules().cfgQuietMs = 0;
  settle(t);                                                    // default eventHoldMs = 500
  feed(t, "{\"RunState\":1}");
  TEST_ASSERT_TRUE(t.poll(100) == StateTable::None);
  feed(t, "{\"ErrorState\":2}");                                // second change inside the hold
  TEST_ASSERT_TRUE(t.poll(599) == StateTable::None);
  TEST_ASSERT_TRUE(t.poll(600) == StateTable::Event);           // one event carrying both
  Status s;
  t.fillStatus(s, true);
  TEST_ASSERT_EQUAL_UINT8(1, s.runState);
  TEST_ASSERT_EQUAL_UINT8(2, s.errorState);
  TEST_ASSERT_TRUE(t.poll(601) == StateTable::None);

  feed(t, "{\"RunState\":9}");                                  // a snapshot trigger during the hold must not hide the event
  feed(t, "{\"TempDesired\":18}");
  TEST_ASSERT_TRUE(t.poll(1000) == StateTable::None);
  TEST_ASSERT_TRUE(t.poll(2000) == StateTable::Event);          // goes out as an acknowledged event, not a plain snapshot
}

void test_error_state_8_blip_is_ignored_until_it_lasts() {
  StateTable t; t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  feed(t, "{\"RunState\":5,\"ErrorState\":1,\"TempCurrent\":17.4,\"TempDesired\":16.5}");
  t.setLink(true);
  uint32_t now = 1000;
  while (t.poll(now) != StateTable::None && now < 1100) now++;       // drain the first snapshot/config
  now = 2000;
  feed(t, "{\"ErrorState\":8}");                                      // brief blip ...
  TEST_ASSERT_EQUAL(StateTable::None, t.poll(now));
  now += 1500;
  TEST_ASSERT_EQUAL(StateTable::None, t.poll(now));
  TEST_ASSERT_EQUAL(1, t.errorState());                               // still reported as OK
  TEST_ASSERT_EQUAL(8, t.errorStateRaw());
  feed(t, "{\"ErrorState\":1}");                                      // ... gone again
  now += 10;
  TEST_ASSERT_EQUAL(StateTable::None, t.poll(now));
  TEST_ASSERT_EQUAL(1, t.errorState());
  now += 20000;
  feed(t, "{\"ErrorState\":8}");                                      // a real one: stays
  t.poll(now);
  now += 4999;
  t.poll(now);
  TEST_ASSERT_EQUAL(1, t.errorState());
  now += 2;
  TEST_ASSERT_EQUAL(StateTable::Event, t.poll(now));                  // reported after 5 s
  TEST_ASSERT_EQUAL(8, t.errorState());
  feed(t, "{\"ErrorState\":1}");                                      // leaving it is immediate
  now += 1;
  TEST_ASSERT_EQUAL(StateTable::Event, t.poll(now));
  TEST_ASSERT_EQUAL(1, t.errorState());
}

void test_other_errors_are_not_held() {
  StateTable t; t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0;
  feed(t, "{\"RunState\":5,\"ErrorState\":1,\"TempCurrent\":17.4,\"TempDesired\":16.5}");
  t.setLink(true);
  uint32_t now = 1000;
  while (t.poll(now) != StateTable::None && now < 1100) now++;
  feed(t, "{\"ErrorState\":5}");
  TEST_ASSERT_EQUAL(StateTable::Event, t.poll(now + 10));
  TEST_ASSERT_EQUAL(5, t.errorState());
}


void test_wifi_state_change_triggers_a_snapshot() {
  StateTable t; t.rules().cfgQuietMs = 0; t.rules().eventHoldMs = 0; t.rules().p1DebounceMs = 0;
  feed(t, "{\"RunState\":5,\"ErrorState\":1,\"TempCurrent\":17.4,\"TempDesired\":16.5}");
  t.setLink(true); t.setWifi(true);
  uint32_t now = 1000;
  while (t.poll(now) != StateTable::None && now < 1100) now++;
  TEST_ASSERT_EQUAL(StateTable::None, t.poll(now + 10));
  t.setWifi(false);                                                   // WiFi to the Afterburner dropped
  TEST_ASSERT_EQUAL(StateTable::Snapshot, t.poll(now + 20));
  Status s; t.fillStatus(s, false);
  TEST_ASSERT_FALSE(s.abWifi);
  TEST_ASSERT_TRUE(s.abUp);
}


int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_json_flat_and_nested);
  RUN_TEST(test_json_empty_and_malformed);
  RUN_TEST(test_initial_config_then_snapshot);
  RUN_TEST(test_replayed_dump_causes_no_traffic);
  RUN_TEST(test_run_state_change_is_an_event);
  RUN_TEST(test_temp_current_deadband_and_min_interval);
  RUN_TEST(test_desired_temp_change_is_debounced_and_batched);
  RUN_TEST(test_heartbeat_carries_tier_c);
  RUN_TEST(test_tier_c_piggybacks_and_never_triggers);
  RUN_TEST(test_noisy_keys_never_send_anything_but_the_heartbeat);
  RUN_TEST(test_low_battery_hold_hysteresis_and_glow_compensation);
  RUN_TEST(test_error_state_8_blip_is_ignored_until_it_lasts);
  RUN_TEST(test_other_errors_are_not_held);
  RUN_TEST(test_wifi_state_change_triggers_a_snapshot);
  RUN_TEST(test_link_state_is_reported);
  RUN_TEST(test_config_changes_and_requests);
  RUN_TEST(test_command_echo_watch);
  RUN_TEST(test_late_echo_is_rescued_by_the_resync);
  RUN_TEST(test_config_arriving_in_pieces_is_sent_once);
  RUN_TEST(test_newer_heater_limits_alone_are_a_complete_config);
  RUN_TEST(test_older_heater_limits_are_complete_too);
  RUN_TEST(test_no_limits_sends_no_config_and_names_what_is_missing);
  RUN_TEST(test_no_limits_at_all_falls_back_to_the_afterburner_defaults);
  RUN_TEST(test_close_events_are_merged_and_always_acknowledged);
  return UNITY_END();
}
