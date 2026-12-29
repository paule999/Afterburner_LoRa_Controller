#include <unity.h>
#include <string.h>
#include "ab_ui.h"

using namespace ab;

void setUp() {}
void tearDown() {}

typedef ButtonDecoder BD;

// Feeds a press of `holdMs` starting at t; returns the events seen as a string like "S" or "L".
static void press(BD& b, uint32_t& t, uint32_t holdMs, char* ev) {
  size_t n = 0; ev[0] = 0;
  uint32_t end = t + holdMs;
  for (; t < end; t += 5) { BD::Event e = b.update(true, t); if (e) ev[n++] = e == BD::Short ? 'S' : 'L'; }
  for (uint32_t e2 = t + 100; t < e2; t += 5) { BD::Event e = b.update(false, t); if (e) ev[n++] = e == BD::Short ? 'S' : 'L'; }
  ev[n] = 0;
}

void test_button_short_long_debounce() {
  BD b; char ev[8]; uint32_t t = 1000;
  press(b, t, 200, ev);  TEST_ASSERT_EQUAL_STRING("S", ev);
  press(b, t, 20, ev);   TEST_ASSERT_EQUAL_STRING("", ev);          // contact bounce shorter than the debounce time
  press(b, t, 1800, ev); TEST_ASSERT_EQUAL_STRING("L", ev);         // long fires once, release reports nothing
  press(b, t, 1400, ev); TEST_ASSERT_EQUAL_STRING("S", ev);         // just under the long time
  // bouncing contact: down/up/down quickly counts as one press
  BD c; uint32_t u = 0; int shorts = 0;
  bool lv[] = {1,0,1,0,1,1,1,1,1,1,1,1,0,0,0,0,0,0,0,0};
  for (bool l : lv) { if (c.update(l, u) == BD::Short) shorts++; u += 5; }
  for (int i = 0; i < 20; i++) { if (c.update(false, u) == BD::Short) shorts++; u += 5; }
  TEST_ASSERT_EQUAL(1, shorts);
}

void test_button_primed_hold() {
  BD b; b.setLongMs(1500); b.primeHeld(1000);
  BD::Event e = BD::None; uint32_t t = 1000;
  for (; t < 2400; t += 5) e = b.update(true, t);
  TEST_ASSERT_EQUAL(BD::None, e);
  bool got = false;
  for (; t < 2700; t += 5) if (b.update(true, t) == BD::Long) got = true;
  TEST_ASSERT_TRUE(got);
}

static UiInputs good() {
  UiInputs in; in.haveStatus = true; in.haveConfig = true; in.runState = 5; in.errorState = 1;
  in.tempCurrent10 = 60; in.tempDesired10 = 190; in.hasVolts = true; in.inputV10 = 137;
  in.abUp = in.abWifi = true; in.heardRx = true; in.rssi = -75; in.thermStep = 1; in.thermMin10 = 30; in.thermMax10 = 345;
  return in;
}
static UiLogic fresh(uint32_t now = 0) { UiLogic u; u.begin(now, BTN_COUNT, false); return u; }
static const BD::Event S = BD::Short, L = BD::Long;

void test_first_press_after_button_wake_only_wakes() {
  UiLogic u; u.begin(0, BTN_UP, true);                 // woken by UP, still held
  UiInputs in = good();
  UiAction a = u.onButton(BTN_UP, S, in, 1000);        // its release
  TEST_ASSERT_EQUAL(UiAction::None, a.kind);
  a = u.onButton(BTN_UP, S, in, 2000);                 // now it acts, but the send waits for the presses to stop
  TEST_ASSERT_EQUAL(UiAction::None, a.kind);
  a = u.tick(in, 2800);
  TEST_ASSERT_EQUAL(UiAction::SendTemp, a.kind);
  TEST_ASSERT_EQUAL(195, a.value);
}

