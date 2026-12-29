# Afterburner LoRa - protocol layer and live RX bridge (Steps 4 and 5)

Authenticated command/ACK/status protocol for the sender (TX) and receiver (RX) nodes, plus the receiver's
bridge to the real Afterburner. Wire format and rules are in sections 3c and 3d of `afterburner-lora-plan.md`.

## Layout

| Path | What |
|---|---|
| `lib/ab_proto/` | the protocol library (no hardware dependencies): SHA-256/HMAC, framing, payloads, replay window, retries, validation |
| `lib/ab_bridge/` | Afterburner JSON scanner and the state/rules engine that decides what goes over LoRa (no hardware dependencies) |
| `test/test_proto/`, `test/test_bridge/` | unit tests (Unity), including a lossy-link simulation |
| `src/main.cpp` | Step 4 demo: TX sends commands, RX acts as a fake heater (envs `tx`, `rx`) |
| `src/rx_live.cpp` | Step 5: RX wired to the real Afterburner websocket (env `rx_live`) |
| `src/tools/replay_log.cpp` | PC tool (env `replay`): replays an Afterburner log through the rules and reports the LoRa traffic and duty |
| `include/` | `pins.h` (selects `pins_tx.h` / `pins_rx.h` by role), `config.h`, `secrets.example.h` |

## 1. Run the unit tests (no hardware)

    pio test -e native

The native env compiles the tests with a host C++ compiler. On Linux/macOS that is already installed.
On Windows install MinGW-w64 (for example via MSYS2: `pacman -S mingw-w64-ucrt-x86_64-gcc`) and make sure
`g++` is on your PATH, otherwise PlatformIO reports that it cannot find the compiler.

## 2. Set the shared key

    cp include/secrets.example.h include/secrets.h
    openssl rand -hex 16        # put these 16 bytes into AB_KEY, same on both nodes

`secrets.h` is git-ignored. The default key in the example file is a placeholder: do not use it.

## 3. Flash and try the demo

    pio run -e rx -t upload --upload-port <rx port>
    pio run -e tx -t upload --upload-port <tx port>
    pio device monitor -p <port>

Serial keys on the TX node: `s` start, `x` stop, `+` / `-` desired temp, `r` state request,
`p` replay the last command, `f` send a forged command, `d` toggle 30% simulated loss.
On either node `d` toggles the simulated loss of incoming frames. The TX button toggles start/stop.

## What to check on the bench

| Try | Expect |
|---|---|
| `s` | TX: `CMD ... attempt 1/4`, then `ACK ok`. RX: command accepted, `RunState -> 1`, STATUS with needs-ACK, TX answers ACK_EVT; RX walks the fake start-up sequence |
| `+` three times quickly | one TempDesired command goes out first, the latest value follows after the 2 s minimum interval |
| `d` on both nodes, then `s` | retries with the same counter; RX logs `duplicate CMD ... NOT applied again` if only the ACK was lost; otherwise `no ACK ... UNCONFIRMED` |
| `p` | RX: `duplicate CMD ... re-ACK, NOT applied again` |
| `f` | RX: `rejected frame (BAD MAC ...)`, nothing applied |
| `x` | RX: `RunState -> 7`, then 8, then 0 |
| `r` | TX prints CONFIG and STATUS (with the extended fields) |

"No ACK" means unconfirmed, not "not applied": the command may have arrived with only the ACK lost.
The next STATUS shows what the heater actually did.

## Step 5: the live receiver (`rx_live`)

1. In `include/secrets.h` set the key (same as the TX node) and check `AB_WIFI_SSID` / `AB_WIFI_PASS`.
2. In `include/config.h` check `AB_WS_PORT` (80 or 81) and `AB_WS_PATH` (`/ws`) against your working sketch, and
   `AB_KEY_RUNSTATE` (`RunState`, as the web page and your AB.log use).
3. Flash `rx_live` to the receiver and keep the TX node on the Step 4 demo firmware (`tx` env).

    pio run -e rx_live -t upload --upload-port <rx port>

Serial keys on the live receiver: `z` forgets the sender's frame counter (use it after the sender has been rebooted so many times, e.g. in a boot loop, that its counter ran more than 1000 ahead and every sender frame is dropped as stale), `v` prints every Afterburner frame, `s` forces a fresh snapshot, `c` resends the
config block, `d` toggles 30% simulated loss of incoming LoRa frames.

