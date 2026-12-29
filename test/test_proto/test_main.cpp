// Host-side tests for ab_proto. Run with:  pio test -e native
#include <unity.h>
#include <string.h>
#include <map>
#include <vector>
#include "ab_crypto.h"
#include "ab_frame.h"
#include "ab_session.h"

using namespace ab;

static const uint8_t KEY[16] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
static const uint8_t KEY2[16] = { 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9, 9 };

void setUp(void) {}
void tearDown(void) {}

static Limits goodLimits() {
  Limits l;
  l.valid = true; l.thermostat = true;
  l.thermMin10 = 30; l.thermMax10 = 345;
  l.tempMin10 = 80; l.tempMax10 = 350;
  l.thermStep = 1;
  return l;
}

static size_t encodeCmd(uint8_t id, int16_t v, uint16_t ctr, const uint8_t* key, uint8_t* out) {
  Frame f; f.type = T_CMD; f.src = NODE_TX; f.dst = NODE_RX; f.ctr = ctr;
  Cmd c; c.id = id; c.value = v;
  f.len = (uint8_t)packCmd(c, f.payload);
  return encode(f, key, 16, out, AB_MAX_FRAME);
}

// ---------- crypto ----------
void test_sha256_and_hmac_vectors() {
  uint8_t o[32];
  const uint8_t abc[3] = { 'a', 'b', 'c' };
  sha256(abc, 3, o);
  const uint8_t shaExp[32] = { 0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,
                               0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad };
  TEST_ASSERT_EQUAL_UINT8_ARRAY(shaExp, o, 32);

  uint8_t k1[20]; memset(k1, 0x0b, 20);
  hmacSha256(k1, 20, (const uint8_t*)"Hi There", 8, o);                   // RFC 4231 test case 1
  const uint8_t h1[32] = { 0xb0,0x34,0x4c,0x61,0xd8,0xdb,0x38,0x53,0x5c,0xa8,0xaf,0xce,0xaf,0x0b,0xf1,0x2b,
                           0x88,0x1d,0xc2,0x00,0xc9,0x83,0x3d,0xa7,0x26,0xe9,0x37,0x6c,0x2e,0x32,0xcf,0xf7 };
  TEST_ASSERT_EQUAL_UINT8_ARRAY(h1, o, 32);

  const char* m2 = "what do ya want for nothing?";                         // RFC 4231 test case 2
  hmacSha256((const uint8_t*)"Jefe", 4, (const uint8_t*)m2, strlen(m2), o);
  const uint8_t h2[32] = { 0x5b,0xdc,0xc1,0x46,0xbf,0x60,0x75,0x4e,0x6a,0x04,0x24,0x26,0x08,0x95,0x75,0xc7,
                           0x5a,0x00,0x3f,0x08,0x9d,0x27,0x39,0x83,0x9d,0xec,0x58,0xb9,0x64,0xec,0x38,0x43 };
  TEST_ASSERT_EQUAL_UINT8_ARRAY(h2, o, 32);
}

