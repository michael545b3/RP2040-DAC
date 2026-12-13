#ifndef _COMMON_TYPES_H_
#define _COMMON_TYPES_H_

enum
{
  ITF_NUM_AUDIO_CONTROL = 0,
  ITF_NUM_AUDIO_STREAMING,
  ITF_NUM_DEBUG,
  ITF_NUM_TOTAL
};

#include <stdint.h>

// Debug report sent via HID (read with 03_Software/dac_debug.py), max 63 bytes
typedef struct __attribute__((packed))
{
  uint32_t sample_rate;
  uint8_t  alt;
  uint8_t  streaming;
  uint8_t  prefilled;
  uint8_t  bits;        // bit depth of the current stream format
  uint16_t pio_div;     // integer PIO divider (0 = fractional fallback)
  uint16_t fifo_count;
  uint32_t rx_packets;
  uint32_t rx_bytes;
  uint32_t set_itf_count;
  uint32_t ctrl_get;
  uint32_t ctrl_set;
  uint32_t ctrl_fail;
  uint8_t  last_fail_entity;
  uint8_t  last_fail_selector;
  uint8_t  last_fail_request;
  uint8_t  last_fail_channel;
  uint32_t underruns;
  uint32_t blocks_played;
  uint32_t silence_played;
  uint32_t uptime_ms;
  int16_t  volume[3];
  uint8_t  mute_bits;   // bit0 master, bit1 left, bit2 right
} audio_debug_info_t;

_Static_assert(sizeof(audio_debug_info_t) <= 64, "HID report too large");

#endif
