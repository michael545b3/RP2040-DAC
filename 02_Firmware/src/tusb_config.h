// TinyUSB configuration for the RP2040 USB DAC (UAC2 speaker with feedback EP)
// Based on the TinyUSB uac2_speaker_fb example (MIT License).

#ifndef _TUSB_CONFIG_H_
#define _TUSB_CONFIG_H_

#ifdef __cplusplus
extern "C" {
#endif

#include "usb_descriptors.h"

#ifndef BOARD_TUD_RHPORT
#define BOARD_TUD_RHPORT      0
#endif

#ifndef BOARD_TUD_MAX_SPEED
#define BOARD_TUD_MAX_SPEED   OPT_MODE_DEFAULT_SPEED
#endif

#ifndef CFG_TUSB_MCU
#error CFG_TUSB_MCU must be defined
#endif

#ifndef CFG_TUSB_OS
#define CFG_TUSB_OS           OPT_OS_PICO
#endif

#ifndef CFG_TUSB_DEBUG
#define CFG_TUSB_DEBUG        0
#endif

#define CFG_TUD_ENABLED       1
#define CFG_TUD_MAX_SPEED     BOARD_TUD_MAX_SPEED

#ifndef CFG_TUSB_MEM_SECTION
#define CFG_TUSB_MEM_SECTION
#endif

#ifndef CFG_TUSB_MEM_ALIGN
#define CFG_TUSB_MEM_ALIGN    __attribute__ ((aligned(4)))
#endif

// Host OS guessing: Windows/Linux use 4-byte feedback, macOS (full speed) needs 3 bytes
#define CFG_QUIRK_OS_GUESSING 1


#ifndef CFG_TUD_ENDPOINT0_SIZE
#define CFG_TUD_ENDPOINT0_SIZE 64
#endif

//------------- CLASS -------------//
#define CFG_TUD_AUDIO         1
#define CFG_TUD_HID           1   // debug + remote-bootloader interface
#define CFG_TUD_HID_EP_BUFSIZE 64
#define CFG_TUD_CDC           0
#define CFG_TUD_MSC           0
#define CFG_TUD_MIDI          0
#define CFG_TUD_VENDOR        0

//--------------------------------------------------------------------
// AUDIO CLASS DRIVER CONFIGURATION
//--------------------------------------------------------------------

#define CFG_TUD_AUDIO_FUNC_1_DESC_LEN                   TUD_AUDIO_DAC_DESC_LEN

#define CFG_TUD_AUDIO_ENABLE_FEEDBACK_FORMAT_CORRECTION 0

#define CFG_TUD_AUDIO_FUNC_1_MAX_SAMPLE_RATE            DAC_MAX_RATE
#define CFG_TUD_AUDIO_FUNC_1_N_CHANNELS_RX              DAC_N_CHANNELS

#define CFG_TUD_AUDIO_ENABLE_EP_OUT                     1

// Largest packet: 32 bit stereo @ 96 kHz = 776 bytes (USB full speed limit is 1023)
#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_MAX   DAC_EP_SIZE(4)
// Generous FIFO: the feedback loop keeps it around half full
#define CFG_TUD_AUDIO_FUNC_1_EP_OUT_SW_BUF_SZ (16 * CFG_TUD_AUDIO_FUNC_1_EP_OUT_SZ_MAX)

#define CFG_TUD_AUDIO_ENABLE_FEEDBACK_EP                1

#define CFG_TUD_AUDIO_FUNC_1_N_AS_INT                   1
#define CFG_TUD_AUDIO_FUNC_1_CTRL_BUF_SZ                64

#ifdef __cplusplus
}
#endif

#endif /* _TUSB_CONFIG_H_ */