// ---------- framing ----------
void test_frame_roundtrip_all_payloads() {
  uint8_t buf[AB_MAX_FRAME];
  Frame f, g;

  Status s; s.runState = 5; s.errorState = 1; s.tempCurrent10 = 174; s.tempDesired10 = 165;
  s.abUp = true; s.abWifi = true; s.lowBatt = true; s.fuelAlarm = 2; s.frost = true; s.needAck = true;
  s.hasExt = true; s.inputV10 = 124; s.fanRpm20 = 200; s.pumpHz10 = 35; s.tempBody = 118;
  f = Frame(); f.type = T_STATUS; f.src = NODE_RX; f.dst = NODE_TX; f.ctr = 4242;
  f.len = (uint8_t)packStatus(s, f.payload);
  TEST_ASSERT_EQUAL_INT(11, f.len);
  size_t n = encode(f, KEY, 16, buf, sizeof buf);
  TEST_ASSERT_EQUAL_INT(19, n);                       // 4 header + 11 payload + 4 MAC
  TEST_ASSERT_TRUE(decode(buf, n, KEY, 16, g) == Decode::Ok);
  TEST_ASSERT_EQUAL_UINT8(T_STATUS, g.type);
  TEST_ASSERT_TRUE(addressedTo(g, NODE_TX, NODE_RX));
  TEST_ASSERT_EQUAL_UINT16(4242, g.ctr);
  Status s2;
  TEST_ASSERT_TRUE(unpackStatus(g.payload, g.len, s2));
  TEST_ASSERT_EQUAL_UINT8(5, s2.runState);
  TEST_ASSERT_EQUAL_INT16(174, s2.tempCurrent10);
  TEST_ASSERT_EQUAL_INT16(165, s2.tempDesired10);
  TEST_ASSERT_TRUE(s2.abUp && s2.abWifi && s2.lowBatt && s2.frost && s2.needAck && s2.hasExt);
  TEST_ASSERT_EQUAL_UINT8(2, s2.fuelAlarm);
  TEST_ASSERT_EQUAL_UINT8(118, s2.tempBody);

  s.hasExt = false;                                   // short form: 7 bytes
  TEST_ASSERT_EQUAL_INT(7, packStatus(s, f.payload));
  Status s3;
  TEST_ASSERT_TRUE(unpackStatus(f.payload, 7, s3));
  TEST_ASSERT_FALSE(s3.hasExt);
  TEST_ASSERT_FALSE(unpackStatus(f.payload, 11, s3)); // length/flag mismatch is rejected

  Config c; c.thermostat = 1; c.tempMode = 0; c.thermMin10 = 30; c.thermMax10 = 345; c.thermStep = 1;
  c.tempMin = 8; c.tempMax = 35; c.lowVolt10 = 115; strcpy(c.sysVer, "V4.0.0.22");
  uint8_t pb[AB_MAX_PAYLOAD];
  size_t pl = packConfig(c, pb);
  Config c2;
  TEST_ASSERT_TRUE(unpackConfig(pb, pl, c2));
  TEST_ASSERT_EQUAL_STRING("V4.0.0.22", c2.sysVer);
  TEST_ASSERT_EQUAL_INT16(345, c2.thermMax10);
  TEST_ASSERT_FALSE(unpackConfig(pb, pl - 1, c2));

  Cmd cm; cm.id = CMD_TEMPDESIRED; cm.value = 165;
  Cmd cm2;
  TEST_ASSERT_TRUE(unpackCmd(pb, packCmd(cm, pb), cm2));
  TEST_ASSERT_EQUAL_UINT8(CMD_TEMPDESIRED, cm2.id);
  TEST_ASSERT_EQUAL_INT16(165, cm2.value);

  Ack a; a.ctr = 777; a.code = ACK_REJECTED;
  Ack a2;
  TEST_ASSERT_TRUE(unpackAck(pb, packAck(a, pb), a2));
  TEST_ASSERT_EQUAL_UINT16(777, a2.ctr);
  TEST_ASSERT_EQUAL_UINT8(ACK_REJECTED, a2.code);

  uint16_t u = 0; uint8_t b = 0;
  TEST_ASSERT_TRUE(unpackU16(pb, packU16(65535, pb), u));
  TEST_ASSERT_EQUAL_UINT16(65535, u);
  TEST_ASSERT_TRUE(unpackU8(pb, packU8(3, pb), b));
  TEST_ASSERT_EQUAL_UINT8(3, b);
}

void test_any_bit_flip_is_rejected() {
  uint8_t buf[AB_MAX_FRAME];
  size_t n = encodeCmd(CMD_RUNSTATE, 1, 100, KEY, buf);
  Frame g;
  TEST_ASSERT_TRUE(decode(buf, n, KEY, 16, g) == Decode::Ok);
  for (size_t i = 0; i < n; i++) {
    for (int bit = 0; bit < 8; bit++) {
      buf[i] ^= (uint8_t)(1 << bit);
      TEST_ASSERT_TRUE(decode(buf, n, KEY, 16, g) == Decode::BadMac);
      buf[i] ^= (uint8_t)(1 << bit);
    }
  }
}

