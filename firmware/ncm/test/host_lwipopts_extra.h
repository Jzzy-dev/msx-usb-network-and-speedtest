// PicoVerse USB network adapter - by JZZY & CLAUDE 2026
// This work is licensed under a "Creative Commons Attribution-NonCommercial-ShareAlike 4.0
// International License". https://creativecommons.org/licenses/by-nc-sa/4.0/
// Uses lib_pico_usb by Serialcomms (BSD-3-Clause), lwIP (BSD) and mbedTLS (Apache-2.0); the
// request protocol is Oduvaldo Pavan Junior's ESP8266 UNAPI firmware's. See THIRD_PARTY_NOTICES.md.
//
// host test: the cartridge's options, then what the test's servers need
#include "ncm_lwipopts.h"
#undef MEM_SIZE
#define MEM_SIZE                    (256 * 1024 - 1024)   // the servers share the heap here
#define LWIP_NETIF_LOOPBACK         1
#define DNS_LOCAL_HOSTLIST          1
#define DNS_LOCAL_HOSTLIST_IS_DYNAMIC 1
#define ALTCP_MBEDTLS_USE_SESSION_CACHE 1
