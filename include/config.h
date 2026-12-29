#pragma once
// Radio settings: BOTH nodes must use identical values.
// Override any of them without editing this file, e.g. build_flags = -DLORA_SF=9

#ifndef LORA_FREQ_MHZ
#define LORA_FREQ_MHZ 869.525f   // UK/EU 869.4-869.65 MHz sub-band; the 868.x sub-bands are typically 1% duty.
                                 // Check the current Ofcom rules for your sub-band before transmitting.
#endif
#ifndef LORA_BW_KHZ
#define LORA_BW_KHZ 125.0f
#endif
#ifndef LORA_SF
#define LORA_SF 10                // SF9: longer range than SF7, about 4x the airtime (see the Settings page for the airtime and the legal budget)
#endif
#ifndef LORA_CR
#define LORA_CR 5                // coding rate 4/5 (RadioLib takes the denominator, 5..8)
#endif
#ifndef LORA_POWER_DBM
#define LORA_POWER_DBM 17        // 25 mW at the radio; with a 0 dBi antenna about 12 dBm e.r.p., far below the 27 dBm (500 mW) limit
#endif
#define LORA_SYNC_WORD 0x42      // private network (LoRaWAN uses 0x34)
#define LORA_PREAMBLE  8

#ifndef DUTY_LIMIT_PCT
#define DUTY_LIMIT_PCT 10.0f     // 1.0 for 868.0-868.6 MHz; 10.0 for 869.4-869.65 MHz (verify)
#endif

// Protocol timing
#ifndef STATUS_HEARTBEAT_MS
#define STATUS_HEARTBEAT_MS 20000   // demo value; production plan is 60000
#endif
#ifndef CMD_MAX_TRIES
#define CMD_MAX_TRIES 4             // first send + 3 retries
#endif
#ifndef TEMP_MIN_INTERVAL_MS
#define TEMP_MIN_INTERVAL_MS 2000
#endif

// OLED
#ifndef OLED_SLEEP_MS
#define OLED_SLEEP_MS 60000
#endif

// Afterburner link (live RX node). SSID/password live in secrets.h.
#ifndef AB_WS_HOST
#define AB_WS_HOST "192.168.4.1"
#endif
#ifndef AB_WS_PORT
#define AB_WS_PORT 80            // the manual says 80 or 81: set whichever your working sketch uses
#endif
#ifndef AB_WS_PATH
#define AB_WS_PATH "/ws"
#endif
#ifndef AB_KEY_RUNSTATE
#define AB_KEY_RUNSTATE "RunState"   // JSON key used to start/stop (the web page and your AB.log use RunState; JSON2.md also documents Run)
#endif
#ifndef AB_WS_HOLDOFF_MS
#define AB_WS_HOLDOFF_MS 35000           // wait this long between websocket attempts that fail or are refused: the Afterburner drops a
                                         // silent socket after 30 s (per the firmware author), so retrying sooner just gets refused
#endif
#ifndef AB_WS_STABLE_MS
#define AB_WS_STABLE_MS 10000            // a connection that was up this long and then closed gets one immediate retry
#endif
#ifndef AB_RESYNC_MS
#define AB_RESYNC_MS 60000               // ask the Afterburner to resend everything this often (it only sends changes, so a lost frame
                                         // is otherwise never repaired); 0 = off. Also logs the WiFi signal strength.
#endif
#ifndef AB_SILENCE_RECONNECT_MS
#define AB_SILENCE_RECONNECT_MS 90000    // nothing at all from the Afterburner for this long (despite the resyncs): drop and reconnect
#endif

// How the live receiver talks to the Afterburner. 0 = WiFi websocket (the settings above), 1 = serial cable to the Afterburner's debug
// UART (pins PIN_AB_RX / PIN_AB_TX in pins.h). This is only the factory default: it is changed on the receiver's setup page.
#ifndef AB_LINK_DEFAULT
#define AB_LINK_DEFAULT 0
#endif
#ifndef AB_SERIAL_BAUD
#define AB_SERIAL_BAUD 115200            // factory default; one of 9600 19200 38400 57600 115200 230400 460800 921600
#endif
#ifndef AB_SERIAL_EOL
#define AB_SERIAL_EOL "\n"               // appended to every command sent to the Afterburner (try "\r\n" if it ignores commands)
#endif
#ifndef AB_SERIAL_GAP_MS
#define AB_SERIAL_GAP_MS 400             // a half-received JSON object is dropped if nothing arrives for this long
#endif
#ifndef AB_SERIAL_LINE_MODE
#define AB_SERIAL_LINE_MODE 1            // 1 = one JSON object per line (a line break inside an object means a stray '{' in debug text);
                                         // 0 = objects may span lines
#endif
#ifndef AB_SERIAL_REFRESH_MS
#define AB_SERIAL_REFRESH_MS 20000       // serial link: ask for a full update this often (also how a missing heater is noticed on a quiet port)
#endif
#ifndef AB_SERIAL_SILENCE_MS
#define AB_SERIAL_SILENCE_MS 65000       // serial link: no JSON at all for this long (3 refreshes unanswered) = link down
#endif

// The sender calls the LoRa link lost when it has heard nothing valid for this long (3 missed 60 s heartbeats).
#ifndef LINK_LOST_MS
#define LINK_LOST_MS 180000
#endif

// Counter resync (ab_sync.h): the sender starts a resync with the receiver when it has heard nothing valid for this long,
// when a command got no ACK after all tries, when it sees a stale frame from the receiver, or when the receiver invites it.
#ifndef SYNC_SILENCE_MS
#define SYNC_SILENCE_MS 120000
#endif

// TX node web access point (tx_web env). 1 = always on; 0 = off at boot, switched on with the 'w' serial key
// (a button gesture comes with the Step 8 button work). SSID/password: TX_AP_SSID / TX_AP_PASS in secrets.h.
#ifndef AB_AP_ALWAYS_ON
#define AB_AP_ALWAYS_ON 1
#endif

// Sender user interface (tx_ui env, plan Step 8)
#ifndef UI_LONG_PRESS_MS
#define UI_LONG_PRESS_MS 1500       // "long" press
#endif
#ifndef UI_SESSION_MS
#define UI_SESSION_MS 30000         // awake time after the last press / command before deep sleep
#endif
#ifndef UI_CONFIRM_MS
#define UI_CONFIRM_MS 5000          // second press of start/stop must come within this
#endif
#ifndef UI_AP_IDLE_OFF_MS
#define UI_AP_IDLE_OFF_MS 300000    // access point switches itself off after this long with no page connected
#endif
#ifndef UI_LED_BRIGHTNESS
#define UI_LED_BRIGHTNESS 40        // 0..255: the LED is dim on purpose
#endif
#ifndef AB_VERSION
#define AB_VERSION "step8-a"        // shown in the OLED menu (About)
#endif
