#include "ab_bootguard.h"

namespace ab {

BootDecision bootDecide(BootState& s, BootReason r, bool enterHeld) {
  bool valid = s.magic == kBootMagic;
  if (!valid) { s.magic = kBootMagic; s.armed = 0; s.unstable = 0; s.pad[0] = s.pad[1] = 0; }   // first power-up: contents were garbage
  if (r == BootReason::DeepSleepWake) { s.armed = 0; return BootDecision::Normal; }
  if (r == BootReason::Software) { s.armed = 0; return BootDecision::Normal; }
  if (r == BootReason::PowerOrReset && enterHeld) { s.armed = 0; s.unstable = 0; return BootDecision::SetupButton; }
  if (s.unstable < 255) s.unstable++;
  if (s.unstable >= kBootLoopLimit) { s.unstable = 0; s.armed = 0; return BootDecision::SetupBootLoop; }
  if (r == BootReason::PowerOrReset) {
    if (valid && s.armed) { s.armed = 0; return BootDecision::SetupDoubleReset; }
    s.armed = 1;
  }
  return BootDecision::Normal;                        // Crash: counted as unstable above, never arms
}

void bootTick(BootState& s, uint32_t up) {
  if (up >= kDoubleResetMs) s.armed = 0;
  if (up >= kStableMs) s.unstable = 0;
}

const char* bootDecisionText(BootDecision d) {
  switch (d) {
    case BootDecision::Normal: return "normal";
    case BootDecision::SetupDoubleReset: return "double reset";
    case BootDecision::SetupButton: return "ENTER held at power-up";
    case BootDecision::SetupBootLoop: return "boot loop, settings restored to defaults";
  }
  return "?";
}

}  // namespace ab
