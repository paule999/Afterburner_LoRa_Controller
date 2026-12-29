#pragma once
// Setup mode entry (plan Step 7b). Pure logic so it is tested on the PC; main.cpp keeps `BootState` in RTC no-init memory
// (survives a reset, lost at power-off), maps esp_reset_reason() to BootReason and calls bootDecide() once at start-up and
// bootTick() from the main loop.
//   - Double reset: reset (or power up) twice within kDoubleResetMs.
//   - ENTER held while powering up / pressing reset (works even if RTC memory does not survive the reset button).
//   - Boot loop: kBootLoopLimit boots in a row that never ran for kStableMs (crashes, brown-outs, quick resets):
//     setup mode with the stored settings put back to their defaults.
// Deep-sleep wakes are deliberate, so they never arm or trigger anything. Software restarts (our own) are not counted.
#include <stdint.h>

namespace ab {

struct BootState {
  uint32_t magic;
  uint8_t armed;       // set at a reset boot, cleared after kDoubleResetMs of running: a second reset while set = double reset
  uint8_t unstable;    // boots in a row that did not reach kStableMs
  uint8_t pad[2];
};

enum class BootReason : uint8_t { PowerOrReset, DeepSleepWake, Software, Crash };
enum class BootDecision : uint8_t { Normal, SetupDoubleReset, SetupButton, SetupBootLoop };

static const uint32_t kBootMagic = 0xB007600D;
static const uint32_t kDoubleResetMs = 2000;
static const uint32_t kStableMs = 5000;
static const uint8_t kBootLoopLimit = 5;

BootDecision bootDecide(BootState& s, BootReason reason, bool enterHeld);
void bootTick(BootState& s, uint32_t uptimeMs);        // call often; clears `armed` and `unstable` as the boot proves itself
const char* bootDecisionText(BootDecision d);

}  // namespace ab
