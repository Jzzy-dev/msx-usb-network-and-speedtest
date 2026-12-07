// PicoVerse USB network adapter - by JZZY & CLAUDE 2026
// This work is licensed under a "Creative Commons Attribution-NonCommercial-ShareAlike 4.0
// International License". https://creativecommons.org/licenses/by-nc-sa/4.0/
// Uses lib_pico_usb by Serialcomms (BSD-3-Clause), lwIP (BSD) and mbedTLS (Apache-2.0); the
// request protocol is Oduvaldo Pavan Junior's ESP8266 UNAPI firmware's. See THIRD_PARTY_NOTICES.md.
//
// host_net.c - ncm_esp.c's platform on a PC, for the tests: lwIP with one interface
// (10.0.0.2) that loops its own traffic, and on that same stack an HTTP server (port 80)
// and an HTTPS server (443, self-signed) that serve files from a folder. "feeds.test"
// resolves to 10.0.0.2 through lwIP's local host list.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/timeouts.h"
#include "lwip/altcp.h"
#include "lwip/altcp_tcp.h"
#include "lwip/altcp_tls.h"
#include "lwip/dns.h"
#include "lwip/etharp.h"
#include "netif/ethernet.h"
#include "mbedtls/platform_time.h"

#include "ncm_esp.h"
#include "test_cert.h"

uint8_t *ncm_heap_ptr;
static struct netif nif;
const char *host_files = ".";
int host_link = 1;

uint32_t ncm_net_now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000u);
}
u32_t sys_now(void) { return ncm_net_now_ms(); }
mbedtls_ms_time_t mbedtls_ms_time(void) { return ncm_net_now_ms(); }

static err_t nif_out(struct netif *n, struct pbuf *p) { return ERR_OK; }   // nobody else
static err_t nif_init(struct netif *n)
{
    n->name[0] = 't'; n->name[1] = 'e';
    n->mtu = 1500;
    n->hwaddr_len = 6;
    memcpy(n->hwaddr, "\x02\x00\x00\x00\x00\x02", 6);
    n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET;
    n->output = etharp_output;
    n->linkoutput = nif_out;
    return ERR_OK;
}

// ---- the servers
typedef struct {
    struct altcp_pcb *pcb;
    char req[2048];
    int reqlen;
    uint8_t *out;
    size_t outlen, sent;
    bool done;
} srv_t;

static void srv_free(srv_t *s)
{
    free(s->out);
    free(s);
}

static void srv_push(srv_t *s)
{
    while (s->sent < s->outlen)
    {
        u16_t room = altcp_sndbuf(s->pcb);
        size_t n = s->outlen - s->sent;
        if (n > room) n = room;
        if (n > 1400) n = 1400;
        if (!n) break;
        if (altcp_write(s->pcb, s->out + s->sent, (u16_t)n, TCP_WRITE_FLAG_COPY) != ERR_OK) break;
        s->sent += n;
    }
    altcp_output(s->pcb);
    if (s->sent == s->outlen && !s->done)
    {
        s->done = true;
        altcp_arg(s->pcb, NULL);
        altcp_close(s->pcb);
        srv_free(s);
    }
}

static err_t srv_sent(void *arg, struct altcp_pcb *pcb, u16_t len) { if (arg) srv_push(arg); return ERR_OK; }

static void srv_err(void *arg, err_t err) { if (arg) srv_free(arg); }

static err_t srv_recv(void *arg, struct altcp_pcb *pcb, struct pbuf *p, err_t err)
{
    srv_t *s = arg;
    if (!p) { if (s) { altcp_arg(pcb, NULL); altcp_close(pcb); srv_free(s); } return ERR_OK; }
    if (!s || s->out) { altcp_recved(pcb, p->tot_len); pbuf_free(p); return ERR_OK; }
    int n = p->tot_len;
    if (s->reqlen + n > (int)sizeof s->req - 1) n = (int)sizeof s->req - 1 - s->reqlen;
    pbuf_copy_partial(p, s->req + s->reqlen, (u16_t)n, 0);
    s->reqlen += n;
    s->req[s->reqlen] = 0;
    altcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    if (!strstr(s->req, "\r\n\r\n")) return ERR_OK;
    char path[512] = "";
    sscanf(s->req, "GET %511s", path);
    char fn[1024];
    snprintf(fn, sizeof fn, "%s/%s", host_files, path[0] == '/' ? path + 1 : path);
    FILE *f = fopen(fn, "rb");
    uint8_t *body = NULL;
    long bl = 0;
    if (f) { fseek(f, 0, SEEK_END); bl = ftell(f); fseek(f, 0, SEEK_SET); body = malloc(bl ? bl : 1); if (fread(body, 1, bl, f) != (size_t)bl) bl = 0; fclose(f); }
    char hdr[256];
    int hl = f ? snprintf(hdr, sizeof hdr, "HTTP/1.0 200 OK\r\nContent-Length: %ld\r\nConnection: close\r\n\r\n", bl)
               : snprintf(hdr, sizeof hdr, "HTTP/1.0 404 Not Found\r\nContent-Length: 0\r\n\r\n");
    s->out = malloc(hl + bl + 1);
    memcpy(s->out, hdr, hl);
    if (bl) memcpy(s->out + hl, body, bl);
    free(body);
    s->outlen = hl + bl;
    srv_push(s);
    return ERR_OK;
}