void test_wrong_key_short_and_long() {
  uint8_t buf[AB_MAX_FRAME + 8];
  size_t n = encodeCmd(CMD_RUNSTATE, 1, 5, KEY, buf);
  Frame g;
  TEST_ASSERT_TRUE(decode(buf, n, KEY2, 16, g) == Decode::BadMac);
  TEST_ASSERT_TRUE(decode(buf, AB_HDR_LEN + AB_MAC_LEN - 1, KEY, 16, g) == Decode::TooShort);
  TEST_ASSERT_TRUE(decode(buf, AB_MAX_FRAME + 1, KEY, 16, g) == Decode::TooLong);
  Frame big; big.len = (uint8_t)(AB_MAX_PAYLOAD + 1);
  TEST_ASSERT_EQUAL_INT(0, encode(big, KEY, 16, buf, sizeof buf));
}

void test_reflected_frame_not_addressed_to_sender() {
  uint8_t buf[AB_MAX_FRAME];
  size_t n = encodeCmd(CMD_RUNSTATE, 1, 5, KEY, buf);     // TX -> RX
  Frame g;
  TEST_ASSERT_TRUE(decode(buf, n, KEY, 16, g) == Decode::Ok);
  TEST_ASSERT_TRUE(addressedTo(g, NODE_RX, NODE_TX));      // the receiver accepts it
  TEST_ASSERT_FALSE(addressedTo(g, NODE_TX, NODE_RX));     // a reflection back to the sender is ignored
}

// ---------- replay / counters ----------
void test_replay_guard() {
  ReplayGuard g;
  TEST_ASSERT_TRUE(g.check(7) == ReplayGuard::New);        // unprimed: first valid frame accepted
  g.accept(7);
  TEST_ASSERT_TRUE(g.check(7) == ReplayGuard::Duplicate);
  TEST_ASSERT_TRUE(g.check(8) == ReplayGuard::New);
  TEST_ASSERT_TRUE(g.check(1007) == ReplayGuard::New);
  TEST_ASSERT_TRUE(g.check(1008) == ReplayGuard::Stale);   // too far ahead
  g.accept(10);                                            // 8 and 9 were never seen
  TEST_ASSERT_TRUE(g.check(9) == ReplayGuard::New);        // late arrival inside the window is allowed once
  g.accept(9);
  TEST_ASSERT_TRUE(g.check(9) == ReplayGuard::Duplicate);
  TEST_ASSERT_TRUE(g.check(7) == ReplayGuard::Duplicate);
  g.accept(200);
  TEST_ASSERT_TRUE(g.check(10) == ReplayGuard::Stale);     // fell out of the 64-wide window
  TEST_ASSERT_TRUE(g.check(130) == ReplayGuard::Stale);    // 70 behind
  TEST_ASSERT_TRUE(g.check(150) == ReplayGuard::New);      // 50 behind, never seen: still inside the window

  ReplayGuard w; w.restore(65530);                         // wrap-around
  TEST_ASSERT_TRUE(w.check(3) == ReplayGuard::New);
  w.accept(3);
  TEST_ASSERT_TRUE(w.check(65529) == ReplayGuard::Duplicate);   // restored guard refuses everything old
  TEST_ASSERT_TRUE(w.check(4) == ReplayGuard::New);

  ReplayGuard r; r.restore(500);
  TEST_ASSERT_TRUE(r.check(400) == ReplayGuard::Stale);
  TEST_ASSERT_TRUE(r.check(499) == ReplayGuard::Duplicate);
  TEST_ASSERT_TRUE(r.check(501) == ReplayGuard::New);
}

void test_tx_counter() {
  TxCounter c;
  c.restore(100);
  TEST_ASSERT_EQUAL_UINT16(117, c.next());                 // saved + 16, then +1
  bool persisted = false;
  for (int i = 0; i < 40; i++) { c.next(); if (c.persistDue()) { persisted = true; TEST_ASSERT_EQUAL_UINT16(0, c.value() & 15); } }
  TEST_ASSERT_TRUE(persisted);
  c.restore(65530);                                        // wraps cleanly
  TEST_ASSERT_EQUAL_UINT16(11, c.next());
}

