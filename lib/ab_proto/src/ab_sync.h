#pragma once
// Counter resync between sender (TX) and receiver (RX), hardware independent. Time and random numbers are passed in.
//
// Problem: each side only accepts frames whose counter is 1..1000 ahead of the newest one it accepted. If the sender is left
// on while the receiver is off (it keeps transmitting), reboots many times, or either side loses its stored counter, the
// two drift apart and every frame is dropped as stale, with nobody at the receiver to fix it.
//
// Handshake (all frames authenticated with the shared key; counters are NOT checked on these frames, one-time nonces are):
//   TX -> RX  SYNC_REQ  {nonceT}
//   RX -> TX  SYNC_CHAL {nonceT, nonceR, rxSeenTx}   rxSeenTx = newest sender counter the receiver accepted (0 if none)
//   TX -> RX  SYNC_ACK  {nonceR, newTxCtr}           newTxCtr = max(own counter, rxSeenTx) + 16: it only ever moves FORWARD
//   RX -> TX  SYNC_DONE {nonceR}
// The sender also takes the CHAL frame's own header counter as the new baseline for frames from the receiver.
// Why a recorded frame cannot be replayed to break or hijack this: a replayed SYNC_REQ only makes the receiver answer with a
// challenge nobody can answer (rate-limited); a replayed SYNC_ACK carries an old nonceR and is refused; a replayed SYNC_CHAL
// carries an old nonceT and is ignored. After a handshake the receiver refuses every counter at or below newTxCtr, so frames
// recorded before it stay dead. Residual risk: if the receiver itself loses its counter (flash wipe), old recorded status
// frames could be replayed to the sender until its counter passes them (display only; commands go the other way).
#include <stddef.h>
#include <stdint.h>
#include "ab_frame.h"

namespace ab {

struct SyncChal { uint32_t nonceT = 0, nonceR = 0; uint16_t rxSeenTx = 0; };
struct SyncAck { uint32_t nonceR = 0; uint16_t txCtr = 0; };

size_t packSyncReq(uint32_t nonceT, uint8_t* out);                 // 4 bytes
bool unpackSyncReq(const uint8_t* in, size_t n, uint32_t& nonceT);
size_t packSyncChal(const SyncChal& c, uint8_t* out);              // 10 bytes
bool unpackSyncChal(const uint8_t* in, size_t n, SyncChal& c);
size_t packSyncAck(const SyncAck& a, uint8_t* out);                // 6 bytes
bool unpackSyncAck(const uint8_t* in, size_t n, SyncAck& a);
size_t packSyncDone(uint32_t nonceR, uint8_t* out);                // 4 bytes
bool unpackSyncDone(const uint8_t* in, size_t n, uint32_t& nonceR);

// ---------- RX side ----------
class SyncServer {
 public:
  enum AckResult : uint8_t { Reject, Accepted, Repeat };   // Accepted: adopt newBase. Repeat: already done, just resend DONE.
  static const uint32_t CHAL_VALID_MS = 15000, CHAL_MIN_GAP_MS = 2000, HELLO_MIN_GAP_MS = 10000;

  // A SYNC_REQ arrived. `fresh` is a new random value, `rxSeenTx` the newest accepted sender counter (0 if none).
  // Returns true if a CHAL should be sent (rate-limited: replayed requests cannot make the receiver chatter).
  bool onReq(uint32_t now, uint32_t nonceT, uint32_t fresh, uint16_t rxSeenTx, SyncChal& out);
  // A SYNC_ACK arrived. `primed`/`last` describe the receiver's replay guard; a primed guard only accepts forward moves.
  AckResult onAck(uint32_t now, const SyncAck& a, bool primed, uint16_t last, uint16_t* newBase);
  // Rate limit for the 'please resync' invitation sent when a valid frame arrives with a stale counter.
  bool helloDue(uint32_t now);

 private:
  bool active_ = false, haveChal_ = false, haveDone_ = false, haveHello_ = false;
  uint32_t nonceR_ = 0, issuedAt_ = 0, lastChal_ = 0, doneNonce_ = 0, lastHello_ = 0;
  uint16_t doneBase_ = 0;
};

// ---------- TX side ----------
class SyncClient {
 public:
  enum Kind : uint8_t { None, SendReq, SendAck };
  struct Action { Kind kind; uint32_t nonceT, nonceR; uint16_t txCtr; };
  struct Params {
    uint32_t stepTimeoutMs = 3000;   // wait this long for each reply before repeating the step
    uint8_t stepTries = 3;
    uint32_t minGapMs = 30000;       // after a failed attempt wait this long, doubling up to maxGapMs
    uint32_t maxGapMs = 300000;
  };

  void setParams(const Params& p) { p_ = p; }
  // Something suggests the counters are out of step (silence, no ACK, stale frame, HELLO). Ignored while a handshake runs
  // or inside the back-off gap after a failed one.
  void trigger(uint32_t now);
  void force();                  // manual request: ignores the back-off
  // Call regularly with a fresh random value. Returns what to transmit now, if anything.
  Action poll(uint32_t now, uint32_t fresh);
  // A CHAL frame arrived. True if it answers our request: set the sender counter to *newTxCtr (and persist it) and take the
  // frame's header counter as the new baseline for frames from the receiver.
  bool onChal(uint32_t now, const SyncChal& c, uint16_t myTxCtr, uint16_t* newTxCtr);
  bool onDone(uint32_t now, uint32_t nonceR);   // true: resync complete
  bool busy() const { return state_ != Idle; }

 private:
  enum State : uint8_t { Idle, Want, WaitChal, AckNow, WaitDone };
  void fail(uint32_t now);
  Params p_;
  State state_ = Idle;
  uint32_t nonceT_ = 0, nonceR_ = 0, deadline_ = 0, nextAllowed_ = 0, gap_ = 0;
  uint16_t newTxCtr_ = 0;
  uint8_t tries_ = 0;
  bool haveGap_ = false;
};

}  // namespace ab
