#include <unity.h>
#include <string.h>
#include "ab_web.h"

using namespace ab;

void setUp() {}
void tearDown() {}

static Status mkStatus(uint8_t run, uint8_t err, int16_t cur, int16_t des) {
  Status s; s.runState = run; s.errorState = err; s.tempCurrent10 = cur; s.tempDesired10 = des; return s;
}
static Config mkConfig() {
  Config c; c.thermostat = 1; c.tempMode = 0; c.thermMin10 = 30; c.thermMax10 = 345; c.thermStep = 1; c.tempMin = 8; c.tempMax = 35; c.lowVolt10 = 115;
  strcpy(c.sysVer, "1.2.3"); return c;
}

void test_tables() {
  TEST_ASSERT_EQUAL_STRING("Running", runString(5));
  TEST_ASSERT_EQUAL_STRING("Stopped/Ready", runString(0));
  TEST_ASSERT_EQUAL_STRING("Heating glow plug", runString(9));
  TEST_ASSERT_EQUAL_STRING("Unknown", runString(99));
  TEST_ASSERT_EQUAL_STRING("E-00: OK", errorString(1));
  TEST_ASSERT_EQUAL_STRING("E-07: No heater comms", errorString(8));
  TEST_ASSERT_EQUAL_STRING("E-15: Crazy Pump", errorString(16));
  TEST_ASSERT_EQUAL_STRING("E-??: Unknown", errorString(17));
}

void test_full_dump_exact() {
  Shadow sh; char b[600];
  TEST_ASSERT_EQUAL(0, sh.fullJson(b, sizeof b));          // nothing known yet
  sh.onStatus(mkStatus(5, 1, 68, 190));
  size_t n = sh.fullJson(b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"RunState\":5,\"RunString\":\"Running\",\"ErrorState\":1,\"ErrorString\":\"E-00: OK\","
                           "\"TempCurrent\":6.8,\"Temp1Current\":6.8,\"TempDesired\":19.0,\"FuelAlarm\":0,\"LinkAB\":0,\"LinkWiFi\":0,\"FrostRun\":0,\"LowBatt\":0}", b);
  TEST_ASSERT_EQUAL(strlen(b), n);
  sh.onConfig(mkConfig());
  sh.fullJson(b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"Thermostat\":1,\"TempMode\":0,\"ThermMin\":3.0,\"ThermMax\":34.5,\"ThermStep\":1,\"TempMin\":8,\"TempMax\":35,\"LowVoltCutout\":11.5,\"SysVer\":\"1.2.3\"}"));
}

void test_diff_only_changes() {
  Shadow sh; char b[600];
  sh.onStatus(mkStatus(5, 1, 68, 190));
  TEST_ASSERT_TRUE(sh.diffJson(b, sizeof b) > 0);          // first diff = everything
  TEST_ASSERT_EQUAL(0, sh.diffJson(b, sizeof b));          // nothing changed
  sh.onStatus(mkStatus(5, 1, 71, 190));
  sh.diffJson(b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"TempCurrent\":7.1,\"Temp1Current\":7.1}", b);
  sh.onStatus(mkStatus(7, 1, 71, 190));
  sh.diffJson(b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"RunState\":7,\"RunString\":\"Shutting down\"}", b);   // string always travels with the state
  sh.onStatus(mkStatus(7, 8, 71, 185));
  sh.diffJson(b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"ErrorState\":8,\"ErrorString\":\"E-07: No heater comms\",\"TempDesired\":18.5}", b);
}