// ---------- validation / receiver ----------
void test_validate_cmd() {
  Limits l = goodLimits();
  int16_t v = 1;
  TEST_ASSERT_EQUAL_UINT8(ACK_OK, validateCmd(CMD_RUNSTATE, v, l));
  v = 2;
  TEST_ASSERT_EQUAL_UINT8(ACK_REJECTED, validateCmd(CMD_RUNSTATE, v, l));
  v = 166;                                                  // snaps to 0.5 C
  TEST_ASSERT_EQUAL_UINT8(ACK_OK, validateCmd(CMD_TEMPDESIRED, v, l));
  TEST_ASSERT_EQUAL_INT16(165, v);
  l.thermStep = 2;                                          // 1.0 C steps
  v = 166;
  TEST_ASSERT_EQUAL_UINT8(ACK_OK, validateCmd(CMD_TEMPDESIRED, v, l));
  TEST_ASSERT_EQUAL_INT16(170, v);
  v = 20;                                                   // below ThermMin (3.0 C)
  TEST_ASSERT_EQUAL_UINT8(ACK_REJECTED, validateCmd(CMD_TEMPDESIRED, v, l));
  v = 400;                                                  // above ThermMax (34.5 C)
  TEST_ASSERT_EQUAL_UINT8(ACK_REJECTED, validateCmd(CMD_TEMPDESIRED, v, l));
  l.thermostat = false;                                     // fixed-Hz mode uses TempMin/TempMax, no snapping
  v = 83;
  TEST_ASSERT_EQUAL_UINT8(ACK_OK, validateCmd(CMD_TEMPDESIRED, v, l));
  TEST_ASSERT_EQUAL_INT16(83, v);
  v = 10;
  TEST_ASSERT_EQUAL_UINT8(ACK_REJECTED, validateCmd(CMD_TEMPDESIRED, v, l));
  v = 1;
  TEST_ASSERT_EQUAL_UINT8(ACK_REJECTED, validateCmd(0x7F, v, l));   // unknown command
  Limits none;                                              // config not read yet
  v = 1;
  TEST_ASSERT_EQUAL_UINT8(ACK_AB_DOWN, validateCmd(CMD_RUNSTATE, v, none));
}

void test_cmd_receiver_apply_duplicate_stale_reject() {
  CmdReceiver rx;
  Limits lim = goodLimits();
  uint8_t buf[AB_MAX_FRAME];
  Frame f; Cmd c; uint8_t res = 99;

  size_t n = encodeCmd(CMD_TEMPDESIRED, 166, 10, KEY, buf);
  TEST_ASSERT_TRUE(decode(buf, n, KEY, 16, f) == Decode::Ok);
  TEST_ASSERT_TRUE(rx.onCmd(f, lim, res, c) == CmdReceiver::Apply);
  TEST_ASSERT_EQUAL_UINT8(ACK_OK, res);
  TEST_ASSERT_EQUAL_INT16(165, c.value);

  TEST_ASSERT_TRUE(rx.onCmd(f, lim, res, c) == CmdReceiver::Resend);   // retry: same counter
  TEST_ASSERT_EQUAL_UINT8(ACK_OK, res);

  n = encodeCmd(CMD_RUNSTATE, 5, 11, KEY, buf);                        // invalid value
  TEST_ASSERT_TRUE(decode(buf, n, KEY, 16, f) == Decode::Ok);
  TEST_ASSERT_TRUE(rx.onCmd(f, lim, res, c) == CmdReceiver::Reject);
  TEST_ASSERT_EQUAL_UINT8(ACK_REJECTED, res);

  n = encodeCmd(CMD_RUNSTATE, 1, 10, KEY, buf);                        // an older, already-handled counter replayed
  TEST_ASSERT_TRUE(decode(buf, n, KEY, 16, f) == Decode::Ok);
  TEST_ASSERT_TRUE(rx.onCmd(f, lim, res, c) == CmdReceiver::Resend);   // re-ACKed, never applied twice
  TEST_ASSERT_EQUAL_UINT8(ACK_OK, res);

  n = encodeCmd(CMD_RUNSTATE, 1, 1000, KEY, buf);                      // first, far ahead: new
  TEST_ASSERT_TRUE(decode(buf, n, KEY, 16, f) == Decode::Ok);
  TEST_ASSERT_TRUE(rx.onCmd(f, lim, res, c) == CmdReceiver::Apply);
  n = encodeCmd(CMD_RUNSTATE, 1, 900, KEY, buf);                       // now far behind the window: stale
  TEST_ASSERT_TRUE(decode(buf, n, KEY, 16, f) == Decode::Ok);
  TEST_ASSERT_TRUE(rx.onCmd(f, lim, res, c) == CmdReceiver::Drop);

  Limits none;                                                         // Afterburner link down / config unknown
  n = encodeCmd(CMD_RUNSTATE, 1, 1001, KEY, buf);
  TEST_ASSERT_TRUE(decode(buf, n, KEY, 16, f) == Decode::Ok);
  TEST_ASSERT_TRUE(rx.onCmd(f, none, res, c) == CmdReceiver::Reject);
  TEST_ASSERT_EQUAL_UINT8(ACK_AB_DOWN, res);
}