void test_wake_press_already_released_is_not_swallowed_twice() {
  UiLogic u; u.begin(0, BTN_UP, false);                // quick tap, finished before boot completed
  UiAction a = u.onButton(BTN_UP, S, good(), 1000);
  TEST_ASSERT_EQUAL(UiAction::None, a.kind);
  TEST_ASSERT_EQUAL(UiAction::SendTemp, u.tick(good(), 1800).kind);
  UiLogic p = fresh();                                 // power-up: also armed
  p.onButton(BTN_DOWN, S, good(), 100);
  TEST_ASSERT_EQUAL(UiAction::SendTemp, p.tick(good(), 900).kind);
}

void test_double_tap_toggles_access_point() {
  UiInputs in = good();
  UiLogic u = fresh();
  TEST_ASSERT_EQUAL(UiAction::None, u.onButton(BTN_ENTER, S, in, 1000).kind);          // one tap: nothing
  TEST_ASSERT_EQUAL(SCR_WAKE, u.screen());
  TEST_ASSERT_EQUAL(UiAction::ApOn, u.onButton(BTN_ENTER, S, in, 1400).kind);          // second tap within 0.5 s
  TEST_ASSERT_EQUAL(UiAction::None, u.onButton(BTN_ENTER, S, in, 1700).kind);          // a third tap starts a new pair
  TEST_ASSERT_EQUAL(UiAction::ApOn, u.onButton(BTN_ENTER, S, in, 2000).kind);
  UiInputs on = good(); on.apOn = true;
  u.onButton(BTN_ENTER, S, on, 5000);
  TEST_ASSERT_EQUAL(UiAction::ApOff, u.onButton(BTN_ENTER, S, on, 5300).kind);
  u.onButton(BTN_ENTER, S, in, 9000);                                                   // taps too far apart
  TEST_ASSERT_EQUAL(UiAction::None, u.onButton(BTN_ENTER, S, in, 9600).kind);
  u.onButton(BTN_ENTER, S, in, 20000);                                                  // another button in between breaks the pair
  u.onButton(BTN_UP, S, in, 20100);
  TEST_ASSERT_EQUAL(UiAction::None, u.onButton(BTN_ENTER, S, in, 20200).kind);
}

void test_held_enter_from_sleep_opens_prompt() {
  UiLogic u; u.begin(0, BTN_ENTER, true);
  UiAction a = u.onButton(BTN_ENTER, L, good(), 1500);       // woken by ENTER and still held: carries on to the prompt
  TEST_ASSERT_EQUAL(UiAction::None, a.kind);
  TEST_ASSERT_EQUAL(SCR_CONFIRM, u.screen());
  UiLogic t; t.begin(0, BTN_ENTER, true);                    // a tap that wakes it is only a wake
  TEST_ASSERT_EQUAL(UiAction::None, t.onButton(BTN_ENTER, S, good(), 300).kind);
  TEST_ASSERT_EQUAL(SCR_WAKE, t.screen());
  UiLogic v; v.begin(0, BTN_UP, true);                       // a long UP as the wake press is just a wake
  TEST_ASSERT_EQUAL(UiAction::None, v.onButton(BTN_UP, L, good(), 1200).kind);
  TEST_ASSERT_EQUAL(SCR_WAKE, v.screen());
}

void test_confirm_start_and_stop() {
  UiInputs in = good();
  UiLogic u = fresh();
  TEST_ASSERT_EQUAL(UiAction::None, u.onButton(BTN_ENTER, L, in, 100).kind);
  TEST_ASSERT_EQUAL(SCR_CONFIRM, u.screen());
  WakeModel m; u.wakeModel(in, 100, m);
  TEST_ASSERT_EQUAL_STRING("Stop now?", m.prompt);      // running -> stop
  UiAction a = u.onButton(BTN_ENTER, S, in, 2000);
  TEST_ASSERT_EQUAL(UiAction::SendRun, a.kind); TEST_ASSERT_EQUAL(0, a.value);
  TEST_ASSERT_EQUAL(SCR_WAKE, u.screen());

  in.runState = 0;
  u.onButton(BTN_ENTER, L, in, 3000);
  u.wakeModel(in, 3000, m); TEST_ASSERT_EQUAL_STRING("Start now?", m.prompt);
  a = u.onButton(BTN_ENTER, S, in, 4000);
  TEST_ASSERT_EQUAL(UiAction::SendRun, a.kind); TEST_ASSERT_EQUAL(1, a.value);
}

