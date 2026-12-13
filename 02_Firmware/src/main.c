// RP2040 USB DAC
//
// USB Audio Class 2 speaker (16 bit stereo, 44.1 / 48 / 88.2 / 96 kHz,
// asynchronous with feedback endpoint) -> I2S (PIO) -> PCM5102.
//
// USB handling based on the TinyUSB uac2_speaker_fb example
// (MIT License, (c) 2020 Jerzy Kasenberg, (c) 2023 HiFiPhile).

#include <string.h>
#include <math.h>

#include "pico/stdlib.h"
#include "pico/bootrom.h"
#include "hardware/pwm.h"
#include "hardware/structs/usb.h"
#include "hardware/regs/usb.h"
#include "tusb.h"
#include "usb_descriptors.h"
#include "common_types.h"
#include "quirk_os_guessing.h"
#include "i2s_out.h"
#include "board_pins.h"

//--------------------------------------------------------------------+
// Settings
//--------------------------------------------------------------------+

static const uint32_t sample_rates[] = {44100, 48000, 88200, 96000};
#define N_SAMPLE_RATES  TU_ARRAY_SIZE(sample_rates)

static volatile uint32_t current_sample_rate = 48000;

// Volume range reported to the host, in 1/256 dB
#define VOLUME_MIN   (-50 * 256)
#define VOLUME_MAX   0
#define VOLUME_RES   256

// LEDs (see "LED Function.md"):
//   not initialized (no USB connection to the host) -> both LEDs blink
//   initialized, communication established          -> both LEDs steady on
//   music playing                                   -> LEDs follow the beat (L / R channel)
#define BLINK_MS               250    // blink half-period while not initialized
#define MUSIC_HOLD_MS          1500   // after the last audible signal the LEDs go back to steady on
#define MUSIC_THRESHOLD_DB     (-50.0f) // peak above this counts as "music playing"

// While music plays both LEDs are a stereo level meter (PWM brightness)
#define METER_UPDATE_MS        10     // envelope / PWM update period
#define METER_RANGE_DB         30.0f  // -30 dBFS..0 dBFS -> LED off..full
#define METER_RELEASE_DB       4.0f   // fall-back speed per update (400 dB/s)
#define METER_CURVE            3      // brightness = x^3 -> dark between beats, flashes on peaks
static volatile uint32_t meter_peak[2];  // max |sample| per channel since the last update

//--------------------------------------------------------------------+
// Audio state
//--------------------------------------------------------------------+

#define N_CH  CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_RX

static int8_t  mute[N_CH + 1];     // index 0 = master
static int16_t volume[N_CH + 1];   // index 0 = master, 1/256 dB

#define GAIN_UNITY  (1 << 30)
static int32_t gain_q30[N_CH];     // effective gain per channel, 1.0 = 2^30
static volatile bool gain_dirty = true;

static volatile bool streaming = false;
static bool prefilled = false;

// Current stream format (set by the alternate setting chosen by the host)
static volatile uint8_t bytes_per_sample = DAC_FMT1_BYTES;
static volatile uint8_t bits_per_sample  = DAC_FMT1_BITS;

// Raw USB data for one I2S block (largest format: 4 bytes x 2 channels)
static uint32_t usb_buf_raw[I2S_BLOCK_FRAMES * N_CH];

// Diagnostics
static volatile uint8_t  dbg_alt;
static volatile uint32_t dbg_rx_packets, dbg_rx_bytes, dbg_set_itf;
static volatile uint32_t dbg_ctrl_get, dbg_ctrl_set, dbg_ctrl_fail, dbg_underruns;
static volatile uint8_t  dbg_fail_entity, dbg_fail_sel, dbg_fail_req, dbg_fail_ch;
static volatile bool     reboot_to_bootsel = false;
static uint32_t          reboot_at_ms;

static inline uint32_t millis(void) { return to_ms_since_boot(get_absolute_time()); }

