# PicoVerse 2040 USB network adapter - by JZZY & CLAUDE 2026 (CC BY-NC-SA 4.0)
#   cmake -S firmware2040 -B build2040 -G Ninja -DPICO_SDK_PATH=... -DLIB_PICO_USB_PATH=...
#         -DBIOS_ROM=bin/ESP8266P-NCM.ROM
cmake_minimum_required(VERSION 3.13)
set(PICO_BOARD pico CACHE STRING "Board type")
set(LIB_PICO_USB_PATH "" CACHE PATH "lib_pico_usb checkout")
set(BIOS_ROM "${CMAKE_CURRENT_LIST_DIR}/../bin/ESP8266P-NCM.ROM" CACHE FILEPATH "the patched WiFi BIOS")
set(SKIP_TINYUSB 1)
include(pico_sdk_import.cmake)
project(picoverse2040_net C CXX ASM)
pico_sdk_init()

set(NCM ${CMAKE_CURRENT_LIST_DIR}/../firmware/ncm)
add_custom_command(OUTPUT ${CMAKE_BINARY_DIR}/bios_rom.h
    COMMAND python3 ${CMAKE_CURRENT_LIST_DIR}/bin2h.py ${BIOS_ROM} esp8266p_ncm_rom ${CMAKE_BINARY_DIR}/bios_rom.h
    DEPENDS ${BIOS_ROM} ${CMAKE_CURRENT_LIST_DIR}/bin2h.py)

add_executable(picoverse2040_net main.c ncm_esp_rp2040.c ${NCM}/ncm_esp.c ${CMAKE_BINARY_DIR}/bios_rom.h)
pico_generate_pio_header(picoverse2040_net ${CMAKE_CURRENT_LIST_DIR}/msx_bus.pio)
pico_set_program_name(picoverse2040_net "PicoVerse 2040 USB network")
pico_set_program_version(picoverse2040_net "1.0")
pico_enable_stdio_uart(picoverse2040_net 0)
pico_enable_stdio_usb(picoverse2040_net 0)

add_subdirectory(${LIB_PICO_USB_PATH}/lib_pico_usb lib_pico_usb)
target_include_directories(picoverse2040_net BEFORE PRIVATE ${NCM} ${CMAKE_BINARY_DIR})
target_link_libraries(picoverse2040_net pico_stdlib pico_multicore hardware_pio
    pico_usb_ncm_lwip pico_lwip_mbedtls pico_mbedtls)
target_compile_definitions(picoverse2040_net PRIVATE
    PICO_USB_NCM_LWIPOPTS_EXTRA="ncm_lwipopts.h"
    PICO_USB_MAX_CLASS_INSTANCES=1
    PICO_USB_NCM_NTB_IN_SIZE=4096
    PICO_USB_NCM_NTB_OUT_SIZE=4096
    PICO_USB_NCM_TX_QUEUE_SIZE=4096)
target_link_options(picoverse2040_net PRIVATE "-Wl,--print-memory-usage")
pico_add_extra_outputs(picoverse2040_net)
