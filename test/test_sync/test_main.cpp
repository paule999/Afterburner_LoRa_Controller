#include <unity.h>
#include <string.h>
#include "ab_frame.h"
#include "ab_session.h"
#include "ab_sync.h"

using namespace ab;

void setUp() {}
void tearDown() {}

// Runs one complete handshake in memory. Returns true if the receiver accepted and the sender saw DONE.
static bool handshake(SyncClient& cl, SyncServer& sv, ReplayGuard& rxGuard, TxCounter& txc, uint32_t t, uint32_t nT = 0x11111111, uint32_t nR = 0x22222222) {
  cl.trigger(t);
  SyncClient::Action a = cl.poll(t, nT);
  if (a.kind != SyncClient::SendReq) return false;
  SyncChal chal;
  uint16_t seen = rxGuard.primed() ? rxGuard.last() : 0;
  if (!sv.onReq(t, a.nonceT, nR, seen, chal)) return false;
  uint16_t newCtr;
  if (!cl.onChal(t, chal, txc.value(), &newCtr)) return false;
  txc.jumpTo(newCtr);
  SyncClient::Action b = cl.poll(t + 1, 0);
  if (b.kind != SyncClient::SendAck) return false;
  SyncAck ack; ack.nonceR = b.nonceR; ack.txCtr = b.txCtr;
  uint16_t base = 0;
  SyncServer::AckResult r = sv.onAck(t + 1, ack, rxGuard.primed(), rxGuard.last(), &base);
  if (r != SyncServer::Accepted) return false;
  rxGuard.restore(base);
  return cl.onDone(t + 2, ack.nonceR);
}

void test_sender_far_ahead_recovers() {            // sender left on while the receiver was off / boot loop
  SyncClient cl; SyncServer sv; ReplayGuard rx; TxCounter tx;
  rx.accept(448);
  tx.jumpTo(3976);
  TEST_ASSERT_NOT_EQUAL(ReplayGuard::New, rx.check(3977));        // the bug: stale, dropped
  TEST_ASSERT_TRUE(handshake(cl, sv, rx, tx, 1000));
  uint16_t c = tx.next();
  TEST_ASSERT_EQUAL(ReplayGuard::New, rx.check(c));               // frames flow again
  rx.accept(c);
  for (uint16_t old = 440; old < 460; old++) TEST_ASSERT_NOT_EQUAL(ReplayGuard::New, rx.check(old));   // recorded old frames stay dead
  TEST_ASSERT_NOT_EQUAL(ReplayGuard::New, rx.check(3976));        // and so does the last pre-sync one
  TEST_ASSERT_NOT_EQUAL(ReplayGuard::New, rx.check(3980));
}

void test_sender_counter_behind_recovers() {       // sender flash wiped: counter restarted low
  SyncClient cl; SyncServer sv; ReplayGuard rx; TxCounter tx;
  rx.accept(900);
  tx.jumpTo(5);
  TEST_ASSERT_TRUE(handshake(cl, sv, rx, tx, 1000));
  TEST_ASSERT_EQUAL(916, tx.value());                             // moved forward past what the receiver had seen
  TEST_ASSERT_EQUAL(ReplayGuard::New, rx.check(tx.next()));
  TEST_ASSERT_NOT_EQUAL(ReplayGuard::New, rx.check(901));         // a recorded frame from before the wipe is not accepted
}

void test_receiver_wiped_accepts_any_baseline() {
  SyncClient cl; SyncServer sv; ReplayGuard rx; TxCounter tx;     // receiver guard not primed
  tx.jumpTo(3000);
  TEST_ASSERT_TRUE(handshake(cl, sv, rx, tx, 1000));
  TEST_ASSERT_TRUE(rx.primed());
  TEST_ASSERT_EQUAL(3016, rx.last());
}

void test_wraparound() {
  SyncClient cl; SyncServer sv; ReplayGuard rx; TxCounter tx;
  rx.accept(10);                                                  // receiver wrapped past 65535, sender still near it
  tx.jumpTo(65530);
  SyncChal chal; chal.nonceT = 1; chal.rxSeenTx = 10;
  cl.trigger(0); cl.poll(0, 1);
  uint16_t n;
  TEST_ASSERT_TRUE(cl.onChal(0, chal, 65530, &n));
  TEST_ASSERT_EQUAL(26, n);                                       // 10 is ahead of 65530 modulo 2^16
}