void test_confirm_cancel_and_timeout() {
  UiInputs in = good(); in.runState = 0;
  UiLogic u = fresh();
  u.onButton(BTN_ENTER, L, in, 100);
  TEST_ASSERT_EQUAL(UiAction::None, u.onButton(BTN_DOWN, S, in, 500).kind);     // other button cancels, and sends nothing
  TEST_ASSERT_EQUAL(SCR_WAKE, u.screen());
  u.onButton(BTN_ENTER, L, in, 1000);
  TEST_ASSERT_EQUAL(5, u.confirmSecLeft(1000));
  u.tick(in, 5900); TEST_ASSERT_EQUAL(SCR_CONFIRM, u.screen());
  u.tick(in, 6000); TEST_ASSERT_EQUAL(SCR_WAKE, u.screen());                    // 5 s passed
  TEST_ASSERT_EQUAL(UiAction::None, u.onButton(BTN_ENTER, S, in, 6100).kind);   // a late tap does nothing
  TEST_ASSERT_EQUAL(SCR_WAKE, u.screen());
  u.onButton(BTN_ENTER, L, in, 7000); TEST_ASSERT_EQUAL(SCR_CONFIRM, u.screen());   // a new long press opens a new prompt
}

void test_no_prompt_without_status_or_while_cooling() {
  UiInputs in = good(); in.haveStatus = false;
  UiLogic u = fresh();
  u.onButton(BTN_ENTER, L, in, 100); TEST_ASSERT_EQUAL(SCR_WAKE, u.screen());
  in = good(); in.runState = 8;
  u.onButton(BTN_ENTER, L, in, 200); TEST_ASSERT_EQUAL(SCR_WAKE, u.screen());
  in.runState = 7; u.onButton(BTN_ENTER, L, in, 300); TEST_ASSERT_EQUAL(SCR_WAKE, u.screen());
  in.runState = 10; u.onButton(BTN_ENTER, L, in, 400); TEST_ASSERT_EQUAL(SCR_CONFIRM, u.screen());   // suspended: stop is allowed
}

void test_temperature_steps_accumulate_and_clamp() {
  UiInputs in = good(); in.tempDesired10 = 190;
  UiLogic u = fresh();
  TEST_ASSERT_EQUAL(UiAction::None, u.onButton(BTN_UP, S, in, 100).kind);          // presses are collected, nothing sent yet
  TEST_ASSERT_EQUAL(UiAction::None, u.onButton(BTN_UP, S, in, 400).kind);          // the echo has not arrived: build on the local value
  TEST_ASSERT_EQUAL(UiAction::None, u.tick(in, 1100).kind);                        // only 700 ms since the last press
  WakeModel m; u.wakeModel(in, 500, m);
  TEST_ASSERT_TRUE(m.showSet); TEST_ASSERT_EQUAL_STRING("20.0", m.temp);           // the display follows every press
  TEST_ASSERT_EQUAL_STRING("20.0", m.setTemp);
  UiAction a = u.tick(in, 1200);                                                    // 800 ms of quiet: ONE command with the final value
  TEST_ASSERT_EQUAL(UiAction::SendTemp, a.kind); TEST_ASSERT_EQUAL(200, a.value);
  TEST_ASSERT_EQUAL(UiAction::None, u.tick(in, 1300).kind);                        // and only one
  u.wakeModel(in, 3500, m);                       // shown for 3 s after the last press
  TEST_ASSERT_FALSE(m.showSet); TEST_ASSERT_EQUAL_STRING("6.0", m.temp);
  TEST_ASSERT_EQUAL_STRING("19.0", m.setTemp);    // back to what the heater last reported until it echoes
  in.tempDesired10 = 200; u.tick(in, 3600);       // echoed
  u.onButton(BTN_DOWN, S, in, 4000);
  a = u.tick(in, 4800);                           TEST_ASSERT_EQUAL(195, a.value);
  in.thermStep = 2; in.tempDesired10 = 340; in.thermMax10 = 345; u.tick(in, 20000);
  u.onButton(BTN_UP, S, in, 21000);
  a = u.tick(in, 21800);                          TEST_ASSERT_EQUAL(345, a.value);   // 1.0 C step, clamped to the maximum
  in.tempDesired10 = 35; in.thermMin10 = 30; u.tick(in, 40000);
  u.onButton(BTN_DOWN, S, in, 41000);
  a = u.tick(in, 41800);                          TEST_ASSERT_EQUAL(30, a.value);
}

