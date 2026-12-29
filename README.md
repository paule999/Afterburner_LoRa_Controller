# Afterburner LoRa Controller

Remote control for an Afterburner diesel heater, split over two ESP32-S3
nodes joined by a LoRa link:

```
 [Sender TX]  -- authenticated LoRa commands / status -->  [Receiver RX]
 handheld, OLED + buttons,                             at the heater:
 deep sleep between uses                               WiFi websocket or
                                                        serial cable
                                                              |
                                                       [Afterburner heater]
```

The receiver sits with the heater and bridges its JSON interface (web
websocket or debug serial port) onto LoRa. The handheld sender shows the
heater state on an OLED wake page and in its own web page, and
sends start/stop and desired-temperature commands. Every LoRa frame is
authenticated (shared key, HMAC) and replay-protected; commands are ACKed
with retries, and "no ACK" is reported as *unconfirmed* — the command may
have arrived with only the ACK lost, and the next STATUS shows what the
heater actually did.

## Hardware

| | Sender (TX) | Receiver (RX) |
|---|---|---|
| Board | ESP32-S3 (generic `esp32-s3-devkitc-1` in `platformio.ini`; adjust board/flash settings there if your Super Mini differs) | same |
| Radio | SX1276 LoRa module (RFM95 or similar), SPI + DIO0 + RST | same |
| Display | 0.96" SSD1306 OLED, I2C 128×64 | same |
| Controls | 3 buttons to GND (ENTER / UP / DOWN, internal pull-ups, all wake from deep sleep) + onboard addressable RGB LED | 1 button to GND (wakes OLED; held at power-up = setup mode) |
| Heater link | — | Afterburner WiFi (websocket, default) **or** serial cable to the Afterburner's debug UART (3.3 V logic only, common ground, RX↔TX crossed) |

Pin assignments are defaults that you must adapt to your wiring:
`include/pins_tx.h` (sender) and `include/pins_rx.h` (receiver), selected
by `include/pins.h` via `-DROLE_TX` / `-DROLE_RX`. Avoid strapping pins
(0, 3, 45, 46), the USB pins (19, 20) and your board's onboard LED pin;
Super Mini clones vary, so check your board's pinout.

Default LoRa settings (in `include/config.h`, **both nodes must agree**):
869.525 MHz, 125 kHz bandwidth, SF10, coding rate 4/5, 17 dBm — the UK/EU
869.4–869.65 MHz sub-band. Check the current Ofcom (or local) rules for
your sub-band and duty-cycle limit before transmitting; these defaults
assume the 10 % duty-cycle sub-bands.

## Configuration

### Secrets (required)

```sh
cp include/secrets.example.h include/secrets.h
```

Edit `include/secrets.h` (git-ignored — never commit it) and set:

| Setting | Used by | Notes |
|---|---|---|
| `AB_KEY[16]` | both | Shared LoRa authentication key. Generate with `openssl rand -hex 16` and write the bytes as `0x..` values in the array. Must be identical on both nodes; the placeholder in the example file must not be used. |
| `AB_WIFI_SSID` / `AB_WIFI_PASS` | receiver | The Afterburner's WiFi network (websocket link method). |
| `RX_AP_PASS` | receiver | Password (≥ 8 chars) for the receiver's own `AB-Receiver` setup access point. |
| `TX_AP_SSID` / `TX_AP_PASS` | sender | Sender access point name/password (≥ 8 chars), joined by your phone for the web page. |

### Compile-time settings (`include/config.h`)

Everything there is `#ifndef`-guarded and can be overridden with
`build_flags`, e.g. `-DLORA_SF=9`. The ones you are most likely to touch:

- LoRa frequency / bandwidth / SF / coding rate / power (must match on both nodes).
- Receiver → Afterburner websocket: `AB_WS_HOST` (default `192.168.4.1`),
  `AB_WS_PORT` (80 or 81), `AB_WS_PATH` (`/ws`), and the start/stop JSON key
  `AB_KEY_RUNSTATE`.