| Try | Expect |
|---|---|
| power on with the Afterburner running | `[AB] WiFi up`, `websocket connected`, then (after about 2 s of quiet) `-> LoRa CONFIG` followed by `-> LoRa STATUS ... +ext`; the TX demo prints both |
| leave it idle | one STATUS heartbeat about every 60 s, nothing else (the Afterburner's noisy keys never go over the air) |
| `s` / `x` / `+` on the TX demo | RX logs `CMD ... accepted, forwarding`, then `[AB] sent {...}`, then `heater echoed command`; the TX shows the new STATUS |
| start/stop | EVENT packets for each RunState change, each acknowledged by the TX (`event acknowledged`) |
| switch the Afterburner off or out of range | `websocket disconnected`, a STATUS with `ab=0`, and further commands are answered `rejected (code 3)` |
| send a command while the heater ignores it | `heater did NOT echo command ... CMD_FAIL sent` after 3 s |

The TX demo's `d` key and the RX's `d` key both simulate incoming loss, so you can test retries against the real heater.

## Replay a log through the rules (no hardware)

    pio run -e replay
    .pio\build\replay\program.exe AB.log        (Linux/macOS: .pio/build/replay/program AB.log)

It prints every packet that would have gone out (time, kind, size, airtime) and the duty cycle at SF7, SF9 and SF10.
Like `pio test -e native` it needs a host C++ compiler (see above). In VS Code, select the `replay` environment in the
PlatformIO status bar if you want IntelliSense to resolve its includes.

## Step 6: sender with its own access point and the web page

    python tools/pack_page.py <path>/index.html             (writes data/index.html.gz)
    pio run -e tx_web -t uploadfs --upload-port <tx port>   (copies data/ to the sender's LittleFS)
    pio run -e tx_web -t upload --upload-port <tx port>

1. In `include/secrets.h` set `TX_AP_SSID` and `TX_AP_PASS` (at least 8 characters).
2. Join that WiFi on your phone and open `http://192.168.5.1/`. The page connects to the sender on the same port, on `/ws` or `/`.
3. With the receiver on `rx_live`, the page should fill in after the first STATUS (the sender asks for config + status at boot).
4. Start/stop and the temperature arrows use the same ACK/retry path as the serial keys. Anything else the page sends is blocked and
   logged as `[WEB] blocked page command '<key>'`.

`AB_AP_ALWAYS_ON` (config.h, default 1): set it to 0 for an access point that is off at boot; the serial key `w` switches it on/off.
Host tests for the page JSON: `pio test -e native` (suite `test_web`).

## Counter resync

If sender and receiver counters drift apart (sender left on while the receiver was off, many reboots, flash wipe) the link repairs
itself: the sender starts a challenge/response resync (`lib/ab_proto/src/ab_sync.h` describes it) after 120 s of silence, after a
command that got no ACK, or when the receiver invites it. Look for `[TX] resync:` and `[RX] resync accepted` in the logs.
Serial key `y` on the sender forces a resync; `z` on the receiver forgets the sender's counter (manual fallback).
Host tests: `pio test -e native` (suite `test_sync`).

## Page (slim home page + link status page)

    python tools/slim_page.py page/index.original.html page/index.html   (home page only, no MQTT, adds the link-status page)
    python tools/pack_page.py page/index.html                            (gzip into data/)
    pio run -e tx_web -t uploadfs --upload-port <tx port>

`page/index.original.html` is the untouched Afterburner page; never edit `page/index.html` by hand. Headless checks: `test/page/README.md`.
The Afterburner JSON protocol is documented in `docs/JSON2.md`.

## Config block: what the sender actually waits for

The receiver only forwards a CONFIG frame once it considers the heater's settings complete, and the sender keeps its UP/DOWN
buttons disabled until that frame arrives. Both used to wait for *every* config key, which on real heaters never happened:
firmware >= 3.405 sends `ThermMin`/`ThermMax` (x0.1 C) and never `TempMin`/`TempMax`, older firmware the other way round.
The result was no CONFIG frame at all and dead buttons on the wake page.

Now (`ab::StateTable::haveConfig()`):

- `Thermostat` plus **one** limit pair (`ThermMin`/`ThermMax` *or* `TempMin`/`TempMax`) is a complete config; the missing
  pair is derived from the other (the Afterburner's own page keeps both in step the same way).
- `ThermStep` defaults to 0.5 C and `TempMode` to Celsius; neither is waited for, and `ThermStep: 0` is never forwarded.
- The receiver logs what is still missing (`[RX] config so far; still missing ThermMax`), keeps asking the heater (3 quick
  refreshes, then once a minute) and this restarts whenever a config value arrives; serial key `c` prints the same on demand.
- The sender asks for the config block *and* STATUS separately (mask 1 / 2), so STATUS keeps flowing even if config never can.
- The wake page shows `no cfg` while the limits are unknown, and **UP/DOWN work with STATUS alone** (0.5 C steps, no clamp);
  the receiver checks the limits anyway and the page tells the sender the step again once CONFIG arrives.

## Step 7c: receiver websocket hold-off (`rx_live`)

The receiver no longer retries the Afterburner's websocket every 5 s. The first attempt after a reboot, after WiFi returns, and after a connection that had been up for `AB_WS_STABLE_MS` (10 s) and then closed is made at once; every other retry waits `AB_WS_HOLDOFF_MS` (35 s, a margin over the Afterburner's 30 s inactivity limit). The OLED shows `ws in 23s` while it holds off. Serial key `R` closes the websocket, leaves WiFi and restarts cleanly (use it for the reboot test). Test: reboot the receiver with `R`, then power-cycle it; with the Afterburner left running both should end in `[AB] websocket connected`, the power-cycle possibly after one 35 s hold-off.

## Serial link to the Afterburner (`rx_live`, alternative to the websocket)

The receiver hosts its `AB-Receiver` setup page in normal operation as well as setup mode. Join that WiFi network and open
`http://192.168.5.1/` to view or change receiver settings while the LoRa bridge keeps running. With the WiFi connection method,
the receiver runs its own AP and joins the Afterburner's WiFi at the same time. The serial connection method uses the UART instead;
the receiver's setup AP remains available.

| Setting | Values | Meaning |
|---|---|---|
| Connection method (`abLink`) | `wifi` (default) / `serial` | `serial` disables the connection to the Afterburner over WiFi and ignores the websocket settings |
| Baud rate (`serBaud`) | 9600 ... 921600, default 115200 | 8N1. Must match the Afterburner's debug port |

Restarting the receiver applies a changed connection method. Factory defaults come from `AB_LINK_DEFAULT` / `AB_SERIAL_BAUD` in `config.h`.

Wiring (3.3 V logic only, check that the Afterburner's debug port is not RS-232 level): receiver `PIN_AB_RX` to the Afterburner's TX, receiver
`PIN_AB_TX` to the Afterburner's RX, and a common ground. The pins are in `pins_rx.h` (receiver) and `pins_tx.h` (sender), chosen automatically by `pins.h` (defaults GPIO 15 / 16, change to suit your board).

How it works: bytes from the UART go through `lib/ab_bridge/src/ab_serial.*` (`JsonFrameScanner`), which pulls complete `{...}` objects out of the
stream and ignores any debug text between them. Each object then goes into the same state table as a websocket frame, so the LoRa rules,
echo check and `CMD_FAIL` behave identically. Commands are written to the UART as one JSON line ending in `AB_SERIAL_EOL`. The link counts as up
when valid JSON has arrived within `AB_SERIAL_SILENCE_MS`; a `{"Refresh":1}` goes out every `AB_SERIAL_REFRESH_MS`.

First bring-up (serial monitor on the receiver):

| Try | Expect |
|---|---|
| `x` | raw bytes from the Afterburner appear as received: confirms wiring and baud rate (press `x` again to stop) |
| power on with the Afterburner running | `[AB] serial link starting`, then `serial link up, full refresh requested`, then `-> LoRa CONFIG` and `-> LoRa STATUS` as with the websocket |
| bytes arrive but `[AB] link down ... bytes but no JSON` | wrong baud rate, or the debug output is not the JSON stream: look at `x` |
| `[AB] link down ... nothing on the wire` | wiring, ground, RX/TX swapped, or the heater is off |
| `s` / `x` / `+` from the TX | `CMD ... accepted, forwarding`, `[AB] sent {...}`, `heater echoed command` |
| unplug the cable | `serial link down (no JSON received)` after `AB_SERIAL_SILENCE_MS`, STATUS with `ab=0`, commands answered `rejected (code 3)` |

If the heater ignores commands, try `-DAB_SERIAL_EOL=\"\\r\\n\"`. If its JSON spans several lines, use `-DAB_SERIAL_LINE_MODE=0`.
The OLED shows `AB ser linked`, `ser no JSON` (bytes but no JSON yet) or `ser silent` (nothing received).
Host tests: `pio test -e native` (suites `test_serial`, `test_rxsettings`).
