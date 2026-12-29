#pragma once
// Receiver settings changed in its setup mode (plan Step 7b). Passwords and the Afterburner WiFi name stay in secrets.h and the LoRa
// radio settings have their own confirm-or-revert path, so what is left is: how the receiver talks to the Afterburner (WiFi
// websocket or a serial cable), where the websocket is, how long to wait between websocket attempts, the serial baud rate, and
// how long the OLED stays on. Everything is validated when it is set AND when it is loaded, so a bad
// stored value can never stop the receiver from starting.
#include <stdint.h>
#include <stddef.h>

namespace ab {

struct RxSettings {
  char wsHost[40];
  uint16_t wsPort;
  char wsPath[32];
  uint16_t holdoffS;       // wait between websocket attempts that fail or are refused (the Afterburner drops a second client)
  uint16_t oledSleepS;     // OLED switches off after this long without a button press (0 = stays on)
  uint8_t abLink;          // how the Afterburner is reached: AB_LINK_WIFI (websocket) or AB_LINK_SERIAL (UART cable)
  uint32_t serBaud;        // serial link only: one of the standard rates in kSerBauds
};

enum : uint8_t { AB_LINK_WIFI = 0, AB_LINK_SERIAL = 1 };
static const uint32_t kSerBauds[] = {9600, 19200, 38400, 57600, 115200, 230400, 460800, 921600};
static const size_t kSerBaudCount = sizeof kSerBauds / sizeof kSerBauds[0];

enum class RxSetResult : uint8_t { Ok, Unknown, Invalid };

// Keys as used by the setup page and the flash storage (also the order of rxKey()).
static const size_t kRxKeyCount = 7;
const char* rxKey(size_t i);                                                   // "wsHost", "wsPort", "wsPath", "holdoffS", "oledSleepS", "abLink" ("wifi" or "serial"), "serBaud"
bool rxValid(const char* key, const char* value);                              // would rxSet accept it?
RxSetResult rxSet(RxSettings& s, const char* key, const char* value);          // sets one field from text; nothing changes unless Ok
void rxDefaults(RxSettings& s, const char* host, uint16_t port, const char* path, uint16_t holdoffS, uint16_t oledSleepS,
                uint8_t abLink = AB_LINK_WIFI, uint32_t serBaud = 115200);
bool rxValidAll(const RxSettings& s);                                          // true if every field is in range (used after loading from flash)
size_t rxValueText(const RxSettings& s, size_t i, char* out, size_t cap);      // field i as text
// `"wsHost":"192.168.4.1","wsPort":80,...` (no braces), for the setup page. Returns 0 if `cap` is too small.
size_t rxJsonFields(const RxSettings& s, char* out, size_t cap);

}  // namespace ab