- Receiver serial-link defaults: baud rate (`AB_SERIAL_BAUD`, 115200),
  line ending (`AB_SERIAL_EOL` — try `\r\n` if the heater ignores serial
  commands), one-JSON-object-per-line mode (`AB_SERIAL_LINE_MODE`).
- Sender UI timing (`UI_*`): long-press time, awake time before deep sleep
  (default 30 s), start/stop confirm window. Most of these can also be
  changed at runtime from the sender's web Settings page.

Runtime radio changes (from the sender's web page) use a confirm-or-revert
handshake so the two nodes can't be left on different settings by a lost
message; the serial key `D` on either node clears the saved radio settings
back to the compile-time defaults (do it on both, then restart/let it wake).

### Receiver settings page

In normal operation the receiver also hosts its setup page: join the
`AB-Receiver` WiFi and open <http://192.168.5.1/>. Settings there:
connection method (`abLink`: `wifi` websocket or `serial` cable), websocket
host/port/path, websocket reconnect hold-off, serial baud rate, OLED sleep
time. Changing the connection method applies after a restart. WiFi name,
passwords and the LoRa key stay in `secrets.h` by design.

**Setup mode** (on either node): hold the button at power-up, double-reset,
or after a boot loop. The Afterburner/heater connection is off, the access
point is forced on with a captive portal to the settings page, and heater
commands are ignored. Press the button to leave; setup mode also leaves by
itself (restart) after 10 minutes with no page connected.

## Build and flash

Prerequisites: [PlatformIO](https://platformio.org/) (the VS Code extension
or the `pio` CLI) and Python 3. No host C++ compiler is needed.

1. Copy and edit `include/secrets.h` (above).

2. Flash the receiver:

   ```sh
   pio run -e rx_live -t upload --upload-port <rx serial port>
   ```

3. Package and flash the sender's web page, then its firmware
   (the page must be uploaded at least once, and re-uploaded whenever
   `page/index.html` changes):

   ```sh
   python3 tools/pack_page.py page/index.html
   pio run -e tx_ui -t uploadfs --upload-port <tx serial port>
   pio run -e tx_ui -t upload --upload-port <tx serial port>
   ```

4. Watch either node on USB serial (115200 baud):

   ```sh
   pio device monitor -p <serial port>
   ```

To just compile without flashing: `pio run -e rx_live` / `pio run -e tx_ui`.

## Using it

### Sender buttons and OLED

The sender deep-sleeps between uses; any button wakes it, and the first
press after waking only wakes it (a held ENTER carries on through). The
wake page shows heater state, temperatures and LoRa link quality
(see [docs/ab_controller_display.jpg](docs/ab_controller_display.jpg)).

| Gesture | Action |
|---|---|
| Long ENTER | Confirm prompt for start/stop; short ENTER again within a few seconds sends it |
| Short UP / DOWN | Desired temperature ±step (one command once the taps stop). Works with STATUS alone (0.5 °C steps, no clamp) before any CONFIG has arrived |
| Double-tap ENTER | Access point on/off |
| Long UP | Menu (link status, event log, about) |

After the awake time (default 30 s from the last press/command) it sleeps
again. The RGB LED shows link state (dim on purpose; brightness is a
Settings-page option).

### Sender web page

Double-tap ENTER (or serial `w`) to turn on the `AB-Sender` access point,
join it on your phone and open <http://192.168.5.1/>: a home page
(start/stop, temperature), a link-status page (LoRa settings, signal,
counters, resyncs) and a Settings page (awake time, AP idle auto-off, LED
brightness, long-press time, confirm window, event log). The AP switches
itself off after the idle time in Settings (default 5 min) when no phone
is connected.

### Receiver

The OLED shows the Afterburner link state, LoRa radio settings and counts.
Normal operation needs no interaction: on power-up it connects to the
Afterburner (websocket, with a 35 s hold-off between failed attempts — the
heater frees a websocket slot only after ~30 s of silence), asks for a full
refresh, and forwards CONFIG/STATUS/events over LoRa. Commands from the
sender are forwarded to the heater and the heater's echo is checked;
if it never echoes, the sender is told (CMD_FAIL) and shows "heater no echo".

### Serial consoles

Both nodes accept single-key commands on the USB serial console (115200):

**Sender:** `s` start · `x` stop · `+`/`-` desired temp ±0.5 °C ·
`r` request state · `w` access point on/off · `y` force counter resync ·
`D` radio defaults · `q` sleep now

**Receiver:** `v` print every Afterburner frame · `x` dump raw serial-link
bytes · `s` force a fresh snapshot · `c` request the config block and print
what is still missing · `z` forget the sender's frame counter ·
`D` clear saved radio settings · `R` clean restart (closes the Afterburner
link first)

## How the link behaves

- **Status/config:** the receiver only forwards a CONFIG frame once the
  heater's config is complete — `Thermostat` plus *one* limit pair
  (`ThermMin`/`ThermMax` on firmware ≥ 3.405, or `TempMin`/`TempMax` on
  older firmware; whichever arrives is derived into the other). `ThermStep`
  defaults to 0.5 °C. The receiver keeps re-asking (3 quick tries, then
  once a minute) and receiver key `c` reports exactly what is missing.
  The sender requests config and status separately, so STATUS keeps
  flowing even if CONFIG never arrives.
- **Counter resync:** if the frame counters drift apart (sender left on
  while the receiver was off, many reboots, flash wipe) the link repairs
  itself with a challenge/response resync after 120 s of silence, after a
  command with no ACK, or when the receiver invites it. Look for
  `[TX] resync:` / `[RX] resync accepted` in the logs. Sender key `y`
  forces it, receiver key `z` forgets the sender's counter manually.
- **Retries:** commands retry up to 4 attempts with the same counter, so a
  lost ACK never re-applies a command. Minimum 2 s between temperature
  commands limits airtime/duty cycle.

## The web pages (regenerating)

Three files are **generated** — don't edit them by hand:

| Generated file | From | Command |
|---|---|---|
| `page/index.html` | `page/index.original.html` + `tools/slim_page.py` (+ `slim_page.js`, `link_page.html`, `settings_page.html`) | `python3 tools/slim_page.py page/index.original.html page/index.html` |
| `data/index.html.gz` | `page/index.html` | `python3 tools/pack_page.py page/index.html` (git-ignored; re-upload with `uploadfs`) |
| `src/rx_setup_page.h` | `tools/rx_setup_page.html` | `python3 tools/embed_rx_page.py` (then rebuild `rx_live`) |

`page/index.html` is the slimmed sender page built from the upstream
Afterburner web UI (`page/index.original.html`, kept untouched as the
source): home page only, no MQTT, with the link-status and Settings pages
added. Rebuild it whenever the original changes. The Afterburner JSON
protocol itself is documented in [docs/JSON2.md](docs/JSON2.md).

## Project layout

| Path | What |
|---|---|
| `src/rx_live.cpp` | Receiver firmware (`rx_live` env): Afterburner websocket/serial bridge over LoRa |
| `src/tx_ui.cpp` | Sender firmware (`tx_ui` env): buttons/OLED/LED/deep sleep, LoRa command sender, web-page glue |
| `src/web_tx.h` | Sender WiFi access point + page serving + websocket plumbing |
| `src/rx_setup_page.h` | Receiver setup page (generated, see above) |
| `include/` | `config.h` (radio/protocol settings), `pins.h` / `pins_tx.h` / `pins_rx.h` (wiring), `secrets.example.h` |
| `lib/ab_proto/` | LoRa wire protocol: framing, HMAC-SHA256, replay protection, retries, counter resync, radio-config handshake |
| `lib/ab_bridge/` | Afterburner JSON parsing, state table and LoRa transmit rules; serial-link JSON scanner |
| `lib/ab_ui/` | Sender UI logic (buttons, screens, LED, event log) |
| `lib/ab_web/` | Sender-side shadow state → page JSON, page command parsing |
| `lib/ab_settings/`, `lib/ab_rxsettings/` | Page-changeable settings (sender / receiver) with validation |
| `lib/ab_radio/` | Airtime and licence-exempt band/duty limits |
| `lib/ab_setup/` | Setup-mode entry (double reset / button held / boot loop) |
| `page/`, `tools/` | Sender web page sources and the scripts above |
| `docs/JSON2.md` | Upstream Afterburner JSON protocol documentation |

The `lib/ab_*` libraries are hardware-independent (time and levels are
passed in); only `src/` touches Arduino hardware.

## Troubleshooting

- **No page on the sender** (`[WEB] no page in LittleFS` on serial):
  run `tools/pack_page.py` and `pio run -e tx_ui -t uploadfs`, then check
  the AP is on (double-tap ENTER) and browse to <http://192.168.5.1/>.
- **Sender says link lost but the receiver is clearly alive:** see known
  limitation 1 below — if the receiver has never received a complete
  heater state it sends nothing on LoRa. Check the receiver OLED/serial:
  is the Afterburner link up (`c` reports what's missing)?
- **Stuck on "connecting" after counters drift:** resync is automatic
  (120 s silence) — see limitation 2 before forcing it.
- **Receiver websocket keeps failing:** check `AB_WS_HOST`/`AB_WS_PORT`/
  `AB_WS_PATH` against a known-working sketch, and allow for the 35 s
  hold-off after failed attempts. Receiver keys `v`/`c` show what arrives.
- **Serial link receives bytes but no JSON / heater ignores commands:**
  wrong baud rate, RS-232 instead of 3.3 V logic, or RX/TX swapped —
  receiver key `x` dumps the raw bytes. Try `-DAB_SERIAL_EOL="\r\n"` or
  `-DAB_SERIAL_LINE_MODE=0` (build flags) if the heater needs them.
- **Wake page shows `no cfg`:** the heater hasn't sent a complete config
  block yet; UP/DOWN still work (STATUS alone), and receiver key `c`
  lists the missing keys.

## Known limitations

1. **No LoRa heartbeat before the first complete heater state.** If the
   receiver boots without complete data from the heater (websocket/serial),
   `StateTable::poll()` supplies nothing — it requires RunState, ErrorState,
   TempCurrent and TempDesired — so the receiver stays silent on LoRa and
   the sender reports the link down, even though the LoRa side is fine.
   (Once valid state has arrived it is retained and heartbeats continue
   through later heater outages.) A fix would send an explicit LoRa link
   heartbeat that says "heater state unavailable" instead of inventing
   zero readings, so "LoRa OK, heater link down" is distinguishable.
2. **Counter desync can wedge the sender.** When the counters go out of
   sync the sender can sit on "connecting" with everything else — including
   the serial console — apparently blocked; you have to be quick to land a
   serial key (e.g. `y` to force a resync, which then may not get through).
   Earlier builds did not show this blocking behaviour, and relatedly a
   forced resync has been observed not to work. Needs investigation.
3. **Resync controls are serial-only.** Forcing a resync (sender `y`) and
   forgetting the sender's counter (receiver `z`) are only available from
   the USB serial consoles. They should also be buttons on the sender's
   Settings page and the receiver's setup page respectively.

## Safety and legal notes

- This firmware switches a fuel-burning heater on and off remotely.
  Install it safely, follow the heater manufacturer's instructions, and
  don't rely on it as a safety device. Test the full command/ACK/echo
  path on the bench before leaving it unattended in a vehicle or building.
- LoRa transmissions must obey the rules for your sub-band (frequency,
  power, duty cycle). The defaults target the UK 869.4–869.65 MHz,
  10 % duty sub-band; verify the current Ofcom IR 2030 (or your local
  equivalent) rules, and keep the firmware's airtime/duty accounting
  consistent with your settings.
- Never commit `include/secrets.h`, and don't use the placeholder key
  from `secrets.example.h`.

## Licence

MIT — see [LICENSE](LICENSE). (`page/index.original.html` is the upstream
Afterburner web UI, kept as the source for the sender page; see
`docs/JSON2.md` for the protocol it speaks.)