void test_ext_kept_and_negative_temps() {
  Shadow sh; char b[600];
  Status s = mkStatus(5, 1, -15, 190); s.hasExt = true; s.inputV10 = 124; s.fanRpm20 = 120; s.pumpHz10 = 22; s.tempBody = 95;
  sh.onStatus(s);
  sh.fullJson(b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"TempCurrent\":-1.5"));
  TEST_ASSERT_NOT_NULL(strstr(b, "\"InputVoltage\":12.4,\"FanRPM\":2400,\"PumpActual\":2.2,\"TempBody\":95"));
  sh.diffJson(b, sizeof b);
  sh.onStatus(mkStatus(5, 1, -15, 190));                    // later STATUS without tier-C: values must persist
  TEST_ASSERT_EQUAL(0, sh.diffJson(b, sizeof b));
  sh.fullJson(b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"FanRPM\":2400"));
  sh.onStatus(mkStatus(5, 1, -5, 190));
  sh.diffJson(b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"TempCurrent\":-0.5,\"Temp1Current\":-0.5}", b);
}

void test_buffer_too_small_is_safe() {
  Shadow sh; char b[40];
  sh.onStatus(mkStatus(5, 1, 68, 190));
  memset(b, 'Z', sizeof b);
  TEST_ASSERT_EQUAL(0, sh.fullJson(b, 20));
  TEST_ASSERT_EQUAL(0, sh.diffJson(b, 20));                 // nothing marked sent
  char big[600];
  TEST_ASSERT_TRUE(sh.diffJson(big, sizeof big) > 0);
}

void test_parse_allowed() {
  WebCmd c[6];
  const char* a = "{\"RunState\":1}";
  TEST_ASSERT_EQUAL(1, parseWebCommands(a, strlen(a), c, 6));
  TEST_ASSERT_EQUAL(WebCmd::Run, c[0].kind); TEST_ASSERT_EQUAL(1, c[0].value);
  const char* b = "{\"RunState\":0}";
  TEST_ASSERT_EQUAL(1, parseWebCommands(b, strlen(b), c, 6));
  TEST_ASSERT_EQUAL(0, c[0].value);
  const char* t = "{\"TempDesired\":18.5}";
  TEST_ASSERT_EQUAL(1, parseWebCommands(t, strlen(t), c, 6));
  TEST_ASSERT_EQUAL(WebCmd::Temp, c[0].kind); TEST_ASSERT_EQUAL(185, c[0].value);
  const char* t2 = "{ \"TempDesired\" : 17 }";
  TEST_ASSERT_EQUAL(1, parseWebCommands(t2, strlen(t2), c, 6));
  TEST_ASSERT_EQUAL(170, c[0].value);
}

void test_parse_local_and_blocked() {
  WebCmd c[6];
  const char* r = "{\"Refresh\":1,\"SQuery\":1,\"IQuery\":1,\"MQuery\":1}";
  TEST_ASSERT_EQUAL(1, parseWebCommands(r, strlen(r), c, 6));      // one local answer covers them all
  TEST_ASSERT_EQUAL(WebCmd::Local, c[0].kind);
  TEST_ASSERT_EQUAL_STRING("Refresh", c[0].key);
  const char* n = "{\"NVsave\":8861}";
  TEST_ASSERT_EQUAL(1, parseWebCommands(n, strlen(n), c, 6));
  TEST_ASSERT_EQUAL(WebCmd::Blocked, c[0].kind); TEST_ASSERT_EQUAL_STRING("NVsave", c[0].key);
  const char* m = "{\"RunState\":1,\"Reboot\":0,\"MPasswd\":\"x\"}";
  TEST_ASSERT_EQUAL(3, parseWebCommands(m, strlen(m), c, 6));      // the allowed pair still goes through
  TEST_ASSERT_EQUAL(WebCmd::Run, c[0].kind);
  TEST_ASSERT_EQUAL(WebCmd::Blocked, c[1].kind); TEST_ASSERT_EQUAL(WebCmd::Blocked, c[2].kind);
}

void test_parse_rejects_bad_values() {
  WebCmd c[6];
  const char* v[] = { "{\"RunState\":2}", "{\"RunState\":\"1\"}", "{\"RunState\":0.5}", "{\"TempDesired\":\"hot\"}", "{\"TempDesired\":500}", "{\"TempDesired\":-30}" };
  for (size_t i = 0; i < sizeof v / sizeof v[0]; i++) {
    TEST_ASSERT_EQUAL(1, parseWebCommands(v[i], strlen(v[i]), c, 6));
    TEST_ASSERT_EQUAL(WebCmd::Blocked, c[0].kind);
  }
}