static void update_gains(void)
{
  for (int ch = 0; ch < N_CH; ch++) {
    if (mute[0] || mute[ch + 1]) {
      gain_q30[ch] = 0;
    } else {
      int32_t vol = volume[0] + volume[ch + 1];
      if (vol >= 0) {
        gain_q30[ch] = GAIN_UNITY;   // 0 dB -> bit-perfect pass-through
      } else {
        double lin = pow(10.0, (double)vol / 256.0 / 20.0);
        gain_q30[ch] = (int32_t)(lin * (double)GAIN_UNITY + 0.5);
      }
    }
  }
}

// Sample is MSB-aligned in 32 bit; volume is applied with 64-bit math,
// so no resolution is lost (the PCM5102 receives all 32 bits).
static inline uint32_t apply_gain(int32_t s, int32_t g)
{
  if (g == GAIN_UNITY) return (uint32_t)s;
  return (uint32_t)(int32_t)(((int64_t)s * g) >> 30);
}

//--------------------------------------------------------------------+
// Audio task: move samples from the USB FIFO into the I2S ring
//--------------------------------------------------------------------+

static void audio_task(void)
{
  if (gain_dirty) {
    gain_dirty = false;
    update_gains();
  }

#ifdef DAC_TEST_TONE
  // Hardware test: endless 1 kHz sine (at 48 kHz), -12 dBFS, ignores USB audio
  static int16_t sine[48];
  static bool sine_init = false;
  static uint32_t phase = 0;
  if (!sine_init) {
    for (int i = 0; i < 48; i++) sine[i] = (int16_t)(8192.0f * sinf(2.0f * 3.14159265f * i / 48.0f));
    sine_init = true;
  }
  uint32_t *tblk;
  while ((tblk = i2s_out_get_free_block()) != NULL) {
    for (int i = 0; i < I2S_BLOCK_FRAMES; i++) {
      uint32_t s = (uint32_t)(uint16_t)sine[phase] << 16;
      tblk[2 * i] = s;
      tblk[2 * i + 1] = s;
      phase = (phase + 1) % 48;
    }
    i2s_out_commit_block();
    meter_peak[0] = meter_peak[1] = 8192u << 16;   // -12 dBFS tone -> constant meter level
  }
  return;
#endif

  if (!streaming) {
    prefilled = false;
    return;
  }

  const uint8_t  bps = bytes_per_sample;
  const uint16_t block_bytes = (uint16_t)(I2S_BLOCK_FRAMES * N_CH * bps);

  // Wait until the FIFO is half full before starting playback
  if (!prefilled) {
    if (tud_audio_available() < CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ / 2) return;
    prefilled = true;
  }

  uint32_t *blk;
  while ((blk = i2s_out_get_free_block()) != NULL) {
    if (tud_audio_available() < block_bytes) {
      // Underrun: let silence play and refill the buffer
      if (i2s_out_queued_blocks() == 0) {
        prefilled = false;
        dbg_underruns++;
      }
      return;
    }

    tud_audio_read(usb_buf_raw, block_bytes);

    const int32_t gl = gain_q30[0];
    const int32_t gr = gain_q30[1];
    if (bps == 2) {
      // 16 bit: shift into the top of the 32-bit slot
      const int16_t *s16 = (const int16_t *)usb_buf_raw;
      for (int i = 0; i < I2S_BLOCK_FRAMES; i++) {
        blk[2 * i]     = apply_gain((int32_t)s16[2 * i]     << 16, gl);
        blk[2 * i + 1] = apply_gain((int32_t)s16[2 * i + 1] << 16, gr);
      }
    } else {
      // 24 bit (MSB-aligned in 32) and 32 bit: already full-scale int32
      const int32_t *s32 = (const int32_t *)usb_buf_raw;
      for (int i = 0; i < I2S_BLOCK_FRAMES; i++) {
        blk[2 * i]     = apply_gain(s32[2 * i],     gl);
        blk[2 * i + 1] = apply_gain(s32[2 * i + 1], gr);
      }
    }
#ifdef PIN_METER_L
    // Peak per channel as it goes to the DAC (after volume); even = L, odd = R
    uint32_t pk[2] = {0, 0};
    for (int i = 0; i < I2S_BLOCK_FRAMES * N_CH; i++) {
      int32_t s = (int32_t)blk[i];
      uint32_t a = s < 0 ? (uint32_t)(-(s + 1)) : (uint32_t)s;
      if (a > pk[i & 1]) pk[i & 1] = a;
    }
    if (pk[0] > meter_peak[0]) meter_peak[0] = pk[0];
    if (pk[1] > meter_peak[1]) meter_peak[1] = pk[1];
#endif
    i2s_out_commit_block();
  }
}

