1.  If the reciever does not get data from either serial or websocket connection the lora connection with the sender fails.
    This looks like a missing LoRa heartbeat when the receiver has never received a complete heater state, rather than the LoRa radio being switched off.

    StateTable::haveA() requires all four fields—RunState, ErrorState, TempCurrent and TempDesired. If any are missing, StateTable::poll() returns None, even when the sender requests a status snapshot. bridgeLoop() only sends status frames when poll() supplies one, and there’s no separate LoRa heartbeat in rx_live.

    The TX marks the receiver link as heard only after receiving a valid LoRa frame, then marks it lost after its timeout (webLink()). So if the RX boots without complete serial/websocket data, it can remain silent on LoRa and the TX reports the link down.

    This is most likely when the heater data is missing from boot; if valid state arrived earlier, the table retains it and can keep sending heartbeats during a later outage. A robust fix would send an explicit LoRa link heartbeat that distinguishes “heater state unavailable” from real heater readings, rather than inventing zero readings.???    I think this may then make it more obvious that the lora connection is ok but serial (or websocket) connection is down?

2.  If the Counters go out of sync and TX node is stuck on connecting... everything else (including serial!!!) is blocked? you have to be very quick to send a key in serial
    monitor... earlier versions of this firmware do not show this blocking type behaviour.

3.  Force resync from TX node doesn't appear to work (probably related to issue 2!) again previous firmware versions still work fine!

2.  There needs to be a way to force a resync (on the sender) (same functionality as serial 
    key 'y') and to trigger the receiver forget the sender's counter (same funcionailty as serial key 'z') outside of sending keys via serial maybe buttons in their respoctive setup pages?

4.  TX: short UP/DOWN presses on the wake page did nothing because `UiLogic::onButton` required `haveConfig`, and no CONFIG
    frame ever arrived.

    Root cause was in the bridge, not the buttons: `StateTable::haveConfig()` demanded BOTH `ThermMin`/`ThermMax` and
    `TempMin`/`TempMax`, but heater firmware >= 3.405 only ever sends the `Therm*` pair (the Afterburner's own page derives
    the other pair and treats `ThermStep` as optional). So the config never became "complete", no CONFIG frame was sent,
    and the receiver's own refresh gave up after 3 tries, so nothing was retried either.

    Fixed by (a) accepting `Thermostat` + either limit pair as complete and deriving the other pair, defaulting `ThermStep`
    to 0.5 C; (b) making UP/DOWN work with STATUS alone (0.5 C steps, no clamp; the receiver validates the limits anyway);
    (c) keeping the receiver's refresh going (quick tries, then once a minute, restarted whenever config data arrives) and
    logging exactly which key is missing; (d) the sender now requests config and status separately so STATUS keeps flowing.
    Diagnostics: receiver serial key `c`, the `[RX] config so far; still missing ...` lines, and `no cfg` on the wake page.
    Still open if a heater sends neither pair: the buttons work with guessed limits, but there is no config to show.