void test_parse_malformed_and_limits() {
  WebCmd c[2];
  const char* bad = "{\"RunState\":1";
  TEST_ASSERT_EQUAL(0, parseWebCommands(bad, strlen(bad), c, 2));
  TEST_ASSERT_EQUAL(0, parseWebCommands("", 0, c, 2));
  const char* many = "{\"A\":1,\"B\":1,\"C\":1}";
  TEST_ASSERT_EQUAL(2, parseWebCommands(many, strlen(many), c, 2));   // capped at maxOut
  const char* longKey = "{\"AVeryLongKeyNameThatDoesNotFit\":1}";
  TEST_ASSERT_EQUAL(1, parseWebCommands(longKey, strlen(longKey), c, 2));
  TEST_ASSERT_EQUAL(15, strlen(c[0].key));                             // truncated, still terminated
}

void test_radio_and_link_keys() {
  Shadow sh; char b[1024];
  RadioInfo r; r.sf = 7; r.bwKHz = 125; r.freqKHz = 869525; r.powerDbm = 10; r.cr = 5;
  sh.setRadio(r);
  LinkInfo l; l.heard = true; l.ageSec = 10; l.rssi = -74; l.snr10 = 95; l.frames = 120; l.bad = 1; l.dropped = 2; l.syncing = false; l.resyncs = 3;
  sh.setLink(l);
  TEST_ASSERT_TRUE(sh.fullJson(b, sizeof b) > 0);
  TEST_ASSERT_EQUAL_STRING("{\"LoRaSF\":7,\"LoRaBW\":125,\"LoRaFreq\":869.525,\"LoRaPower\":10,\"LoRaCR\":5,\"RlOk\":1,\"RlText\":\"Within UK limits\",\"RlAirtime\":98,\"RlFramesHour\":3673,\"LinkLoRa\":1,\"LinkAge\":10,\"LinkRSSI\":-74,"
                           "\"LinkSNR\":9.5,\"LinkFrames\":120,\"LinkBad\":1,\"LinkDropped\":2,\"LinkSync\":0,\"LinkResyncs\":3}", b);
  sh.diffJson(b, sizeof b);
  l.ageSec = 15; l.frames = 121;
  sh.setLink(l);
  sh.diffJson(b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"LinkAge\":15,\"LinkFrames\":121}", b);
  Status s = mkStatus(5, 1, 68, 190); s.abUp = true; s.abWifi = false;
  sh.onStatus(s);
  sh.diffJson(b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"LinkAB\":1,\"LinkWiFi\":0"));
  s.abWifi = true; sh.onStatus(s);
  sh.diffJson(b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"LinkWiFi\":1}", b);
}


void test_parse_phone_time() {
  WebCmd c[4];
  size_t n = parseWebCommands("{\"PhoneTime\":39665}", 20, c, 4);
  TEST_ASSERT_EQUAL(1, n); TEST_ASSERT_EQUAL(WebCmd::Time, c[0].kind); TEST_ASSERT_EQUAL(39665, c[0].big);
  const char* hi = "{\"PhoneTime\":86400}";
  n = parseWebCommands(hi, strlen(hi), c, 4);
  TEST_ASSERT_EQUAL(1, n); TEST_ASSERT_EQUAL(WebCmd::Blocked, c[0].kind);       // out of range
  const char* neg = "{\"PhoneTime\":-5}";
  n = parseWebCommands(neg, strlen(neg), c, 4);
  TEST_ASSERT_EQUAL(WebCmd::Blocked, c[0].kind);
  const char* both = "{\"PhoneTime\":0,\"RunState\":1}";
  n = parseWebCommands(both, strlen(both), c, 4);
  TEST_ASSERT_EQUAL(2, n); TEST_ASSERT_EQUAL(WebCmd::Time, c[0].kind); TEST_ASSERT_EQUAL(0, c[0].big); TEST_ASSERT_EQUAL(WebCmd::Run, c[1].kind);
}

