#include "ab_serial.h"

namespace ab {

void JsonFrameScanner::reset() { len_ = 0; depth_ = 0; inStr_ = esc_ = done_ = skipLine_ = false; }

void JsonFrameScanner::discard() {
  resyncs_++;
  len_ = 0; depth_ = 0; inStr_ = esc_ = false;
}

bool JsonFrameScanner::feed(uint8_t c, uint32_t nowMs) {
  if (done_) { len_ = 0; done_ = false; }                          // the previous object has been handed out
  bool gap = (int32_t)(nowMs - lastByteMs_) > (int32_t)gapMs_;
  lastByteMs_ = nowMs;
  if (depth_ > 0 && gap) discard();                                // stalled in the middle of an object
  if (skipLine_) {                                                 // after an oversize object: wait for the end of the line
    if (c == '\n' || c == '\r' || gap) skipLine_ = false;
    else return false;
  }
  if (depth_ == 0) {
    if (c != '{') return false;                                    // debug text between objects
    len_ = 0; inStr_ = esc_ = false;
    depth_ = 1;
    buf_[len_++] = (char)c;
    return false;
  }
  if (lineMode_ && !inStr_ && (c == '\n' || c == '\r')) { discard(); return false; }
  if (len_ >= kAbFrameMax) { discard(); skipLine_ = true; return false; }
  buf_[len_++] = (char)c;
  if (inStr_) {
    if (esc_) esc_ = false;
    else if (c == '\\') esc_ = true;
    else if (c == '"') inStr_ = false;
    return false;
  }
  if (c == '"') inStr_ = true;
  else if (c == '{' || c == '[') depth_++;
  else if (c == '}' || c == ']') {
    depth_--;
    if (depth_ == 0) {
      if (c != '}') { discard(); return false; }                   // "{ ... ]": not an object
      buf_[len_] = 0;
      done_ = true;
      frames_++;
      return true;
    }
  }
  return false;
}

}  // namespace ab
