#include <unity.h>
#include <string.h>
#include <stdio.h>
#include "ab_rxsettings.h"
using namespace ab;
void setUp() {}
void tearDown() {}
static RxSettings D() { RxSettings s; rxDefaults(s, "192.168.4.1", 80, "/ws", 35, 60, AB_LINK_WIFI, 115200); return s; }

void test_defaults_are_valid() {
  RxSettings s = D();
  TEST_ASSERT_TRUE(rxValidAll(s));
  TEST_ASSERT_EQUAL_STRING("192.168.4.1", s.wsHost); TEST_ASSERT_EQUAL(80, s.wsPort); TEST_ASSERT_EQUAL_STRING("/ws", s.wsPath);
  TEST_ASSERT_EQUAL(35, s.holdoffS); TEST_ASSERT_EQUAL(60, s.oledSleepS);
  TEST_ASSERT_EQUAL(AB_LINK_WIFI, s.abLink); TEST_ASSERT_EQUAL(115200, s.serBaud);
}
void test_host() {
  RxSettings s = D();
  TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(s, "wsHost", "afterburner.local")); TEST_ASSERT_EQUAL_STRING("afterburner.local", s.wsHost);
  TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(s, "wsHost", "10.0.0.7"));
  const char* bad[] = {"", ".x", "x.", "-x", "x-", "a..b", "a b", "a\"b", "a/b", "a:80", "a<b", "a,b", "this-host-name-is-way-too-long-for-the-field-123456"};
  for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) {
    RxSettings t = s;
    TEST_ASSERT_EQUAL((int)RxSetResult::Invalid, (int)rxSet(t, "wsHost", bad[i]));
    TEST_ASSERT_EQUAL_STRING(s.wsHost, t.wsHost);                       // refused values change nothing
  }
}
void test_port() {
  RxSettings s = D();
  TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(s, "wsPort", "81")); TEST_ASSERT_EQUAL(81, s.wsPort);
  TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(s, "wsPort", "65535")); TEST_ASSERT_EQUAL(65535, s.wsPort);
  TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(s, "wsPort", "1"));
  const char* bad[] = {"0", "65536", "99999", "-1", "+80", "8 0", "80.5", "0x50", "", "123456", "abc"};
  for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) TEST_ASSERT_EQUAL((int)RxSetResult::Invalid, (int)rxSet(s, "wsPort", bad[i]));
  TEST_ASSERT_EQUAL(1, s.wsPort);
}
void test_path() {
  RxSettings s = D();
  TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(s, "wsPath", "/")); TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(s, "wsPath", "/socket-1/x_y.z"));
  const char* bad[] = {"", "ws", "/a b", "/a\"b", "/a?x=1", "/../etc", "/a//..", "/a\\b", "/a#b"};
  for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++) TEST_ASSERT_EQUAL((int)RxSetResult::Invalid, (int)rxSet(s, "wsPath", bad[i]));
  TEST_ASSERT_EQUAL_STRING("/socket-1/x_y.z", s.wsPath);
}
void test_numbers_and_ranges() {
  RxSettings s = D();
  TEST_ASSERT_EQUAL((int)RxSetResult::Invalid, (int)rxSet(s, "holdoffS", "4")); TEST_ASSERT_EQUAL((int)RxSetResult::Invalid, (int)rxSet(s, "holdoffS", "301"));
  TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(s, "holdoffS", "5")); TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(s, "holdoffS", "300"));
  TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(s, "oledSleepS", "0")); TEST_ASSERT_EQUAL(0, s.oledSleepS);
  TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(s, "oledSleepS", "3600")); TEST_ASSERT_EQUAL((int)RxSetResult::Invalid, (int)rxSet(s, "oledSleepS", "3601"));
  TEST_ASSERT_EQUAL(3600, s.oledSleepS);
}
void test_unknown_and_prefix_keys() {
  RxSettings s = D();
  TEST_ASSERT_EQUAL((int)RxSetResult::Unknown, (int)rxSet(s, "wsHos", "x")); TEST_ASSERT_EQUAL((int)RxSetResult::Unknown, (int)rxSet(s, "wsHostX", "x"));
  TEST_ASSERT_EQUAL((int)RxSetResult::Unknown, (int)rxSet(s, "", "x")); TEST_ASSERT_EQUAL((int)RxSetResult::Unknown, (int)rxSet(s, "ssid", "x"));
  TEST_ASSERT_TRUE(!rxValid("nope", "1"));
}
void test_keys_values_json() {
  RxSettings s = D(); char b[260], t[64];
  for (size_t i = 0; i < kRxKeyCount; i++) {                              // every key's own text is accepted back
    TEST_ASSERT_TRUE(rxValueText(s, i, t, sizeof t) > 0);
    RxSettings c = s; TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(c, rxKey(i), t));
  }
  size_t n = rxJsonFields(s, b, sizeof b);
  TEST_ASSERT_EQUAL_STRING("\"wsHost\":\"192.168.4.1\",\"wsPort\":80,\"wsPath\":\"/ws\",\"holdoffS\":35,\"oledSleepS\":60,\"abLink\":\"wifi\",\"serBaud\":115200", b);
  TEST_ASSERT_EQUAL(strlen(b), n);
  TEST_ASSERT_EQUAL(0, rxJsonFields(s, b, 20));
  TEST_ASSERT_EQUAL(0, rxValueText(s, 99, t, sizeof t));
}
void test_validate_loaded_values() {
  RxSettings s = D(); TEST_ASSERT_TRUE(rxValidAll(s));
  RxSettings a = s; a.wsPort = 0; TEST_ASSERT_TRUE(!rxValidAll(a));
  RxSettings b = s; strcpy(b.wsHost, "bad host"); TEST_ASSERT_TRUE(!rxValidAll(b));
  RxSettings c = s; c.holdoffS = 2; TEST_ASSERT_TRUE(!rxValidAll(c));
  RxSettings d = s; c = s; d.oledSleepS = 4000; TEST_ASSERT_TRUE(!rxValidAll(d));
  RxSettings e = s; strcpy(e.wsPath, "nope"); TEST_ASSERT_TRUE(!rxValidAll(e));
  RxSettings h = s; h.abLink = 2; TEST_ASSERT_TRUE(!rxValidAll(h));
  RxSettings k = s; k.serBaud = 12345; TEST_ASSERT_TRUE(!rxValidAll(k));
  RxSettings g; memset(&g, 0xA5, sizeof g); g.wsHost[39] = 0; g.wsPath[31] = 0; TEST_ASSERT_TRUE(!rxValidAll(g));   // garbage never validates
}
void test_link_method_and_baud() {
  RxSettings s = D();
  TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(s, "abLink", "serial")); TEST_ASSERT_EQUAL(AB_LINK_SERIAL, s.abLink);
  TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(s, "abLink", "wifi")); TEST_ASSERT_EQUAL(AB_LINK_WIFI, s.abLink);
  const char* badLink[] = {"", "Serial", "WIFI", "websocket", "1", "serial ", "uart"};
  for (size_t i = 0; i < sizeof badLink / sizeof badLink[0]; i++) {
    RxSettings t = s; t.abLink = AB_LINK_SERIAL;
    TEST_ASSERT_EQUAL((int)RxSetResult::Invalid, (int)rxSet(t, "abLink", badLink[i])); TEST_ASSERT_EQUAL(AB_LINK_SERIAL, t.abLink);
  }
  for (size_t i = 0; i < kSerBaudCount; i++) {
    char v[12]; snprintf(v, sizeof v, "%lu", (unsigned long)kSerBauds[i]);
    TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(s, "serBaud", v)); TEST_ASSERT_EQUAL(kSerBauds[i], s.serBaud);
  }
  const char* badBaud[] = {"0", "115201", "1200", "1000000", "-9600", "9600.0", "0x2580", "", "abc", "1152000", "11520"};
  for (size_t i = 0; i < sizeof badBaud / sizeof badBaud[0]; i++) TEST_ASSERT_EQUAL((int)RxSetResult::Invalid, (int)rxSet(s, "serBaud", badBaud[i]));
  TEST_ASSERT_EQUAL(921600, s.serBaud);
}
void test_serial_defaults_and_roundtrip() {
  RxSettings s; rxDefaults(s, "192.168.4.1", 80, "/ws", 35, 60, AB_LINK_SERIAL, 57600);
  TEST_ASSERT_TRUE(rxValidAll(s));
  TEST_ASSERT_EQUAL(AB_LINK_SERIAL, s.abLink); TEST_ASSERT_EQUAL(57600, s.serBaud);
  char t[24]; RxSettings c = D();
  for (size_t i = 0; i < kRxKeyCount; i++) { TEST_ASSERT_TRUE(rxValueText(s, i, t, sizeof t) > 0); TEST_ASSERT_EQUAL((int)RxSetResult::Ok, (int)rxSet(c, rxKey(i), t)); }
  TEST_ASSERT_EQUAL(AB_LINK_SERIAL, c.abLink); TEST_ASSERT_EQUAL(57600, c.serBaud);       // what is saved to flash comes back identical
  char b[260]; rxJsonFields(s, b, sizeof b);
  TEST_ASSERT_NOT_NULL(strstr(b, "\"abLink\":\"serial\",\"serBaud\":57600"));
}
int main() {
  UNITY_BEGIN();
  RUN_TEST(test_defaults_are_valid); RUN_TEST(test_host); RUN_TEST(test_port); RUN_TEST(test_path); RUN_TEST(test_numbers_and_ranges);
  RUN_TEST(test_unknown_and_prefix_keys); RUN_TEST(test_keys_values_json); RUN_TEST(test_validate_loaded_values);
  RUN_TEST(test_link_method_and_baud); RUN_TEST(test_serial_defaults_and_roundtrip);
  return UNITY_END();
}
