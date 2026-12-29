#include "ab_radio.h"

namespace ab {

uint32_t airtimeMs(uint8_t sf, uint32_t bwHz, uint8_t cr, uint8_t payloadBytes) {
  if (sf < 6 || sf > 12 || bwHz == 0 || cr < 5 || cr > 8) return 0;
  // work in microseconds to stay in integers
  uint64_t tsymUs = ((uint64_t)1000000 << sf) / bwHz;                 // symbol time
  bool ldro = tsymUs > 16000;                                         // low data rate optimise when symbol > 16 ms
  int32_t num = 8 * (int32_t)payloadBytes - 4 * sf + 28 + 16;         // explicit header (H=0), CRC on
  int32_t den = 4 * (sf - (ldro ? 2 : 0));
  int32_t blocks = num > 0 ? (num + den - 1) / den : 0;
  int32_t payloadSyms = 8 + blocks * cr;
  // preamble 8 symbols + 4.25 sync symbols = 12.25; payload symbols after it
  uint64_t totalQuarter = (uint64_t)(49 + 4 * payloadSyms);           // in quarter symbols (12.25 * 4 = 49)
  uint64_t us = totalQuarter * tsymUs / 4;
  return (uint32_t)((us + 500) / 1000);
}

LimitResult checkLimits(const RadioParams& p, int gain) {
  if (p.sf < 6 || p.sf > 12 || p.bwHz < 7800 || p.bwHz > 500000 || p.cr < 5 || p.cr > 8) return LimitResult::BadParams;
  uint32_t half = p.bwHz / 2;
  if (p.freqHz < kBandLowHz + half || p.freqHz + half > kBandHighHz) return LimitResult::OutsideBand;
  // e.r.p. = conducted + antenna gain (dBi) - 2.15 dB; keep it in tenths of a dB to avoid floats
  int erpTenth = p.powerDbm * 10 + gain * 10 - 22;                    // 2.15 rounded up to 2.2 (conservative)
  if (erpTenth > kMaxErpDbm * 10) return LimitResult::TooMuchPower;
  return LimitResult::Ok;
}

bool hardwareOk(const RadioParams& p) {
  if (p.sf < 7 || p.sf > 12 || p.cr < 5 || p.cr > 8) return false;
  if (p.bwHz != 125000 && p.bwHz != 250000) return false;
  if (p.powerDbm < 2 || p.powerDbm > 17) return false;
  if (p.freqHz % 1000 != 0) return false;                                       // the wire format carries whole kHz
  return true;
}

bool radioAllowed(const RadioParams& p, int gain) { return hardwareOk(p) && checkLimits(p, gain) == LimitResult::Ok; }

const char* limitText(LimitResult r) {
  switch (r) {
    case LimitResult::Ok: return "Within UK limits";
    case LimitResult::OutsideBand: return "Outside 869.4-869.65 MHz";
    case LimitResult::TooMuchPower: return "Over 500 mW e.r.p.";
    case LimitResult::BadParams: return "Invalid radio settings";
  }
  return "?";
}

uint32_t lawMsPerHour() { return 3600000UL / 10; }
uint32_t framesPerHourAtLaw(uint32_t ms) { return ms ? lawMsPerHour() / ms : 0; }

}  // namespace ab
