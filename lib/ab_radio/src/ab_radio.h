#pragma once
// Radio limits for the LoRa link (plan Step 7b). Hardware independent so it is tested on the PC.
// Rule used: Ofcom IR 2030 (UK licence-exempt short range devices), band 869.4-869.65 MHz: 500 mW e.r.p., duty cycle <= 10 %
// (or listen-before-talk, which this link does not do). Checked against the April 2021 edition of IR 2030; Ofcom has published
// later drafts, so keep these numbers in one place (kBand*) and re-check them from time to time.
#include <stdint.h>

namespace ab {

struct RadioParams {
  uint32_t freqHz = 869525000;
  uint32_t bwHz = 125000;
  uint8_t sf = 7;             // 6..12
  uint8_t cr = 5;             // coding rate 4/5..4/8, written 5..8
  int8_t powerDbm = 10;       // conducted power at the radio output
};

enum class LimitResult : uint8_t { Ok, OutsideBand, TooMuchPower, BadParams };

static const uint32_t kBandLowHz = 869400000;      // IR2030/1/19
static const uint32_t kBandHighHz = 869650000;
static const int kMaxErpDbm = 27;                  // 500 mW e.r.p.
static const int kDutyLimitPct10 = 100;            // 10.0 %, in tenths of a percent
static const int kAntennaGainDbiDefault = 0;       // the plan's antennas are short whips, assumed 0 dBi

// Time on air of one frame, in milliseconds (Semtech formula: explicit header, CRC on, 8 preamble symbols).
uint32_t airtimeMs(uint8_t sf, uint32_t bwHz, uint8_t cr, uint8_t payloadBytes);

// What the SX1276 module and this firmware can do, and the bandwidths we allow for now (125 and 250 kHz, until the Ofcom bandwidth
// question in the plan is settled): SF 7-12, CR 4/5-4/8, 2..17 dBm on PA_BOOST.
bool hardwareOk(const RadioParams& p);
// Both checks together: this is what the sender and the receiver each apply before accepting a change.
bool radioAllowed(const RadioParams& p, int antennaGainDbi = kAntennaGainDbiDefault);

// True when the whole occupied bandwidth lies inside the band and e.r.p. (conducted + gain - 2.15 dB) stays within the limit.
LimitResult checkLimits(const RadioParams& p, int antennaGainDbi = kAntennaGainDbiDefault);
const char* limitText(LimitResult r);

// How much of an hour of airtime this link may use under the law, and how many frames of this size that is.
uint32_t lawMsPerHour();                           // 10 % of an hour
uint32_t framesPerHourAtLaw(uint32_t frameAirtimeMs);

}  // namespace ab
