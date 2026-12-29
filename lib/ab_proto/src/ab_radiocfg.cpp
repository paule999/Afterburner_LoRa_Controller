#include "ab_radiocfg.h"

namespace ab {

static inline void w16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)(v >> 8); }
static inline uint16_t r16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline void w32(uint8_t* p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); }
static inline uint32_t r32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

// id, freq kHz (u32), bandwidth in 100 Hz (u16), SF, CR, power dBm (s8), delay ms (u16)
size_t packProposal(const RadioProposal& pr, uint8_t* o) {
  o[0] = pr.id;
  w32(o + 1, pr.p.freqHz / 1000);
  w16(o + 5, (uint16_t)(pr.p.bwHz / 100));
  o[7] = pr.p.sf; o[8] = pr.p.cr; o[9] = (uint8_t)pr.p.powerDbm;
  w16(o + 10, pr.delayMs);
  return 12;
}

bool unpackProposal(const uint8_t* in, size_t n, RadioProposal& pr) {
  if (n != 12) return false;
  pr.id = in[0];
  pr.p.freqHz = r32(in + 1) * 1000UL;
  pr.p.bwHz = (uint32_t)r16(in + 5) * 100UL;
  pr.p.sf = in[7]; pr.p.cr = in[8]; pr.p.powerDbm = (int8_t)in[9];
  pr.delayMs = r16(in + 10);
  if (pr.delayMs < 500 || pr.delayMs > 20000) return false;
  return true;                                       // the radio limits are checked separately (checkLimits)
}

size_t packRadioAck(uint8_t id, uint8_t status, uint8_t* o) { o[0] = id; o[1] = status; return 2; }
bool unpackRadioAck(const uint8_t* in, size_t n, uint8_t& id, uint8_t& status) {
  if (n != 2) return false;
  id = in[0]; status = in[1];
  return true;
}

// ------------------------------------------------------------------ sender
bool RadioCfgTx::start(const RadioParams& oldP, const RadioParams& newP, uint32_t now) {
  if (busy()) return false;
  if (haveBlock_ && (int32_t)(now - blockedUntil_) < 0) return false;
  if (!radioAllowed(newP)) return false;                                         // radio limits, the module's abilities, and exact on the wire
  old_ = oldP; new_ = newP;
  id_++;
  tries_ = 0; saved_ = false; fail_ = FailNone; state_ = Proposing; lastTx_ = now;
  return true;
}

RadioCfgTx::Act RadioCfgTx::poll(uint32_t now) {
  switch (state_) {
    case Proposing:
      if (tries_ == 0 || (uint32_t)(now - lastTx_) >= t_.ackTimeoutMs) {
        if (tries_ >= t_.maxPropose) { state_ = Failed; fail_ = FailNoAck; haveBlock_ = true; blockedUntil_ = now + kRadioCooldownMs; return ActNone; }
        tries_++; lastTx_ = now;
        return ActSendPropose;
      }
      return ActNone;
    case WaitSwitch:
      if ((int32_t)(now - switchAt_) >= 0) {
        state_ = Committing; commitStart_ = now; nextCommit_ = now + t_.guardMs;
        return ActSwitchToNew;
      }
      return ActNone;
    case Committing:
      if ((uint32_t)(now - commitStart_) >= t_.windowMs) {
        state_ = Failed; fail_ = FailNoDone; haveBlock_ = true; blockedUntil_ = now + kRadioCooldownMs;
        return ActRevertToOld;
      }
      if ((int32_t)(now - nextCommit_) >= 0) { nextCommit_ = now + t_.commitEveryMs; return ActSendCommit; }
      return ActNone;
    case Succeeded:
      if (!saved_) { saved_ = true; return ActSaveNew; }
      return ActNone;
    default:
      return ActNone;
  }
}

void RadioCfgTx::onAck(uint8_t id, uint8_t status, uint32_t now) {
  if (state_ != Proposing || id != id_) return;
  if (status == RADIO_ACCEPTED) { state_ = WaitSwitch; switchAt_ = now + t_.switchDelayMs; }
  else { state_ = Failed; fail_ = status == RADIO_BUSY ? FailBusy : FailRefused; }
}

void RadioCfgTx::onDone(uint8_t id, uint32_t) {
  if (state_ == Committing && id == id_) state_ = Succeeded;
}

// ---------------------------------------------------------------- receiver
uint8_t RadioCfgRx::onPropose(const RadioProposal& pr, bool legal, uint32_t) {
  if (state_ == Trial) return RADIO_BUSY;
  if (!legal) return RADIO_REFUSED;
  if (state_ == Acked && pr.id == id_) return RADIO_ACCEPTED;                   // a repeat of the PROPOSE: our ACK was lost
  pending_ = pr.p; id_ = pr.id; delayMs_ = pr.delayMs;
  haveCommitted_ = false;
  state_ = Acked; armed_ = false;
  return RADIO_ACCEPTED;
}

void RadioCfgRx::onAckSent(uint32_t now) {
  if (state_ != Acked) return;
  armed_ = true; switchAt_ = now + delayMs_;                                    // every ACK restarts the countdown, to stay in step with the sender
}

bool RadioCfgRx::onCommit(uint8_t id, uint32_t) {
  if (state_ == Trial && id == id_) { state_ = Idle; committedId_ = id; haveCommitted_ = true; savePending_ = true; return true; }
  if (state_ == Idle && haveCommitted_ && id == committedId_) return true;      // DONE was lost: answer again
  return false;
}

RadioCfgRx::Act RadioCfgRx::poll(uint32_t now) {
  if (savePending_) { savePending_ = false; return ActSaveNew; }
  if (state_ == Acked && armed_ && (int32_t)(now - switchAt_) >= 0) {
    state_ = Trial; trialUntil_ = now + kRadioTrialMs;
    return ActSwitchToNew;
  }
  if (state_ == Trial && (int32_t)(now - trialUntil_) >= 0) { state_ = Idle; return ActRevertToOld; }
  return ActNone;
}

}  // namespace ab
