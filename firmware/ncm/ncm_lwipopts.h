// PicoVerse USB network adapter - by JZZY & CLAUDE 2026
// This work is licensed under a "Creative Commons Attribution-NonCommercial-ShareAlike 4.0
// International License". https://creativecommons.org/licenses/by-nc-sa/4.0/
// Uses lib_pico_usb by Serialcomms (BSD-3-Clause), lwIP (BSD) and mbedTLS (Apache-2.0); the
// request protocol is Oduvaldo Pavan Junior's ESP8266 UNAPI firmware's. See THIRD_PARTY_NOTICES.md.
//
// ncm_lwipopts.h - added to lib_pico_usb's lwipopts.h (PICO_USB_NCM_LWIPOPTS_EXTRA).
//
// All of lwIP's dynamic memory (pbufs, PCBs, segments) and mbedTLS's comes from one heap
// that lives in RAM the firmware does not use in the WiFi modes: the YM2413 emulator's TL
// table (128 KB, emu2413_spare_ram()), only filled when MSX-MUSIC is on.
#ifndef NCM_LWIPOPTS_H
#define NCM_LWIPOPTS_H

#include <stdint.h>
extern uint8_t *ncm_heap_ptr;

#undef MEM_SIZE
#define MEM_SIZE                    (128 * 1024 - 1024)
#define LWIP_RAM_HEAP_POINTER       ncm_heap_ptr
#undef MEMP_MEM_MALLOC
#define MEMP_MEM_MALLOC             1

// a whole TLS record (16 KB) has to fit in the window, with room for the next one starting
#undef TCP_WND
#define TCP_WND                     (16 * TCP_MSS)
#undef TCP_SND_BUF
#define TCP_SND_BUF                 (4 * TCP_MSS)
#undef TCP_SND_QUEUELEN
#define TCP_SND_QUEUELEN            ((4 * TCP_SND_BUF) / TCP_MSS)
#undef MEMP_NUM_TCP_SEG
#define MEMP_NUM_TCP_SEG            64
#undef PBUF_POOL_SIZE
#define PBUF_POOL_SIZE              32
#undef MEMP_NUM_PBUF
#define MEMP_NUM_PBUF               32
#undef MEMP_NUM_TCP_PCB
#define MEMP_NUM_TCP_PCB            8
#undef MEMP_NUM_UDP_PCB
#define MEMP_NUM_UDP_PCB            8

#define LWIP_ALTCP                  1
#define LWIP_ALTCP_TLS              1
#define LWIP_ALTCP_TLS_MBEDTLS      1

#define MEMP_NUM_SYS_TIMEOUT        (LWIP_NUM_SYS_TIMEOUT_INTERNAL + 4)
#define DNS_TABLE_SIZE              4
#define DNS_MAX_NAME_LENGTH         256

#endif