void test_temperature_burst_is_one_command_and_blocks_sleep() {
  UiInputs in = good(); in.tempDesired10 = 190;
  UiLogic u = fresh();
  for (int i = 0; i < 6; i++) TEST_ASSERT_EQUAL(UiAction::None, u.onButton(BTN_UP, S, in, 100 + i * 300).kind);   // six taps, last at 1600
  TEST_ASSERT_EQUAL(UiAction::None, u.tick(in, 2300).kind);                          // 700 ms of quiet: still waiting
  UiAction a = u.tick(in, 2400);                                                      // 800 ms: one command with the final value
  TEST_ASSERT_EQUAL(UiAction::SendTemp, a.kind); TEST_ASSERT_EQUAL(220, a.value);     // 190 + 6 x 5
  TEST_ASSERT_EQUAL(UiAction::None, u.tick(in, 2500).kind);
  UiLogic s = fresh(); s.onButton(BTN_UP, S, in, 100);                                // an unsent value must not be lost to deep sleep
  TEST_ASSERT_FALSE(s.shouldSleep(in, 40000));
  s.tick(in, 40000);                                                                  // sent
  TEST_ASSERT_TRUE(s.shouldSleep(in, 80000));
}

void test_temperature_needs_status_but_makes_do_without_config() {
  UiInputs in = good(); in.haveConfig = false;                   // a heater that never sends ThermMin/ThermMax/ThermStep
  in.tempDesired10 = 190; in.thermStep = 1;
  UiLogic u = fresh();
  TEST_ASSERT_EQUAL(UiAction::None, u.onButton(BTN_UP, S, in, 100).kind);      // collected, nothing sent yet
  UiAction a = u.tick(in, 900);
  TEST_ASSERT_EQUAL(UiAction::SendTemp, a.kind); TEST_ASSERT_EQUAL(195, a.value);   // 0.5 C: the same step the heater had
  WakeModel m; u.wakeModel(in, 200, m);
  TEST_ASSERT_TRUE(m.showSet); TEST_ASSERT_EQUAL_STRING("19.5", m.temp);
  in.tempDesired10 = 195; u.tick(in, 1000);
  u.onButton(BTN_DOWN, S, in, 2000);
  TEST_ASSERT_EQUAL(190, u.tick(in, 2800).value);
  in.tempDesired10 = 190; u.tick(in, 2900);                       // the heater echoed: the local value is cleared
  in.tempDesired10 = 340; u.tick(in, 2950);                       // ...then reports 34.0 (its own control panel)
  for (int i = 0; i < 3; i++) u.onButton(BTN_UP, S, in, 3000 + i * 300);   // last at 3600
  TEST_ASSERT_EQUAL(355, u.tick(in, 4400).value);                 // over the usual 34.5 limit and NOT clamped here: no limits known

  UiInputs nos = good(); nos.haveStatus = false;                  // no STATUS yet: still nothing (the desired temp is unknown)
  UiLogic v = fresh();
  TEST_ASSERT_EQUAL(UiAction::None, v.onButton(BTN_UP, S, nos, 100).kind);
  TEST_ASSERT_EQUAL(UiAction::None, v.tick(nos, 1000).kind);
}

