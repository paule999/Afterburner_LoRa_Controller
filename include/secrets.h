#pragma once
// Copy this file to include/secrets.h and fill in your own values:
//     cp include/secrets.example.h include/secrets.h
// secrets.h is git-ignored - never commit real credentials or keys.
//
// Generate the shared LoRa key with:  openssl rand -hex 16
// (16 bytes, hex). The same key must be in BOTH nodes' secrets.h.

// Shared key authenticating every LoRa frame. Must be identical on both nodes.
static const uint8_t AB_KEY[16] = { 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                                    0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F };  // PLACEHOLDER - replace me!

// --- Receiver node (rx_live): connecting TO the Afterburner ---

// The Afterburner's WiFi network (needed for the websocket link method;
// leave as-is if you use the serial cable method instead).
#ifndef AB_WIFI_SSID
#define AB_WIFI_SSID "AfterburnerWifi"
#endif
#ifndef AB_WIFI_PASS
#define AB_WIFI_PASS "your-afterburner-wifi-password"
#endif

// Receiver's own setup access point ("AB-Receiver"). At least 8 characters.
// Used when the receiver is in setup mode (button held at power-up, double
// reset, or boot loop) and for its settings page in normal operation.
#ifndef RX_AP_PASS
#define RX_AP_PASS "your-receiver-ap-password"
#endif

// --- Sender node (tx_ui): its own access point, joined by your phone ---

// At least 8 characters. The control page is at http://192.168.5.1/ .
#ifndef TX_AP_SSID
#define TX_AP_SSID "AB-Sender"
#endif
#ifndef TX_AP_PASS
#define TX_AP_PASS "your-sender-ap-password"
#endif