void test_replays_do_not_work() {
  SyncClient cl; SyncServer sv; ReplayGuard rx; TxCounter tx;
  rx.accept(100); tx.jumpTo(2000);
  TEST_ASSERT_TRUE(handshake(cl, sv, rx, tx, 1000));
  uint16_t base;
  SyncAck same; same.nonceR = 0x22222222; same.txCtr = 2016;
  TEST_ASSERT_EQUAL(SyncServer::Repeat, sv.onAck(1500, same, rx.primed(), rx.last(), &base));   // lost DONE: resend, no change
  TEST_ASSERT_EQUAL(2016, rx.last());
  SyncAck other = same; other.txCtr = 2500;                       // same nonce, different counter: not the original
  TEST_ASSERT_EQUAL(SyncServer::Reject, sv.onAck(1500, other, rx.primed(), rx.last(), &base));
  SyncAck unknown; unknown.nonceR = 0xDEADBEEF; unknown.txCtr = 3000;
  TEST_ASSERT_EQUAL(SyncServer::Reject, sv.onAck(1500, unknown, rx.primed(), rx.last(), &base));
}

void test_replayed_request_gets_a_challenge_nobody_can_answer() {
  SyncServer sv; SyncChal c; ReplayGuard rx; rx.accept(50);
  TEST_ASSERT_TRUE(sv.onReq(0, 0xAAAA, 0x1234, 50, c));           // replayed old request
  SyncAck guess; guess.nonceR = 0x1111; guess.txCtr = 500; uint16_t b;
  TEST_ASSERT_EQUAL(SyncServer::Reject, sv.onAck(100, guess, true, 50, &b));
  TEST_ASSERT_FALSE(sv.onReq(500, 0xAAAA, 0x9999, 50, c));        // rate limited: no chatter
  TEST_ASSERT_TRUE(sv.onReq(2500, 0xAAAA, 0x9999, 50, c));
  TEST_ASSERT_EQUAL_HEX32(0x1234, c.nonceR);                      // same challenge reused while still valid
  TEST_ASSERT_TRUE(sv.onReq(60000, 0xBBBB, 0x7777, 50, c));
  TEST_ASSERT_EQUAL_HEX32(0x7777, c.nonceR);                      // new one after expiry
}

void test_expired_and_backward_acks_rejected() {
  SyncServer sv; SyncChal c; uint16_t b;
  TEST_ASSERT_TRUE(sv.onReq(0, 1, 0x55, 900, c));
  SyncAck a; a.nonceR = 0x55; a.txCtr = 916;
  TEST_ASSERT_EQUAL(SyncServer::Reject, sv.onAck(SyncServer::CHAL_VALID_MS + 1, a, true, 900, &b));   // too late
  TEST_ASSERT_TRUE(sv.onReq(60000, 1, 0x66, 900, c));
  a.nonceR = 0x66; a.txCtr = 895;
  TEST_ASSERT_EQUAL(SyncServer::Reject, sv.onAck(60100, a, true, 900, &b));                           // backward
  a.txCtr = 900;
  TEST_ASSERT_EQUAL(SyncServer::Reject, sv.onAck(60100, a, true, 900, &b));                           // not forward
  a.txCtr = 916;
  TEST_ASSERT_EQUAL(SyncServer::Accepted, sv.onAck(60100, a, true, 900, &b));
  TEST_ASSERT_EQUAL(916, b);
}

void test_client_ignores_wrong_replies() {
  SyncClient cl; uint16_t n;
  SyncChal chal; chal.nonceT = 5; chal.nonceR = 6; chal.rxSeenTx = 1;
  TEST_ASSERT_FALSE(cl.onChal(0, chal, 10, &n));                  // not waiting
  cl.trigger(0);
  SyncClient::Action a = cl.poll(0, 0xABCD);
  TEST_ASSERT_EQUAL(SyncClient::SendReq, a.kind);
  TEST_ASSERT_FALSE(cl.onChal(0, chal, 10, &n));                  // wrong nonceT (a replayed CHAL)
  TEST_ASSERT_FALSE(cl.onDone(0, 6));                             // DONE before the ACK step
  chal.nonceT = 0xABCD;
  TEST_ASSERT_TRUE(cl.onChal(0, chal, 10, &n));
  TEST_ASSERT_EQUAL(26, n);                                       // max(10, 1) + 16
  TEST_ASSERT_FALSE(cl.onChal(0, chal, 10, &n));                  // a duplicate CHAL is ignored
  TEST_ASSERT_FALSE(cl.onDone(0, 99));                            // wrong nonce
  cl.poll(1, 0);
  TEST_ASSERT_TRUE(cl.onDone(2, 6));
  TEST_ASSERT_FALSE(cl.busy());
}

void test_client_retries_then_backs_off() {
  SyncClient cl;
  cl.trigger(0);
  TEST_ASSERT_EQUAL(SyncClient::SendReq, cl.poll(0, 1).kind);
  TEST_ASSERT_EQUAL(SyncClient::None, cl.poll(1000, 2).kind);
  TEST_ASSERT_EQUAL(SyncClient::SendReq, cl.poll(3000, 2).kind);  // retry 2
  TEST_ASSERT_EQUAL(SyncClient::SendReq, cl.poll(6000, 2).kind);  // retry 3
  TEST_ASSERT_EQUAL(SyncClient::None, cl.poll(9000, 2).kind);     // gives up
  TEST_ASSERT_FALSE(cl.busy());
  cl.trigger(20000);                                              // inside the 30 s gap: ignored
  TEST_ASSERT_FALSE(cl.busy());
  cl.trigger(40000);
  TEST_ASSERT_TRUE(cl.busy());
  cl.poll(40000, 3); cl.poll(43000, 3); cl.poll(46000, 3); cl.poll(49000, 3);   // fails again: gap doubles to 60 s
  cl.trigger(100000);
  TEST_ASSERT_FALSE(cl.busy());
  cl.trigger(110000);
  TEST_ASSERT_TRUE(cl.busy());
}