void test_cmd_retry_after_interleaved_frame_is_reacked() {
  // The sender may transmit other frames (e.g. an ACK_EVT) between a command and its retry.
  CmdReceiver rx;
  Limits lim = goodLimits();
  uint8_t buf[AB_MAX_FRAME];
  Frame f; Cmd c; uint8_t res = 99;
  size_t n = encodeCmd(CMD_TEMPDESIRED, 165, 30, KEY, buf);
  TEST_ASSERT_TRUE(decode(buf, n, KEY, 16, f) == Decode::Ok);
  TEST_ASSERT_TRUE(rx.onCmd(f, lim, res, c) == CmdReceiver::Apply);    // ACK for this is lost
  TEST_ASSERT_TRUE(rx.guard().check(31) == ReplayGuard::New);          // sender then sends another frame (ctr 31)
  rx.guard().accept(31);
  TEST_ASSERT_TRUE(decode(buf, n, KEY, 16, f) == Decode::Ok);          // the retry of ctr 30 arrives afterwards
  TEST_ASSERT_TRUE(rx.onCmd(f, lim, res, c) == CmdReceiver::Resend);   // must be re-ACKed, not dropped
  TEST_ASSERT_EQUAL_UINT8(ACK_OK, res);
}

// ---------- CmdSender ----------
void test_cmd_sender_retries_then_gives_up() {
  CmdSender cs; cs.setAckTimeoutMs(500); cs.setMaxTries(4);
  uint32_t t = 0;
  cs.submit(CMD_RUNSTATE, 1);
  CmdSender::Action a = cs.poll(t);
  TEST_ASSERT_TRUE(a.kind == CmdSender::Send);
  TEST_ASSERT_EQUAL_UINT8(CMD_RUNSTATE, a.cmdId);
  TEST_ASSERT_TRUE(cs.poll(t).kind == CmdSender::Send);      // not reported as sent yet: asked again
  cs.markSent(50, t);
  TEST_ASSERT_TRUE(cs.poll(t + 499).kind == CmdSender::None);
  for (int tries = 2; tries <= 4; tries++) {
    t += 500;
    a = cs.poll(t);
    TEST_ASSERT_TRUE(a.kind == CmdSender::Resend);
    TEST_ASSERT_EQUAL_UINT16(50, a.ctr);                     // same counter on every retry
    TEST_ASSERT_EQUAL_UINT8(tries, a.attempt);
    cs.markSent(a.ctr, t);
  }
  t += 500;
  TEST_ASSERT_TRUE(cs.poll(t).kind == CmdSender::GaveUp);
  TEST_ASSERT_TRUE(cs.poll(t + 1).kind == CmdSender::None);
  TEST_ASSERT_FALSE(cs.busy());
}