//--------------------------------------------------------------------+
// DAC soft mute (PCM5102 XSMT)
//
// Muted at boot, while no stream is open and around sample-rate changes.
// Unmuted only after the stream has run stably for DAC_UNMUTE_DELAY_MS
// -> no clicks/pops when starting, stopping or switching rates.
// A short underrun does NOT mute (silence is played instead).
//--------------------------------------------------------------------+

static bool dac_unmuted = false;
static bool unmute_pending = false;
static uint32_t unmute_ready_since_ms;

static void dac_set_mute(bool muted)
{
  gpio_put(PIN_DAC_XSMT, !muted);
  dac_unmuted = !muted;
  unmute_pending = false;
}

static void mute_task(void)
{
#ifdef DAC_TEST_TONE
  const bool active = true;
  const bool ready  = true;
#else
  const bool active = streaming;
  const bool ready  = streaming && prefilled;
#endif

  if (!active) {
    if (dac_unmuted) dac_set_mute(true);
    unmute_pending = false;
    return;
  }
  if (dac_unmuted) return;

  if (!ready) {
    unmute_pending = false;
    return;
  }
  if (!unmute_pending) {
    unmute_pending = true;
    unmute_ready_since_ms = millis();
    return;
  }
  if (millis() - unmute_ready_since_ms >= DAC_UNMUTE_DELAY_MS) {
    dac_set_mute(false);
  }
}

//--------------------------------------------------------------------+
// LED
//--------------------------------------------------------------------+

// true = enumerated and configured by the host (suspended = host asleep, still initialized)
static bool usb_initialized(void)
{
  return tud_mounted() || tud_suspended();
}

static bool blink_state(uint32_t now)
{
  return (now / BLINK_MS) & 1;
}

#ifdef PIN_METER_L
// Level meter envelope for one channel: instant attack, fast release.
// Returns the PWM level (0..65535).
static uint16_t meter_level(float *level_db, uint32_t peak)
{
  float peak_db = -METER_RANGE_DB;
  if (peak > 0) peak_db = 20.0f * log10f((float)peak / 2147483648.0f);

  if (peak_db > *level_db) {
    *level_db = peak_db;                         // attack: immediately
  } else {
    *level_db -= METER_RELEASE_DB;               // release: fast decay
    if (*level_db < peak_db) *level_db = peak_db;
  }
  if (*level_db < -METER_RANGE_DB) *level_db = -METER_RANGE_DB;

  float x = (*level_db + METER_RANGE_DB) / METER_RANGE_DB;   // 0..1
  float y = x;
  for (int i = 1; i < METER_CURVE; i++) y *= x;
  return (uint16_t)(y * 65535.0f);
}
#endif

// LEDs (RevA, seen from the top: D3 = left, D2 = right):
//   not initialized  -> D3 + D2 blink together
//   initialized      -> D3 + D2 steady on
//   music playing    -> D3 = left channel, D2 = right channel, following the beat
// Pico: the single LED blinks / is steady on (no level meter).
static void led_task(void)
{
  static uint32_t last_ms = 0;
  uint32_t now = millis();
  if (now - last_ms < METER_UPDATE_MS) return;
  last_ms = now;

  const bool initialized = usb_initialized();

#ifdef PIN_METER_L
  static float level_db[2] = {-METER_RANGE_DB, -METER_RANGE_DB};
  static uint32_t last_music_ms = 0;
  static bool music_seen = false;

  uint32_t peak_l = meter_peak[0], peak_r = meter_peak[1];
  meter_peak[0] = meter_peak[1] = 0;
  if (!dac_unmuted) peak_l = peak_r = 0;

  // "Music playing" = audible signal within the last MUSIC_HOLD_MS
  // (an open but silent stream, e.g. paused player, counts as idle)
  const uint32_t threshold = (uint32_t)(2147483648.0f * powf(10.0f, MUSIC_THRESHOLD_DB / 20.0f));
  if (peak_l > threshold || peak_r > threshold) {
    last_music_ms = now;
    music_seen = true;
  }
  const bool music = dac_unmuted && music_seen && (now - last_music_ms < MUSIC_HOLD_MS);

  uint16_t lv_l = meter_level(&level_db[0], peak_l);
  uint16_t lv_r = meter_level(&level_db[1], peak_r);

  uint16_t out_l, out_r;
  if (!initialized) {
    out_l = out_r = blink_state(now) ? 65535 : 0;
  } else if (music) {
    out_l = lv_l;
    out_r = lv_r;
  } else {
    out_l = out_r = 65535;
  }
  pwm_set_gpio_level(PIN_METER_L, out_l);
  pwm_set_gpio_level(PIN_METER_R, out_r);
#elif defined(PIN_LED_STATUS)
  gpio_put(PIN_LED_STATUS, initialized ? 1 : blink_state(now));
#endif
}

