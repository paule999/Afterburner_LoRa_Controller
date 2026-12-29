#include <unity.h>
#include <string.h>
#include "ab_bootguard.h"
using namespace ab;
void setUp() {}
void tearDown() {}
static BootState garbage() { BootState s; memset(&s, 0xA5, sizeof s); return s; }

void test_first_power_up_is_normal_and_arms() {
  BootState s = garbage();
  TEST_ASSERT_EQUAL((int)BootDecision::Normal, (int)bootDecide(s, BootReason::PowerOrReset, false));
  TEST_ASSERT_EQUAL(1, s.armed); TEST_ASSERT_EQUAL(1, s.unstable);
}
void test_double_reset() {
  BootState s = garbage();
  bootDecide(s, BootReason::PowerOrReset, false);                // first reset arms
  bootTick(s, 800);                                              // reset again before 2 s
  TEST_ASSERT_EQUAL((int)BootDecision::SetupDoubleReset, (int)bootDecide(s, BootReason::PowerOrReset, false));
  TEST_ASSERT_EQUAL(0, s.armed);
  // and the setup boot itself does not leave it armed: one more reset is a normal start
  bootTick(s, 100);
  TEST_ASSERT_EQUAL((int)BootDecision::Normal, (int)bootDecide(s, BootReason::PowerOrReset, false));
}
void test_slow_second_reset_is_not_double() {
  BootState s = garbage();
  bootDecide(s, BootReason::PowerOrReset, false);
  bootTick(s, 2500);                                             // ran past the window: disarmed, and stable
  TEST_ASSERT_EQUAL(0, s.armed);
  TEST_ASSERT_EQUAL((int)BootDecision::Normal, (int)bootDecide(s, BootReason::PowerOrReset, false));
}
void test_enter_held_at_power_up() {
  BootState s = garbage();
  TEST_ASSERT_EQUAL((int)BootDecision::SetupButton, (int)bootDecide(s, BootReason::PowerOrReset, true));
  BootState t = garbage(); bootDecide(t, BootReason::PowerOrReset, false); bootTick(t, 6000);
  TEST_ASSERT_EQUAL((int)BootDecision::SetupButton, (int)bootDecide(t, BootReason::PowerOrReset, true));
}
void test_deep_sleep_wake_is_never_setup() {
  BootState s = garbage();
  bootDecide(s, BootReason::PowerOrReset, false);                // armed
  TEST_ASSERT_EQUAL((int)BootDecision::Normal, (int)bootDecide(s, BootReason::DeepSleepWake, false));
  TEST_ASSERT_EQUAL(0, s.armed);                                 // a wake clears it: reset after a wake cannot be a "double"
  TEST_ASSERT_EQUAL((int)BootDecision::Normal, (int)bootDecide(s, BootReason::DeepSleepWake, true));       // ENTER held to wake: the prompt, not setup
  for (int i = 0; i < 20; i++) TEST_ASSERT_EQUAL((int)BootDecision::Normal, (int)bootDecide(s, BootReason::DeepSleepWake, false));
}
void test_software_restart_not_counted() {
  BootState s = garbage();
  for (int i = 0; i < 20; i++) TEST_ASSERT_EQUAL((int)BootDecision::Normal, (int)bootDecide(s, BootReason::Software, false));
  TEST_ASSERT_EQUAL(0, s.unstable);
}
void test_boot_loop() {
  BootState s = garbage();
  bootDecide(s, BootReason::Crash, false);
  for (int i = 0; i < 3; i++) TEST_ASSERT_EQUAL((int)BootDecision::Normal, (int)bootDecide(s, BootReason::Crash, false));
  TEST_ASSERT_EQUAL((int)BootDecision::SetupBootLoop, (int)bootDecide(s, BootReason::Crash, false));   // 5th boot in a row
  TEST_ASSERT_EQUAL(0, s.unstable);
  TEST_ASSERT_EQUAL(0, s.armed);
}
void test_crash_never_arms_and_stable_boot_resets_the_count() {
  BootState s = garbage();
  bootDecide(s, BootReason::Crash, false);
  TEST_ASSERT_EQUAL(0, s.armed);
  for (int i = 0; i < 3; i++) bootDecide(s, BootReason::Crash, false);
  bootTick(s, 5000);                                             // this boot ran 5 s: the loop is over
  TEST_ASSERT_EQUAL(0, s.unstable);
  for (int i = 0; i < 3; i++) TEST_ASSERT_EQUAL((int)BootDecision::Normal, (int)bootDecide(s, BootReason::Crash, false));
}
void test_quick_resets_hit_boot_loop_limit_only_after_double_reset_chance() {
  BootState s = garbage();
  bootDecide(s, BootReason::PowerOrReset, false);                // 1: arms
  TEST_ASSERT_EQUAL((int)BootDecision::SetupDoubleReset, (int)bootDecide(s, BootReason::PowerOrReset, false));   // 2: setup
}
void test_decision_text() {
  TEST_ASSERT_TRUE(strlen(bootDecisionText(BootDecision::SetupBootLoop)) > 5);
}
int main() {
  UNITY_BEGIN();
  RUN_TEST(test_first_power_up_is_normal_and_arms); RUN_TEST(test_double_reset); RUN_TEST(test_slow_second_reset_is_not_double);
  RUN_TEST(test_enter_held_at_power_up); RUN_TEST(test_deep_sleep_wake_is_never_setup); RUN_TEST(test_software_restart_not_counted);
  RUN_TEST(test_boot_loop); RUN_TEST(test_crash_never_arms_and_stable_boot_resets_the_count);
  RUN_TEST(test_quick_resets_hit_boot_loop_limit_only_after_double_reset_chance); RUN_TEST(test_decision_text);
  return UNITY_END();
}