void test_cmd_sender_ack_after_retry_and_wrong_ack_ignored() {
  CmdSender cs; cs.setAckTimeoutMs(500);
  cs.submit(CMD_TEMPDESIRED, 165);
  CmdSender::Action a = cs.poll(0);
  cs.markSent(60, 0);
  a = cs.poll(500);
  TEST_ASSERT_TRUE(a.kind == CmdSender::Resend);
  cs.markSent(60, 500);
  TEST_ASSERT_TRUE(cs.onAck(59, ACK_OK) == CmdSender::AckNone);  // ack for something else
  uint8_t id = 0;
  TEST_ASSERT_TRUE(cs.onAck(60, ACK_OK, &id) == CmdSender::AckOk);
  TEST_ASSERT_EQUAL_UINT8(CMD_TEMPDESIRED, id);
  TEST_ASSERT_FALSE(cs.busy());
  cs.submit(CMD_RUNSTATE, 1);
  cs.poll(1000); cs.markSent(61, 1000);
  TEST_ASSERT_TRUE(cs.onAck(61, ACK_REJECTED) == CmdSender::AckRejected);
}

void test_cmd_sender_stop_preempts_latest_wins_and_rate_limit() {
  CmdSender cs; cs.setAckTimeoutMs(500); cs.setTempMinIntervalMs(2000);
  cs.submit(CMD_RUNSTATE, 1);
  CmdSender::Action a = cs.poll(0);
  cs.markSent(10, 0);                                         // start in flight
  cs.submit(CMD_RUNSTATE, 0);                                 // stop abandons the start
  a = cs.poll(10);
  TEST_ASSERT_TRUE(a.kind == CmdSender::Send);
  TEST_ASSERT_EQUAL_INT16(0, a.value);
  cs.markSent(11, 10);
  TEST_ASSERT_TRUE(cs.onAck(10, ACK_OK) == CmdSender::AckNone); // late ack for the abandoned start
  TEST_ASSERT_TRUE(cs.onAck(11, ACK_OK) == CmdSender::AckOk);

  cs.submit(CMD_TEMPDESIRED, 160);
  cs.submit(CMD_TEMPDESIRED, 165);
  cs.submit(CMD_TEMPDESIRED, 170);                            // latest wins
  a = cs.poll(100);
  TEST_ASSERT_TRUE(a.kind == CmdSender::Send);
  TEST_ASSERT_EQUAL_INT16(170, a.value);
  cs.markSent(12, 100);
  TEST_ASSERT_TRUE(cs.onAck(12, ACK_OK) == CmdSender::AckOk);
  cs.submit(CMD_TEMPDESIRED, 175);
  TEST_ASSERT_TRUE(cs.poll(1000).kind == CmdSender::None);    // rate limited (< 2 s since last)
  a = cs.poll(2100);
  TEST_ASSERT_TRUE(a.kind == CmdSender::Send);
  TEST_ASSERT_EQUAL_INT16(175, a.value);
}

// ---------- EventRetry ----------
void test_event_retry_schedule() {
  EventRetry er;
  er.start(100, 0);
  TEST_ASSERT_TRUE(er.poll(2999) == EventRetry::None);
  TEST_ASSERT_TRUE(er.poll(3000) == EventRetry::Resend);
  er.markResent(101, 3000);
  TEST_ASSERT_TRUE(er.poll(8999) == EventRetry::None);        // +6 s
  TEST_ASSERT_TRUE(er.poll(9000) == EventRetry::Resend);
  er.markResent(102, 9000);
  TEST_ASSERT_TRUE(er.poll(20999) == EventRetry::None);       // +12 s
  TEST_ASSERT_TRUE(er.poll(21000) == EventRetry::Resend);
  er.markResent(103, 21000);
  TEST_ASSERT_TRUE(er.poll(33000) == EventRetry::GaveUp);     // 3 retries done, then give up
  TEST_ASSERT_FALSE(er.active());

  er.start(200, 0);
  er.markResent(201, 3000);
  TEST_ASSERT_TRUE(er.onAck(201));                            // ack of a retry frame satisfies the event
  TEST_ASSERT_FALSE(er.active());
  er.start(300, 0);
  TEST_ASSERT_FALSE(er.onAck(500));                           // unrelated counter
  TEST_ASSERT_TRUE(er.active());
}