void test_low_batt_and_cmd_feedback() {
  Shadow sh; char b[600];
  Status st = mkStatus(5, 1, 68, 190); st.lowBatt = true;
  sh.onStatus(st); sh.onConfig(mkConfig());
  size_t n = sh.fullJson(b, sizeof b);
  TEST_ASSERT_TRUE(n > 0 && strstr(b, "\"LowBatt\":1") != nullptr);
  TEST_ASSERT_TRUE(strstr(b, "CmdSeq") == nullptr);              // a Refresh dump never replays a command result
  sh.diffJson(b, sizeof b);
  TEST_ASSERT_EQUAL(0, sh.diffJson(b, sizeof b));
  st.lowBatt = false; sh.onStatus(st);
  n = sh.diffJson(b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"LowBatt\":0}", b);
  sh.setCmd(2, CmdFeedback::Sending, 195);
  n = sh.diffJson(b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"CmdKind\":2,\"CmdValue\":195,\"CmdState\":1,\"CmdSeq\":1}", b);
  TEST_ASSERT_EQUAL(0, sh.diffJson(b, sizeof b));
  sh.setCmd(2, CmdFeedback::Acked, 195);                         // same command, new state: a new seq so the page reacts
  sh.diffJson(b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"CmdKind\":2,\"CmdValue\":195,\"CmdState\":2,\"CmdSeq\":2}", b);
  sh.setCmd(1, CmdFeedback::Unconfirmed, 0);
  sh.diffJson(b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"CmdKind\":1,\"CmdValue\":0,\"CmdState\":4,\"CmdSeq\":3}", b);
}

void test_settings_parse_and_render() {
  WebCmd c[6];
  size_t n = parseWebCommands("{\"SetSessionS\":45}", 19, c, 6);
  TEST_ASSERT_EQUAL(1, n); TEST_ASSERT_EQUAL(WebCmd::Setting, c[0].kind); TEST_ASSERT_EQUAL(45, c[0].big);
  TEST_ASSERT_EQUAL_STRING("SetSessionS", c[0].key);
  const char* a = "{\"SetLedPct\":30,\"SetEventLog\":0}";
  n = parseWebCommands(a, strlen(a), c, 6);
  TEST_ASSERT_EQUAL(2, n); TEST_ASSERT_EQUAL(WebCmd::Setting, c[1].kind);
  const char* d = "{\"SetDefaults\":1}";
  n = parseWebCommands(d, strlen(d), c, 6);
  TEST_ASSERT_EQUAL(1, n); TEST_ASSERT_EQUAL(WebCmd::Setting, c[0].kind); TEST_ASSERT_EQUAL_STRING("SetDefaults", c[0].key);
  const char* d0 = "{\"SetDefaults\":0}";
  n = parseWebCommands(d0, strlen(d0), c, 6);
  TEST_ASSERT_EQUAL(WebCmd::Blocked, c[0].kind);
  const char* frac = "{\"SetSessionS\":45.5}";                       // whole numbers only
  n = parseWebCommands(frac, strlen(frac), c, 6);
  TEST_ASSERT_EQUAL(WebCmd::Blocked, c[0].kind);
  const char* unk = "{\"SetRadioPower\":20}";                        // radio changes are not a page setting (yet)
  n = parseWebCommands(unk, strlen(unk), c, 6);
  TEST_ASSERT_EQUAL(WebCmd::Blocked, c[0].kind);
  // render: full dump has every setting, a diff only the changed one
  Shadow sh; char b[700];
  Settings st; sh.setSettings(st); sh.onStatus(mkStatus(5, 1, 68, 190)); sh.onConfig(mkConfig());
  sh.fullJson(b, sizeof b);
  TEST_ASSERT_TRUE(strstr(b, "\"SetSessionS\":30") && strstr(b, "\"SetApIdleMin\":5") && strstr(b, "\"SetLedPct\":16") &&
                   strstr(b, "\"SetLongPressMs\":1500") && strstr(b, "\"SetConfirmS\":5") && strstr(b, "\"SetEventLog\":1"));
  sh.diffJson(b, sizeof b);
  st.ledPct = 50; sh.setSettings(st);
  sh.diffJson(b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"SetLedPct\":50}", b);
}

