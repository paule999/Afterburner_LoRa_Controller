#pragma once
// Frames the Afterburner's JSON out of a raw serial byte stream (hardware independent: bytes and time are passed in).
// The debug port may carry other text between the JSON objects, so this looks for a '{', follows the nesting (strings and
// escapes are respected) and reports the object once its closing '}' arrives. Anything outside an object is ignored.
//
// A half-received object is thrown away (and counted in resyncs()) when
//   - it grows beyond kAbFrameMax bytes,
//   - nothing arrives for gapMs in the middle of it (the heater stopped talking / a stray '{' in debug text), or
//   - lineMode is on and a line break arrives inside it (an Afterburner object is one line; a stray '{' in a log line must
//     not swallow the real frames that follow).
// After a discard the scanner waits for the next '{' that starts a new object.
#include <stddef.h>
#include <stdint.h>

namespace ab {

static const size_t kAbFrameMax = 4096;

class JsonFrameScanner {
 public:
  explicit JsonFrameScanner(uint32_t gapMs = 400, bool lineMode = true) : gapMs_(gapMs), lineMode_(lineMode) {}
  // Returns true when this byte completed an object: frame()/frameLen() are valid until the next feed().
  bool feed(uint8_t c, uint32_t nowMs);
  const char* frame() const { return buf_; }
  size_t frameLen() const { return len_; }
  uint32_t resyncs() const { return resyncs_; }       // partial objects discarded
  uint32_t frames() const { return frames_; }         // complete objects reported
  void reset();                                        // drop any partial object (keeps the counters)

 private:
  void discard();
  char buf_[kAbFrameMax + 1];
  size_t len_ = 0;
  int depth_ = 0;
  bool inStr_ = false, esc_ = false, done_ = false, skipLine_ = false;
  uint32_t lastByteMs_ = 0, resyncs_ = 0, frames_ = 0, gapMs_;
  bool lineMode_;
};

}  // namespace ab