// ---------- end-to-end over a lossy link ----------
namespace {
struct Msg { uint32_t at; uint8_t buf[AB_MAX_FRAME]; size_t n; bool toRx; };
uint32_t rngState = 12345;
bool lose(int pct) { rngState = rngState * 1664525u + 1013904223u; return (int)((rngState >> 16) % 100) < pct; }
}

void test_end_to_end_lossy_link_exactly_once() {
  CmdSender cs; cs.setAckTimeoutMs(500); cs.setMaxTries(4); cs.setTempMinIntervalMs(0);
  CmdReceiver rx;
  TxCounter txc, rxc;
  txc.restore(0); rxc.restore(0);
  Limits lim = goodLimits();
  std::vector<Msg> wire;
  std::map<uint16_t, int> applied;
  int sent = 0, ackedOk = 0, gaveUp = 0, rejected = 0, applyCount = 0;
  const int LOSS = 30;
  uint32_t now = 0;

  for (int step = 0; step < 100 * 150 + 1000; step++) {      // 10 ms ticks
    now = (uint32_t)step * 10;
    if (step % 150 == 0 && step < 100 * 150) {                // a command every 1.5 s
      if ((step / 150) % 2) cs.submit(CMD_RUNSTATE, 1);
      else cs.submit(CMD_TEMPDESIRED, (int16_t)(100 + 5 * ((step / 150) % 40)));
    }
    CmdSender::Action a = cs.poll(now);
    if (a.kind == CmdSender::Send || a.kind == CmdSender::Resend) {
      uint16_t ctr = (a.kind == CmdSender::Send) ? txc.next() : a.ctr;
      if (a.kind == CmdSender::Send) sent++;
      Frame f; f.type = T_CMD; f.src = NODE_TX; f.dst = NODE_RX; f.ctr = ctr;
      Cmd c; c.id = a.cmdId; c.value = a.value;
      f.len = (uint8_t)packCmd(c, f.payload);
      Msg m; m.n = encode(f, KEY, 16, m.buf, sizeof m.buf); m.at = now + 60; m.toRx = true;
      if (!lose(LOSS)) wire.push_back(m);
      cs.markSent(ctr, now);
    } else if (a.kind == CmdSender::GaveUp) {
      gaveUp++;
    }
    for (size_t i = 0; i < wire.size();) {
      if (wire[i].at > now) { i++; continue; }
      Msg m = wire[i];
      wire.erase(wire.begin() + (long)i);
      Frame f;
      TEST_ASSERT_TRUE(decode(m.buf, m.n, KEY, 16, f) == Decode::Ok);
      if (m.toRx) {
        TEST_ASSERT_TRUE(addressedTo(f, NODE_RX, NODE_TX));
        uint8_t res = 0; Cmd c;
        CmdReceiver::Outcome o = rx.onCmd(f, lim, res, c);
        if (o == CmdReceiver::Apply) { applied[f.ctr]++; applyCount++; }
        if (o != CmdReceiver::Drop) {
          Frame ack; ack.type = T_ACK; ack.src = NODE_RX; ack.dst = NODE_TX; ack.ctr = rxc.next();
          Ack aa; aa.ctr = f.ctr; aa.code = res;
          ack.len = (uint8_t)packAck(aa, ack.payload);
          Msg r; r.n = encode(ack, KEY, 16, r.buf, sizeof r.buf); r.at = now + 40; r.toRx = false;
          if (!lose(LOSS)) wire.push_back(r);
        }
      } else {
        Ack aa;
        TEST_ASSERT_TRUE(unpackAck(f.payload, f.len, aa));
        CmdSender::AckEvent ev = cs.onAck(aa.ctr, aa.code);
        if (ev == CmdSender::AckOk) ackedOk++;
        if (ev == CmdSender::AckRejected) rejected++;
      }
    }
  }
  TEST_ASSERT_TRUE(sent > 50);
  TEST_ASSERT_EQUAL_INT(0, rejected);
  TEST_ASSERT_EQUAL_INT(sent, ackedOk + gaveUp);              // every command ends acknowledged or reported failed
  TEST_ASSERT_TRUE(ackedOk * 100 >= sent * 80);               // 30% loss each way, 4 tries: ~93% expected
  for (std::map<uint16_t, int>::iterator it = applied.begin(); it != applied.end(); ++it)
    TEST_ASSERT_EQUAL_INT(1, it->second);                     // retries and duplicates never apply twice
  TEST_ASSERT_TRUE(applyCount >= ackedOk);                    // every acknowledged command was applied
  TEST_ASSERT_TRUE(applyCount <= sent);
}

