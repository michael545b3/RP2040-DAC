cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion 15_2_Rel1)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================

# RevA PCB uses the same 2 MB flash (W25Q16) and 12 MHz crystal as the Pico,
# so the "pico" board config fits both; board pins come from src/board_pins.h.
set(PICO_BOARD pico CACHE STRING "Board type")

include(pico_sdk_import.cmake)

project(rp2040_dac C CXX ASM)

pico_sdk_init()

# One firmware image; extra compile definitions select board / test mode
function(add_dac_firmware name)
    add_executable(${name}
        src/main.c
        src/usb_descriptors.c
        src/quirk_os_guessing.c
        src/i2s_out.c
    )
    pico_generate_pio_header(${name} ${CMAKE_CURRENT_LIST_DIR}/src/i2s.pio)
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src)
    if (ARGN)
        target_compile_definitions(${name} PRIVATE ${ARGN})
    endif()
    target_link_libraries(${name} PRIVATE
        pico_stdlib
        pico_unique_id
        pico_bootrom
        hardware_pio
        hardware_dma
        hardware_pwm
        hardware_clocks
        tinyusb_device
    )
    pico_set_program_name(${name} "RP2040 DAC")
    pico_set_program_version(${name} "0.1")
    # No UART/USB stdio - TinyUSB is used directly for the audio device
    pico_enable_stdio_uart(${name} 0)
    pico_enable_stdio_usb(${name} 0)
    pico_add_extra_outputs(${name})
endfunction()

# Raspberry Pi Pico + PCM5102 module (breadboard)
add_dac_firmware(rp2040_dac)

# Hardware test: endless 1 kHz test tone on I2S (Pico)
add_dac_firmware(rp2040_dac_testton DAC_TEST_TONE=1)

# Own PCB RP2040_DAC_RevA (LEDs GPIO2/3, XSMT GPIO18)
add_dac_firmware(rp2040_dac_reva DAC_BOARD_REVA=1)

# Hardware test tone for the RevA PCB
add_dac_firmware(rp2040_dac_reva_testton DAC_BOARD_REVA=1 DAC_TEST_TONE=1)
