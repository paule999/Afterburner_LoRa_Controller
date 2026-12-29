#include <unity.h>
#include <string.h>
#include <string>
#include <vector>
#include "ab_serial.h"
#include "ab_state.h"
using namespace ab;
void setUp() {}
void tearDown() {}

// Feed text at 1 ms per byte starting at t; collect every completed object.
static std::vector<std::string> feedText(JsonFrameScanner& s, const std::string& text, uint32_t& t) {
  std::vector<std::string> out;
  for (unsigned char c : text) { t++; if (s.feed(c, t)) out.emplace_back(s.frame(), s.frameLen()); }
  return out;
}

void test_single_and_back_to_back() {
  JsonFrameScanner s; uint32_t t = 1000;
  auto f = feedText(s, "{\"RunState\":5}\r\n{\"TempDesired\":22.5,\"RunString\":\"Running\"}\r\n", t);
  TEST_ASSERT_EQUAL(2, f.size());
  TEST_ASSERT_EQUAL_STRING("{\"RunState\":5}", f[0].c_str());
  TEST_ASSERT_EQUAL_STRING("{\"TempDesired\":22.5,\"RunString\":\"Running\"}", f[1].c_str());
  f = feedText(s, "{\"a\":1}{\"b\":2}", t);                       // no separator at all
  TEST_ASSERT_EQUAL(2, f.size());
  TEST_ASSERT_EQUAL(0, s.resyncs());
}
void test_ignores_debug_text() {
  JsonFrameScanner s; uint32_t t = 0;
  auto f = feedText(s, "boot v1.2\r\n[DBG] heater poll ok\r\n{\"RunState\":0}\r\n[DBG] tick\r\n", t);
  TEST_ASSERT_EQUAL(1, f.size());
  TEST_ASSERT_EQUAL_STRING("{\"RunState\":0}", f[0].c_str());
}
void test_nested_and_strings() {
  JsonFrameScanner s; uint32_t t = 0;
  auto f = feedText(s, "{\"Events\":[{\"t\":1},{\"t\":2}],\"Msg\":\"a } b { c \\\" } d\",\"X\":{\"y\":[1,2]}}\n", t);
  TEST_ASSERT_EQUAL(1, f.size());
  TEST_ASSERT_EQUAL(0, s.resyncs());
  size_t n = f[0].size();
  TEST_ASSERT_TRUE(f[0][0] == '{' && f[0][n - 1] == '}');
  TEST_ASSERT_NOT_NULL(strstr(f[0].c_str(), "a } b { c \\\" } d"));
}
void test_stray_brace_in_debug_line_does_not_swallow_next_frame() {
  JsonFrameScanner s; uint32_t t = 0;
  auto f = feedText(s, "[DBG] got {weird text\r\n{\"RunState\":7}\r\n", t);
  TEST_ASSERT_EQUAL(1, f.size());
  TEST_ASSERT_EQUAL_STRING("{\"RunState\":7}", f[0].c_str());
  TEST_ASSERT_EQUAL(1, s.resyncs());
}
void test_gap_discards_partial_object() {
  JsonFrameScanner s; uint32_t t = 0;
  feedText(s, "{\"RunState\":", t);
  t += 1000;                                                     // heater went quiet mid-object
  auto f = feedText(s, "{\"RunState\":3}", t);
  TEST_ASSERT_EQUAL(1, f.size());
  TEST_ASSERT_EQUAL_STRING("{\"RunState\":3}", f[0].c_str());
  TEST_ASSERT_EQUAL(1, s.resyncs());
}
void test_gap_across_millis_wrap() {
  JsonFrameScanner s; uint32_t t = 0xFFFFFFF0u;
  auto f = feedText(s, "{\"a\":1,\"b\":2}", t);                  // time wraps while the object is arriving
  TEST_ASSERT_EQUAL(1, f.size());
  TEST_ASSERT_EQUAL(0, s.resyncs());
}
void test_oversize_object_is_dropped_and_next_one_survives() {
  JsonFrameScanner s; uint32_t t = 0;
  std::string big = "{\"Blob\":\"";
  big.append(kAbFrameMax + 100, 'x');
  big += "\"}\r\n";
  auto f = feedText(s, big + "{\"RunState\":1}\r\n", t);
  TEST_ASSERT_EQUAL(1, f.size());
  TEST_ASSERT_EQUAL_STRING("{\"RunState\":1}", f[0].c_str());
  TEST_ASSERT_EQUAL(1, s.resyncs());
}
void test_multiline_object_when_line_mode_off() {
  JsonFrameScanner s(400, false); uint32_t t = 0;
  auto f = feedText(s, "{\"a\":1,\r\n \"b\":2}\r\n", t);
  TEST_ASSERT_EQUAL(1, f.size());
  TEST_ASSERT_EQUAL(0, s.resyncs());
}
void test_mismatched_closer_and_garbage() {
  JsonFrameScanner s; uint32_t t = 0;
  auto f = feedText(s, "{\"a\":[1,2}}\r\n}]\x01\xff{\"ok\":1}\r\n", t);
  TEST_ASSERT_TRUE(f.size() >= 1);
  TEST_ASSERT_EQUAL_STRING("{\"ok\":1}", f.back().c_str());
}
// The scanned text must drive the real state table exactly like a websocket frame does.
void test_frames_drive_state_table() {
  JsonFrameScanner s; StateTable tb; uint32_t t = 0;
  auto f = feedText(s, "{\"RunState\":5,\"ErrorState\":0,\"TempCurrent\":18.5,\"TempDesired\":22}\r\n", t);
  TEST_ASSERT_EQUAL(1, f.size());
  TEST_ASSERT_TRUE(tb.onFrame(f[0].c_str(), f[0].size()));
  TEST_ASSERT_TRUE(tb.haveA());
  TEST_ASSERT_EQUAL(5, tb.runState());
  TEST_ASSERT_EQUAL(185, tb.tempCurrent10());
  TEST_ASSERT_EQUAL(220, tb.tempDesired10());
}
int main() {
  UNITY_BEGIN();
  RUN_TEST(test_single_and_back_to_back); RUN_TEST(test_ignores_debug_text); RUN_TEST(test_nested_and_strings);
  RUN_TEST(test_stray_brace_in_debug_line_does_not_swallow_next_frame); RUN_TEST(test_gap_discards_partial_object);
  RUN_TEST(test_gap_across_millis_wrap); RUN_TEST(test_oversize_object_is_dropped_and_next_one_survives);
  RUN_TEST(test_multiline_object_when_line_mode_off); RUN_TEST(test_mismatched_closer_and_garbage); RUN_TEST(test_frames_drive_state_table);
  return UNITY_END();
}
