#pragma once
// Sender settings that the user may change from the page (plan Step 7b, slice 1). Hardware independent: validation, defaults and the
// key names live here so they are tested on the PC; main.cpp stores the struct in flash (NVS) and applies it.
// Every value is validated on save AND clamped on load, so a bad stored value can never make the sender unusable.
#include <stdint.h>
#include <stddef.h>

namespace ab {

struct Settings {
  uint16_t sessionS = 30;        // awake time after the last press or command before deep sleep
  uint16_t apIdleMin = 5;        // access point switches itself off after this long with no page connected (0 = never)
  uint8_t  ledPct = 16;          // LED brightness, percent (0 = LED off)
  uint16_t longPressMs = 1500;   // "long" press
  uint8_t  confirmS = 5;         // second press of start/stop must come within this
  bool     eventLog = true;      // keep the commands log
};

struct SettingSpec { const char* key; int32_t min, max; };   // key as sent by the page

// Page key -> allowed range. One table used by the parser, the validator and the tests.
extern const SettingSpec kSettingSpecs[];
extern const size_t kSettingSpecCount;

enum class SetResult : uint8_t { Ok, Unknown, OutOfRange };

// Applies one value. Out-of-range values are refused and nothing changes.
SetResult setSetting(Settings& s, const char* key, size_t keyLen, int32_t value);
// Clamp every field into its range (used after loading from flash).
void clampSettings(Settings& s);
// Reads a field by its table index (for rendering) and the key of that index.
int32_t getSetting(const Settings& s, size_t index);
const char* settingKey(size_t index);
bool settingsEqual(const Settings& a, const Settings& b);

}  // namespace ab
