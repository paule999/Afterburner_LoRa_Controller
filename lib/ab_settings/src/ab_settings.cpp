#include "ab_settings.h"
#include <string.h>

namespace ab {

// Order matters: getSetting/settingKey/setSetting all use these indices.
const SettingSpec kSettingSpecs[] = {
  {"SetSessionS",   10, 600},     // seconds awake after the last press
  {"SetApIdleMin",   0, 120},     // minutes; 0 = never switch the access point off by itself
  {"SetLedPct",      0, 100},     // percent
  {"SetLongPressMs", 800, 3000},  // ms
  {"SetConfirmS",    2, 15},      // seconds
  {"SetEventLog",    0, 1},       // 0 off, 1 on
};
const size_t kSettingSpecCount = sizeof kSettingSpecs / sizeof kSettingSpecs[0];

static void put(Settings& s, size_t i, int32_t v) {
  switch (i) {
    case 0: s.sessionS = (uint16_t)v; break;
    case 1: s.apIdleMin = (uint16_t)v; break;
    case 2: s.ledPct = (uint8_t)v; break;
    case 3: s.longPressMs = (uint16_t)v; break;
    case 4: s.confirmS = (uint8_t)v; break;
    case 5: s.eventLog = v != 0; break;
  }
}

int32_t getSetting(const Settings& s, size_t i) {
  switch (i) {
    case 0: return s.sessionS;
    case 1: return s.apIdleMin;
    case 2: return s.ledPct;
    case 3: return s.longPressMs;
    case 4: return s.confirmS;
    case 5: return s.eventLog ? 1 : 0;
  }
  return 0;
}

const char* settingKey(size_t i) { return i < kSettingSpecCount ? kSettingSpecs[i].key : ""; }

SetResult setSetting(Settings& s, const char* key, size_t kl, int32_t v) {
  for (size_t i = 0; i < kSettingSpecCount; i++) {
    const SettingSpec& sp = kSettingSpecs[i];
    if (strlen(sp.key) == kl && memcmp(sp.key, key, kl) == 0) {
      if (v < sp.min || v > sp.max) return SetResult::OutOfRange;
      put(s, i, v);
      return SetResult::Ok;
    }
  }
  return SetResult::Unknown;
}

void clampSettings(Settings& s) {
  for (size_t i = 0; i < kSettingSpecCount; i++) {
    int32_t v = getSetting(s, i);
    if (v < kSettingSpecs[i].min) v = kSettingSpecs[i].min;
    if (v > kSettingSpecs[i].max) v = kSettingSpecs[i].max;
    put(s, i, v);
  }
}

bool settingsEqual(const Settings& a, const Settings& b) {
  for (size_t i = 0; i < kSettingSpecCount; i++) if (getSetting(a, i) != getSetting(b, i)) return false;
  return true;
}

}  // namespace ab
