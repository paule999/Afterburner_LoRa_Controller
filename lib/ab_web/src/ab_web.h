#pragma once
// Sender side of the web page link, hardware independent.
//  - Shadow: holds the last STATUS/CONFIG received over LoRa and renders it as the flat JSON the unmodified
//    index.html expects from an Afterburner (full dump for Refresh, only-the-changes for live updates).
//  - parseWebCommands: turns a message from the page into allowed commands; everything else is reported as Blocked.
#include "ab_settings.h"
#include "ab_radio.h"
#include "ab_ui.h"
#include <stddef.h>
#include <stdint.h>
#include "ab_frame.h"

namespace ab {

// runString()/errorString() are declared in ab_ui.h (included above) and defined in lib/ab_ui.

struct WebCmd {
  enum Kind : uint8_t { None, Run, Temp, Local, Blocked, Time, Setting, LogReq, Radio, Resync };
  Kind kind = None;
  int16_t value = 0;       // Run: 0 or 1; Temp: degrees C x10
  int32_t big = 0;         // Time: the phone's local time as seconds since midnight (0..86399)
  uint32_t client = 0;     // websocket client id, filled in by the caller
  char key[16] = {0};      // Local/Blocked/Setting: the key (truncated); for Setting the value is in `big`, and SetDefaults (value 1) restores all defaults
};

// Scans one page message. Allowed: PhoneTime (local seconds since midnight, answered by the sender itself for its clock; never forwarded over LoRa), RunState (exactly 0 or 1), TempDesired (a number), and the Refresh/SQuery/IQuery/MQuery
// requests (reported once as Local: answer them from the shadow, never forward), and the sender's own settings (Set*, whole numbers, range checked by the caller;
// SetDefaults = 1 restores all defaults), and the radio change (Radio kind: RadioFreq kHz, RadioBW kHz, RadioSF, RadioCR, RadioPower dBm, then RadioApply = 1 change both
// ends with the confirm-or-revert handshake / 2 apply on this sender only; RadioDefaults = 1; whole numbers, validated by the caller), and Resync = 1 (force a counter resync with the receiver, same as serial key y or the OLED menu: nothing is sent to the heater). Settings are answered by the sender itself and never forwarded. Anything else is Blocked.
// Returns the number of entries written (at most maxOut); 0 if the text is not a well-formed JSON object.
size_t parseWebCommands(const char* s, size_t n, WebCmd* out, size_t maxOut);

// The commands log as one small reply for the asking page: {"LogN":3,"Log":"t,k,v,r,n;t,k,v,r,n;..."}, newest first, where
// t = seconds after the sender woke, k = kind (1 run, 2 temp, 3 resync, 4 access point), v = value, r = result (0 queued, 1 ACK, 2 refused,
// 3 no ACK, 4 no echo, 5 started, 6 done), n = tries. Only digits, '-', ',' and ';' appear, so no escaping is needed. Returns 0 if `cap` is too small.
size_t logJson(const EventLog& log, char* out, size_t cap);

// What the sender itself knows (not from the heater): fixed radio settings and the state of the links. Shown on the page's link-status page.
struct RadioInfo { uint8_t sf = 0; uint16_t bwKHz = 0; uint32_t freqKHz = 0; int8_t powerDbm = 0; uint8_t cr = 0; };   // cr = denominator 5..8
struct LinkInfo {
  bool heard = false;          // a valid frame from the receiver arrived recently
  uint32_t ageSec = 0;         // seconds since the last one (callers quantise it so the page is not flooded)
  int16_t rssi = 0;            // of the last frame, dBm
  int16_t snr10 = 0;           // of the last frame, x10 dB
  uint32_t frames = 0, bad = 0, dropped = 0;   // frames accepted / rejected (bad MAC, not addressed) / dropped as duplicate or stale
  bool syncing = false;        // counter resync in progress
  uint16_t resyncs = 0;        // completed resyncs since boot
};

// Result of the page's latest command, shown on the page as a short message. A new `seq` is issued on every change so the page
// reacts even when the same state repeats. Sent only as a live update, never in a Refresh dump (a reconnecting page must not replay it).
struct CmdFeedback {
  enum State : uint8_t { None = 0, Sending = 1, Acked = 2, Rejected = 3, Unconfirmed = 4, NoEcho = 5, SetupMode = 6, RadioBusy = 7 };
  uint16_t seq = 0;
  uint8_t kind = 0;            // 1 = RunState, 2 = TempDesired
  uint8_t state = None;
  int16_t value = 0;           // RunState 0/1, TempDesired x10 C
};

class Shadow {
 public:
  void setRadio(const RadioInfo& r) { cur_.r = r; cur_.hasRadio = true; }
  void setLink(const LinkInfo& l) { cur_.l = l; cur_.hasLink = true; }
  void onStatus(const Status& s);      // tier-C fields are kept when a later STATUS has none
  void onNoData(bool abUp, bool abWifi) { cur_.noData = true; cur_.s.abUp = abUp; cur_.s.abWifi = abWifi; }
  void onConfig(const Config& c);
  void setRadioCfg(uint8_t state, uint8_t why) { cur_.rcState = state; cur_.rcWhy = why; }
  void setSetupMode(bool on) { cur_.setup = on; }
  void setSettings(const Settings& st) { cur_.st = st; cur_.hasSettings = true; }
  void setCmd(uint8_t kind, uint8_t state, int16_t value) { cur_.cmd.seq++; if (!cur_.cmd.seq) cur_.cmd.seq = 1; cur_.cmd.kind = kind; cur_.cmd.state = state; cur_.cmd.value = value; }
  bool haveStatus() const { return cur_.hasStatus; }
  bool haveConfig() const { return cur_.hasConfig; }

  // Everything known, as one JSON object. Returns the length, or 0 if nothing is known yet or the buffer is too small.
  size_t fullJson(char* out, size_t cap) const;
  // Only what changed since the previous diffJson call (the Afterburner moderates its output the same way).
  // Returns 0 if nothing changed or the buffer is too small (in that case nothing is marked as sent).
  size_t diffJson(char* out, size_t cap);

 private:
  struct Snap { bool hasStatus = false, hasConfig = false, hasRadio = false, hasLink = false, hasSettings = false, setup = false, noData = false; uint8_t rcState = 0, rcWhy = 0; Settings st; Status s; Config c; RadioInfo r; LinkInfo l; CmdFeedback cmd; };
  static size_t render(const Snap& cur, const Snap* prev, char* out, size_t cap);
  Snap cur_, sent_;
};

}  // namespace ab
