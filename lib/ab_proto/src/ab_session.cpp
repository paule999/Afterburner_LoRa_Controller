#include "ab_session.h"

namespace ab {

// ---------- validation ----------
uint8_t validateCmd(uint8_t cmdId, int16_t& value, const Limits& lim) {
  if (cmdId == CMD_RUNSTATE && value == 0) return lim.linkUp ? ACK_OK : ACK_AB_DOWN;   // STOP never waits for the config
  if (!lim.valid) return ACK_AB_DOWN;
  if (cmdId == CMD_RUNSTATE) return (value == 0 || value == 1) ? ACK_OK : ACK_REJECTED;
  if (cmdId == CMD_TEMPDESIRED) {
    int16_t lo = lim.thermostat ? lim.thermMin10 : lim.tempMin10;
    int16_t hi = lim.thermostat ? lim.thermMax10 : lim.tempMax10;
    int32_t v = value;
    if (lim.thermostat) {                       // snap to the thermostat step (fixed-Hz mode is range-checked only)
      int32_t step = (lim.thermStep == 2) ? 10 : 5;
      if (v < 0) return ACK_REJECTED;
      v = ((v + step / 2) / step) * step;
    }
    if (v < lo || v > hi) return ACK_REJECTED;
    value = (int16_t)v;
    return ACK_OK;
  }
  return ACK_REJECTED;
}

// ---------- CmdReceiver ----------
CmdReceiver::Outcome CmdReceiver::onCmd(const Frame& f, const Limits& lim, uint8_t& result, Cmd& cmdOut) {
  ReplayGuard::Verdict v = guard_.check(f.ctr);
  if (v == ReplayGuard::Stale) return Drop;
  if (v == ReplayGuard::Duplicate) return lookup(f.ctr, result) ? Resend : Drop;
  Cmd c;
  if (f.type != T_CMD || !unpackCmd(f.payload, f.len, c)) return Drop;
  guard_.accept(f.ctr);
  result = validateCmd(c.id, c.value, lim);
  remember(f.ctr, result);
  cmdOut = c;
  return result == ACK_OK ? Apply : Reject;
}

// ---------- CmdSender ----------
void CmdSender::submit(uint8_t cmdId, int16_t value) {
  if (cmdId == CMD_RUNSTATE) {
    runQ_.valid = true;
    runQ_.value = value;
    if (value == 0) inflight_.active = false;   // a stop preempts anything in flight
  } else if (cmdId == CMD_TEMPDESIRED) {
    tempQ_.valid = true;
    tempQ_.value = value;
  }
}

CmdSender::Action CmdSender::poll(uint32_t nowMs) {
  Action none = { None, 0, 0, 0, 0 };
  if (inflight_.active) {
    if (inflight_.tries == 0) {
      Action a = { Send, inflight_.cmdId, inflight_.value, 0, 1 };   // caller never reported the send
      return a;
    }
    if ((int32_t)(nowMs - inflight_.deadline) < 0) return none;
    if (inflight_.tries < maxTries_) {
      Action a = { Resend, inflight_.cmdId, inflight_.value, inflight_.ctr, (uint8_t)(inflight_.tries + 1) };
      return a;
    }
    Action g = { GaveUp, inflight_.cmdId, inflight_.value, inflight_.ctr, inflight_.tries };
    inflight_.active = false;
    return g;
  }

  uint8_t id = 0;
  int16_t val = 0;
  if (runQ_.valid) {
    id = CMD_RUNSTATE; val = runQ_.value; runQ_.valid = false;
  } else if (tempQ_.valid && (!tempSentOnce_ || (uint32_t)(nowMs - lastTempSend_) >= tempMinInterval_)) {
    id = CMD_TEMPDESIRED; val = tempQ_.value; tempQ_.valid = false;
  } else {
    return none;
  }
  inflight_.active = true;
  inflight_.cmdId = id;
  inflight_.value = val;
  inflight_.ctr = 0;
  inflight_.tries = 0;
  inflight_.deadline = 0;
  Action a = { Send, id, val, 0, 1 };
  return a;
}

void CmdSender::markSent(uint16_t ctr, uint32_t nowMs) {
  if (!inflight_.active) return;
  inflight_.ctr = ctr;
  inflight_.tries++;
  inflight_.deadline = nowMs + ackTimeout_;
  if (inflight_.cmdId == CMD_TEMPDESIRED && inflight_.tries == 1) {
    lastTempSend_ = nowMs;
    tempSentOnce_ = true;
  }
}

CmdSender::AckEvent CmdSender::onAck(uint16_t ackCtr, uint8_t result, uint8_t* cmdIdOut) {
  if (!inflight_.active || inflight_.tries == 0 || ackCtr != inflight_.ctr) return AckNone;
  if (cmdIdOut) *cmdIdOut = inflight_.cmdId;
  inflight_.active = false;
  return result == ACK_OK ? AckOk : AckRejected;
}

// ---------- EventRetry ----------
static const uint32_t EVENT_WAIT_MS[4] = { 3000, 6000, 12000, 12000 };

void EventRetry::start(uint16_t ctr, uint32_t nowMs, uint32_t jitterMs) {
  active_ = true;
  first_ = ctr;
  retries_ = 0;
  due_ = nowMs + EVENT_WAIT_MS[0] + jitterMs;
}

EventRetry::Kind EventRetry::poll(uint32_t nowMs) {
  if (!active_) return None;
  if ((int32_t)(nowMs - due_) < 0) return None;
  if (retries_ < 3) return Resend;
  active_ = false;
  return GaveUp;
}

void EventRetry::markResent(uint16_t, uint32_t nowMs, uint32_t jitterMs) {
  if (!active_) return;
  if (retries_ < 3) retries_++;
  due_ = nowMs + EVENT_WAIT_MS[retries_] + jitterMs;
}

bool EventRetry::onAck(uint16_t ackCtr) {
  if (!active_) return false;
  if ((uint16_t)(ackCtr - first_) < 64) { active_ = false; return true; }
  return false;
}

}  // namespace ab
