#include <unity.h>
#include <string.h>
#include "ab_settings.h"
#include "ab_radio.h"
using namespace ab;
void setUp() {}
void tearDown() {}

void test_defaults_in_range() {
  Settings s; Settings c = s; clampSettings(c);
  TEST_ASSERT_TRUE(settingsEqual(s, c));
}
void test_set_ok_and_range() {
  Settings s;
  TEST_ASSERT_EQUAL((int)SetResult::Ok, (int)setSetting(s, "SetSessionS", 11, 60));
  TEST_ASSERT_EQUAL(60, s.sessionS);
  TEST_ASSERT_EQUAL((int)SetResult::OutOfRange, (int)setSetting(s, "SetSessionS", 11, 5));
  TEST_ASSERT_EQUAL((int)SetResult::OutOfRange, (int)setSetting(s, "SetSessionS", 11, 601));
  TEST_ASSERT_EQUAL(60, s.sessionS);                         // refused values change nothing
  TEST_ASSERT_EQUAL((int)SetResult::Ok, (int)setSetting(s, "SetApIdleMin", 12, 0));
  TEST_ASSERT_EQUAL(0, s.apIdleMin);
  TEST_ASSERT_EQUAL((int)SetResult::Ok, (int)setSetting(s, "SetEventLog", 11, 0));
  TEST_ASSERT_TRUE(!s.eventLog);
  TEST_ASSERT_EQUAL((int)SetResult::OutOfRange, (int)setSetting(s, "SetEventLog", 11, 2));
}
void test_unknown_and_prefix_keys() {
  Settings s;
  TEST_ASSERT_EQUAL((int)SetResult::Unknown, (int)setSetting(s, "SetNothing", 10, 1));
  TEST_ASSERT_EQUAL((int)SetResult::Unknown, (int)setSetting(s, "SetSession", 10, 60));     // prefix of a real key
  TEST_ASSERT_EQUAL((int)SetResult::Unknown, (int)setSetting(s, "SetSessionSX", 12, 60));
}
void test_clamp_after_bad_load() {
  Settings s; s.sessionS = 5000; s.ledPct = 250; s.longPressMs = 10; s.confirmS = 0; s.apIdleMin = 9999;
  clampSettings(s);
  TEST_ASSERT_EQUAL(600, s.sessionS); TEST_ASSERT_EQUAL(100, s.ledPct); TEST_ASSERT_EQUAL(800, s.longPressMs);
  TEST_ASSERT_EQUAL(2, s.confirmS); TEST_ASSERT_EQUAL(120, s.apIdleMin);
}
void test_get_and_keys_agree() {
  Settings s;
  for (size_t i = 0; i < kSettingSpecCount; i++) {
    Settings t = s;
    TEST_ASSERT_EQUAL((int)SetResult::Ok, (int)setSetting(t, settingKey(i), strlen(settingKey(i)), getSetting(s, i)));
    TEST_ASSERT_TRUE(settingsEqual(s, t));
  }
}
void test_airtime_known_values() {
  TEST_ASSERT_EQUAL(57, airtimeMs(7, 125000, 5, 20));        // 56.6 ms
  TEST_ASSERT_EQUAL(1319, airtimeMs(12, 125000, 5, 20));     // 1318.9 ms, low data rate optimise on
  TEST_ASSERT_EQUAL(0, airtimeMs(5, 125000, 5, 20));
  TEST_ASSERT_TRUE(airtimeMs(9, 125000, 5, 20) > airtimeMs(8, 125000, 5, 20));
  TEST_ASSERT_TRUE(airtimeMs(7, 250000, 5, 20) < airtimeMs(7, 125000, 5, 20));
}
void test_limits() {
  RadioParams p;                                              // 869.525 MHz, 125 kHz, 10 dBm
  TEST_ASSERT_EQUAL((int)LimitResult::Ok, (int)checkLimits(p));
  p.freqHz = 868100000; TEST_ASSERT_EQUAL((int)LimitResult::OutsideBand, (int)checkLimits(p));
  p.freqHz = 869400000 + 62500; TEST_ASSERT_EQUAL((int)LimitResult::Ok, (int)checkLimits(p));     // exactly at the low edge
  p.freqHz = 869400000 + 62499; TEST_ASSERT_EQUAL((int)LimitResult::OutsideBand, (int)checkLimits(p));
  p.freqHz = 869650000 - 62500; TEST_ASSERT_EQUAL((int)LimitResult::Ok, (int)checkLimits(p));     // exactly at the high edge
  p.freqHz = 869650000 - 62499; TEST_ASSERT_EQUAL((int)LimitResult::OutsideBand, (int)checkLimits(p));
  p.freqHz = 869525000; p.bwHz = 250000; TEST_ASSERT_EQUAL((int)LimitResult::Ok, (int)checkLimits(p));   // the whole 250 kHz band
  p.bwHz = 500000; TEST_ASSERT_EQUAL((int)LimitResult::OutsideBand, (int)checkLimits(p));
  p.bwHz = 125000; p.powerDbm = 22; TEST_ASSERT_EQUAL((int)LimitResult::Ok, (int)checkLimits(p));
  p.powerDbm = 30; TEST_ASSERT_EQUAL((int)LimitResult::TooMuchPower, (int)checkLimits(p));
  p.powerDbm = 22; TEST_ASSERT_EQUAL((int)LimitResult::TooMuchPower, (int)checkLimits(p, 8));          // 22 + 8 - 2.2 > 27
  p.sf = 13; TEST_ASSERT_EQUAL((int)LimitResult::BadParams, (int)checkLimits(p));
}
void test_hardware_and_allowed() {
  RadioParams p; p.powerDbm = 14;
  TEST_ASSERT_TRUE(hardwareOk(p) && radioAllowed(p));
  p.sf = 6; TEST_ASSERT_TRUE(!hardwareOk(p)); p.sf = 12; TEST_ASSERT_TRUE(radioAllowed(p)); p.sf = 13; TEST_ASSERT_TRUE(!radioAllowed(p));
  p.sf = 9; p.bwHz = 250000; TEST_ASSERT_TRUE(radioAllowed(p));
  p.bwHz = 62500; TEST_ASSERT_TRUE(!hardwareOk(p)); p.bwHz = 500000; TEST_ASSERT_TRUE(!radioAllowed(p));
  p.bwHz = 125000; p.powerDbm = 1; TEST_ASSERT_TRUE(!hardwareOk(p)); p.powerDbm = 17; TEST_ASSERT_TRUE(radioAllowed(p)); p.powerDbm = 18; TEST_ASSERT_TRUE(!radioAllowed(p));
  p.powerDbm = 14; p.freqHz = 869525500; TEST_ASSERT_TRUE(!radioAllowed(p));        // not a whole kHz
  p.freqHz = 868100000; TEST_ASSERT_TRUE(hardwareOk(p) && !radioAllowed(p));        // fine for the module, outside the UK band we allow
}
void test_duty_budget() {
  TEST_ASSERT_EQUAL(360000, lawMsPerHour());
  TEST_ASSERT_EQUAL(6315, framesPerHourAtLaw(57));
  TEST_ASSERT_EQUAL(0, framesPerHourAtLaw(0));
}
int main() {
  UNITY_BEGIN();
  RUN_TEST(test_defaults_in_range); RUN_TEST(test_set_ok_and_range); RUN_TEST(test_unknown_and_prefix_keys);
  RUN_TEST(test_clamp_after_bad_load); RUN_TEST(test_get_and_keys_agree); RUN_TEST(test_airtime_known_values);
  RUN_TEST(test_limits); RUN_TEST(test_duty_budget); RUN_TEST(test_hardware_and_allowed);
  return UNITY_END();
}