void test_lost_ack_step_is_retried() {
  SyncClient cl; SyncChal c; uint16_t n;
  cl.trigger(0); cl.poll(0, 7);
  c.nonceT = 7; c.nonceR = 8; c.rxSeenTx = 0;
  TEST_ASSERT_TRUE(cl.onChal(0, c, 100, &n));
  SyncClient::Action a = cl.poll(1, 0);
  TEST_ASSERT_EQUAL(SyncClient::SendAck, a.kind);
  TEST_ASSERT_EQUAL(116, a.txCtr);
  TEST_ASSERT_EQUAL(SyncClient::None, cl.poll(2000, 0).kind);
  a = cl.poll(4001, 0);                                           // no DONE yet: the same ACK again
  TEST_ASSERT_EQUAL(SyncClient::SendAck, a.kind);
  TEST_ASSERT_EQUAL(116, a.txCtr);
  TEST_ASSERT_EQUAL_HEX32(8, a.nonceR);
}

void test_hello_rate_limit() {
  SyncServer sv;
  TEST_ASSERT_TRUE(sv.helloDue(0));
  TEST_ASSERT_FALSE(sv.helloDue(5000));
  TEST_ASSERT_TRUE(sv.helloDue(10000));
}

void test_payloads_and_authentication() {
  uint8_t key[16], bad[16];
  for (int i = 0; i < 16; i++) { key[i] = (uint8_t)i; bad[i] = (uint8_t)(i + 1); }
  SyncChal c; c.nonceT = 0x01020304; c.nonceR = 0xA0B0C0D0; c.rxSeenTx = 0xBEEF;
  Frame f; f.type = T_SYNC_CHAL; f.src = NODE_RX; f.dst = NODE_TX; f.ctr = 77; f.len = (uint8_t)packSyncChal(c, f.payload);
  uint8_t buf[AB_MAX_FRAME];
  size_t n = encode(f, key, 16, buf, sizeof buf);
  Frame g; TEST_ASSERT_TRUE(decode(buf, n, key, 16, g) == Decode::Ok);
  SyncChal d; TEST_ASSERT_TRUE(unpackSyncChal(g.payload, g.len, d));
  TEST_ASSERT_EQUAL_HEX32(c.nonceT, d.nonceT); TEST_ASSERT_EQUAL_HEX32(c.nonceR, d.nonceR); TEST_ASSERT_EQUAL_HEX16(c.rxSeenTx, d.rxSeenTx);
  TEST_ASSERT_TRUE(decode(buf, n, bad, 16, g) == Decode::BadMac);          // wrong key: cannot forge a challenge
  buf[5] ^= 1;
  TEST_ASSERT_TRUE(decode(buf, n, key, 16, g) == Decode::BadMac);          // tampered nonce
  uint8_t p[16]; uint32_t v;
  TEST_ASSERT_FALSE(unpackSyncChal(p, 9, d)); TEST_ASSERT_FALSE(unpackSyncReq(p, 3, v));
  SyncAck a; a.nonceR = 9; a.txCtr = 1234;
  size_t m = packSyncAck(a, p); SyncAck e; TEST_ASSERT_TRUE(unpackSyncAck(p, m, e)); TEST_ASSERT_EQUAL(1234, e.txCtr);
  Frame h; h.type = T_SYNC_HELLO; h.src = NODE_RX; h.dst = NODE_TX; h.ctr = 1; h.len = 0;                // empty payload frame
  n = encode(h, key, 16, buf, sizeof buf);
  TEST_ASSERT_TRUE(decode(buf, n, key, 16, g) == Decode::Ok); TEST_ASSERT_EQUAL(0, g.len);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_sender_far_ahead_recovers);
  RUN_TEST(test_sender_counter_behind_recovers);
  RUN_TEST(test_receiver_wiped_accepts_any_baseline);
  RUN_TEST(test_wraparound);
  RUN_TEST(test_replays_do_not_work);
  RUN_TEST(test_replayed_request_gets_a_challenge_nobody_can_answer);
  RUN_TEST(test_expired_and_backward_acks_rejected);
  RUN_TEST(test_client_ignores_wrong_replies);
  RUN_TEST(test_client_retries_then_backs_off);
  RUN_TEST(test_lost_ack_step_is_retried);
  RUN_TEST(test_hello_rate_limit);
  RUN_TEST(test_payloads_and_authentication);
  return UNITY_END();
}
