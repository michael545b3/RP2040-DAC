// I2S output via PIO + DMA for the PCM5102.
//
// A ring of I2S_NUM_BLOCKS blocks is filled by the main loop. The DMA IRQ
// plays the next queued block; if none is ready it plays silence, so the
// I2S clocks never stop (PCM5102 stays locked).

#include <string.h>
#include "pico/stdlib.h"
#include "hardware/pio.h"
#include "hardware/dma.h"
#include "hardware/irq.h"
#include "hardware/clocks.h"
#include "hardware/sync.h"
#include "hardware/pll.h"
#include "hardware/vreg.h"

#include "i2s_out.h"
#include "i2s.pio.h"

static PIO i2s_pio = pio0;
static uint i2s_sm;
static int dma_ch;

static uint32_t blocks[I2S_NUM_BLOCKS][I2S_BLOCK_WORDS];
static uint32_t silence[I2S_BLOCK_WORDS];

// Monotonic counters: wr = committed blocks, rd = finished blocks
static volatile uint32_t wr_count;
static volatile uint32_t rd_count;
static volatile bool playing_ring_block;
static volatile uint32_t silence_count;

static void start_next_block(void)
{
  const uint32_t *src;
  if (wr_count != rd_count) {
    src = blocks[rd_count % I2S_NUM_BLOCKS];
    playing_ring_block = true;
  } else {
    src = silence;
    playing_ring_block = false;
    silence_count++;
  }
  dma_channel_transfer_from_buffer_now(dma_ch, src, I2S_BLOCK_WORDS);
}

static void __isr dma_irq_handler(void)
{
  dma_hw->ints0 = 1u << dma_ch;
  if (playing_ring_block) {
    rd_count++;   // block finished -> free
  }
  start_next_block();
}

// ---- Low-jitter clocking -------------------------------------------------
// The PIO needs sample_rate * 128 (64 BCK per frame, 2 PIO cycles per bit).
// A fractional PIO divider causes period jitter (1 sys clock = ~6 ns), so the
// system clock is re-tuned per sample rate such that the divider is an INTEGER.
// All clocks still come from the 12 MHz crystal; no external parts needed.
// The small remaining rate error (<= 63 ppm, like a normal crystal) is handled
// by the asynchronous USB feedback.
typedef struct {
  uint32_t rate;
  uint8_t  refdiv;
  uint32_t vco_hz;
  uint8_t  pd1, pd2;
  uint16_t pio_div;
} clock_cfg_t;

static const clock_cfg_t clock_cfgs[] = {
  //  rate   ref  VCO            pd1 pd2  div    sys clock     error
  { 44100,  1,  1524000000u,  3,  3,  30 },  // 169.333 MHz  -63 ppm
  { 48000,  1,  1536000000u,  5,  2,  25 },  // 153.600 MHz    0 ppm
  { 88200,  1,  1524000000u,  3,  3,  15 },  // 169.333 MHz  -63 ppm
  { 96000,  2,  1278000000u,  4,  2,  13 },  // 159.750 MHz  +38 ppm
};

static const clock_cfg_t *active_cfg = NULL;

static void set_sys_clock_cfg(const clock_cfg_t *cfg)
{
  uint32_t freq = cfg->vco_hz / (cfg->pd1 * cfg->pd2);

  // Run clk_sys from the USB PLL (48 MHz) while the system PLL is re-locked
  clock_configure_undivided(clk_sys,
                            CLOCKS_CLK_SYS_CTRL_SRC_VALUE_CLKSRC_CLK_SYS_AUX,
                            CLOCKS_CLK_SYS_CTRL_AUXSRC_VALUE_CLKSRC_PLL_USB,
                            USB_CLK_HZ);

  pll_init(pll_sys, cfg->refdiv, cfg->vco_hz, cfg->pd1, cfg->pd2);

  clock_configure_undivided(clk_sys,
                            CLOCKS_CLK_SYS_CTRL_SRC_VALUE_CLKSRC_CLK_SYS_AUX,
                            CLOCKS_CLK_SYS_CTRL_AUXSRC_VALUE_CLKSRC_PLL_SYS,
                            freq);
}

void i2s_out_set_sample_rate(uint32_t sample_rate)
{
  const clock_cfg_t *cfg = NULL;
  for (unsigned i = 0; i < sizeof(clock_cfgs) / sizeof(clock_cfgs[0]); i++) {
    if (clock_cfgs[i].rate == sample_rate) cfg = &clock_cfgs[i];
  }

  if (cfg == NULL) {
    // Unknown rate: fall back to a fractional divider at the current clock
    float div = (float)clock_get_hz(clk_sys) / (float)(sample_rate * 128u);
    pio_sm_set_clkdiv(i2s_pio, i2s_sm, div);
    active_cfg = NULL;
    return;
  }

  if (cfg != active_cfg) {
    if (active_cfg == NULL || active_cfg->vco_hz != cfg->vco_hz || active_cfg->refdiv != cfg->refdiv ||
        active_cfg->pd1 != cfg->pd1 || active_cfg->pd2 != cfg->pd2) {
      set_sys_clock_cfg(cfg);
    }
    active_cfg = cfg;
  }

  pio_sm_set_clkdiv_int_frac8(i2s_pio, i2s_sm, cfg->pio_div, 0);
}

uint32_t i2s_out_sys_clock_hz(void) { return clock_get_hz(clk_sys); }
uint16_t i2s_out_pio_div(void)      { return active_cfg ? active_cfg->pio_div : 0; }

void i2s_out_init(uint32_t sample_rate)
{
  memset(silence, 0, sizeof(silence));

  // Up to 170 MHz system clock: raise core voltage slightly for margin
  vreg_set_voltage(VREG_VOLTAGE_1_15);
  busy_wait_us(1000);

  uint offset = pio_add_program(i2s_pio, &i2s_out_program);
  i2s_sm = pio_claim_unused_sm(i2s_pio, true);
  i2s_out_program_init(i2s_pio, i2s_sm, offset, I2S_PIN_DIN, I2S_PIN_BCK);
  i2s_out_set_sample_rate(sample_rate);

  dma_ch = dma_claim_unused_channel(true);
  dma_channel_config c = dma_channel_get_default_config(dma_ch);
  channel_config_set_transfer_data_size(&c, DMA_SIZE_32);
  channel_config_set_read_increment(&c, true);
  channel_config_set_write_increment(&c, false);
  channel_config_set_dreq(&c, pio_get_dreq(i2s_pio, i2s_sm, true));
  dma_channel_configure(dma_ch, &c, &i2s_pio->txf[i2s_sm], silence, I2S_BLOCK_WORDS, false);

  dma_channel_set_irq0_enabled(dma_ch, true);
  irq_set_exclusive_handler(DMA_IRQ_0, dma_irq_handler);
  irq_set_priority(DMA_IRQ_0, 0);   // highest priority
  irq_set_enabled(DMA_IRQ_0, true);

  start_next_block();
  pio_sm_set_enabled(i2s_pio, i2s_sm, true);
}

uint32_t i2s_out_blocks_played(void)  { return rd_count; }
uint32_t i2s_out_silence_played(void) { return silence_count; }

uint32_t i2s_out_queued_blocks(void)
{
  return wr_count - rd_count;
}

uint32_t *i2s_out_get_free_block(void)
{
  if (wr_count - rd_count >= I2S_NUM_BLOCKS) return NULL;
  return blocks[wr_count % I2S_NUM_BLOCKS];
}

void i2s_out_commit_block(void)
{
  __dmb();
  wr_count++;
}
