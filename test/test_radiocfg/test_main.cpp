#include <unity.h>
#include <string.h>
#include <stdlib.h>
#include "ab_radiocfg.h"
using namespace ab;
void setUp() {}
void tearDown() {}

static RadioParams P(uint8_t sf, int8_t dbm = 14, uint32_t bw = 125000, uint32_t f = 869525000) { RadioParams p; p.sf = sf; p.powerDbm = dbm; p.bwHz = bw; p.freqHz = f; return p; }
static bool same(const RadioParams& a, const RadioParams& b) { return a.sf == b.sf && a.cr == b.cr && a.powerDbm == b.powerDbm && a.bwHz == b.bwHz && a.freqHz == b.freqHz; }

void test_proposal_roundtrip() {
  RadioProposal a; a.id = 7; a.p = P(10, -3, 250000, 869525000); a.p.cr = 6; a.delayMs = 4000;
  uint8_t b[16]; size_t n = packProposal(a, b);
  TEST_ASSERT_EQUAL(12, n);
  RadioProposal c; TEST_ASSERT_TRUE(unpackProposal(b, n, c));
  TEST_ASSERT_EQUAL(7, c.id); TEST_ASSERT_TRUE(same(a.p, c.p)); TEST_ASSERT_EQUAL(4000, c.delayMs);
  TEST_ASSERT_TRUE(!unpackProposal(b, n - 1, c));
  b[10] = 0; b[11] = 0;                                  // delay 0 ms is refused
  TEST_ASSERT_TRUE(!unpackProposal(b, n, c));
  uint8_t k[2]; uint8_t id, st;
  TEST_ASSERT_EQUAL(2, packRadioAck(9, RADIO_BUSY, k));
  TEST_ASSERT_TRUE(unpackRadioAck(k, 2, id, st) && id == 9 && st == RADIO_BUSY);
  TEST_ASSERT_TRUE(!unpackRadioAck(k, 1, id, st));
}

void test_tx_rejects_illegal_and_busy() {
  RadioCfgTx tx;
  TEST_ASSERT_TRUE(!tx.start(P(9), P(9, 30), 0));                      // 30 dBm: over the e.r.p. limit
  TEST_ASSERT_TRUE(!tx.start(P(9), P(9, 14, 125000, 868100000), 0));   // outside the band
  TEST_ASSERT_TRUE(!tx.start(P(9), P(13), 0));                         // invalid SF
  TEST_ASSERT_TRUE(!tx.start(P(9), P(9, 14, 125000, 869525500), 0));   // not a whole kHz: would not survive the wire
  TEST_ASSERT_EQUAL((int)RadioCfgTx::Idle, (int)tx.state());
  TEST_ASSERT_TRUE(tx.start(P(9), P(10), 0));
  TEST_ASSERT_TRUE(!tx.start(P(9), P(11), 1));                         // already running
}

void test_tx_no_ack_gives_up_and_cools_down() {
  RadioCfgTx tx; tx.start(P(9), P(10), 0);
  int sent = 0; uint32_t t = 0;
  for (; t < 30000; t += 10) { RadioCfgTx::Act a = tx.poll(t); if (a == RadioCfgTx::ActSendPropose) sent++; TEST_ASSERT_TRUE(a == RadioCfgTx::ActNone || a == RadioCfgTx::ActSendPropose); }
  TEST_ASSERT_EQUAL(4, sent);
  TEST_ASSERT_EQUAL((int)RadioCfgTx::Failed, (int)tx.state());
  TEST_ASSERT_EQUAL((int)RadioCfgTx::FailNoAck, (int)tx.fail());
  TEST_ASSERT_TRUE(!tx.start(P(9), P(10), t + 1000));                  // the receiver may still be on trial: wait
  TEST_ASSERT_TRUE(tx.start(P(9), P(10), t + kRadioCooldownMs + 1000));
}

void test_tx_refused_and_busy() {
  RadioCfgTx tx; tx.start(P(9), P(10), 0); tx.poll(0);
  tx.onAck(tx.id(), RADIO_REFUSED, 100);
  TEST_ASSERT_EQUAL((int)RadioCfgTx::FailRefused, (int)tx.fail());
  RadioCfgTx t2; t2.start(P(9), P(10), 0); t2.poll(0);
  t2.onAck((uint8_t)(t2.id() + 1), RADIO_ACCEPTED, 100);                // wrong id is ignored
  TEST_ASSERT_EQUAL((int)RadioCfgTx::Proposing, (int)t2.state());
  t2.onAck(t2.id(), RADIO_BUSY, 100);
  TEST_ASSERT_EQUAL((int)RadioCfgTx::FailBusy, (int)t2.fail());
}