void test_captured_frame_replay_is_not_applied() {
  CmdReceiver rx;
  Limits lim = goodLimits();
  uint8_t first[AB_MAX_FRAME], later[AB_MAX_FRAME];
  size_t n1 = encodeCmd(CMD_RUNSTATE, 1, 20, KEY, first);     // an attacker records this frame
  size_t n2 = encodeCmd(CMD_RUNSTATE, 0, 21, KEY, later);
  Frame f; Cmd c; uint8_t res;
  TEST_ASSERT_TRUE(decode(first, n1, KEY, 16, f) == Decode::Ok);
  TEST_ASSERT_TRUE(rx.onCmd(f, lim, res, c) == CmdReceiver::Apply);
  TEST_ASSERT_TRUE(decode(later, n2, KEY, 16, f) == Decode::Ok);
  TEST_ASSERT_TRUE(rx.onCmd(f, lim, res, c) == CmdReceiver::Apply);
  TEST_ASSERT_TRUE(decode(first, n1, KEY, 16, f) == Decode::Ok);       // replayed later
  TEST_ASSERT_TRUE(rx.onCmd(f, lim, res, c) == CmdReceiver::Resend);   // re-ACKed, but not applied again
  TEST_ASSERT_TRUE(decode(later, n2, KEY, 16, f) == Decode::Ok);       // replay of the newest frame
  TEST_ASSERT_TRUE(rx.onCmd(f, lim, res, c) == CmdReceiver::Resend);
  for (uint16_t k = 0; k < 100; k++) {                                 // time passes: 100 newer commands
    size_t nk = encodeCmd(CMD_RUNSTATE, 1, (uint16_t)(30 + k), KEY, later);
    TEST_ASSERT_TRUE(decode(later, nk, KEY, 16, f) == Decode::Ok);
    TEST_ASSERT_TRUE(rx.onCmd(f, lim, res, c) == CmdReceiver::Apply);
  }
  TEST_ASSERT_TRUE(decode(first, n1, KEY, 16, f) == Decode::Ok);       // the recorded frame is now stale
  TEST_ASSERT_TRUE(rx.onCmd(f, lim, res, c) == CmdReceiver::Drop);
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(test_sha256_and_hmac_vectors);
  RUN_TEST(test_frame_roundtrip_all_payloads);
  RUN_TEST(test_any_bit_flip_is_rejected);
  RUN_TEST(test_wrong_key_short_and_long);
  RUN_TEST(test_reflected_frame_not_addressed_to_sender);
  RUN_TEST(test_replay_guard);
  RUN_TEST(test_tx_counter);
  RUN_TEST(test_validate_cmd);
  RUN_TEST(test_cmd_receiver_apply_duplicate_stale_reject);
  RUN_TEST(test_cmd_retry_after_interleaved_frame_is_reacked);
  RUN_TEST(test_cmd_sender_retries_then_gives_up);
  RUN_TEST(test_cmd_sender_ack_after_retry_and_wrong_ack_ignored);
  RUN_TEST(test_cmd_sender_stop_preempts_latest_wins_and_rate_limit);
  RUN_TEST(test_event_retry_schedule);
  RUN_TEST(test_end_to_end_lossy_link_exactly_once);
  RUN_TEST(test_captured_frame_replay_is_not_applied);
  return UNITY_END();
}