void test_radio_limit_keys() {
  Shadow sh; char b[700];
  RadioInfo r; r.sf = 7; r.bwKHz = 125; r.freqKHz = 868100; r.powerDbm = 10; r.cr = 5;
  sh.setRadio(r); sh.onStatus(mkStatus(5, 1, 68, 190));
  sh.fullJson(b, sizeof b);
  TEST_ASSERT_TRUE(strstr(b, "\"RlOk\":0") && strstr(b, "Outside 869.4-869.65 MHz"));
}

void test_setup_mode_key() {
  Shadow sh; char b[700];
  sh.onStatus(mkStatus(5, 1, 68, 190)); sh.onConfig(mkConfig());
  sh.fullJson(b, sizeof b);
  TEST_ASSERT_TRUE(strstr(b, "SetupMode") == nullptr);           // normal mode: the key is absent
  sh.diffJson(b, sizeof b);
  sh.setSetupMode(true);
  sh.diffJson(b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"SetupMode\":1}", b);
  TEST_ASSERT_EQUAL(0, sh.diffJson(b, sizeof b));
  sh.fullJson(b, sizeof b);                                      // a reconnecting page learns it from the Refresh dump too
  TEST_ASSERT_TRUE(strstr(b, "\"SetupMode\":1") != nullptr);
  sh.setCmd(2, CmdFeedback::SetupMode, 195);
  sh.diffJson(b, sizeof b);
  TEST_ASSERT_TRUE(strstr(b, "\"CmdState\":6") != nullptr);
}

void test_log_request_and_json() {
  WebCmd c[6];
  const char* q = "{\"LogQuery\":1}";
  size_t n = parseWebCommands(q, strlen(q), c, 6);
  TEST_ASSERT_EQUAL(1, n); TEST_ASSERT_EQUAL(WebCmd::LogReq, c[0].kind);
  const char* q0 = "{\"LogQuery\":0}";
  n = parseWebCommands(q0, strlen(q0), c, 6);
  TEST_ASSERT_EQUAL(WebCmd::Blocked, c[0].kind);
  EventLog log; char b[600];
  size_t m = logJson(log, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"LogN\":0,\"Log\":\"\"}", b);
  TEST_ASSERT_EQUAL(strlen(b), m);
  log.add(LogEntry::Run, 1, LogEntry::Queued, 0, 3);
  log.add(LogEntry::Run, 1, LogEntry::Acked, 1, 4);
  log.add(LogEntry::Temp, -35, LogEntry::Unconfirmed, 4, 20);
  m = logJson(log, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"LogN\":3,\"Log\":\"20,2,-35,3,4;4,1,1,1,1;3,1,1,0,0\"}", b);   // newest first
  TEST_ASSERT_EQUAL(strlen(b), m);
  for (int i = 0; i < 40; i++) log.add(LogEntry::Temp, 195, LogEntry::Acked, 1, 1000 + i);          // wraps at 25 entries
  m = logJson(log, b, sizeof b);
  TEST_ASSERT_TRUE(m > 0 && strstr(b, "\"LogN\":25") != nullptr);
  TEST_ASSERT_TRUE(m < 600);                                                                          // the longest case fits the sender's buffer
  TEST_ASSERT_EQUAL(0, logJson(log, b, 40));                                                          // too small: nothing, no overflow
  TEST_ASSERT_EQUAL(0, logJson(log, b, 5));
}

