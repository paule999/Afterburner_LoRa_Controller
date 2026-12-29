#pragma once
// Picks the pin map for the node being built. Edit the per-role files, not this one:
//   include/pins_tx.h   sender hardware   (envs tx, tx_web, tx_ui, tx_test  -> -DROLE_TX)
//   include/pins_rx.h   receiver hardware (envs rx, rx_live                 -> -DROLE_RX)
//
// When the new RX hardware uses the same wiring as the TX node, replace the RX branch's
// include with "pins_tx.h" (and delete pins_rx.h).

#if defined(ROLE_TX) && defined(ROLE_RX)
#error "Define only one of ROLE_TX / ROLE_RX"
#elif defined(ROLE_TX)
#include "pins_tx.h"
#elif defined(ROLE_RX)
#include "pins_rx.h"
#else
#error "pins.h: neither ROLE_TX nor ROLE_RX is defined (check the env's build_flags in platformio.ini)"
#endif