//--------------------------------------------------------------------+
// Debug report (HID) + remote reboot into BOOTSEL
//--------------------------------------------------------------------+

static void debug_task(void)
{
  static uint32_t last_ms = 0;
  uint32_t now = millis();

  if (reboot_to_bootsel && (int32_t)(now - reboot_at_ms) >= 0) {
    reset_usb_boot(0, 0);
  }

  if (now - last_ms < 50) return;
  last_ms = now;

  if (!tud_hid_ready()) return;

  audio_debug_info_t d;
  memset(&d, 0, sizeof(d));
  d.sample_rate     = current_sample_rate;
  d.alt             = dbg_alt;
  d.streaming       = streaming;
  d.prefilled       = prefilled;
  d.bits            = bits_per_sample;
  d.pio_div         = i2s_out_pio_div();
  d.fifo_count      = tud_audio_available();
  d.rx_packets      = dbg_rx_packets;
  d.rx_bytes        = dbg_rx_bytes;
  d.set_itf_count   = dbg_set_itf;
  d.ctrl_get        = dbg_ctrl_get;
  d.ctrl_set        = dbg_ctrl_set;
  d.ctrl_fail       = dbg_ctrl_fail;
  d.last_fail_entity   = dbg_fail_entity;
  d.last_fail_selector = dbg_fail_sel;
  d.last_fail_request  = dbg_fail_req;
  d.last_fail_channel  = dbg_fail_ch;
  d.underruns       = dbg_underruns;
  d.blocks_played   = i2s_out_blocks_played();
  d.silence_played  = i2s_out_silence_played();
  d.uptime_ms       = now;
  for (int i = 0; i < 3; i++) {
    d.volume[i] = volume[i];
    if (mute[i]) d.mute_bits |= (uint8_t)(1u << i);
  }

  tud_hid_report(0, &d, sizeof(d));
}

uint16_t tud_hid_get_report_cb(uint8_t itf, uint8_t report_id, hid_report_type_t report_type, uint8_t *buffer, uint16_t reqlen)
{
  (void)itf; (void)report_id; (void)report_type; (void)buffer; (void)reqlen;
  return 0;
}

// Output report "BOOTSEL!" -> reboot into the USB bootloader (for flashing without the button)
void tud_hid_set_report_cb(uint8_t itf, uint8_t report_id, hid_report_type_t report_type, uint8_t const *buffer, uint16_t bufsize)
{
  (void)itf; (void)report_id; (void)report_type;
  if (bufsize >= 8 && memcmp(buffer, "BOOTSEL!", 8) == 0) {
    reboot_to_bootsel = true;
    reboot_at_ms = millis() + 100;   // let the control transfer finish first
  }
}

bool tud_audio_rx_done_post_read_cb(uint8_t rhport, uint16_t n_bytes_received, uint8_t func_id, uint8_t ep_out, uint8_t cur_alt_setting)
{
  (void)rhport; (void)func_id; (void)ep_out; (void)cur_alt_setting;
  dbg_rx_packets++;
  dbg_rx_bytes += n_bytes_received;
  return true;
}

//--------------------------------------------------------------------+
// Main
//--------------------------------------------------------------------+

