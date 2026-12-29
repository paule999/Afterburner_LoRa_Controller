#pragma once
// EDIT THESE to match your wiring. The numbers below are only examples.
// Avoid strapping pins (0, 3, 45, 46), the USB pins (19, 20) and your board's on-board LED pin.
// Check your Super Mini's pinout, since clones vary.

// RFM95 (SX1276) on SPI
#define PIN_LORA_MISO  5
#define PIN_LORA_MOSI  6
#define PIN_LORA_SCK   4

#define PIN_LORA_CS    7   // NSS
#define PIN_LORA_DIO0  8   // RxDone / TxDone interrupt
#define PIN_LORA_RST   9

// 0.96" SSD1306 OLED on I2C
#define PIN_OLED_SDA   13
#define PIN_OLED_SCL   12

// Momentary button to GND (internal pull-up used): wakes the OLED; on the TX node it also toggles start/stop
#define PIN_BUTTON     1

// Step 8 sender controls (tx_ui env): three buttons to GND (internal pull-ups), all RTC-capable so each can wake deep sleep.
// Note: GPIO3 is a strapping pin on the ESP32-S3 (JTAG source); with the default eFuses a button held at reset is harmless.
#define PIN_BTN_ENTER  1   // start/stop/enter: short = confirm prompt, long = access point on/off
//#define PIN_BTN_UP     9   // temperature up; long = menu
//#define PIN_BTN_DOWN   10  // temperature down
// Addressable RGB LED (connection status only)
#define PIN_LED_RGB    48

// Serial link to the Afterburner's debug UART (receiver, "Serial" link method). 3.3 V logic only, common ground:
// receiver RX <- Afterburner TX, receiver TX -> Afterburner RX. Pick two free pins that are not used above.
#define PIN_AB_RX      10
#define PIN_AB_TX      11
