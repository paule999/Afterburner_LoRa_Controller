#include "ab_json.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>

namespace ab {

bool JsonValue::toFloat(float& out) const {
  if (type != Number || n == 0 || n > 31) return false;
  char buf[32];
  memcpy(buf, p, n);
  buf[n] = 0;
  char* end = nullptr;
  float v = strtof(buf, &end);
  if (end == buf || *end != 0) return false;
  out = v;
  return true;
}

bool JsonValue::toInt(int32_t& out) const {
  float f;
  if (!toFloat(f)) return false;
  out = (int32_t)lroundf(f);
  return true;
}

static size_t skipWs(const char* s, size_t i, size_t n) {
  while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
  return i;
}

// s[i] must be the opening quote. On success i is just past the closing quote.
static bool parseString(const char* s, size_t& i, size_t n, size_t& start, size_t& len) {
  i++;
  start = i;
  while (i < n) {
    if (s[i] == '\\') { i += 2; continue; }
    if (s[i] == '"') { len = i - start; i++; return true; }
    i++;
  }
  return false;
}

// s[i] must be '[' or '{'. On success i is just past the matching closer.
static bool skipNested(const char* s, size_t& i, size_t n) {
  int depth = 0;
  while (i < n) {
    char c = s[i];
    if (c == '"') {
      size_t st, ln;
      if (!parseString(s, i, n, st, ln)) return false;
      continue;
    }
    if (c == '[' || c == '{') depth++;
    else if (c == ']' || c == '}') { depth--; if (depth == 0) { i++; return true; } }
    i++;
  }
  return false;
}

bool scanFlatJson(const char* s, size_t n, JsonPairFn fn, void* ctx) {
  size_t i = skipWs(s, 0, n);
  if (i >= n || s[i] != '{') return false;
  i++;
  i = skipWs(s, i, n);
  if (i < n && s[i] == '}') return true;
  for (;;) {
    i = skipWs(s, i, n);
    if (i >= n || s[i] != '"') return false;
    size_t ks, kl;
    if (!parseString(s, i, n, ks, kl)) return false;
    i = skipWs(s, i, n);
    if (i >= n || s[i] != ':') return false;
    i++;
    i = skipWs(s, i, n);
    if (i >= n) return false;

    JsonValue v;
    if (s[i] == '"') {
      size_t vs, vl;
      if (!parseString(s, i, n, vs, vl)) return false;
      v.type = JsonValue::String; v.p = s + vs; v.n = vl;
    } else if (s[i] == '[' || s[i] == '{') {
      size_t st = i;
      if (!skipNested(s, i, n)) return false;
      v.type = JsonValue::Other; v.p = s + st; v.n = i - st;
    } else {
      size_t st = i;
      while (i < n && s[i] != ',' && s[i] != '}' && s[i] != ' ' && s[i] != '\t' && s[i] != '\r' && s[i] != '\n') i++;
      if (i == st) return false;
      char c = s[st];
      v.type = (c == '-' || c == '.' || (c >= '0' && c <= '9')) ? JsonValue::Number : JsonValue::Other;
      v.p = s + st; v.n = i - st;
    }
    fn(s + ks, kl, v, ctx);

    i = skipWs(s, i, n);
    if (i >= n) return false;
    if (s[i] == ',') { i++; continue; }
    if (s[i] == '}') return true;
    return false;
  }
}

}  // namespace ab
