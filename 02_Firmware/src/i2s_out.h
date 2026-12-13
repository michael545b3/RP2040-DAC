#ifndef I2S_OUT_H
#define I2S_OUT_H

#include <stdint.h>
#include <stdbool.h>

// ---- Pin assignment (PCM5102 module) -------------------------------------
// BCK and LRCK must be consecutive GPIOs (LRCK = BCK + 1)
#define I2S_PIN_BCK   26
#define I2S_PIN_LRCK  27   // = I2S_PIN_BCK + 1, fixed by the PIO program
#define I2S_PIN_DIN   28

// Number of stereo frames per DMA block and number of blocks in the ring
#define I2S_BLOCK_FRAMES  64
#define I2S_NUM_BLOCKS    4

void i2s_out_init(uint32_t sample_rate);
void i2s_out_set_sample_rate(uint32_t sample_rate);

// 2 words per stereo frame (left, right), sample MSB-aligned in 32 bit
#define I2S_BLOCK_WORDS   (I2S_BLOCK_FRAMES * 2)

// Returns a free block to fill (I2S_BLOCK_WORDS words),
// or NULL if all blocks are queued. Call i2s_out_commit_block() after filling.
uint32_t *i2s_out_get_free_block(void);
void i2s_out_commit_block(void);

// Number of blocks currently queued for playback
uint32_t i2s_out_queued_blocks(void);

// Clocking info
uint32_t i2s_out_sys_clock_hz(void);
uint16_t i2s_out_pio_div(void);   // 0 = fractional fallback

// Statistics
uint32_t i2s_out_blocks_played(void);
uint32_t i2s_out_silence_played(void);

#endif
