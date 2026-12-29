#pragma once
// Hardware-independent protocol logic (replay protection, counters, retries, command validation).
// Everything takes the current time as an argument.
#include <stddef.h>
#include <stdint.h>
#include "ab_frame.h"

namespace ab {

// ---------- replay protection ----------
// Sliding window (like IPsec anti-replay): a counter is accepted if it is 1..1000 ahead of the newest accepted one,
// or up to 63 behind it and not seen before (frames can interleave: a command retry may arrive after newer frames).
// A counter seen before is a Duplicate (a retry: re-ACK it, don't re-apply). Anything older is Stale.
class ReplayGuard {
 public:
  enum Verdict : uint8_t { New, Duplicate, Stale };
  Verdict check(uint16_t ctr) const {
    if (!primed_) return New;                 // first valid frame after boot with nothing stored
    uint16_t ahead = (uint16_t)(ctr - last_);
    if (ahead == 0) return Duplicate;
    if (ahead <= 1000) return New;
    uint16_t back = (uint16_t)(last_ - ctr);
    if (back < 64) return ((seen_ >> back) & 1u) ? Duplicate : New;
    return Stale;
  }
  void accept(uint16_t ctr) {
    if (!primed_) { last_ = ctr; seen_ = 1; primed_ = true; return; }
    uint16_t ahead = (uint16_t)(ctr - last_);
    if (ahead == 0) return;
    if (ahead <= 1000) { seen_ = (ahead >= 64) ? 0 : (seen_ << ahead); seen_ |= 1u; last_ = ctr; return; }
    uint16_t back = (uint16_t)(last_ - ctr);
    if (back < 64) seen_ |= ((uint64_t)1 << back);
  }
  // After a reboot: refuse everything at or behind the stored counter.
  void restore(uint16_t last) { last_ = last; seen_ = ~(uint64_t)0; primed_ = true; }
  uint16_t last() const { return last_; }
  bool primed() const { return primed_; }

 private:
  uint16_t last_ = 0;
  uint64_t seen_ = 0;     // bit n set = counter (last_ - n) has been accepted
  bool primed_ = false;
};

// Per-sender frame counter. Persist value() whenever persistDue() is true after next();
// on boot call restore(saved) (adds 16, so a crash never reuses a counter).
class TxCounter {
 public:
  void restore(uint16_t saved) { ctr_ = (uint16_t)(saved + 16); }
  void jumpTo(uint16_t v) { ctr_ = v; }         // resync: the caller persists value()
  uint16_t next() { return ++ctr_; }
  bool persistDue() const { return (ctr_ & 15) == 0; }
  uint16_t value() const { return ctr_; }

 private:
  uint16_t ctr_ = 0;
};

// ---------- command validation (RX side) ----------
struct Limits {
  bool linkUp = false;          // the Afterburner link is up: all that STOP needs
  bool valid = false;           // false until the Afterburner config has been read
  bool thermostat = true;       // thermostat mode (TempDesired is degrees C) vs fixed-Hz mode
  int16_t thermMin10 = 0, thermMax10 = 0;
  int16_t tempMin10 = 0, tempMax10 = 0;
  uint8_t thermStep = 1;        // 1 = 0.5 C, 2 = 1.0 C
};

// Validates (and quantises) a command. Returns ACK_OK, ACK_REJECTED or ACK_AB_DOWN.
uint8_t validateCmd(uint8_t cmdId, int16_t& value, const Limits& lim);

// ---------- RX: handling an incoming CMD frame ----------
class CmdReceiver {
 public:
  enum Outcome : uint8_t { Drop, Resend, Apply, Reject };
  // Apply/Reject: send ACK(frame.ctr, result). Resend: send ACK(frame.ctr, result) again, don't re-apply.
  // Drop: stale/unknown counter, send nothing.
  Outcome onCmd(const Frame& f, const Limits& lim, uint8_t& result, Cmd& cmdOut);
  // Use this guard for ALL frames from the sender (not just commands) so the counter stream stays consistent.
  ReplayGuard& guard() { return guard_; }

 private:
  struct Entry { uint16_t ctr = 0; uint8_t result = 0; bool used = false; };
  void remember(uint16_t ctr, uint8_t result) { ring_[pos_] = Entry(); ring_[pos_].ctr = ctr; ring_[pos_].result = result; ring_[pos_].used = true; pos_ = (uint8_t)((pos_ + 1) & 7); }
  bool lookup(uint16_t ctr, uint8_t& result) const {
    for (uint8_t i = 0; i < 8; i++) if (ring_[i].used && ring_[i].ctr == ctr) { result = ring_[i].result; return true; }
    return false;
  }
  ReplayGuard guard_;
  Entry ring_[8];
  uint8_t pos_ = 0;
};

// ---------- TX: one outstanding command with retries ----------
class CmdSender {
 public:
  enum Kind : uint8_t { None, Send, Resend, GaveUp };
  struct Action { Kind kind; uint8_t cmdId; int16_t value; uint16_t ctr; uint8_t attempt; };
  enum AckEvent : uint8_t { AckNone, AckOk, AckRejected };

  void setAckTimeoutMs(uint32_t ms) { ackTimeout_ = ms; }
  void setMaxTries(uint8_t n) { maxTries_ = n; }
  void setTempMinIntervalMs(uint32_t ms) { tempMinInterval_ = ms; }

  // Latest value wins per command type; a stop abandons whatever is in flight and replaces a queued start.
  void submit(uint8_t cmdId, int16_t value);

  // Call regularly. Send: allocate a counter, transmit, then markSent(ctr). Resend: transmit with a.ctr, then markSent(a.ctr).
  Action poll(uint32_t nowMs);
  void markSent(uint16_t ctr, uint32_t nowMs);

  // Feed ACK frames in. `cmdIdOut` (optional) receives the acknowledged command id.
  AckEvent onAck(uint16_t ackCtr, uint8_t result, uint8_t* cmdIdOut = nullptr);

  bool busy() const { return inflight_.active || runQ_.valid || tempQ_.valid; }

 private:
  struct Slot { bool valid = false; int16_t value = 0; };
  struct Inflight { bool active = false; uint8_t cmdId = 0; int16_t value = 0; uint16_t ctr = 0; uint8_t tries = 0; uint32_t deadline = 0; };
  Slot runQ_, tempQ_;
  Inflight inflight_;
  uint32_t ackTimeout_ = 1000;
  uint32_t tempMinInterval_ = 2000;
  uint32_t lastTempSend_ = 0;
  bool tempSentOnce_ = false;
  uint8_t maxTries_ = 4;   // first send + 3 retries
};

// ---------- RX: acknowledged uplink events ----------
// After sending a STATUS with needAck: retries at about 3 s, 6 s, 12 s, 12 s, then gives up.
// Each retry should be a fresh snapshot with a new counter.
class EventRetry {
 public:
  enum Kind : uint8_t { None, Resend, GaveUp };
  void start(uint16_t ctr, uint32_t nowMs, uint32_t jitterMs = 0);
  Kind poll(uint32_t nowMs);
  void markResent(uint16_t ctr, uint32_t nowMs, uint32_t jitterMs = 0);
  bool onAck(uint16_t ackCtr);   // true if it satisfied the pending event
  bool active() const { return active_; }

 private:
  bool active_ = false;
  uint16_t first_ = 0;
  uint8_t retries_ = 0;
  uint32_t due_ = 0;
};

}  // namespace ab
