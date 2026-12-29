#pragma once
// Confirm-or-revert radio settings change (plan section 3d). Hardware independent: frame payloads and the two state machines, tested on
// the PC with a lossy-link simulation. The firmware only applies the actions (switch the radio, save to flash, send a frame).
//
//   TX                                   RX
//   PROPOSE(id, params, delay) -------->  checks the limits, keeps it as pending            (old settings)
//   <-------------------- ACK(id, status)                                                    (old settings)
//   switches `delay` after the ACK        switches `delay` after sending the ACK
//   COMMIT(id) every ~2 s ------------->  id matches while on trial: asks for the save
//   <------------------------ DONE(id)                                                       (new settings)
//   saves on DONE                         saves, answers every repeated COMMIT with DONE
//
// Nothing is saved before the commit. The receiver goes back to the old settings by itself if no COMMIT arrives within kTrialMs of its
// switch, so it cannot be stranded; the sender goes back if no DONE arrives within its window. A power cycle before the save also reverts.
// Known corner (documented, tiny): if the receiver saved the new settings and every DONE is lost, the sender reverts and the two differ;
// the page's "apply locally" / "radio defaults" actions recover that.
#include <stdint.h>
#include <stddef.h>
#include "ab_radio.h"

namespace ab {

struct RadioProposal {
  uint8_t id = 0;
  RadioParams p;
  uint16_t delayMs = 3000;
};
size_t packProposal(const RadioProposal& pr, uint8_t* out);                // 13 bytes
bool unpackProposal(const uint8_t* in, size_t n, RadioProposal& pr);       // false on a short frame or out-of-range fields
enum RadioAckStatus : uint8_t { RADIO_ACCEPTED = 0, RADIO_REFUSED = 1, RADIO_BUSY = 2 };
size_t packRadioAck(uint8_t id, uint8_t status, uint8_t* out);             // 2 bytes
bool unpackRadioAck(const uint8_t* in, size_t n, uint8_t& id, uint8_t& status);
// COMMIT and DONE carry only the id: use packU8 / unpackU8.

static const uint32_t kRadioTrialMs = 60000;      // receiver: back to the old settings if no COMMIT within this after its switch (must exceed the sender's longest window)
static const uint32_t kRadioCooldownMs = 70000;   // sender: after a failed attempt the receiver may still be on trial (up to kRadioTrialMs + the switch delay): wait before trying again

class RadioCfgTx {
 public:
  enum State : uint8_t { Idle, Proposing, WaitSwitch, Committing, Succeeded, Failed };
  enum Fail : uint8_t { FailNone, FailNoAck, FailRefused, FailNoDone, FailBusy };
  enum Act : uint8_t { ActNone, ActSendPropose, ActSwitchToNew, ActSendCommit, ActRevertToOld, ActSaveNew };
  struct Timing {
    uint32_t ackTimeoutMs = 3000;      // between PROPOSE attempts (the firmware sets it from the airtime)
    uint8_t maxPropose = 4;
    uint16_t switchDelayMs = 3000;
    uint32_t guardMs = 500;            // first COMMIT this long after the switch
    uint32_t commitEveryMs = 2000;
    uint32_t windowMs = 24000;         // give up (and go back) after this long on the new settings; the firmware raises it to 8 commit intervals at slow settings (never above ~45 s)
  };
  void setTiming(const Timing& t) { t_ = t; }
  // False if a change is already running, the cooldown is still on, or the new settings fail the radio limits check.
  bool start(const RadioParams& oldP, const RadioParams& newP, uint32_t now);
  Act poll(uint32_t now);              // call often; each action is returned once
  void onAck(uint8_t id, uint8_t status, uint32_t now);
  void onDone(uint8_t id, uint32_t now);
  State state() const { return state_; }
  Fail fail() const { return fail_; }
  bool busy() const { return state_ == Proposing || state_ == WaitSwitch || state_ == Committing; }
  RadioProposal proposal() const { RadioProposal r; r.id = id_; r.p = new_; r.delayMs = t_.switchDelayMs; return r; }
  uint8_t id() const { return id_; }
  const RadioParams& newParams() const { return new_; }
  const RadioParams& oldParams() const { return old_; }

 private:
  Timing t_;
  State state_ = Idle;
  Fail fail_ = FailNone;
  RadioParams old_, new_;
  uint8_t id_ = 0, tries_ = 0;
  bool saved_ = false, haveBlock_ = false;
  uint32_t lastTx_ = 0, switchAt_ = 0, commitStart_ = 0, nextCommit_ = 0, blockedUntil_ = 0;
};

class RadioCfgRx {
 public:
  enum State : uint8_t { Idle, Acked, Trial };
  enum Act : uint8_t { ActNone, ActSwitchToNew, ActRevertToOld, ActSaveNew };
  // Returns the status to send in the ACK. `legal` = the caller's checkLimits() result for the proposed settings.
  uint8_t onPropose(const RadioProposal& pr, bool legal, uint32_t now);
  void onAckSent(uint32_t now);        // (re)starts the switch countdown; call after every ACK for an accepted proposal
  bool onCommit(uint8_t id, uint32_t now);   // true: send DONE(id)
  Act poll(uint32_t now);
  State state() const { return state_; }
  bool busy() const { return state_ != Idle; }
  const RadioParams& pending() const { return pending_; }
  uint8_t id() const { return id_; }

 private:
  State state_ = Idle;
  RadioParams pending_;
  uint8_t id_ = 0, committedId_ = 0;
  uint16_t delayMs_ = 0;
  bool armed_ = false, savePending_ = false, haveCommitted_ = false;
  uint32_t switchAt_ = 0, trialUntil_ = 0;
};

}  // namespace ab
