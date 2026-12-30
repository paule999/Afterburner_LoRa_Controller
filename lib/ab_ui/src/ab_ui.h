#pragma once
// Sender user interface logic, hardware independent (time and button levels are passed in).
//  - ButtonDecoder: debounce + short / long press per button.
//  - PhoneClock:    the phone's time of day, set by the page, kept across deep sleep by the caller (plain data).
//  - EventLog:      last 25 commands with their result (RAM / RTC memory, no flash).
//  - UiLogic:       screens, the "first press only wakes" rule, confirm prompt, menu, session timer, access point
//                   auto-off, what the wake page and the LED should show.
// Everything takes the current time as an argument.
#include <stddef.h>
#include <stdint.h>

namespace ab {

// Text tables from the Afterburner JSON documentation (docs/JSON2.md), shared by
// the OLED wake page (here) and the web page (lib/ab_web). Unknown values give "Unknown".
const char* runString(uint8_t runState);
const char* errorString(uint8_t errorState);

enum Btn : uint8_t { BTN_ENTER = 0, BTN_UP = 1, BTN_DOWN = 2, BTN_COUNT = 3 };

// ---------------------------------------------------------------- buttons
class ButtonDecoder {
 public:
  enum Event : uint8_t { None, Short, Long };
  void setLongMs(uint32_t ms) { longMs_ = ms; }
  // `pressed` = the raw level (true while the button is down). Call at least every few ms.
  // Short is reported on release, Long as soon as the button has been held long enough (the release after it reports nothing).
  Event update(bool pressed, uint32_t now);
  // Boot after a button woke the board and it is still down: start measuring the hold from `now`.
  void primeHeld(uint32_t now) { stable_ = true; raw_ = true; rawSince_ = now; downSince_ = now; longFired_ = false; }
  bool down() const { return stable_; }

 private:
  static const uint32_t DEBOUNCE_MS = 30;
  uint32_t longMs_ = 1500;
  bool stable_ = false, raw_ = false, longFired_ = false;
  uint32_t rawSince_ = 0, downSince_ = 0;
};

// ---------------------------------------------------------------- phone clock
// Plain data so the caller can keep it in RTC memory. `nowSec` is any clock that keeps running across deep sleep
// (time(nullptr) on the ESP32) and starts at 0 or anything else at power-up; valid is cleared by the caller on power-up.
struct PhoneClock {
  bool valid = false;
  uint32_t secOfDayAtSet = 0;   // local seconds since midnight when the page sent it
  uint32_t nowSecAtSet = 0;
  void set(uint32_t secOfDay, uint32_t nowSec) { if (secOfDay < 86400) { valid = true; secOfDayAtSet = secOfDay; nowSecAtSet = nowSec; } }
  // Local seconds since midnight now, or -1 if never set.
  int32_t secOfDay(uint32_t nowSec) const {
    if (!valid) return -1;
    return (int32_t)((secOfDayAtSet + (uint32_t)(nowSec - nowSecAtSet)) % 86400u);
  }
};

// ---------------------------------------------------------------- events log
struct LogEntry {
  enum Kind : uint8_t { None, Run, Temp, Resync, AccessPoint };
  enum Result : uint8_t { Queued, Acked, Rejected, Unconfirmed, HeaterNoEcho, Started, Done };
  uint8_t kind = None;
  uint8_t result = Queued;
  uint8_t tries = 0;
  int16_t value = 0;       // Run: 0/1; Temp: x10 C
  uint32_t tSec = 0;       // seconds since wake
};
class EventLog {
 public:
  static const uint8_t N = 25;
  void add(uint8_t kind, int16_t value, uint8_t result, uint8_t tries, uint32_t tSec);
  size_t count() const { return count_; }
  const LogEntry& fromNewest(size_t i) const { return e_[(head_ + N - 1 - i) % N]; }   // i = 0 is the newest; i < count()
  void clear() { count_ = 0; head_ = 0; }