void test_menu_navigation() {
  UiInputs in = good(); in.logCount = 3;
  UiLogic u = fresh();
  u.onButton(BTN_UP, L, in, 100);                 TEST_ASSERT_EQUAL(SCR_MENU, u.screen());
  u.onButton(BTN_DOWN, S, in, 200);               TEST_ASSERT_EQUAL(1, u.menuIndex());
  u.onButton(BTN_ENTER, S, in, 300);              TEST_ASSERT_EQUAL(SCR_LOG, u.screen());
  u.onButton(BTN_DOWN, S, in, 400); u.onButton(BTN_DOWN, S, in, 500); u.onButton(BTN_DOWN, S, in, 600);
  TEST_ASSERT_EQUAL(2, u.logScroll());            // stops at the last entry
  u.onButton(BTN_UP, S, in, 700);                 TEST_ASSERT_EQUAL(1, u.logScroll());
  u.onButton(BTN_ENTER, S, in, 800);              TEST_ASSERT_EQUAL(SCR_MENU, u.screen());
  u.onButton(BTN_UP, S, in, 900);                 TEST_ASSERT_EQUAL(0, u.menuIndex());
  u.onButton(BTN_ENTER, S, in, 1000);             TEST_ASSERT_EQUAL(SCR_LINK, u.screen());
  u.onButton(BTN_DOWN, S, in, 1100);              TEST_ASSERT_EQUAL(SCR_MENU, u.screen());
  u.onButton(BTN_UP, S, in, 1200); u.onButton(BTN_ENTER, S, in, 1300);   // menu index 3 = Back
  TEST_ASSERT_EQUAL(SCR_WAKE, u.screen());
  u.onButton(BTN_UP, L, in, 2000); u.tick(in, 2000 + 15000);              // idle in a sub-screen: back to the wake page
  TEST_ASSERT_EQUAL(SCR_WAKE, u.screen());
}

void test_sleep_rules() {
  UiInputs in = good();
  UiLogic u = fresh(0);
  TEST_ASSERT_FALSE(u.shouldSleep(in, 29999));
  TEST_ASSERT_TRUE(u.shouldSleep(in, 30000));
  u.onButton(BTN_ENTER, S, in, 20000);            // a press restarts the 30 s
  TEST_ASSERT_FALSE(u.shouldSleep(in, 49999));
  TEST_ASSERT_TRUE(u.shouldSleep(in, 50000));
  UiInputs b = in; b.cmdBusy = true;  TEST_ASSERT_FALSE(u.shouldSleep(b, 90000));
  b = in; b.apOn = true;              TEST_ASSERT_FALSE(u.shouldSleep(b, 90000));
  b = in; b.syncing = true;           TEST_ASSERT_FALSE(u.shouldSleep(b, 90000));
}

void test_access_point_auto_off() {
  UiInputs in = good(); in.apOn = true; in.apClients = 0;
  UiLogic u = fresh(0);
  TEST_ASSERT_EQUAL(UiAction::None, u.tick(in, 1000).kind);                 // starts the idle timer
  TEST_ASSERT_EQUAL(UiAction::None, u.tick(in, 300000).kind);
  TEST_ASSERT_EQUAL(UiAction::ApOff, u.tick(in, 301000).kind);              // 5 min with nobody connected
  in.apClients = 1; u.tick(in, 400000);
  TEST_ASSERT_EQUAL(UiAction::None, u.tick(in, 900000).kind);               // a page is connected: stays on
  in.apClients = 0; u.tick(in, 900001);                                     // the page left: timer restarts
  TEST_ASSERT_EQUAL(UiAction::None, u.tick(in, 1100000).kind);
  TEST_ASSERT_EQUAL(UiAction::ApOff, u.tick(in, 1200001).kind);
}