int main(void)
{
  // Mute the DAC first (R18 pulls XSMT high until the firmware takes over)
  gpio_init(PIN_DAC_XSMT);
  gpio_put(PIN_DAC_XSMT, 0);
  gpio_set_dir(PIN_DAC_XSMT, GPIO_OUT);

#ifdef PIN_METER_L
  // Both meter LEDs on PWM (GPIO2/3 share slice 1); wrap 65535 -> ~2 kHz, no flicker
  {
    const uint pins[2] = {PIN_METER_L, PIN_METER_R};
    for (int i = 0; i < 2; i++) {
      gpio_set_function(pins[i], GPIO_FUNC_PWM);
      pwm_config cfg = pwm_get_default_config();
      pwm_init(pwm_gpio_to_slice_num(pins[i]), &cfg, true);
      pwm_set_gpio_level(pins[i], 0);
    }
  }
#elif defined(PIN_LED_STATUS)
  gpio_init(PIN_LED_STATUS);
  gpio_set_dir(PIN_LED_STATUS, GPIO_OUT);
#endif
  dac_set_mute(true);

  i2s_out_init(current_sample_rate);

  tusb_rhport_init_t dev_init = {
    .role  = TUSB_ROLE_DEVICE,
    .speed = TUSB_SPEED_AUTO
  };
  tusb_init(BOARD_TUD_RHPORT, &dev_init);

  while (1) {
    tud_task();
    audio_task();
    mute_task();
    led_task();
    debug_task();
  }
}

//--------------------------------------------------------------------+
// Device callbacks
//--------------------------------------------------------------------+

void tud_mount_cb(void)   { }
void tud_umount_cb(void)  { streaming = false; }

void tud_suspend_cb(bool remote_wakeup_en)
{
  (void)remote_wakeup_en;
  streaming = false;
}

void tud_resume_cb(void)
{
}

//--------------------------------------------------------------------+
// Audio class requests
//--------------------------------------------------------------------+

static bool clock_get_request(uint8_t rhport, audio_control_request_t const *request)
{
  TU_VERIFY(request->bEntityID == UAC2_ENTITY_CLOCK);

  if (request->bControlSelector == AUDIO_CS_CTRL_SAM_FREQ) {
    if (request->bRequest == AUDIO_CS_REQ_CUR) {
      audio_control_cur_4_t curf = { (int32_t) tu_htole32(current_sample_rate) };
      return tud_audio_buffer_and_schedule_control_xfer(rhport, (tusb_control_request_t const *)request, &curf, sizeof(curf));
    } else if (request->bRequest == AUDIO_CS_REQ_RANGE) {
      audio_control_range_4_n_t(N_SAMPLE_RATES) rangef = { .wNumSubRanges = tu_htole16(N_SAMPLE_RATES) };
      for (uint8_t i = 0; i < N_SAMPLE_RATES; i++) {
        rangef.subrange[i].bMin = (int32_t) sample_rates[i];
        rangef.subrange[i].bMax = (int32_t) sample_rates[i];
        rangef.subrange[i].bRes = 0;
      }
      return tud_audio_buffer_and_schedule_control_xfer(rhport, (tusb_control_request_t const *)request, &rangef, sizeof(rangef));
    }
  } else if (request->bControlSelector == AUDIO_CS_CTRL_CLK_VALID && request->bRequest == AUDIO_CS_REQ_CUR) {
    audio_control_cur_1_t cur_valid = { .bCur = 1 };
    return tud_audio_buffer_and_schedule_control_xfer(rhport, (tusb_control_request_t const *)request, &cur_valid, sizeof(cur_valid));
  }
  return false;
}

static bool clock_set_request(uint8_t rhport, audio_control_request_t const *request, uint8_t const *buf)
{
  (void)rhport;
  TU_VERIFY(request->bEntityID == UAC2_ENTITY_CLOCK);
  TU_VERIFY(request->bRequest == AUDIO_CS_REQ_CUR);

  if (request->bControlSelector == AUDIO_CS_CTRL_SAM_FREQ) {
    TU_VERIFY(request->wLength == sizeof(audio_control_cur_4_t));
    uint32_t rate = (uint32_t) ((audio_control_cur_4_t const *)buf)->bCur;

    bool supported = false;
    for (uint8_t i = 0; i < N_SAMPLE_RATES; i++) {
      if (sample_rates[i] == rate) supported = true;
    }
    TU_VERIFY(supported);

    // Re-tuning the PLL disturbs the I2S clocks: ramp the DAC down first.
    // mute_task() unmutes again once the stream is stable.
    if (rate != current_sample_rate && dac_unmuted) {
      dac_set_mute(true);
      busy_wait_ms(DAC_MUTE_RAMP_MS);
    }

    current_sample_rate = rate;
    i2s_out_set_sample_rate(rate);
    return true;
  }
  return false;
}

