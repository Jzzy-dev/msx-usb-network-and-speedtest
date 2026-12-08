// PicoVerse 2040 USB network adapter - by JZZY & CLAUDE 2026
// This work is licensed under a "Creative Commons Attribution-NonCommercial-ShareAlike 4.0
// International License". https://creativecommons.org/licenses/by-nc-sa/4.0/
// Uses lib_pico_usb by Serialcomms (BSD-3-Clause). See THIRD_PARTY_NOTICES.md.
//
// ncm_esp.c's platform on the PicoVerse 2040: lib_pico_usb's CDC-NCM device and lwIP, started
// and polled from core 1. lwIP's (and mbedTLS's) heap is a plain 128 KB array here (no ROM
// cache to share with). There is no ESP-01: without the USB network the requests are dropped
// and the BIOS times out, as with an ESP-01 that is not there.
#include <string.h>
#include "pico/stdlib.h"
#include "pico_usb/usb_device.h"
#include "pico_usb/usb_ncm.h"
#include "pico_usb/usb_ncm_lwip.h"
#include "lwip/opt.h"
#include "mbedtls/platform_time.h"
#include "ncm_esp.h"

static uint8_t heap[MEM_SIZE + 1024] __attribute__((aligned(8)));
uint8_t *ncm_heap_ptr = heap;
static usb_ncm_t net;

void ncm_net_start(void)
{
    static const usb_device_config_t device = {
        .vendor_id = 0x2E8A,
        .product_id = 0x0012,
        .device_version = 0x0100,
        .manufacturer = "PicoVerse",
        .product = "PicoVerse 2040 USB network",
        .max_power_ma = 100,
    };
    static const usb_ncm_config_t ncm_config = { .name = "PicoVerse 2040 USB network (NCM)" };
    static const usb_ncm_lwip_config_t lwip_config = { .hostname = "picoverse2040" };
    usb_ncm_init(&net, &ncm_config);
    usb_ncm_lwip_init(&net, &lwip_config);
    usb_device_init(&device);           // on core 1: its interrupt is core 1's
}

void ncm_net_poll(void) { usb_ncm_lwip_poll(); }

bool ncm_net_link_up(void)
{
    return usb_ncm_lwip_link_up() && usb_device_is_configured() && !usb_device_is_suspended();
}

uint32_t ncm_net_now_ms(void) { return to_ms_since_boot(get_absolute_time()); }

// no ESP-01 on the 2040
void ncm_uart_start(void) {}
void ncm_uart_put(uint8_t b) { (void)b; }
void ncm_uart_drain(void) {}

mbedtls_ms_time_t mbedtls_ms_time(void) { return (mbedtls_ms_time_t)to_ms_since_boot(get_absolute_time()); }