void test_rx_basics() {
  RadioCfgRx rx; RadioProposal pr; pr.id = 3; pr.p = P(10); pr.delayMs = 3000;
  TEST_ASSERT_EQUAL(RADIO_REFUSED, rx.onPropose(pr, false, 0));
  TEST_ASSERT_EQUAL((int)RadioCfgRx::Idle, (int)rx.state());
  TEST_ASSERT_EQUAL(RADIO_ACCEPTED, rx.onPropose(pr, true, 0));
  TEST_ASSERT_EQUAL(RADIO_ACCEPTED, rx.onPropose(pr, true, 100));      // repeat: same answer
  TEST_ASSERT_EQUAL((int)RadioCfgRx::ActNone, (int)rx.poll(5000));     // not armed until the ACK has been sent
  rx.onAckSent(200);
  TEST_ASSERT_EQUAL((int)RadioCfgRx::ActNone, (int)rx.poll(3100));
  rx.onAckSent(3000);                                                  // a repeat ACK restarts the countdown
  TEST_ASSERT_EQUAL((int)RadioCfgRx::ActNone, (int)rx.poll(5900));
  TEST_ASSERT_EQUAL((int)RadioCfgRx::ActSwitchToNew, (int)rx.poll(6000));
  TEST_ASSERT_EQUAL(RADIO_BUSY, rx.onPropose(pr, true, 6100));          // on trial: busy
  TEST_ASSERT_TRUE(!rx.onCommit(4, 6200));                             // wrong id
  TEST_ASSERT_TRUE(rx.onCommit(3, 6300));
  TEST_ASSERT_EQUAL((int)RadioCfgRx::ActSaveNew, (int)rx.poll(6300));
  TEST_ASSERT_EQUAL((int)RadioCfgRx::ActNone, (int)rx.poll(6400));
  TEST_ASSERT_TRUE(rx.onCommit(3, 9000));                              // repeated COMMIT: answered again, nothing more to do
  TEST_ASSERT_EQUAL((int)RadioCfgRx::ActNone, (int)rx.poll(9100));
}

void test_rx_trial_times_out() {
  RadioCfgRx rx; RadioProposal pr; pr.id = 1; pr.p = P(11); pr.delayMs = 2000;
  rx.onPropose(pr, true, 0); rx.onAckSent(0);
  TEST_ASSERT_EQUAL((int)RadioCfgRx::ActSwitchToNew, (int)rx.poll(2000));
  TEST_ASSERT_EQUAL((int)RadioCfgRx::ActNone, (int)rx.poll(2000 + kRadioTrialMs - 1));
  TEST_ASSERT_EQUAL((int)RadioCfgRx::ActRevertToOld, (int)rx.poll(2000 + kRadioTrialMs));
  TEST_ASSERT_EQUAL((int)RadioCfgRx::Idle, (int)rx.state());
  TEST_ASSERT_TRUE(!rx.onCommit(1, 50000));                            // a late COMMIT after the revert is not honoured
  TEST_ASSERT_EQUAL((int)RadioCfgRx::ActNone, (int)rx.poll(50000));
}

// ---- two nodes on a lossy link: frames only arrive when both are on the same settings ----
struct Node { RadioParams cur, saved; };
static uint32_t rng = 1;
static bool lost(int lossPct) { rng = rng * 1664525u + 1013904223u; return (int)((rng >> 16) % 100) < lossPct; }
enum Outcome { BothNew, BothOld, Mismatch, RxLimbo };

