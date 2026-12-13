// USB descriptors for the RP2040 USB DAC.
// Based on the TinyUSB uac2_speaker_fb example (MIT License, (c) 2023 HiFiPhile).

#include <string.h>
#include "pico/unique_id.h"
#include "tusb.h"
#include "usb_descriptors.h"
#include "common_types.h"
#include "quirk_os_guessing.h"

// 0xCafe is TinyUSB's test VID - fine for personal use
#define USB_VID   0xCafe
#define USB_PID   0x4DAE

//--------------------------------------------------------------------+
// Device Descriptor
//--------------------------------------------------------------------+
tusb_desc_device_t const desc_device =
{
    .bLength            = sizeof(tusb_desc_device_t),
    .bDescriptorType    = TUSB_DESC_DEVICE,
    .bcdUSB             = 0x0201,

    // IAD for audio
    .bDeviceClass       = TUSB_CLASS_MISC,
    .bDeviceSubClass    = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol    = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0    = CFG_TUD_ENDPOINT0_SIZE,

    .idVendor           = USB_VID,
    .idProduct          = USB_PID,
    .bcdDevice          = 0x0100,

    .iManufacturer      = 0x01,
    .iProduct           = 0x02,
    .iSerialNumber      = 0x03,

    .bNumConfigurations = 0x01
};

uint8_t const * tud_descriptor_device_cb(void)
{
  quirk_os_guessing_desc_device_cb();
  return (uint8_t const *)&desc_device;
}

//--------------------------------------------------------------------+
// HID Report Descriptor (debug input report + command output report)
//--------------------------------------------------------------------+
uint8_t const desc_hid_report[] =
{
  HID_USAGE_PAGE_N ( HID_USAGE_PAGE_VENDOR, 2   ),
  HID_USAGE        ( 0x01                       ),
  HID_COLLECTION   ( HID_COLLECTION_APPLICATION ),
    HID_USAGE        ( 0x02                                   ),
    HID_LOGICAL_MIN  ( 0x00                                   ),
    HID_LOGICAL_MAX_N( 0xff, 2                                ),
    HID_REPORT_SIZE  ( 8                                      ),
    HID_REPORT_COUNT ( sizeof(audio_debug_info_t)             ),
    HID_INPUT        ( HID_DATA | HID_VARIABLE | HID_ABSOLUTE ),
    HID_USAGE        ( 0x03                                   ),
    HID_REPORT_COUNT ( 8                                      ),
    HID_OUTPUT       ( HID_DATA | HID_VARIABLE | HID_ABSOLUTE ),
  HID_COLLECTION_END
};

uint8_t const * tud_hid_descriptor_report_cb(uint8_t itf)
{
  (void) itf;
  return desc_hid_report;
}

//--------------------------------------------------------------------+
// Configuration Descriptor
//--------------------------------------------------------------------+
#define CONFIG_TOTAL_LEN  (TUD_CONFIG_DESC_LEN + TUD_AUDIO_DAC_DESC_LEN + TUD_HID_DESC_LEN)

#define EPNUM_AUDIO_FB    0x01
#define EPNUM_AUDIO_OUT   0x01
#define EPNUM_DEBUG       0x02

// Windows / Linux: 4-byte feedback
uint8_t const desc_configuration_default[] =
{
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 100),
    TUD_AUDIO_DAC_DESCRIPTOR(0, 4, EPNUM_AUDIO_OUT, EPNUM_AUDIO_FB | 0x80, 4),
    TUD_HID_DESCRIPTOR(ITF_NUM_DEBUG, 0, HID_ITF_PROTOCOL_NONE, sizeof(desc_hid_report), EPNUM_DEBUG | 0x80, CFG_TUD_HID_EP_BUFSIZE, 10),
};

// macOS on full speed: 3-byte feedback
uint8_t const desc_configuration_osx_fs[] =
{
    TUD_CONFIG_DESCRIPTOR(1, ITF_NUM_TOTAL, 0, CONFIG_TOTAL_LEN, 0x00, 100),
    TUD_AUDIO_DAC_DESCRIPTOR(0, 4, EPNUM_AUDIO_OUT, EPNUM_AUDIO_FB | 0x80, 3),
    TUD_HID_DESCRIPTOR(ITF_NUM_DEBUG, 0, HID_ITF_PROTOCOL_NONE, sizeof(desc_hid_report), EPNUM_DEBUG | 0x80, CFG_TUD_HID_EP_BUFSIZE, 10),
};

uint8_t const * tud_descriptor_configuration_cb(uint8_t index)
{
  (void)index;
  quirk_os_guessing_desc_configuration_cb();
  if (tud_speed_get() == TUSB_SPEED_FULL && quirk_os_guessing_get() == QUIRK_OS_GUESSING_OSX) {
    return desc_configuration_osx_fs;
  }
  return desc_configuration_default;
}

//--------------------------------------------------------------------+
// BOS Descriptor (needed for OS guessing)
//--------------------------------------------------------------------+
#define TUD_BOS_USB20_EXT_DESC_LEN  7
#define BOS_TOTAL_LEN      (TUD_BOS_DESC_LEN + TUD_BOS_USB20_EXT_DESC_LEN)

uint8_t const desc_bos[] =
{
  TUD_BOS_DESCRIPTOR(BOS_TOTAL_LEN, 1),
  // USB 2.0 Extension Descriptor
  0x07, TUSB_DESC_DEVICE_CAPABILITY, DEVICE_CAPABILITY_USB20_EXTENSION, 0x00, 0x00, 0x00, 0x00
};

uint8_t const * tud_descriptor_bos_cb(void)
{
  quirk_os_guessing_desc_bos_cb();
  return desc_bos;
}

//--------------------------------------------------------------------+
// String Descriptors
//--------------------------------------------------------------------+
enum {
  STRID_LANGID = 0,
  STRID_MANUFACTURER,
  STRID_PRODUCT,
  STRID_SERIAL,
};

static char const *string_desc_arr[] =
{
  (const char[]) { 0x09, 0x04 },  // 0: English (0x0409)
  "DIY",                          // 1: Manufacturer
  "RP2040 USB DAC",               // 2: Product
  NULL,                           // 3: Serial (unique flash ID)
  "RP2040 DAC",                   // 4: Audio interface
};

static uint16_t _desc_str[32 + 1];

uint16_t const *tud_descriptor_string_cb(uint8_t index, uint16_t langid)
{
  (void) langid;
  size_t chr_count;

  quirk_os_guessing_desc_string_cb();

  if (index == STRID_LANGID) {
    memcpy(&_desc_str[1], string_desc_arr[0], 2);
    chr_count = 1;
  } else {
    char serial[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
    const char *str;

    if (index == STRID_SERIAL) {
      pico_get_unique_board_id_string(serial, sizeof(serial));
      str = serial;
    } else {
      if (index >= TU_ARRAY_SIZE(string_desc_arr)) return NULL;
      str = string_desc_arr[index];
    }

    chr_count = strlen(str);
    size_t const max_count = TU_ARRAY_SIZE(_desc_str) - 1;
    if (chr_count > max_count) chr_count = max_count;

    for (size_t i = 0; i < chr_count; i++) {
      _desc_str[1 + i] = str[i];
    }
  }

  _desc_str[0] = (uint16_t) ((TUSB_DESC_STRING << 8) | (2 * chr_count + 2));
  return _desc_str;
}
