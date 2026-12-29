#include "ab_rxsettings.h"
#include <stdio.h>
#include <string.h>

namespace ab {

static const char* const kKeys[kRxKeyCount] = {"wsHost", "wsPort", "wsPath", "holdoffS", "oledSleepS", "abLink", "serBaud"};
const char* rxKey(size_t i) { return i < kRxKeyCount ? kKeys[i] : ""; }

static bool isAlnum(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// Host name or IPv4 literal: letters, digits, '.', '-'; no empty parts, cannot start or end with '.' or '-'. Up to 39 characters.
static bool validHost(const char* h) {
  size_t n = strlen(h);
  if (n == 0 || n > 39) return false;
  if (!isAlnum(h[0]) || !isAlnum(h[n - 1])) return false;
  for (size_t i = 0; i < n; i++) {
    char c = h[i];
    if (!(isAlnum(c) || c == '.' || c == '-')) return false;
    if (c == '.' && h[i + 1] == '.') return false;
  }
  return true;
}

// Path: starts with '/', then letters, digits, '/', '_', '.', '-'; no "..". Up to 31 characters.
static bool validPath(const char* p) {
  size_t n = strlen(p);
  if (n == 0 || n > 31 || p[0] != '/') return false;
  for (size_t i = 0; i < n; i++) {
    char c = p[i];
    if (!(isAlnum(c) || c == '/' || c == '_' || c == '.' || c == '-')) return false;
    if (c == '.' && p[i + 1] == '.') return false;
  }
  return true;
}

// Whole decimal number only: digits, at most maxDigits of them (no sign, spaces, hex or fractions).
static bool parseNum(const char* v, uint32_t& out, size_t maxDigits = 5) {
  size_t n = strlen(v);
  if (n == 0 || n > maxDigits) return false;
  uint32_t x = 0;
  for (size_t i = 0; i < n; i++) { if (v[i] < '0' || v[i] > '9') return false; x = x * 10 + (uint32_t)(v[i] - '0'); }
  out = x;
  return true;
}

static bool validBaud(uint32_t b) { for (size_t i = 0; i < kSerBaudCount; i++) if (kSerBauds[i] == b) return true; return false; }
static const char* linkText(uint8_t l) { return l == AB_LINK_SERIAL ? "serial" : "wifi"; }

static int indexOf(const char* key) {
  for (size_t i = 0; i < kRxKeyCount; i++) if (strcmp(key, kKeys[i]) == 0) return (int)i;
  return -1;
}

bool rxValid(const char* key, const char* value) {
  int i = indexOf(key); uint32_t n;
  switch (i) {
    case 0: return validHost(value);
    case 1: return parseNum(value, n) && n >= 1 && n <= 65535;
    case 2: return validPath(value);
    case 3: return parseNum(value, n) && n >= 5 && n <= 300;
    case 4: return parseNum(value, n) && n <= 3600;
    case 5: return strcmp(value, "wifi") == 0 || strcmp(value, "serial") == 0;
    case 6: return parseNum(value, n, 6) && validBaud(n);
  }
  return false;
}

RxSetResult rxSet(RxSettings& s, const char* key, const char* value) {
  int i = indexOf(key);
  if (i < 0) return RxSetResult::Unknown;
  if (!rxValid(key, value)) return RxSetResult::Invalid;
  uint32_t n = 0;
  switch (i) {
    case 0: strncpy(s.wsHost, value, sizeof s.wsHost - 1); s.wsHost[sizeof s.wsHost - 1] = 0; break;
    case 1: parseNum(value, n); s.wsPort = (uint16_t)n; break;
    case 2: strncpy(s.wsPath, value, sizeof s.wsPath - 1); s.wsPath[sizeof s.wsPath - 1] = 0; break;
    case 3: parseNum(value, n); s.holdoffS = (uint16_t)n; break;
    case 4: parseNum(value, n); s.oledSleepS = (uint16_t)n; break;
    case 5: s.abLink = strcmp(value, "serial") == 0 ? AB_LINK_SERIAL : AB_LINK_WIFI; break;
    case 6: parseNum(value, n, 6); s.serBaud = n; break;
  }
  return RxSetResult::Ok;
}

void rxDefaults(RxSettings& s, const char* host, uint16_t port, const char* path, uint16_t holdoffS, uint16_t oledSleepS,
                uint8_t abLink, uint32_t serBaud) {
  memset(&s, 0, sizeof s);
  strncpy(s.wsHost, host, sizeof s.wsHost - 1);
  s.wsPort = port;
  strncpy(s.wsPath, path, sizeof s.wsPath - 1);
  s.holdoffS = holdoffS; s.oledSleepS = oledSleepS;
  s.abLink = abLink; s.serBaud = serBaud;
}

bool rxValidAll(const RxSettings& s) {
  char t[8];
  snprintf(t, sizeof t, "%u", (unsigned)s.wsPort);
  if (!validHost(s.wsHost) || !validPath(s.wsPath) || !rxValid("wsPort", t)) return false;
  snprintf(t, sizeof t, "%u", (unsigned)s.holdoffS);
  if (!rxValid("holdoffS", t)) return false;
  snprintf(t, sizeof t, "%u", (unsigned)s.oledSleepS);
  if (!rxValid("oledSleepS", t)) return false;
  if (s.abLink != AB_LINK_WIFI && s.abLink != AB_LINK_SERIAL) return false;
  return validBaud(s.serBaud);
}

size_t rxValueText(const RxSettings& s, size_t i, char* out, size_t cap) {
  int w = 0;
  switch (i) {
    case 0: w = snprintf(out, cap, "%s", s.wsHost); break;
    case 1: w = snprintf(out, cap, "%u", (unsigned)s.wsPort); break;
    case 2: w = snprintf(out, cap, "%s", s.wsPath); break;
    case 3: w = snprintf(out, cap, "%u", (unsigned)s.holdoffS); break;
    case 4: w = snprintf(out, cap, "%u", (unsigned)s.oledSleepS); break;
    case 5: w = snprintf(out, cap, "%s", linkText(s.abLink)); break;
    case 6: w = snprintf(out, cap, "%lu", (unsigned long)s.serBaud); break;
    default: return 0;
  }
  return (w < 0 || (size_t)w >= cap) ? 0 : (size_t)w;
}

size_t rxJsonFields(const RxSettings& s, char* out, size_t cap) {
  int w = snprintf(out, cap, "\"wsHost\":\"%s\",\"wsPort\":%u,\"wsPath\":\"%s\",\"holdoffS\":%u,\"oledSleepS\":%u,\"abLink\":\"%s\",\"serBaud\":%lu",
                   s.wsHost, (unsigned)s.wsPort, s.wsPath, (unsigned)s.holdoffS, (unsigned)s.oledSleepS, linkText(s.abLink), (unsigned long)s.serBaud);
  return (w < 0 || (size_t)w >= cap) ? 0 : (size_t)w;   // host and path are validated: only safe characters, no escaping needed
}

}  // namespace ab