static Outcome run(int lossPct, uint32_t seed, RadioCfgTx& tx, RadioCfgRx& rx, Node& nt, Node& nr, bool& txOk) {
  rng = seed * 2654435761u + 12345u;
  RadioParams oldP = P(9), newP = P(11);
  nt.cur = nt.saved = nr.cur = nr.saved = oldP;
  tx.start(oldP, newP, 0);
  for (uint32_t t = 0; t < 200000; t += 10) {
    RadioCfgTx::Act ta = tx.poll(t);
    if (ta == RadioCfgTx::ActSendPropose) {
      if (same(nt.cur, nr.cur) && !lost(lossPct)) {
        RadioProposal pr = tx.proposal();
        uint8_t st = rx.onPropose(pr, checkLimits(pr.p) == LimitResult::Ok, t);
        if (st == RADIO_ACCEPTED || st == RADIO_REFUSED) {
          bool arrives = same(nt.cur, nr.cur) && !lost(lossPct);
          if (st == RADIO_ACCEPTED) rx.onAckSent(t);
          if (arrives) tx.onAck(pr.id, st, t);
        }
      }
    } else if (ta == RadioCfgTx::ActSwitchToNew) nt.cur = tx.newParams();
    else if (ta == RadioCfgTx::ActRevertToOld) nt.cur = tx.oldParams();
    else if (ta == RadioCfgTx::ActSaveNew) nt.saved = tx.newParams();
    else if (ta == RadioCfgTx::ActSendCommit) {
      if (same(nt.cur, nr.cur) && !lost(lossPct)) {
        if (rx.onCommit(tx.id(), t) && same(nt.cur, nr.cur) && !lost(lossPct)) tx.onDone(tx.id(), t);
      }
    }
    RadioCfgRx::Act ra = rx.poll(t);
    if (ra == RadioCfgRx::ActSwitchToNew) nr.cur = rx.pending();
    else if (ra == RadioCfgRx::ActRevertToOld) nr.cur = oldP;
    else if (ra == RadioCfgRx::ActSaveNew) nr.saved = rx.pending();
  }
  txOk = tx.state() == RadioCfgTx::Succeeded;
  if (rx.state() != RadioCfgRx::Idle) return RxLimbo;
  bool tNew = same(nt.cur, newP) && same(nt.saved, newP), tOld = same(nt.cur, oldP) && same(nt.saved, oldP);
  bool rNew = same(nr.cur, newP) && same(nr.saved, newP), rOld = same(nr.cur, oldP) && same(nr.saved, oldP);
  if (tNew && rNew) return BothNew;
  if (tOld && rOld) return BothOld;
  return Mismatch;
}

void test_sim_no_loss_always_succeeds() {
  for (uint32_t s = 1; s <= 20; s++) {
    RadioCfgTx tx; RadioCfgRx rx; Node a, b; bool ok;
    TEST_ASSERT_EQUAL(BothNew, run(0, s, tx, rx, a, b, ok));
    TEST_ASSERT_TRUE(ok);
  }
}
void test_sim_total_loss_changes_nothing() {
  RadioCfgTx tx; RadioCfgRx rx; Node a, b; bool ok;
  TEST_ASSERT_EQUAL(BothOld, run(100, 5, tx, rx, a, b, ok));
  TEST_ASSERT_TRUE(!ok); TEST_ASSERT_EQUAL((int)RadioCfgTx::FailNoAck, (int)tx.fail());
}
void test_sim_lossy_links_never_strand() {
  const int losses[] = {10, 30, 50};
  for (int li = 0; li < 3; li++) {
    int n = 3000, both = 0, old = 0, mismatch = 0, limbo = 0, okc = 0;
    for (int s = 1; s <= n; s++) {
      RadioCfgTx tx; RadioCfgRx rx; Node a, b; bool ok;
      Outcome o = run(losses[li], (uint32_t)s, tx, rx, a, b, ok);
      if (o == BothNew) both++; else if (o == BothOld) old++; else if (o == Mismatch) mismatch++; else limbo++;
      if (ok) okc++;
      if (ok) TEST_ASSERT_EQUAL(BothNew, o);                            // the sender only reports success when the receiver has saved
    }
    printf("  loss %d%%: new %d, reverted %d, mismatch %d, limbo %d (of %d)\n", losses[li], both, old, mismatch, limbo, n);
    TEST_ASSERT_EQUAL(0, limbo);                                       // the receiver is never left on trial
    TEST_ASSERT_TRUE(both + old + mismatch == n);
    if (losses[li] <= 30) TEST_ASSERT_TRUE(mismatch * 100 <= n * 2);   // the documented corner stays rare
  }
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_proposal_roundtrip); RUN_TEST(test_tx_rejects_illegal_and_busy); RUN_TEST(test_tx_no_ack_gives_up_and_cools_down);
  RUN_TEST(test_tx_refused_and_busy); RUN_TEST(test_rx_basics); RUN_TEST(test_rx_trial_times_out);
  RUN_TEST(test_sim_no_loss_always_succeeds); RUN_TEST(test_sim_total_loss_changes_nothing); RUN_TEST(test_sim_lossy_links_never_strand);
  return UNITY_END();
}
