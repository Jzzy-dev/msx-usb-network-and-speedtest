// PicoVerse USB network adapter - by JZZY & CLAUDE 2026
// This work is licensed under a "Creative Commons Attribution-NonCommercial-ShareAlike 4.0
// International License". https://creativecommons.org/licenses/by-nc-sa/4.0/
// Uses lib_pico_usb by Serialcomms (BSD-3-Clause), lwIP (BSD) and mbedTLS (Apache-2.0); the
// request protocol is Oduvaldo Pavan Junior's ESP8266 UNAPI firmware's. See THIRD_PARTY_NOTICES.md.
//
// ncm_esp_pico.c - the cartridge side of ncm_esp.c: lib_pico_usb's CDC-NCM device with lwIP
// on top, started and polled from core 1 (so the USB interrupt runs there too, never on
// core 0's bus loop).
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/uart.h"
#include "hardware/irq.h"
#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "pico_usb/usb_device.h"
#include "pico_usb/usb_ncm.h"
#include "pico_usb/usb_ncm_lwip.h"
#include "audio/emu2413.h"
#include "ncm_esp.h"

uint8_t *ncm_heap_ptr;
static usb_ncm_t net;

void ncm_net_start(void)
{
    size_t size;
    ncm_heap_ptr = emu2413_spare_ram(&size);    // 128 KB (MEM_SIZE in ncm_lwipopts.h)
    memset(ncm_heap_ptr, 0, size);

    static const usb_device_config_t device = {
        .vendor_id = 0x2E8A,
        .product_id = 0x0012,
        .device_version = 0x0100,
        .manufacturer = "PicoVerse",
        .product = "PicoVerse USB network",
        .max_power_ma = 100,
    };
    static const usb_ncm_config_t ncm_config = {
        .name = "PicoVerse USB network (NCM)",
    };
    static const usb_ncm_lwip_config_t lwip_config = {
        .hostname = "picoverse",
    };
    usb_ncm_init(&net, &ncm_config);
    usb_ncm_lwip_init(&net, &lwip_config);
    usb_device_init(&device);           // on core 1: its interrupt is core 1's
}

void ncm_net_poll(void) { usb_ncm_lwip_poll(); }

// the PC enabled the adapter, and the bus is not suspended (the cable out, the PC asleep)
bool ncm_net_link_up(void)
{
    return usb_ncm_lwip_link_up() && usb_device_is_configured() && !usb_device_is_suspended();
}

// ---- the ESP-01 (as LoadROM's own UART code: UART1 on GPIO38/39, 859372 baud), on core 1
#define ESP_UART uart1
#define ESP_TX 38
#define ESP_RX 39

static void __not_in_flash_func(esp_rx_irq)(void)
{
    while (uart_is_readable(ESP_UART)) ncm_esp_uart_rx((uint8_t)uart_getc(ESP_UART));
}

void ncm_uart_start(void)
{
    uart_init(ESP_UART, 859372);
    gpio_set_function(ESP_TX, GPIO_FUNC_UART_AUX);
    gpio_set_function(ESP_RX, GPIO_FUNC_UART_AUX);
    uart_set_format(ESP_UART, 8, 1, UART_PARITY_NONE);
    uart_set_hw_flow(ESP_UART, false, false);
    uart_set_fifo_enabled(ESP_UART, true);
    while (uart_is_readable(ESP_UART)) (void)uart_getc(ESP_UART);
    irq_set_exclusive_handler(UART1_IRQ, esp_rx_irq);
    irq_set_enabled(UART1_IRQ, true);           // core 1's
    uart_set_irq_enables(ESP_UART, true, false);
}

void ncm_uart_put(uint8_t b) { uart_putc_raw(ESP_UART, (char)b); }

void ncm_uart_drain(void)
{
    uint32_t s = save_and_disable_interrupts();
    while (uart_is_readable(ESP_UART)) (void)uart_getc(ESP_UART);
    restore_interrupts(s);
}

uint32_t ncm_net_now_ms(void) { return to_ms_since_boot(get_absolute_time()); }

// core 1's idle hook in sunrise_sd.c
void sunrise_core1_idle(void) { ncm_esp_poll(); }

// mbedTLS's clock (MBEDTLS_PLATFORM_MS_TIME_ALT)
#include "mbedtls/platform_time.h"
mbedtls_ms_time_t mbedtls_ms_time(void) { return (mbedtls_ms_time_t)to_ms_since_boot(get_absolute_time()); }