 private:
  LogEntry e_[N];
  uint8_t head_ = 0;          // next slot to write
  uint8_t count_ = 0;
};

// ---------------------------------------------------------------- UI logic
enum Screen : uint8_t { SCR_WAKE, SCR_CONFIRM, SCR_MENU, SCR_LINK, SCR_LOG, SCR_ABOUT };

// What the rest of the firmware tells the UI each time round the loop.
struct UiInputs {
  bool haveStatus = false;        // a STATUS arrived since wake (before that the page shows dashes)
  bool haveConfig = false;        // the CONFIG block arrived: thermStep / thermMin10 / thermMax10 are usable...
                                  // ...without it short UP/DOWN still work (0.5 C steps, no clamp); it only refines them
  bool noHeaterData = false;      // the receiver is reachable but has nothing from the heater yet
  uint8_t runState = 0, errorState = 1;
  int16_t tempCurrent10 = 0, tempDesired10 = 0;
  bool hasVolts = false; uint8_t inputV10 = 0;
  bool abUp = false, abWifi = false;     // receiver's websocket / WiFi to the Afterburner
  bool heardRx = false;           // a valid frame from the receiver arrived this session and is not older than LINK_LOST_MS
  uint32_t lastRxAgeSec = 0;
  int16_t rssi = 0; int16_t snr10 = 0;
  uint32_t frames = 0, bad = 0, dropped = 0; uint16_t resyncs = 0;
  bool syncing = false;
  uint8_t logCount = 0;           // entries in the events log (to limit scrolling)
  bool apOn = false; uint8_t apClients = 0;
  bool cmdBusy = false;           // a command is waiting for its ACK / retries
  uint8_t thermStep = 1;          // 1 = 0.5 C, 2 = 1.0 C
  int16_t thermMin10 = 30, thermMax10 = 345;
  int32_t clockSecOfDay = -1;     // phone clock, -1 = not set
  bool setupMode = false;         // true in setup mode (access point forced on, heater commands ignored)
};

struct UiAction {
  enum Kind : uint8_t { None, SendRun, SendTemp, ApOn, ApOff, Resync };
  Kind kind = None;
  int16_t value = 0;     // SendRun: 0/1; SendTemp: x10 C (already stepped and clamped)
};

struct UiConfig {
  uint32_t longPressMs = 1500;
  uint32_t sessionMs = 30000;       // awake time after the last press
  uint32_t doubleMs = 500;          // two taps of enter within this = access point on/off
  uint32_t confirmMs = 5000;        // second press must come within this
  uint32_t setShowMs = 3000;        // "Set" value stays on the big digits this long after a +/- press
  uint32_t tempSettleMs = 800;      // +/- presses are collected; the one SendTemp goes out this long after the last press
  uint32_t noLinkMs = 10000;        // no reply this long after wake: "no link"
  uint32_t apIdleOffMs = 300000;    // access point switches itself off after this long with no page connected
};

// Strings and flags for drawing the wake page (the heater controller's layout).
struct WakeModel {
  char clock[8];         // "11:01" or ""
  char ampm[3];          // "AM" / "PM" or ""
  char temp[8];          // "6.0", "--"
  char setTemp[8];       // desired temperature for the small SET column: "20.0", "--" until a STATUS arrived
  char unit[3];          // "C"
  char status[28];       // bottom line (longest error text is 26 characters)
  char volts[8];         // "13.7V" or "--"
  uint8_t battBars;      // 0..4
  uint8_t linkBars;      // 0..4; meaningful if !linkLost
  bool linkLost;         // draw the LoRa icon crossed / empty
  bool apIcon;           // draw the access point icon with "AP"
  bool showSet;          // big digits show the desired temperature
  char prompt[16];       // "Start now?" / "Stop now?" or ""
  char fb[20];           // command feedback replacing the status line: "Sending...", "ACK ok", ... or ""
  bool fbBad;            // feedback is a failure: draw it as an inverted bar
};

enum LedMode : uint8_t { LED_STEADY, LED_BREATHE };
struct LedState { uint8_t r, g, b; LedMode mode; };

class UiLogic {
 public:
  void configure(const UiConfig& c);
  // Call once after boot. `wakeBtn` is the button that woke the board (BTN_COUNT = none: power-up or reset),
  // `stillHeld` is whether it is still down now.
  void begin(uint32_t now, uint8_t wakeBtn, bool stillHeld);

  // Feed button events (from ButtonDecoder). Returns what the firmware must do.
  UiAction onButton(uint8_t btn, ButtonDecoder::Event ev, const UiInputs& in, uint32_t now);
  // Call every loop pass: expires the confirm prompt / menu timeouts and decides on access point auto-off.
  UiAction tick(const UiInputs& in, uint32_t now);

  // The firmware tells the UI a command was just sent (white LED flash) / a page or serial command counts as activity.
  void noteCommandSent(uint32_t now) { flashUntil_ = now + 300; touch(now); }
  // Command progress for the bottom line. state = 1 sending, 2 acked, 3 rejected, 4 unconfirmed, 5 heater no echo
  // (same numbers as the web page). tries/maxTries label retries while sending.
  void noteFeedback(uint8_t state, uint8_t tries, uint8_t maxTries, uint32_t now) {
    fbState_ = state; fbTries_ = tries; fbMax_ = maxTries; fbAt_ = now; touch(now);
  }
  void touch(uint32_t now) { lastActivity_ = now; }

  bool shouldSleep(const UiInputs& in, uint32_t now) const;
  Screen screen() const { return screen_; }
  uint8_t menuIndex() const { return menu_; }
  uint8_t logScroll() const { return logScroll_; }
  static const uint8_t MENU_N = 5;            // Link info, Commands, Resync, About, Back
  static const char* menuLabel(uint8_t i);

  void wakeModel(const UiInputs& in, uint32_t now, WakeModel& out) const;
  LedState led(const UiInputs& in, uint32_t now) const;
  // Remaining seconds of the confirm prompt, for drawing (0 when none).
  uint8_t confirmSecLeft(uint32_t now) const;
  bool pendingStart() const { return screen_ == SCR_CONFIRM && confirmStart_; }

 private:
  void toWake() { screen_ = SCR_WAKE; }
  bool noReply(const UiInputs& in, uint32_t now) const { return !in.haveStatus && (uint32_t)(now - wakeAt_) >= cfg_.noLinkMs; }
  UiConfig cfg_;
  Screen screen_ = SCR_WAKE;
  uint8_t menu_ = 0, logScroll_ = 0;
  bool armed_ = true;                 // false until the wake press has been used up
  bool confirmStart_ = false;
  bool hasTap_ = false;
  uint32_t lastTap_ = 0;
  bool pendingValid_ = false;
  bool tempUnsent_ = false;           // +/- pressed, final value not yet sent (waiting for tempSettleMs of quiet)
  uint32_t tempPressAt_ = 0;
  int16_t pendingDesired_ = 0, setValue_ = 0;
  uint32_t pendingUntil_ = 0;
  uint8_t fbState_ = 0, fbTries_ = 0, fbMax_ = 0; uint32_t fbAt_ = 0;
  uint32_t confirmUntil_ = 0, lastActivity_ = 0, wakeAt_ = 0, setShownUntil_ = 0, flashUntil_ = 0, apNoClientSince_ = 0;
  bool apWasIdle_ = false;
};

}  // namespace ab
