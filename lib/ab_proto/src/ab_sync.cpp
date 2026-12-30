#include "ab_sync.h"

namespace ab {

static void p32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static uint32_t g32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
static void p16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)(v >> 8); }
static uint16_t g16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

size_t packSyncReq(uint32_t n, uint8_t* o) { p32(o, n); return 4; }
bool unpackSyncReq(const uint8_t* in, size_t n, uint32_t& v) { if (n != 4) return false; v = g32(in); return true; }
size_t packSyncChal(const SyncChal& c, uint8_t* o) { p32(o, c.nonceT); p32(o + 4, c.nonceR); p16(o + 8, c.rxSeenTx); return 10; }
bool unpackSyncChal(const uint8_t* in, size_t n, SyncChal& c) {
  if (n != 10) return false;
  c.nonceT = g32(in); c.nonceR = g32(in + 4); c.rxSeenTx = g16(in + 8);
  return true;
}
size_t packSyncAck(const SyncAck& a, uint8_t* o) { p32(o, a.nonceR); p16(o + 4, a.txCtr); return 6; }
bool unpackSyncAck(const uint8_t* in, size_t n, SyncAck& a) { if (n != 6) return false; a.nonceR = g32(in); a.txCtr = g16(in + 4); return true; }
size_t packSyncDone(uint32_t n, uint8_t* o) { p32(o, n); return 4; }
bool unpackSyncDone(const uint8_t* in, size_t n, uint32_t& v) { if (n != 4) return false; v = g32(in); return true; }

// ---------------------------------------------------------------- RX
bool SyncServer::onReq(uint32_t now, uint32_t nonceT, uint32_t fresh, uint16_t rxSeenTx, SyncChal& out) {
  if (haveChal_ && (uint32_t)(now - lastChal_) < CHAL_MIN_GAP_MS) return false;
  if (!active_ || (uint32_t)(now - issuedAt_) > CHAL_VALID_MS) { nonceR_ = fresh; issuedAt_ = now; active_ = true; }
  lastChal_ = now; haveChal_ = true;
  out.nonceT = nonceT; out.nonceR = nonceR_; out.rxSeenTx = rxSeenTx;
  return true;
}

SyncServer::AckResult SyncServer::onAck(uint32_t now, const SyncAck& a, bool primed, uint16_t last, uint16_t* newBase) {
  if (haveDone_ && a.nonceR == doneNonce_ && a.txCtr == doneBase_) return Repeat;    // our DONE was lost: resend it, change nothing
  if (!active_ || (uint32_t)(now - issuedAt_) > CHAL_VALID_MS || a.nonceR != nonceR_) return Reject;
  if (primed) {
    uint16_t d = (uint16_t)(a.txCtr - last);
    if (d == 0 || d >= 32768) return Reject;                                         // only ever forward
  }
  active_ = false;                                                                   // one use only
  haveDone_ = true; doneNonce_ = a.nonceR; doneBase_ = a.txCtr;
  *newBase = a.txCtr;
  return Accepted;
}

bool SyncServer::helloDue(uint32_t now) {
  if (haveHello_ && (uint32_t)(now - lastHello_) < HELLO_MIN_GAP_MS) return false;
  haveHello_ = true; lastHello_ = now;
  return true;
}

// ---------------------------------------------------------------- TX
void SyncClient::trigger(uint32_t now) {
  if (state_ != Idle) return;
  if (haveGap_ && (int32_t)(now - nextAllowed_) < 0) return;
  state_ = Want;
}

void SyncClient::force() {
  if (state_ == Idle) state_ = Want;      // asked for by a person: skip the back-off
}

void SyncClient::fail(uint32_t now) {
  state_ = Idle;
  gap_ = gap_ ? (gap_ * 2 > p_.maxGapMs ? p_.maxGapMs : gap_ * 2) : p_.minGapMs;
  nextAllowed_ = now + gap_;
  haveGap_ = true;
}

SyncClient::Action SyncClient::poll(uint32_t now, uint32_t fresh) {
  Action a = {None, 0, 0, 0};
  switch (state_) {
    case Idle: break;
    case Want:
      nonceT_ = fresh; tries_ = 1; deadline_ = now + p_.stepTimeoutMs; state_ = WaitChal;
      a.kind = SendReq; a.nonceT = nonceT_;
      break;
    case WaitChal:
      if ((int32_t)(now - deadline_) < 0) break;
      if (tries_ >= p_.stepTries) { fail(now); break; }
      tries_++; deadline_ = now + p_.stepTimeoutMs;
      a.kind = SendReq; a.nonceT = nonceT_;
      break;
    case AckNow:
      tries_ = 1; deadline_ = now + p_.stepTimeoutMs; state_ = WaitDone;
      a.kind = SendAck; a.nonceR = nonceR_; a.txCtr = newTxCtr_;
      break;
    case WaitDone:
      if ((int32_t)(now - deadline_) < 0) break;
      if (tries_ >= p_.stepTries) { fail(now); break; }
      tries_++; deadline_ = now + p_.stepTimeoutMs;
      a.kind = SendAck; a.nonceR = nonceR_; a.txCtr = newTxCtr_;
      break;
  }
  return a;
}

bool SyncClient::onChal(uint32_t now, const SyncChal& c, uint16_t myTxCtr, uint16_t* newTxCtr) {
  (void)now;
  if (state_ != WaitChal || c.nonceT != nonceT_) return false;
  uint16_t base = ((uint16_t)(c.rxSeenTx - myTxCtr) < 32768) ? c.rxSeenTx : myTxCtr;   // whichever is further ahead (wrap-safe)
  newTxCtr_ = (uint16_t)(base + 16);
  nonceR_ = c.nonceR;
  state_ = AckNow;
  *newTxCtr = newTxCtr_;
  return true;
}

bool SyncClient::onDone(uint32_t now, uint32_t nonceR) {
  (void)now;
  if ((state_ != WaitDone && state_ != AckNow) || nonceR != nonceR_) return false;
  state_ = Idle; gap_ = 0; haveGap_ = false;
  return true;
}

}  // namespace ab
