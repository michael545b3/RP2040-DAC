#ifndef BOARD_PINS_H
#define BOARD_PINS_H

// Board-specific pins (I2S pins: see i2s_out.h, identical on all boards)

#ifdef DAC_BOARD_REVA
// ---- Own PCB "RP2040_DAC_RevA" -------------------------------------------
#define PIN_LED_STATUS  2    // D3 (green)
#define PIN_LED_AUDIO   3    // D2 (green)
// Both blink = not initialized, both on = connected, music = level meter
// (seen from the top: D3 left, D2 right)
#define PIN_METER_L     2    // D3 = left channel
#define PIN_METER_R     3    // D2 = right channel
#define PIN_DAC_XSMT    18   // PCM5102A XSMT: low = soft mute, high = play
#else
// ---- Raspberry Pi Pico + PCM5102 module (breadboard) ---------------------
#define PIN_LED_STATUS  PICO_DEFAULT_LED_PIN   // on-board LED (GPIO25)
// no second LED
#define PIN_DAC_XSMT    18   // optional: wire module XSMT to GP18 (otherwise harmless)
#endif

// XSMT timing
#define DAC_UNMUTE_DELAY_MS  50   // stable audio needed before unmuting
#define DAC_MUTE_RAMP_MS     3    // PCM5102 soft-mute ramp (104 samples @ 44.1 kHz = 2.4 ms)

#endif