static bool feature_unit_get_request(uint8_t rhport, audio_control_request_t const *request)
{
  TU_VERIFY(request->bEntityID == UAC2_ENTITY_FEATURE_UNIT);
  TU_VERIFY(request->bChannelNumber <= N_CH);

  if (request->bControlSelector == AUDIO_FU_CTRL_MUTE && request->bRequest == AUDIO_CS_REQ_CUR) {
    audio_control_cur_1_t mute1 = { .bCur = mute[request->bChannelNumber] };
    return tud_audio_buffer_and_schedule_control_xfer(rhport, (tusb_control_request_t const *)request, &mute1, sizeof(mute1));
  } else if (request->bControlSelector == AUDIO_FU_CTRL_VOLUME) {
    if (request->bRequest == AUDIO_CS_REQ_RANGE) {
      audio_control_range_2_n_t(1) range_vol = {
        .wNumSubRanges = tu_htole16(1),
        .subrange[0] = { .bMin = tu_htole16(VOLUME_MIN), tu_htole16(VOLUME_MAX), tu_htole16(VOLUME_RES) }
      };
      return tud_audio_buffer_and_schedule_control_xfer(rhport, (tusb_control_request_t const *)request, &range_vol, sizeof(range_vol));
    } else if (request->bRequest == AUDIO_CS_REQ_CUR) {
      audio_control_cur_2_t cur_vol = { .bCur = tu_htole16(volume[request->bChannelNumber]) };
      return tud_audio_buffer_and_schedule_control_xfer(rhport, (tusb_control_request_t const *)request, &cur_vol, sizeof(cur_vol));
    }
  }
  return false;
}

static bool feature_unit_set_request(uint8_t rhport, audio_control_request_t const *request, uint8_t const *buf)
{
  (void)rhport;
  TU_VERIFY(request->bEntityID == UAC2_ENTITY_FEATURE_UNIT);
  TU_VERIFY(request->bRequest == AUDIO_CS_REQ_CUR);
  TU_VERIFY(request->bChannelNumber <= N_CH);

  if (request->bControlSelector == AUDIO_FU_CTRL_MUTE) {
    TU_VERIFY(request->wLength == sizeof(audio_control_cur_1_t));
    mute[request->bChannelNumber] = ((audio_control_cur_1_t const *)buf)->bCur;
    gain_dirty = true;
    return true;
  } else if (request->bControlSelector == AUDIO_FU_CTRL_VOLUME) {
    TU_VERIFY(request->wLength == sizeof(audio_control_cur_2_t));
    volume[request->bChannelNumber] = ((audio_control_cur_2_t const *)buf)->bCur;
    gain_dirty = true;
    return true;
  }
  return false;
}

static void record_fail(audio_control_request_t const *request)
{
  dbg_ctrl_fail++;
  dbg_fail_entity = request->bEntityID;
  dbg_fail_sel    = request->bControlSelector;
  dbg_fail_req    = request->bRequest;
  dbg_fail_ch     = request->bChannelNumber;
}

bool tud_audio_get_req_entity_cb(uint8_t rhport, tusb_control_request_t const *p_request)
{
  audio_control_request_t const *request = (audio_control_request_t const *)p_request;
  bool ok = false;
  dbg_ctrl_get++;

  if (request->bEntityID == UAC2_ENTITY_CLOCK)             ok = clock_get_request(rhport, request);
  else if (request->bEntityID == UAC2_ENTITY_FEATURE_UNIT) ok = feature_unit_get_request(rhport, request);

  if (!ok) record_fail(request);
  return ok;
}