void test_radio_keys() {
  WebCmd c[6];
  const char* m = "{\"RadioFreq\":869525,\"RadioBW\":125,\"RadioSF\":11,\"RadioCR\":5,\"RadioPower\":14,\"RadioApply\":1}";
  size_t n = parseWebCommands(m, strlen(m), c, 6);
  TEST_ASSERT_EQUAL(6, n);
  for (size_t i = 0; i < n; i++) TEST_ASSERT_EQUAL(WebCmd::Radio, c[i].kind);
  TEST_ASSERT_EQUAL_STRING("RadioFreq", c[0].key); TEST_ASSERT_EQUAL(869525, c[0].big);
  TEST_ASSERT_EQUAL_STRING("RadioSF", c[2].key); TEST_ASSERT_EQUAL(11, c[2].big);
  TEST_ASSERT_EQUAL_STRING("RadioApply", c[5].key); TEST_ASSERT_EQUAL(1, c[5].big);
  const char* two = "{\"RadioApply\":2}"; n = parseWebCommands(two, strlen(two), c, 6); TEST_ASSERT_EQUAL(WebCmd::Radio, c[0].kind);
  const char* bad = "{\"RadioApply\":3}"; n = parseWebCommands(bad, strlen(bad), c, 6); TEST_ASSERT_EQUAL(WebCmd::Blocked, c[0].kind);
  const char* df = "{\"RadioDefaults\":1}"; n = parseWebCommands(df, strlen(df), c, 6); TEST_ASSERT_EQUAL(WebCmd::Radio, c[0].kind);
  const char* df0 = "{\"RadioDefaults\":0}"; n = parseWebCommands(df0, strlen(df0), c, 6); TEST_ASSERT_EQUAL(WebCmd::Blocked, c[0].kind);
  const char* fr = "{\"RadioSF\":9.5}"; n = parseWebCommands(fr, strlen(fr), c, 6); TEST_ASSERT_EQUAL(WebCmd::Blocked, c[0].kind);
  const char* un = "{\"RadioSync\":1}"; n = parseWebCommands(un, strlen(un), c, 6); TEST_ASSERT_EQUAL(WebCmd::Blocked, c[0].kind);
  // progress keys: diff only, and a Refresh dump carries the state (a page that reconnects mid-change sees it)
  Shadow sh; char b[700];
  sh.onStatus(mkStatus(5, 1, 68, 190)); sh.onConfig(mkConfig());
  sh.fullJson(b, sizeof b);
  TEST_ASSERT_TRUE(strstr(b, "RadioCfgState") == nullptr);
  sh.diffJson(b, sizeof b);
  sh.setRadioCfg(3, 0); sh.diffJson(b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"RadioCfgState\":3,\"RadioCfgWhy\":0}", b);
  sh.fullJson(b, sizeof b); TEST_ASSERT_TRUE(strstr(b, "\"RadioCfgState\":3") != nullptr);
  sh.setRadioCfg(5, 2); sh.diffJson(b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("{\"RadioCfgState\":5,\"RadioCfgWhy\":2}", b);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_tables);
  RUN_TEST(test_full_dump_exact);
  RUN_TEST(test_diff_only_changes);
  RUN_TEST(test_ext_kept_and_negative_temps);
  RUN_TEST(test_buffer_too_small_is_safe);
  RUN_TEST(test_parse_allowed);
  RUN_TEST(test_parse_local_and_blocked);
  RUN_TEST(test_parse_rejects_bad_values);
  RUN_TEST(test_parse_malformed_and_limits);
  RUN_TEST(test_radio_and_link_keys);
  RUN_TEST(test_parse_phone_time);
  RUN_TEST(test_low_batt_and_cmd_feedback);
  RUN_TEST(test_settings_parse_and_render);
  RUN_TEST(test_radio_limit_keys);
  RUN_TEST(test_setup_mode_key);
  RUN_TEST(test_log_request_and_json);
  RUN_TEST(test_radio_keys);
  return UNITY_END();
}
