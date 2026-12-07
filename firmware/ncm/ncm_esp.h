// PicoVerse USB network adapter - by JZZY & CLAUDE 2026
// This work is licensed under a "Creative Commons Attribution-NonCommercial-ShareAlike 4.0
// International License". https://creativecommons.org/licenses/by-nc-sa/4.0/
// Uses lib_pico_usb by Serialcomms (BSD-3-Clause), lwIP (BSD) and mbedTLS (Apache-2.0); the
// request protocol is Oduvaldo Pavan Junior's ESP8266 UNAPI firmware's. See THIRD_PARTY_NOTICES.md.
//
// ncm_esp.h - the cartridge's ESP-01, answered by the RP2350 itself over the USB cable.
//
// The PicoVerse's WiFi BIOS (ESP8266P.ROM, Oduvaldo Pavan's TCP/IP UNAPI driver) talks to an
// ESP-01 that runs the UNAPI ESP8266 firmware: memory-mapped ports at 7F06h/7F07h, a byte
// stream each way. In this build there is no ESP-01: the bytes go to ncm_esp.c on core 1,
// which answers the same requests with lwIP (and mbedTLS for TLS) over a USB network adapter
// (CDC-NCM, lib_pico_usb). The PC shares its internet connection with that adapter; no
// program runs on the PC.
//
// When the USB network is not there (no cable, the PC asleep, no lease within 15 s), the
// bytes go to the ESP-01 as before (when the cartridge has one): ncm_esp.c switches between
// the two between requests, by itself.
//
// Core 0 (the MSX bus loop) only moves bytes: ncm_esp_put() for what the MSX writes,
// ncm_esp_get() / ncm_esp_rx_ready() for what it reads, ncm_esp_clear() for the "clear
// UART" command (20). Everything else runs on core 1 from ncm_esp_poll().
#ifndef NCM_ESP_H
#define NCM_ESP_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---- core 0 (must not block, kept in RAM)
void ncm_esp_put(uint8_t b);            // a byte the MSX sent
bool ncm_esp_get(uint8_t *b);           // a byte for the MSX, if there is one
bool ncm_esp_rx_ready(void);            // something for the MSX to read
bool ncm_esp_rx_full(void);
void ncm_esp_clear(void);               // the MSX cleared its receive FIFO

// ---- core 1
void ncm_esp_poll(void);                // starts the network on its first call

// ---- status, for a debug line
typedef struct {
    bool link_up;                       // the PC enabled the adapter
    bool via_wifi;                      // the requests go to the ESP-01 now
    bool have_ip;                       // a DHCP lease
    uint8_t ip[4];
    uint32_t commands;                  // requests answered
    uint32_t tls_opens, tls_fails, tls_resumed;
    uint32_t heap_free;
} ncm_esp_status_t;
void ncm_esp_get_status(ncm_esp_status_t *s);

// ---- platform (ncm_esp_pico.c on the cartridge, test/host_net.c on a PC)
void ncm_net_start(void);               // USB device, lwIP and the DHCP client
void ncm_net_poll(void);                // frames in, lwIP timers
bool ncm_net_link_up(void);
uint32_t ncm_net_now_ms(void);
extern uint8_t *ncm_heap_ptr;           // lwIP's heap (also mbedTLS's), MEM_SIZE bytes
// the ESP-01's UART, for when there is no USB network
void ncm_uart_start(void);              // (its receive interrupt calls ncm_esp_uart_rx)
void ncm_uart_put(uint8_t b);
void ncm_uart_drain(void);              // drop what it received and did not pass on yet
void ncm_esp_uart_rx(uint8_t b);        // a byte from the ESP-01
extern uint32_t ncm_usb_grace_ms;       // a link without a lease is waited for this long

#ifdef __cplusplus
}
#endif

#endif