void test_wake_model_strings() {
  UiLogic u = fresh(0); WakeModel m;
  UiInputs in = good(); in.clockSecOfDay = 11 * 3600 + 1 * 60 + 5;
  u.wakeModel(in, 100, m);
  TEST_ASSERT_EQUAL_STRING("11:01", m.clock); TEST_ASSERT_EQUAL_STRING("AM", m.ampm);
  TEST_ASSERT_EQUAL_STRING("6.0", m.temp); TEST_ASSERT_EQUAL_STRING("C", m.unit);
  TEST_ASSERT_EQUAL_STRING("19.0", m.setTemp);                                      // desired temperature for the SET column
  TEST_ASSERT_EQUAL_STRING("Running", m.status); TEST_ASSERT_EQUAL_STRING("13.7V", m.volts);
  TEST_ASSERT_EQUAL(4, m.battBars); TEST_ASSERT_FALSE(m.linkLost); TEST_ASSERT_EQUAL(3, m.linkBars);
  TEST_ASSERT_FALSE(m.apIcon); TEST_ASSERT_EQUAL_STRING("", m.prompt);
  in.clockSecOfDay = 0;         u.wakeModel(in, 100, m); TEST_ASSERT_EQUAL_STRING("12:00", m.clock); TEST_ASSERT_EQUAL_STRING("AM", m.ampm);
  in.clockSecOfDay = 12 * 3600; u.wakeModel(in, 100, m); TEST_ASSERT_EQUAL_STRING("12:00", m.clock); TEST_ASSERT_EQUAL_STRING("PM", m.ampm);
  in.clockSecOfDay = 23 * 3600 + 59 * 60; u.wakeModel(in, 100, m); TEST_ASSERT_EQUAL_STRING("11:59", m.clock); TEST_ASSERT_EQUAL_STRING("PM", m.ampm);
  in.clockSecOfDay = -1;        u.wakeModel(in, 100, m); TEST_ASSERT_EQUAL_STRING("", m.clock); TEST_ASSERT_EQUAL_STRING("", m.ampm);
  in.tempCurrent10 = -15; in.runState = 8; in.apOn = true;
  u.wakeModel(in, 100, m);
  TEST_ASSERT_EQUAL_STRING("-1.5", m.temp); TEST_ASSERT_EQUAL_STRING("Cooling", m.status); TEST_ASSERT_TRUE(m.apIcon);
  in.errorState = 8; u.wakeModel(in, 100, m);
  TEST_ASSERT_EQUAL_STRING("E-07: No heater comms", m.status);
  in.errorState = 13; u.wakeModel(in, 100, m); TEST_ASSERT_EQUAL_STRING("E-12: Excess fuel shutdown", m.status);   // longest error texts must not be cut
  in.errorState = 15; u.wakeModel(in, 100, m); TEST_ASSERT_EQUAL_STRING("E-14: Body Sensor failure", m.status);
  // ErrorState is the number in the code (docs/JSON2.md): 11 = E-10, 12 = E-11, 13 = E-12, 15 = E-14
}

void test_wake_model_dashes_and_no_link() {
  UiLogic u = fresh(0); WakeModel m;
  UiInputs in; in.hasVolts = false;
  u.wakeModel(in, 1000, m);
  TEST_ASSERT_EQUAL_STRING("--", m.temp); TEST_ASSERT_EQUAL_STRING("--", m.setTemp); TEST_ASSERT_EQUAL_STRING("--", m.volts);
  TEST_ASSERT_EQUAL_STRING("connecting...", m.status); TEST_ASSERT_TRUE(m.linkLost); TEST_ASSERT_EQUAL(0, m.battBars);
  u.wakeModel(in, 9999, m);  TEST_ASSERT_EQUAL_STRING("connecting...", m.status);
  u.wakeModel(in, 10000, m); TEST_ASSERT_EQUAL_STRING("no link", m.status);          // 10 s without a reply
  in.haveStatus = true; in.heardRx = true; u.wakeModel(in, 10001, m);
  TEST_ASSERT_EQUAL_STRING("Stopped", m.status);
}

