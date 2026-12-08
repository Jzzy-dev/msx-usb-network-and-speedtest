// PicoVerse 2040 USB network adapter - by JZZY & CLAUDE 2026
// This work is licensed under a "Creative Commons Attribution-NonCommercial-ShareAlike 4.0
// International License". https://creativecommons.org/licenses/by-nc-sa/4.0/
// Uses lib_pico_usb by Serialcomms (BSD-3-Clause), lwIP (BSD) and mbedTLS (Apache-2.0); the bus
// programs (msx_bus.pio) and the pin layout are the PicoVerse 2040's, by Cristiano Goncalves
// (CC BY-NC-SA 4.0). See THIRD_PARTY_NOTICES.md.
//
// A network-only cartridge for the PicoVerse 2040: the WiFi BIOS (ESP8266P-NCM.ROM, the TCP/IP
// UNAPI by Oduvaldo Pavan Junior with the receive window patch) at 4000h-7FFFh, and the
// RP2040 answering its requests over the USB cable (CDC-NCM, ../firmware/ncm). The 2040's USB
// port is its only one, so there is no USB disk here: Nextor and the programs come from
// another cartridge or drive. No ESP-01 either: without the cable there is no network.
//
// Core 0 serves the bus: the BIOS from RAM, the ports at 7F05h-7F07h and the read window at
// 7000h-77FFh. Core 1 runs USB, lwIP, mbedTLS and the request protocol (ncm_esp.c).
#include <string.h>
#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/clocks.h"
#include "hardware/pio.h"
#include "hardware/sync.h"
#include "msx_bus.pio.h"
#include "ncm_esp.h"
#include "bios_rom.h"           // esp8266p_ncm_rom[16384]

// ---- pins (the PicoVerse 2040's, as in its loadrom.h)
#define PIN_A0      0
#define PIN_A15     15
#define PIN_D0      16
#define PIN_D7      23
#define PIN_RD      24
#define PIN_WR      25
#define PIN_IORQ    26
#define PIN_SLTSL   27
#define PIN_WAIT    28
#define PIN_BUSSDIR 29

// ---- the WiFi BIOS's memory-mapped ports
#define WIFI_F2     0x7F05u
#define WIFI_CMD    0x7F06u     // write: command (20 = clear the receive FIFO); read: data
#define WIFI_DATA   0x7F07u     // write: data; read: status
#define ST_RX_READY 0x01u
#define ST_RX_FULL  0x04u
#define ST_QUICK_RX 0x08u
#define ST_UNDERRUN 0x10u
#define ST_WINDOW   0x20u       // the read window at 7000h-77FFh (the patched BIOS)
#define ST_FREE     0x80u
#define QUICK_WAIT_US 25000u

static uint8_t bios[16384];     // the BIOS, from RAM: no flash waits on core 0
static uint8_t f2_state = 0xFF;
static bool underrun;

static PIO pio = pio0;
static const uint sm_read = 0, sm_write = 1;

// in the firmware, for whoever looks
const char picoverse2040_credit[] __attribute__((used)) =
    "PicoVerse 2040 USB network adapter solution by JZZY & CLAUDE 2026 (CC BY-NC-SA 4.0); "
    "USB: lib_pico_usb by Serialcomms (BSD-3-Clause); lwIP (BSD); mbedTLS (Apache-2.0); "
    "bus: PicoVerse by Cristiano Goncalves; BIOS: Oduvaldo Pavan Junior";

static void setup_gpio(void)
{
    for (uint pin = PIN_A0; pin <= PIN_A15; ++pin) { gpio_init(pin); gpio_set_dir(pin, GPIO_IN); }
    for (uint pin = PIN_D0; pin <= PIN_D7; ++pin) gpio_init(pin);
    gpio_init(PIN_RD);      gpio_set_dir(PIN_RD, GPIO_IN);
    gpio_init(PIN_WR);      gpio_set_dir(PIN_WR, GPIO_IN);
    gpio_init(PIN_IORQ);    gpio_set_dir(PIN_IORQ, GPIO_IN);
    gpio_init(PIN_SLTSL);   gpio_set_dir(PIN_SLTSL, GPIO_IN);
    gpio_init(PIN_BUSSDIR); gpio_set_dir(PIN_BUSSDIR, GPIO_IN);
}

