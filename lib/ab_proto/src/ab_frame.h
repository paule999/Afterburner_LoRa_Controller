#pragma once
// Afterburner LoRa wire protocol v1: framing, MAC and payload packing.
// Frame: [type u8][ids u8 = src<<4 | dst][ctr u16 LE][payload ...][MAC 4 B]
// MAC = first 4 bytes of HMAC-SHA256(key, header || payload). Little-endian throughout.
#include <stddef.h>
#include <stdint.h>

namespace ab {

static const size_t AB_HDR_LEN = 4;
static const size_t AB_MAC_LEN = 4;
static const size_t AB_MAX_PAYLOAD = 40;
static const size_t AB_MAX_FRAME = AB_HDR_LEN + AB_MAX_PAYLOAD + AB_MAC_LEN;

enum Type : uint8_t {
  T_STATUS = 0x01,     // RX -> TX
  T_CONFIG = 0x02,     // RX -> TX
  T_LINK = 0x03,       // RX -> TX  (LINK_* flags): LoRa is fine but the receiver has no heater state yet
  T_CMD = 0x10,        // TX -> RX
  T_ACK = 0x11,        // RX -> TX  (ackCtr, result)
  T_ACK_EVT = 0x12,    // TX -> RX  (ackCtr)
  T_CMD_FAIL = 0x13,   // RX -> TX  (cmdCtr, reason)
  T_STATE_REQ = 0x20,  // TX -> RX  (mask)
  T_RADIO_CFG = 0x30,  // TX -> RX  (proposal: id, freq, bandwidth, SF, CR, power, switch delay) at the OLD settings
  T_RADIO_ACK = 0x31,  // RX -> TX  (id, status) at the OLD settings
  T_RADIO_COMMIT = 0x32,  // TX -> RX  (id) at the NEW settings
  T_RADIO_DONE = 0x33,    // RX -> TX  (id) at the NEW settings: the receiver has saved them
  // Counter resync (ab_sync.h). These frames bypass the replay counters and are protected by one-time nonces instead.
  T_SYNC_REQ = 0x40,   // TX -> RX  (nonceT)
  T_SYNC_CHAL = 0x41,  // RX -> TX  (nonceT echo, nonceR, newest sender counter the receiver accepted)
  T_SYNC_ACK = 0x42,   // TX -> RX  (nonceR, sender's new counter)
  T_SYNC_DONE = 0x43,  // RX -> TX  (nonceR)
  T_SYNC_HELLO = 0x44  // RX -> TX  (no payload): 'your frames are stale, please resync'
};

enum LinkFlag : uint8_t { LINK_AB_UP = 1, LINK_AB_WIFI = 2 };

enum NodeId : uint8_t { NODE_TX = 1, NODE_RX = 2 };

enum CmdId : uint8_t { CMD_RUNSTATE = 1, CMD_TEMPDESIRED = 2 };

enum AckResult : uint8_t { ACK_OK = 0, ACK_REJECTED = 2, ACK_AB_DOWN = 3 };

struct Frame {
  uint8_t type = 0;
  uint8_t src = 0;
  uint8_t dst = 0;
  uint16_t ctr = 0;
  uint8_t len = 0;
  uint8_t payload[AB_MAX_PAYLOAD];
};

enum class Decode : uint8_t { Ok, TooShort, TooLong, BadMac };

// Returns the encoded length, or 0 on error (payload too long / buffer too small).
size_t encode(const Frame& f, const uint8_t* key, size_t keyLen, uint8_t* out, size_t cap);
Decode decode(const uint8_t* in, size_t n, const uint8_t* key, size_t keyLen, Frame& f);

// True if the frame came from `peer` and is addressed to `me` (blocks reflected frames).
bool addressedTo(const Frame& f, uint8_t me, uint8_t peer);

// ---------- payloads ----------
struct Status {
  uint8_t runState = 0;
  uint8_t errorState = 0;
  int16_t tempCurrent10 = 0;   // x10 degrees C
  int16_t tempDesired10 = 0;   // x10 degrees C
  bool abUp = false;           // RX's websocket to the Afterburner is up
  bool abWifi = false;         // RX's WiFi link to the Afterburner is up (flag bit 6)
  bool lowBatt = false;
  uint8_t fuelAlarm = 0;       // 0..3
  bool frost = false;
  bool needAck = false;        // sender wants an ACK_EVT
  bool hasExt = false;         // tier-C fields below are present
  uint8_t inputV10 = 0;        // x0.1 V
  uint8_t fanRpm20 = 0;        // RPM / 20
  uint8_t pumpHz10 = 0;        // x0.1 Hz
  uint8_t tempBody = 0;        // degrees C
};
size_t packStatus(const Status& s, uint8_t* out);                 // 7 or 11 bytes
bool unpackStatus(const uint8_t* in, size_t n, Status& s);

struct Config {
  uint8_t thermostat = 0;
  uint8_t tempMode = 0;        // display unit only (0 = C, 1 = F)
  int16_t thermMin10 = 0;
  int16_t thermMax10 = 0;
  uint8_t thermStep = 0;       // 1 = 0.5 C, 2 = 1.0 C
  uint8_t tempMin = 0;
  uint8_t tempMax = 0;
  uint8_t lowVolt10 = 0;       // x0.1 V
  char sysVer[13] = {0};       // up to 12 chars + NUL
};
size_t packConfig(const Config& c, uint8_t* out);                 // 11 + strlen(sysVer) bytes
bool unpackConfig(const uint8_t* in, size_t n, Config& c);

struct Cmd {
  uint8_t id = 0;
  int16_t value = 0;           // RunState 0/1; TempDesired x10 C
};
size_t packCmd(const Cmd& c, uint8_t* out);                       // 3 bytes
bool unpackCmd(const uint8_t* in, size_t n, Cmd& c);

// Used for T_ACK (ackCtr, result) and T_CMD_FAIL (cmdCtr, reason).
struct Ack {
  uint16_t ctr = 0;
  uint8_t code = 0;
};
size_t packAck(const Ack& a, uint8_t* out);                       // 3 bytes
bool unpackAck(const uint8_t* in, size_t n, Ack& a);

size_t packU16(uint16_t v, uint8_t* out);                         // T_ACK_EVT
bool unpackU16(const uint8_t* in, size_t n, uint16_t& v);
size_t packU8(uint8_t v, uint8_t* out);                           // T_STATE_REQ
bool unpackU8(const uint8_t* in, size_t n, uint8_t& v);

}  // namespace ab