void test_led_states() {
  UiLogic u = fresh(0);
  UiInputs in;
  LedState l = u.led(in, 1000);   TEST_ASSERT_EQUAL(LED_BREATHE, l.mode); TEST_ASSERT_EQUAL(255, l.b); TEST_ASSERT_EQUAL(0, l.r);   // connecting
  l = u.led(in, 10000);           TEST_ASSERT_EQUAL(255, l.r); TEST_ASSERT_EQUAL(LED_STEADY, l.mode);                              // lost: red
  in = good();
  l = u.led(in, 20000);           TEST_ASSERT_EQUAL(255, l.g); TEST_ASSERT_EQUAL(0, l.r);                                          // green
  in.abUp = false; l = u.led(in, 20000); TEST_ASSERT_EQUAL(255, l.r); TEST_ASSERT_EQUAL(110, l.g);                               // amber
  in = good(); in.syncing = true; l = u.led(in, 20000); TEST_ASSERT_EQUAL(110, l.g);
  in = good(); in.apOn = true; l = u.led(in, 20000); TEST_ASSERT_EQUAL(255, l.b); TEST_ASSERT_EQUAL(0, l.g);                      // blue steady
  in = good(); u.noteCommandSent(21000);
  l = u.led(in, 21100);           TEST_ASSERT_EQUAL(255, l.r); TEST_ASSERT_EQUAL(255, l.g); TEST_ASSERT_EQUAL(255, l.b);           // white flash
  l = u.led(in, 21400);           TEST_ASSERT_EQUAL(255, l.g); TEST_ASSERT_EQUAL(0, l.r);
  in.setupMode = true; l = u.led(in, 30000); TEST_ASSERT_EQUAL(160, l.r);                                                        // purple
}

void test_event_log_ring() {
  EventLog log;
  TEST_ASSERT_EQUAL(0, log.count());
  for (int i = 1; i <= 30; i++) log.add(LogEntry::Run, (int16_t)i, LogEntry::Acked, 1, (uint32_t)i);
  TEST_ASSERT_EQUAL(25, log.count());
  TEST_ASSERT_EQUAL(30, log.fromNewest(0).value);
  TEST_ASSERT_EQUAL(6, log.fromNewest(24).value);            // the oldest five were overwritten
}

void test_phone_clock() {
  PhoneClock c;
  TEST_ASSERT_EQUAL(-1, c.secOfDay(100));
  c.set(86399, 1000);                                         // 23:59:59
  TEST_ASSERT_EQUAL(86399, c.secOfDay(1000));
  TEST_ASSERT_EQUAL(0, c.secOfDay(1001));                     // wraps past midnight
  TEST_ASSERT_EQUAL(59, c.secOfDay(1060));
  c.set(90000, 5);                                            // out of range: ignored
  TEST_ASSERT_EQUAL(59, c.secOfDay(1060));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_button_short_long_debounce);
  RUN_TEST(test_button_primed_hold);
  RUN_TEST(test_first_press_after_button_wake_only_wakes);
  RUN_TEST(test_wake_press_already_released_is_not_swallowed_twice);
  RUN_TEST(test_double_tap_toggles_access_point);
  RUN_TEST(test_held_enter_from_sleep_opens_prompt);
  RUN_TEST(test_confirm_start_and_stop);
  RUN_TEST(test_confirm_cancel_and_timeout);
  RUN_TEST(test_no_prompt_without_status_or_while_cooling);
  RUN_TEST(test_temperature_steps_accumulate_and_clamp);
  RUN_TEST(test_temperature_burst_is_one_command_and_blocks_sleep);
  RUN_TEST(test_temperature_needs_status_but_makes_do_without_config);
  RUN_TEST(test_menu_navigation);
  RUN_TEST(test_sleep_rules);
  RUN_TEST(test_access_point_auto_off);
  RUN_TEST(test_wake_model_strings);
  RUN_TEST(test_wake_model_dashes_and_no_link);
  RUN_TEST(test_led_states);
  RUN_TEST(test_event_log_ring);
  RUN_TEST(test_phone_clock);
  return UNITY_END();
}