// as LoadROM 2040's msx_pio_bus_init
static void bus_init(void)
{
    uint off_read = pio_add_program(pio, &msx_read_responder_program);
    uint off_write = pio_add_program(pio, &msx_write_captor_program);

    pio_sm_config cr = msx_read_responder_program_get_default_config(off_read);
    sm_config_set_in_pins(&cr, PIN_A0);
    sm_config_set_in_shift(&cr, false, false, 16);
    sm_config_set_out_pins(&cr, PIN_D0, 8);
    sm_config_set_out_shift(&cr, true, false, 32);
    sm_config_set_set_pins(&cr, PIN_WAIT, 1);
    sm_config_set_jmp_pin(&cr, PIN_RD);
    sm_config_set_clkdiv(&cr, 1.0f);
    pio_sm_init(pio, sm_read, off_read, &cr);

    pio_sm_config cw = msx_write_captor_program_get_default_config(off_write);
    sm_config_set_in_pins(&cw, PIN_A0);
    sm_config_set_in_shift(&cw, false, false, 32);
    sm_config_set_fifo_join(&cw, PIO_FIFO_JOIN_RX);
    sm_config_set_jmp_pin(&cw, PIN_WR);
    sm_config_set_clkdiv(&cw, 1.0f);
    pio_sm_init(pio, sm_write, off_write, &cw);

    pio_sm_set_pins_with_mask(pio, sm_read, 0u, 1u << PIN_WAIT);
    pio_gpio_init(pio, PIN_WAIT);
    pio_sm_set_consecutive_pindirs(pio, sm_read, PIN_WAIT, 1, false);
    for (uint pin = PIN_D0; pin <= PIN_D7; ++pin) pio_gpio_init(pio, pin);
    pio_sm_set_consecutive_pindirs(pio, sm_read, PIN_D0, 8, false);
    pio_sm_set_consecutive_pindirs(pio, sm_write, PIN_D0, 8, false);

    pio_sm_set_enabled(pio, sm_read, true);
    pio_sm_set_enabled(pio, sm_write, true);
}

static inline void __not_in_flash_func(on_write)(uint16_t addr, uint8_t data)
{
    if (addr == WIFI_F2) f2_state = data;
    else if (addr == WIFI_CMD) { if (data == 20u) { ncm_esp_clear(); underrun = false; } }
    else if (addr == WIFI_DATA) ncm_esp_put(data);
}

static inline void __not_in_flash_func(drain_writes)(void)
{
    while (!pio_sm_is_rx_fifo_empty(pio, sm_write))
    {
        uint32_t s = pio_sm_get(pio, sm_write);
        on_write((uint16_t)(s & 0xFFFFu), (uint8_t)(s >> 16));
    }
}

static inline uint8_t __not_in_flash_func(data_read)(void)
{
    uint8_t b;
    if (ncm_esp_get(&b)) return b;
    uint32_t until = time_us_32() + QUICK_WAIT_US;
    while ((int32_t)(time_us_32() - until) < 0)
        if (ncm_esp_get(&b)) return b;
    underrun = true;
    return 0xFF;
}

static inline uint8_t __not_in_flash_func(status_read)(void)
{
    uint8_t st = ST_QUICK_RX | ST_FREE | ST_WINDOW;
    if (ncm_esp_rx_ready()) st |= ST_RX_READY;
    if (ncm_esp_rx_full()) st |= ST_RX_FULL;
    if (underrun) { st |= ST_UNDERRUN; underrun = false; }
    return st;
}

static void core1_main(void)
{
    while (true) ncm_esp_poll();
}

int __no_inline_not_in_flash_func(main)(void)
{
    set_sys_clock_khz(230000, true);    // as LoadROM 2040
    memcpy(bios, esp8266p_ncm_rom, sizeof bios);
    setup_gpio();
    bus_init();
    multicore_launch_core1(core1_main);

    const uint32_t read_empty = 1u << (PIO_FSTAT_RXEMPTY_LSB + sm_read);
    const uint32_t write_empty = 1u << (PIO_FSTAT_RXEMPTY_LSB + sm_write);
    while (true)
    {
        uint32_t fstat = pio->fstat;
        if (!(fstat & write_empty)) drain_writes();
        if (fstat & read_empty) continue;
        drain_writes();                 // a write just before this read comes first
        uint16_t addr = (uint16_t)pio_sm_get(pio, sm_read);
        bool in = addr >= 0x4000u && addr < 0x8000u;
        uint8_t data = 0xFF;
        if (in)
        {
            if (addr == WIFI_CMD) data = data_read();
            else if (addr == WIFI_DATA) data = status_read();
            else if (addr == WIFI_F2) data = f2_state;
            else if (addr >= 0x7000u && addr < 0x7800u) data = data_read();
            else data = bios[addr - 0x4000u];
        }
        pio_sm_put_blocking(pio, sm_read, (uint16_t)data | (in ? 0xFF00u : 0u));
    }
}
