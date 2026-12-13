# RP2040 USB DAC (PCM5102A)

![RP2040 DAC RevA – assembled PCB with USB-C input and RCA outputs](04_Docs/Picture%20DAC.jpg)

DIY hi-fi USB audio DAC based on an RP2040 microcontroller and a PCM5102A DAC chip from
Texas Instruments (originally Burr-Brown).

This started as a fun weekend project: the hardware is a fully custom PCB, and the firmware
and tools were written entirely by Claude Code (model Opus 5.5) – so it's vibe coded.

```
PC/ Phone USB-C (UAC2)──► RP2040 ──I2S──► PCM5102A ──► Amplifier
```

## Features

- 16 / 24 / 32-bit stereo at 44.1 / 48 / 88.2 / 96 kHz (the host selects the format)
- 32-bit internal processing; full 32-bit slots are sent to the PCM5102A (BCK = 64 fs)
- Bit-perfect at 0 dB; volume uses 64-bit math with no loss of resolution
- Asynchronous mode with feedback endpoint (no clicks from clock drift)
- Volume and mute controllable from the operating system
- Pop-free start: the DAC stays soft-muted (XSMT) until the audio stream is stable
- Stereo level meter on two LEDs
- Diagnostics and remote reboot into the bootloader via HID – no button needed for flashing
- Driverless (USB Audio Class 2.0) on Windows 10/11, macOS, Linux and Android (USB OTG)

## Status

| Test                                                         | Result    |
|--------------------------------------------------------------|-----------|
| Hardware tests                                               | ✅ passed |
| Firmware self-tests (performed by Claude Code)               | ✅ passed |
| Noise test                                                   | ✅ passed |
| Music playback from PC (Windows 11 Pro, build 26300)         | ✅ passed |
| Music playback from Android (Android 15, Ulefone Armor 27T Pro) | ✅ passed |

## Project structure

| Folder        | Content                                                               |
|---------------|-----------------------------------------------------------------------|
| `01_Hardware` | KiCad project of the PCB (RP2040_DAC_RevA), schematic PDF, BOM, Gerbers |
| `02_Firmware` | RP2040 firmware (C, Pico SDK, TinyUSB) + `build.ps1`                  |
| `03_Software` | PC tools: `flash.ps1`, `bootsel.ps1`, `dac_debug.py`                  |
| `04_Docs`     | Specifications and reference schematics                               |

## Hardware

Custom PCB **RP2040_DAC_RevA** (KiCad project, schematic and BOM in `01_Hardware`).

- USB-C input (USB 2.0 full speed), powered from USB
- Stereo line output on two RCA jacks (PCM5102A: 2.1 Vrms full scale)
- Separate 3.3 V LDOs (NCP163) for the digital and analog supplies
- ESD protection on USB (USBLC6-2SC6) and on the outputs (TVS diodes)
- RP2040 with 2 MB QSPI flash (W25Q16) and 12 MHz crystal, BOOTSEL button

| Signal           | GPIO | Note                                 |
|------------------|------|--------------------------------------|
| I2S BCK          | 26   |                                      |
| I2S LRCK         | 27   | must always be BCK + 1 (PIO program) |
| I2S DIN          | 28   |                                      |
| XSMT (soft mute) | 18   | low = muted, high = playing          |
| LED D3 (left)    | 2    |                                      |
| LED D2 (right)   | 3    |                                      |

Pins are defined in `02_Firmware/src/i2s_out.h` and `02_Firmware/src/board_pins.h`.

## Building

> **Note:** The build and flash scripts (`build.ps1`, `flash.ps1`, `bootsel.ps1`) are
> PowerShell scripts and currently run on **Windows only**. The DAC itself works driverless
> on all operating systems. On Linux/macOS the firmware can be built with the standard
> Pico SDK workflow (`cmake` + `ninja` in `02_Firmware`) and flashed by copying the UF2 file.

Requires the Pico SDK toolchain in `%USERPROFILE%\.pico-sdk` (as installed by the
Raspberry Pi Pico VS Code extension).

```
powershell -ExecutionPolicy Bypass -File 02_Firmware\build.ps1          # add -Clean for a full rebuild
```

Output in `02_Firmware\build\`:

| File                          | Purpose                        |
|-------------------------------|--------------------------------|
| `rp2040_dac_reva.uf2`         | DAC firmware                   |
| `rp2040_dac_reva_testton.uf2` | Hardware test: endless 1 kHz test tone |

## Flashing

```
powershell -ExecutionPolicy Bypass -File 03_Software\flash.ps1 -Target rp2040_dac_reva
```

If the DAC firmware is already running,
`flash.ps1` switches the board into BOOTSEL mode via HID and copies the UF2 file onto it –
no button needed. With several DACs plugged in, it picks an arbitrary one.

Manually (first flash or empty board):

1. Hold the BOOTSEL button, plug in USB, release
2. The drive `RPI-RP2` appears
3. Copy the `.uf2` file from `02_Firmware\build` onto it – the board reboots automatically

## Diagnostics

Requires Python and `pip install hidapi`:

```
python 03_Software\dac_debug.py           # live status: rate, bit depth, buffer, dropouts
python 03_Software\dac_debug.py once      # print a single status report
python 03_Software\dac_debug.py bootsel   # reboot into BOOTSEL (RPI-RP2 drive)
```

## LEDs

Seen from above: D3 on the left, D2 on the right.

| State                                   | D3 (left)          | D2 (right)          |
|-----------------------------------------|--------------------|---------------------|
| Not connected / not set up by the host  | blinking           | blinking            |
| Connected, no music                     | steady on          | steady on           |
| Music playing                           | left channel level | right channel level |

The level meter can be tuned via the `METER_…` constants in `02_Firmware/src/main.c`.
The full LED specification is in `04_Docs/LED Function.md`.

## Firmware files (`02_Firmware/src`)

- `main.c` – USB audio logic, volume, buffering, LEDs
- `i2s_out.c`, `i2s.pio` – I2S output via PIO + DMA
- `usb_descriptors.c` – USB device descriptors (device name "RP2040 USB DAC")
- `board_pins.h` – pin assignment (LEDs, XSMT)

The device uses TinyUSB's test vendor ID `0xCAFE` (PID `0x4DAE`) – fine for personal
use, but not an officially assigned ID.

Parts of the USB audio code are based on the TinyUSB `uac2_speaker_fb` example
(MIT License, © HiFiPhile and contributors); see the headers of the respective files.

## License

This project – hardware design files, firmware, PC tools and documentation – is released
under the [MIT License](LICENSE).
Third-party code (TinyUSB example code, Pico SDK `pico_sdk_import.cmake`) keeps its
original license as stated in the respective file headers.