bool tud_audio_set_req_entity_cb(uint8_t rhport, tusb_control_request_t const *p_request, uint8_t *buf)
{
  audio_control_request_t const *request = (audio_control_request_t const *)p_request;
  bool ok = false;
  dbg_ctrl_set++;

  if (request->bEntityID == UAC2_ENTITY_FEATURE_UNIT) ok = feature_unit_set_request(rhport, request, buf);
  else if (request->bEntityID == UAC2_ENTITY_CLOCK)   ok = clock_set_request(rhport, request, buf);

  if (!ok) record_fail(request);
  return ok;
}

// Workaround for the TinyUSB RP2040 port: ISO endpoints are never closed
// (TUP_DCD_EDPT_ISO_ALLOC), so a transfer armed before the host switched to
// alt 0 stays "available" in DPRAM. Re-arming it on the next alt 1 then hits
// panic("ep 01 was already available") and the device freezes.
// -> Abort and clear both audio endpoints (EP1 OUT data, EP1 IN feedback).
#define usb_hw_set   ((usb_hw_t *) hw_set_alias_untyped(usb_hw))
#define usb_hw_clear ((usb_hw_t *) hw_clear_alias_untyped(usb_hw))

static void audio_iso_endpoints_abort(void)
{
  const uint32_t mask = USB_EP_ABORT_EP1_OUT_BITS | USB_EP_ABORT_EP1_IN_BITS;

  usb_hw_set->abort = mask;
  for (int i = 0; i < 10000 && (usb_hw->abort_done & mask) != mask; i++) {
    tight_loop_contents();
  }

  usb_dpram->ep_buf_ctrl[1].out = 0;
  usb_dpram->ep_buf_ctrl[1].in  = 0;

  usb_hw_clear->abort_done = mask;
  usb_hw_clear->abort = mask;
}

bool tud_audio_set_itf_close_EP_cb(uint8_t rhport, tusb_control_request_t const *p_request)
{
  (void)rhport;
  uint8_t const itf = tu_u16_low(tu_le16toh(p_request->wIndex));
  uint8_t const alt = tu_u16_low(tu_le16toh(p_request->wValue));

  if (ITF_NUM_AUDIO_STREAMING == itf) {
    audio_iso_endpoints_abort();
  }

  if (ITF_NUM_AUDIO_STREAMING == itf && alt == 0) {
    dbg_alt = 0;
    streaming = false;
  }
  return true;
}

bool tud_audio_set_itf_cb(uint8_t rhport, tusb_control_request_t const *p_request)
{
  (void)rhport;
  uint8_t const itf = tu_u16_low(tu_le16toh(p_request->wIndex));
  uint8_t const alt = tu_u16_low(tu_le16toh(p_request->wValue));

  dbg_set_itf++;
  if (ITF_NUM_AUDIO_STREAMING == itf) dbg_alt = alt;

  if (ITF_NUM_AUDIO_STREAMING == itf) {
    if (alt != 0) {
      switch (alt) {
        case 2:  bytes_per_sample = DAC_FMT2_BYTES; bits_per_sample = DAC_FMT2_BITS; break;
        case 3:  bytes_per_sample = DAC_FMT3_BYTES; bits_per_sample = DAC_FMT3_BITS; break;
        default: bytes_per_sample = DAC_FMT1_BYTES; bits_per_sample = DAC_FMT1_BITS; break;
      }
      prefilled = false;
      streaming = true;
    } else {
      streaming = false;
    }
  }
  return true;
}

void tud_audio_feedback_params_cb(uint8_t func_id, uint8_t alt_itf, audio_feedback_params_t *feedback_param)
{
  (void)func_id;
  (void)alt_itf;
  // The feedback value is derived from the FIFO fill level, so the host
  // follows the real I2S clock of the RP2040.
  feedback_param->method = AUDIO_FEEDBACK_METHOD_FIFO_COUNT;
  feedback_param->sample_freq = current_sample_rate;
}

bool tud_audio_feedback_format_correction_cb(uint8_t func_id)
{
  (void)func_id;
  return tud_speed_get() == TUSB_SPEED_FULL && quirk_os_guessing_get() == QUIRK_OS_GUESSING_OSX;
}