static err_t srv_accept(void *arg, struct altcp_pcb *pcb, err_t err)
{
    if (err != ERR_OK || !pcb) return ERR_VAL;
    srv_t *s = calloc(1, sizeof *s);
    s->pcb = pcb;
    altcp_arg(pcb, s);
    altcp_recv(pcb, srv_recv);
    altcp_sent(pcb, srv_sent);
    altcp_err(pcb, srv_err);
    return ERR_OK;
}

static void listen_on(struct altcp_pcb *pcb, u16_t port)
{
    altcp_bind(pcb, IP_ADDR_ANY, port);
    pcb = altcp_listen(pcb);
    altcp_accept(pcb, srv_accept);
}

void ncm_net_start(void)
{
    ncm_heap_ptr = calloc(1, 256 * 1024);
    lwip_init();
    ip4_addr_t a, m, g;
    IP4_ADDR(&a, 10, 0, 0, 2); IP4_ADDR(&m, 255, 255, 255, 0); IP4_ADDR(&g, 10, 0, 0, 1);
    netif_add(&nif, &a, &m, &g, NULL, nif_init, ethernet_input);
    netif_set_default(&nif);
    netif_set_up(&nif);
    netif_set_link_up(&nif);
    dns_local_addhost("feeds.test", (ip_addr_t *)&a);

    listen_on(altcp_tcp_new_ip_type(IPADDR_TYPE_V4), 80);
    struct altcp_tls_config *sc = altcp_tls_create_config_server_privkey_cert(
        (const u8_t *)test_key, sizeof test_key, NULL, 0, (const u8_t *)test_cert, sizeof test_cert);
    if (!sc) { printf("TLS server config failed\n"); exit(1); }
    listen_on(altcp_tls_new(sc, IPADDR_TYPE_V4), 443);
}

void ncm_net_poll(void)
{
    sys_check_timeouts();
    netif_poll(&nif);
}

bool ncm_net_link_up(void) { return host_link; }

// ---- a stand-in ESP-01 behind the UART: answers ?, W, NET_STATE (with 77h, so the test
// knows who answered) and GET_IPINFO (9.9.9.9)
int fake_esp_bytes;
static uint8_t fe_buf[16];
static int fe_n;
void ncm_uart_start(void) {}
void ncm_uart_drain(void) {}
static void fe_out(const char *p, int n) { for (int i = 0; i < n; i++) ncm_esp_uart_rx((uint8_t)p[i]); }
void ncm_uart_put(uint8_t b)
{
    fake_esp_bytes++;
    if (fe_n < (int)sizeof fe_buf) fe_buf[fe_n++] = b;
    if (fe_buf[0] == '?') { fe_out("OK", 2); fe_n = 0; }
    else if (fe_buf[0] == 'W') { fe_out("Ready\r\n", 7); fe_n = 0; }
    else if (fe_buf[0] == 3 && fe_n == 3) { fe_out("\x03\x00\x00\x01\x77", 5); fe_n = 0; }
    else if (fe_buf[0] == 2 && fe_n == 4) { fe_out("\x02\x00\x00\x04\x09\x09\x09\x09", 8); fe_n = 0; }
    else if (fe_buf[0] != 3 && fe_buf[0] != 2) fe_n = 0;
}
void host_set_ip(int on)
{
    ip4_addr_t a;
    IP4_ADDR(&a, 10, 0, 0, on ? 2 : 0);
    if (!on) ip4_addr_set_zero(&a);
    netif_set_ipaddr(&nif, &a);
}
