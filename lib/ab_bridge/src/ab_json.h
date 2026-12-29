#pragma once
// Minimal scanner for the Afterburner's flat JSON objects, e.g. {"RunState":5,"RunString":"Running"}.
// No heap, no dependencies. Nested arrays/objects (events, config lists) are reported as Other and skipped.
#include <stddef.h>
#include <stdint.h>

namespace ab {

struct JsonValue {
  enum Type : uint8_t { Number, String, Other };
  Type type = Other;
  const char* p = nullptr;   // raw token; for strings the text between the quotes (escapes are not decoded)
  size_t n = 0;
  bool toFloat(float& out) const;    // Number only
  bool toInt(int32_t& out) const;    // Number only, rounded to nearest
};

typedef void (*JsonPairFn)(const char* key, size_t keyLen, const JsonValue& v, void* ctx);

// Calls fn for every top-level "key": value pair. Returns false if the text is not a well-formed object
// (pairs before the error may already have been reported).
bool scanFlatJson(const char* s, size_t n, JsonPairFn fn, void* ctx);

}  // namespace ab
