#include "ab_ui.h"
#include <stdio.h>
#include <string.h>

namespace ab {

const char* runString(uint8_t rs) {
  switch (rs) {
    case 0: case 1: return "Stopped/Ready";
    case 2: return "Igniting...";
    case 3: return "Ignition retry pause";
    case 4: return "Ignited";
    case 5: return "Running";
    case 6: return "Stopping";
    case 7: return "Shutting down";
    case 8: return "Cooling";
    case 9: return "Heating glow plug";
    case 10: return "Suspended";
    case 11: return "Suspending...";
    case 12: return "Suspend cooling";
    default: return "Unknown";
  }
}

const char* errorString(uint8_t es) {
  static const char* const t[] = {
    "E-00: OK", "E-00: OK", "E-01: Low voltage", "E-02: High voltage", "E-03: Glow plug fault", "E-04: Pump fault",
    "E-05: Overheat", "E-06: Motor fault", "E-07: No heater comms", "E-08: Flame out", "E-09: Temp sense",
    "E-10: Ignition fail", "E-11: Failed 1st ignite", "E-12: Excess fuel shutdown", "E-13: Low voltage cutout",
    "E-14: Body Sensor failure", "E-15: Crazy Pump"
  };
  return es < sizeof t / sizeof t[0] ? t[es] : "E-??: Unknown";
}

// ---------------------------------------------------------------- ButtonDecoder
ButtonDecoder::Event ButtonDecoder::update(bool pressed, uint32_t now) {
  if (pressed != raw_) { raw_ = pressed; rawSince_ = now; }
  if (raw_ != stable_ && (uint32_t)(now - rawSince_) >= DEBOUNCE_MS) {
    stable_ = raw_;
    if (stable_) { downSince_ = rawSince_; longFired_ = false; }
    else return longFired_ ? None : Short;
  }
  if (stable_ && !longFired_ && (uint32_t)(now - downSince_) >= longMs_) { longFired_ = true; return Long; }
  return None;
}

// ---------------------------------------------------------------- EventLog
void EventLog::add(uint8_t kind, int16_t value, uint8_t result, uint8_t tries, uint32_t tSec) {
  LogEntry& e = e_[head_];
  e.kind = kind; e.value = value; e.result = result; e.tries = tries; e.tSec = tSec;
  head_ = (uint8_t)((head_ + 1) % N);
  if (count_ < N) count_++;
}

// ---------------------------------------------------------------- UiLogic
namespace {
const char* const MENU[] = { "Link info", "Commands", "Resync", "About", "Back" };

const char* shortRun(uint8_t rs) {
  switch (rs) {
    case 0: return "Stopped";
    case 1: return "Starting";
    case 2: return "Igniting";
    case 3: return "Ignition retry";
    case 4: return "Ignited";
    case 5: return "Running";
    case 6: return "Stopping";
    case 7: return "Shutting down";
    case 8: return "Cooling";
    case 9: return "Glow plug";
    case 10: return "Suspended";
    case 11: return "Suspending";
    case 12: return "Suspend cooling";
    default: return "Unknown";
  }
}

void fmt10(char* out, size_t n, int v) {
  int a = v < 0 ? -v : v;
  snprintf(out, n, "%s%d.%d", v < 0 ? "-" : "", a / 10, a % 10);
}

int16_t clamp16(int v, int lo, int hi) { return (int16_t)(v < lo ? lo : (v > hi ? hi : v)); }
}  // namespace

const char* UiLogic::menuLabel(uint8_t i) { return i < MENU_N ? MENU[i] : ""; }

void UiLogic::configure(const UiConfig& c) { cfg_ = c; }

void UiLogic::begin(uint32_t now, uint8_t wakeBtn, bool stillHeld) {
  screen_ = SCR_WAKE; menu_ = 0; logScroll_ = 0; confirmStart_ = false;
  wakeAt_ = lastActivity_ = now;
  flashUntil_ = setShownUntil_ = 0; apWasIdle_ = false; fbState_ = 0;
  pendingValid_ = false; tempUnsent_ = false; hasTap_ = false;
  armed_ = !(wakeBtn < BTN_COUNT && stillHeld);      // the press that woke the board is used up when it ends
}

UiAction UiLogic::onButton(uint8_t btn, ButtonDecoder::Event ev, const UiInputs& in, uint32_t now) {
  UiAction a;
  if (ev == ButtonDecoder::None || btn >= BTN_COUNT) return a;
  touch(now);
  if (!armed_) {                                     // first press after waking only wakes (a held enter carries on and opens the prompt)
    armed_ = true;
    if (!(btn == BTN_ENTER && ev == ButtonDecoder::Long)) return a;
  }
  const bool isLong = ev == ButtonDecoder::Long;
  if (btn != BTN_ENTER || isLong) hasTap_ = false;    // only two plain taps of enter in a row count
  switch (screen_) {
    case SCR_WAKE:
      if (btn == BTN_ENTER) {
        if (!isLong) {                               // double tap = access point on/off; a single tap does nothing
          if (hasTap_ && (uint32_t)(now - lastTap_) <= cfg_.doubleMs) { hasTap_ = false; a.kind = in.apOn ? UiAction::ApOff : UiAction::ApOn; }
          else { hasTap_ = true; lastTap_ = now; }
          break;
        }
        if (!in.haveStatus) break;                   // state unknown: nothing to confirm
        uint8_t rs = in.runState;
        if (rs == 6 || rs == 7 || rs == 8) break;    // already stopping / cooling
        confirmStart_ = (rs == 0);
        confirmUntil_ = now + cfg_.confirmMs;
        screen_ = SCR_CONFIRM;
      } else if (btn == BTN_UP && isLong) {
        menu_ = 0; screen_ = SCR_MENU;
      } else if (!isLong && in.haveStatus) {
        // STATUS alone is enough: the temperature in it is real and a step is a step. CONFIG only refines the step and
        // the limits, and it may never arrive at all (some heaters only send ThermMin/ThermMax after a config change),
        // so waiting for it left UP and DOWN dead. Without it: 0.5 C steps and no clamp.
        int step = in.haveConfig ? ((in.thermStep == 2) ? 10 : 5) : 5;
        int base = (pendingValid_ && (int32_t)(pendingUntil_ - now) > 0) ? pendingDesired_ : in.tempDesired10;
        int nv = base + (btn == BTN_UP ? step : -step);
        pendingDesired_ = in.haveConfig ? clamp16(nv, in.thermMin10, in.thermMax10) : (int16_t)nv;
        pendingValid_ = true; pendingUntil_ = now + 10000;
        setShownUntil_ = now + cfg_.setShowMs; setValue_ = pendingDesired_;
        tempUnsent_ = true; tempPressAt_ = now;      // sent from tick() once the presses stop, so a run of taps is ONE command
      }
      break;
    case SCR_CONFIRM:
      if (btn == BTN_ENTER && !isLong) { a.kind = UiAction::SendRun; a.value = confirmStart_ ? 1 : 0; noteCommandSent(now); }
      toWake();
      break;
    case SCR_MENU:
      if (isLong) { toWake(); break; }
      if (btn == BTN_DOWN) menu_ = (uint8_t)((menu_ + MENU_N - 1) % MENU_N);
      else if (btn == BTN_UP) menu_ = (uint8_t)((menu_ + 1) % MENU_N);
      else if (menu_ == 0) screen_ = SCR_LINK;
      else if (menu_ == 1) { logScroll_ = 0; screen_ = SCR_LOG; }
      else if (menu_ == 2) { a.kind = UiAction::Resync; screen_ = SCR_LINK; }   // the link page shows the resync count
      else if (menu_ == 3) screen_ = SCR_ABOUT;
      else toWake();
      break;
    case SCR_LOG:
      if (btn == BTN_DOWN && !isLong) { if (logScroll_) logScroll_--; }
      else if (btn == BTN_UP && !isLong) { if (in.logCount && logScroll_ + 1 < in.logCount) logScroll_++; }
      else screen_ = SCR_MENU;
      break;
    case SCR_LINK:
    case SCR_ABOUT:
      screen_ = SCR_MENU;
      break;
  }
  return a;
}

UiAction UiLogic::tick(const UiInputs& in, uint32_t now) {
  UiAction a;
  if (tempUnsent_ && (uint32_t)(now - tempPressAt_) >= cfg_.tempSettleMs) {
    tempUnsent_ = false;
    a.kind = UiAction::SendTemp; a.value = pendingDesired_;
    noteCommandSent(now);
    return a;                                         // the other checks below run on the next tick
  }
  if (screen_ == SCR_CONFIRM && (int32_t)(now - confirmUntil_) >= 0) toWake();
  if (screen_ != SCR_WAKE && screen_ != SCR_CONFIRM && (uint32_t)(now - lastActivity_) >= 15000) toWake();
  if (pendingValid_ && (int32_t)(now - pendingUntil_) >= 0) pendingValid_ = false;
  if (pendingValid_ && in.tempDesired10 == pendingDesired_) pendingValid_ = false;   // the heater echoed it
  if (in.apOn && in.apClients == 0) {
    if (!apWasIdle_) { apWasIdle_ = true; apNoClientSince_ = now; }
    else if ((uint32_t)(now - apNoClientSince_) >= cfg_.apIdleOffMs) { apWasIdle_ = false; a.kind = UiAction::ApOff; }
  } else {
    apWasIdle_ = false;
  }
  return a;
}

bool UiLogic::shouldSleep(const UiInputs& in, uint32_t now) const {
  if (in.apOn || in.cmdBusy || in.syncing || in.setupMode || tempUnsent_) return false;
  if (screen_ == SCR_CONFIRM) return false;
  return (uint32_t)(now - lastActivity_) >= cfg_.sessionMs;
}

uint8_t UiLogic::confirmSecLeft(uint32_t now) const {
  if (screen_ != SCR_CONFIRM || (int32_t)(confirmUntil_ - now) <= 0) return 0;
  return (uint8_t)((confirmUntil_ - now + 999) / 1000);
}

void UiLogic::wakeModel(const UiInputs& in, uint32_t now, WakeModel& m) const {
  memset(&m, 0, sizeof m);
  strcpy(m.unit, "C");
  if (in.clockSecOfDay >= 0) {
    int h24 = (int)(in.clockSecOfDay / 3600), mi = (int)((in.clockSecOfDay / 60) % 60);
    int h12 = h24 % 12; if (h12 == 0) h12 = 12;
    snprintf(m.clock, sizeof m.clock, "%d:%02d", h12, mi);
    strcpy(m.ampm, h24 >= 12 ? "PM" : "AM");
  }
  m.showSet = (int32_t)(setShownUntil_ - now) > 0;
  if (m.showSet) fmt10(m.temp, sizeof m.temp, setValue_);
  else if (in.haveStatus) fmt10(m.temp, sizeof m.temp, in.tempCurrent10);
  else strcpy(m.temp, "--");
  if (m.showSet) fmt10(m.setTemp, sizeof m.setTemp, setValue_);          // follows the +/- presses until the heater echoes
  else if (in.haveStatus) fmt10(m.setTemp, sizeof m.setTemp, in.tempDesired10);
  else strcpy(m.setTemp, "--");

  if (!in.haveStatus) strcpy(m.status, (in.noHeaterData && in.heardRx) ? "no heater data" : noReply(in, now) ? "no link" : "connecting...");
  else if (in.errorState >= 2) snprintf(m.status, sizeof m.status, "%s", errorString(in.errorState));
  else snprintf(m.status, sizeof m.status, "%s", shortRun(in.runState));

  if (in.hasVolts) {
    snprintf(m.volts, sizeof m.volts, "%d.%dV", in.inputV10 / 10, in.inputV10 % 10);
    m.battBars = in.inputV10 >= 124 ? 4 : in.inputV10 >= 120 ? 3 : in.inputV10 >= 115 ? 2 : in.inputV10 >= 110 ? 1 : 0;
  } else {
    strcpy(m.volts, "--");
  }
  m.linkLost = !in.heardRx;
  m.linkBars = in.rssi > -70 ? 4 : in.rssi > -85 ? 3 : in.rssi > -100 ? 2 : in.rssi > -115 ? 1 : 0;
  m.apIcon = in.apOn;
  m.fb[0] = 0; m.fbBad = false;
  if (fbState_) {
    uint32_t age = now - fbAt_;
    switch (fbState_) {
      case 1: if (age < 20000) { if (fbTries_ > 1) snprintf(m.fb, sizeof m.fb, "Retry %u/%u", fbTries_, fbMax_); else strcpy(m.fb, "Sending..."); } break;
      case 2: if (age < 2500) strcpy(m.fb, "ACK ok"); break;
      case 3: if (age < 4000) { strcpy(m.fb, "Rejected"); m.fbBad = true; } break;
      case 4: if (age < 5000) { strcpy(m.fb, "No ACK"); m.fbBad = true; } break;
      case 5: if (age < 5000) { strcpy(m.fb, "No heater echo"); m.fbBad = true; } break;
    }
  }
  if (screen_ == SCR_CONFIRM) snprintf(m.prompt, sizeof m.prompt, "%s", confirmStart_ ? "Start now?" : "Stop now?");
}

LedState UiLogic::led(const UiInputs& in, uint32_t now) const {
  if ((int32_t)(flashUntil_ - now) > 0) return LedState{255, 255, 255, LED_STEADY};      // command sent
  if (in.setupMode) return LedState{160, 0, 255, LED_STEADY};                            // purple
  if (in.apOn) return LedState{0, 0, 255, LED_STEADY};                                   // blue: access point on
  if (!in.heardRx) {
    if ((uint32_t)(now - wakeAt_) < cfg_.noLinkMs) return LedState{0, 0, 255, LED_BREATHE};   // connecting
    return LedState{255, 0, 0, LED_STEADY};                                              // LoRa lost
  }
  if (!in.haveStatus || !in.abUp || !in.abWifi || in.syncing) return LedState{255, 110, 0, LED_STEADY};   // amber
  return LedState{0, 255, 0, LED_STEADY};                                                // all good
}

}  // namespace ab
