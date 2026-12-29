#include "ab_frame.h"
#include "ab_crypto.h"
#include <string.h>

namespace ab {

static inline void put16(uint8_t* p, uint16_t v) { p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)(v >> 8); }
static inline uint16_t get16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static void computeMac(const uint8_t* key, size_t keyLen, const uint8_t* msg, size_t n, uint8_t mac[AB_MAC_LEN]) {
  uint8_t full[32];
  hmacSha256(key, keyLen, msg, n, full);
  memcpy(mac, full, AB_MAC_LEN);
}

size_t encode(const Frame& f, const uint8_t* key, size_t keyLen, uint8_t* out, size_t cap) {
  if (f.len > AB_MAX_PAYLOAD) return 0;
  size_t n = AB_HDR_LEN + f.len + AB_MAC_LEN;
  if (cap < n) return 0;
  out[0] = f.type;
  out[1] = (uint8_t)((f.src << 4) | (f.dst & 0x0F));
  put16(out + 2, f.ctr);
  if (f.len) memcpy(out + AB_HDR_LEN, f.payload, f.len);
  computeMac(key, keyLen, out, AB_HDR_LEN + f.len, out + AB_HDR_LEN + f.len);
  return n;
}

Decode decode(const uint8_t* in, size_t n, const uint8_t* key, size_t keyLen, Frame& f) {
  if (n < AB_HDR_LEN + AB_MAC_LEN) return Decode::TooShort;
  size_t plen = n - AB_HDR_LEN - AB_MAC_LEN;
  if (plen > AB_MAX_PAYLOAD) return Decode::TooLong;
  uint8_t mac[AB_MAC_LEN];
  computeMac(key, keyLen, in, AB_HDR_LEN + plen, mac);
  if (!constTimeEq(mac, in + AB_HDR_LEN + plen, AB_MAC_LEN)) return Decode::BadMac;
  f.type = in[0];
  f.src = in[1] >> 4;
  f.dst = in[1] & 0x0F;
  f.ctr = get16(in + 2);
  f.len = (uint8_t)plen;
  if (plen) memcpy(f.payload, in + AB_HDR_LEN, plen);
  return Decode::Ok;
}

bool addressedTo(const Frame& f, uint8_t me, uint8_t peer) { return f.src == peer && f.dst == me; }

// ---------- Status ----------
enum : uint8_t { FL_AB_UP = 0x01, FL_LOWBATT = 0x02, FL_FUEL_MASK = 0x0C, FL_FROST = 0x10, FL_EXT = 0x20, FL_AB_WIFI = 0x40, FL_NEEDACK = 0x80 };

size_t packStatus(const Status& s, uint8_t* out) {
  out[0] = s.runState;
  out[1] = s.errorState;
  put16(out + 2, (uint16_t)s.tempCurrent10);
  put16(out + 4, (uint16_t)s.tempDesired10);
  uint8_t fl = 0;
  if (s.abUp) fl |= FL_AB_UP;
  if (s.abWifi) fl |= FL_AB_WIFI;
  if (s.lowBatt) fl |= FL_LOWBATT;
  fl |= (uint8_t)((s.fuelAlarm & 3) << 2);
  if (s.frost) fl |= FL_FROST;
  if (s.hasExt) fl |= FL_EXT;
  if (s.needAck) fl |= FL_NEEDACK;
  out[6] = fl;
  if (!s.hasExt) return 7;
  out[7] = s.inputV10; out[8] = s.fanRpm20; out[9] = s.pumpHz10; out[10] = s.tempBody;
  return 11;
}

bool unpackStatus(const uint8_t* in, size_t n, Status& s) {
  if (n != 7 && n != 11) return false;
  uint8_t fl = in[6];
  bool ext = (fl & FL_EXT) != 0;
  if (ext != (n == 11)) return false;
  s.runState = in[0];
  s.errorState = in[1];
  s.tempCurrent10 = (int16_t)get16(in + 2);
  s.tempDesired10 = (int16_t)get16(in + 4);
  s.abUp = (fl & FL_AB_UP) != 0;
  s.abWifi = (fl & FL_AB_WIFI) != 0;
  s.lowBatt = (fl & FL_LOWBATT) != 0;
  s.fuelAlarm = (uint8_t)((fl & FL_FUEL_MASK) >> 2);
  s.frost = (fl & FL_FROST) != 0;
  s.needAck = (fl & FL_NEEDACK) != 0;
  s.hasExt = ext;
  if (ext) { s.inputV10 = in[7]; s.fanRpm20 = in[8]; s.pumpHz10 = in[9]; s.tempBody = in[10]; }
  else { s.inputV10 = s.fanRpm20 = s.pumpHz10 = s.tempBody = 0; }
  return true;
}

// ---------- Config ----------
size_t packConfig(const Config& c, uint8_t* out) {
  size_t vl = strnlen(c.sysVer, sizeof c.sysVer - 1);
  out[0] = c.thermostat;
  out[1] = c.tempMode;
  put16(out + 2, (uint16_t)c.thermMin10);
  put16(out + 4, (uint16_t)c.thermMax10);
  out[6] = c.thermStep;
  out[7] = c.tempMin;
  out[8] = c.tempMax;
  out[9] = c.lowVolt10;
  out[10] = (uint8_t)vl;
  memcpy(out + 11, c.sysVer, vl);
  return 11 + vl;
}

bool unpackConfig(const uint8_t* in, size_t n, Config& c) {
  if (n < 11) return false;
  size_t vl = in[10];
  if (vl > sizeof c.sysVer - 1 || n != 11 + vl) return false;
  c.thermostat = in[0];
  c.tempMode = in[1];
  c.thermMin10 = (int16_t)get16(in + 2);
  c.thermMax10 = (int16_t)get16(in + 4);
  c.thermStep = in[6];
  c.tempMin = in[7];
  c.tempMax = in[8];
  c.lowVolt10 = in[9];
  memcpy(c.sysVer, in + 11, vl);
  c.sysVer[vl] = 0;
  return true;
}

// ---------- small payloads ----------
size_t packCmd(const Cmd& c, uint8_t* out) { out[0] = c.id; put16(out + 1, (uint16_t)c.value); return 3; }
bool unpackCmd(const uint8_t* in, size_t n, Cmd& c) {
  if (n != 3) return false;
  c.id = in[0];
  c.value = (int16_t)get16(in + 1);
  return true;
}

size_t packAck(const Ack& a, uint8_t* out) { put16(out, a.ctr); out[2] = a.code; return 3; }
bool unpackAck(const uint8_t* in, size_t n, Ack& a) {
  if (n != 3) return false;
  a.ctr = get16(in);
  a.code = in[2];
  return true;
}

size_t packU16(uint16_t v, uint8_t* out) { put16(out, v); return 2; }
bool unpackU16(const uint8_t* in, size_t n, uint16_t& v) {
  if (n != 2) return false;
  v = get16(in);
  return true;
}

size_t packU8(uint8_t v, uint8_t* out) { out[0] = v; return 1; }
bool unpackU8(const uint8_t* in, size_t n, uint8_t& v) {
  if (n != 1) return false;
  v = in[0];
  return true;
}

}  // namespace ab
