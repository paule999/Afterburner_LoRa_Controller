#pragma once
// Portable SHA-256 / HMAC-SHA256 (no external dependencies, so it also builds and tests on a PC).
#include <stddef.h>
#include <stdint.h>

namespace ab {

void hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* msg, size_t msgLen, uint8_t out[32]);
void sha256(const uint8_t* msg, size_t len, uint8_t out[32]);

// Constant-time comparison (avoids leaking how many MAC bytes matched).
bool constTimeEq(const uint8_t* a, const uint8_t* b, size_t n);

}  // namespace ab
