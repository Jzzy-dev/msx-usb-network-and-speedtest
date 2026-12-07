// PicoVerse USB network adapter - by JZZY & CLAUDE 2026
// This work is licensed under a "Creative Commons Attribution-NonCommercial-ShareAlike 4.0
// International License". https://creativecommons.org/licenses/by-nc-sa/4.0/
// Uses lib_pico_usb by Serialcomms (BSD-3-Clause), lwIP (BSD) and mbedTLS (Apache-2.0); the
// request protocol is Oduvaldo Pavan Junior's ESP8266 UNAPI firmware's. See THIRD_PARTY_NOTICES.md.
//
// ncm_esp.c - the UNAPI ESP8266 firmware's requests, answered with lwIP over USB (see ncm_esp.h).
//
// The protocol is Oduvaldo Pavan Junior's (ESP8266-UNAPI-Firmware, v1.6): one request at a
// time, the MSX waits for the answer.
//   quick request    [cmd]
//   regular request  [cmd] [size MSB] [size LSB] [data]       (no more than 250 ms between bytes)
//   answer           [cmd] [rc] [size MSB] [size LSB] [data]  or, for quick ones, [cmd] [rc]
// TCP/IP UNAPI functions keep their numbers (1-29); the custom ones are letters.
// What differs from the ESP-01:
//   * The network is the USB cable: an Ethernet adapter on the PC (CDC-NCM), whose
//     connection the PC shares (Internet Connection Sharing). DHCP gives the address.
//   * Wi-Fi commands (scan, connect, radio off, timers) answer OK and change nothing; the
//     scan lists one network, "USB cable".
//   * TLS: mbedTLS, certificates are not checked (as with the ESP when the MSX does not ask);
//     one TLS connection at a time, as on the ESP.
//   * Passive TCP (listening) is not there (NOT_IMP); firmware updates and the ESP's HTTP
//     client (200-202) neither.
//   * Settings (auto clock, GMT, Nagle) are kept until the power goes off.
//   * Without the USB network (no cable, no lease) the requests go to the ESP-01 unchanged:
//     the switch is made between requests (see "which way" below).
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/ip_addr.h"
#include "lwip/pbuf.h"
#include "lwip/udp.h"
#include "lwip/dns.h"
#include "lwip/mem.h"
#include "lwip/altcp.h"
#include "lwip/altcp_tcp.h"
#include "lwip/altcp_tls.h"
#include "lwip/tcp.h"
#include "lwip/stats.h"
#include "mbedtls/ssl.h"

#include "ncm_esp.h"

#ifdef NCM_ESP_HOST
#define RAMFUNC(f) f
#define DMB() __sync_synchronize()
#else
#include "pico/platform.h"
#include "hardware/sync.h"
#define RAMFUNC(f) __not_in_flash_func(f)
#define DMB() __dmb()
#endif

// ------------------------------------------------------------------ codes
enum {
    ERR_OK_ = 0, ERR_NOT_IMP, ERR_NO_NETWORK, ERR_NO_DATA, ERR_INV_PARAM, ERR_QUERY_EXISTS,
    ERR_INV_IP, ERR_NO_DNS, ERR_DNS, ERR_NO_FREE_CONN, ERR_CONN_EXISTS, ERR_NO_CONN,
    ERR_CONN_STATE, ERR_BUFFER, ERR_LARGE_DGRAM, ERR_INV_OPER
};
enum {
    F_GET_CAPAB = 1, F_GET_IPINFO = 2, F_NET_STATE = 3, F_DNS_Q = 6, F_UDP_OPEN = 8,
    F_UDP_CLOSE = 9, F_UDP_STATE = 10, F_UDP_SEND = 11, F_UDP_RCV = 12, F_TCP_OPEN = 13,
    F_TCP_CLOSE = 14, F_TCP_ABORT = 15, F_TCP_STATE = 16, F_TCP_SEND = 17, F_TCP_RCV = 18,
    F_CONFIG_AUTOIP = 25, F_CONFIG_IP = 26, F_HTTP_OPEN = 200, F_HTTP_RECEIVE = 201,
    F_HTTP_CLOSE = 202, F_DNS_Q_NEW = 206, F_UDP_STATEX = 210
};
#define C_RESET 'R'
#define C_RETRY 'r'
#define C_SCAN 'S'
#define C_SCAN_R 's'
#define C_CONNECT_AP 'A'
#define C_CLEAR_AP 'a'
#define C_UPDATE_FW 'U'
#define C_UPDATE_CERTS 'u'
#define C_GET_VER 'V'
#define C_START_UPD 'Z'
#define C_START_CERT_UPD 'Y'
#define C_BLOCK_UPD 'z'
#define C_END_UPD 'E'
#define C_NO_DELAY 'N'
#define C_DELAY 'D'
#define C_INITCERTS 'I'
#define C_TIMER_SET 'T'
#define C_WIFI_OFF 'O'
#define C_RS232_OFF 'o'
#define C_QUERY_SETTINGS 'Q'
#define C_QUERY_AUTOCLOCK 'c'
#define C_SET_AUTOCLOCK 'C'
#define C_GET_DATETIME 'G'
#define C_WARMBOOT 'W'
#define C_HOLD 'H'
#define C_RELEASE 'h'
#define C_GETAPSTS 'g'
#define C_QUERY '?'

// in the firmware, for whoever looks
const char ncm_esp_credit[] __attribute__((used)) =
    "PicoVerse USB network adapter solution by JZZY & CLAUDE 2026 (CC BY-NC-SA 4.0); "
    "USB: lib_pico_usb by Serialcomms (BSD-3-Clause); lwIP (BSD); mbedTLS (Apache-2.0)";

#define FW_MAJOR 1
#define FW_MINOR 6
#define MAX_CMD_DATA 2148
#define MAX_RCV 2048
#define NCONN 4
#define UDP_QUEUE 4

// ------------------------------------------------------------------ the two rings
// Core 0 -> core 1: what the MSX sends. 16-bit entries, 0x100 marks "clear UART" in the
// stream, so a clear lands between the bytes it came between.
#define CMD_RING 2304u
static uint16_t cmd_ring[CMD_RING];
static volatile uint32_t cmd_head, cmd_tail;
// Core 1 -> core 0: what the MSX reads.
#define RSP_RING 4096u
static uint8_t rsp_ring[RSP_RING];
static volatile uint32_t rsp_head, rsp_tail;

void RAMFUNC(ncm_esp_put)(uint8_t b)
{
    uint32_t h = cmd_head, n = (h + 1u) % CMD_RING;
    if (n == cmd_tail) return;                  // (cannot happen: one request at a time)
    cmd_ring[h] = b;
    DMB();
    cmd_head = n;
}

void RAMFUNC(ncm_esp_clear)(void)
{
    rsp_tail = rsp_head;                        // what was not read yet is dropped
    uint32_t h = cmd_head, n = (h + 1u) % CMD_RING;
    if (n == cmd_tail) return;
    cmd_ring[h] = 0x100u;
    DMB();
    cmd_head = n;
}

bool RAMFUNC(ncm_esp_rx_ready)(void) { return rsp_head != rsp_tail; }

bool RAMFUNC(ncm_esp_rx_full)(void) { return (rsp_head + 1u) % RSP_RING == rsp_tail; }

bool RAMFUNC(ncm_esp_get)(uint8_t *b)
{
    uint32_t t = rsp_tail;
    if (t == rsp_head) return false;
    DMB();
    *b = rsp_ring[t];
    rsp_tail = (t + 1u) % RSP_RING;
    return true;
}

static uint32_t rsp_free(void) { return (rsp_tail + RSP_RING - rsp_head - 1u) % RSP_RING; }

static void rsp_push(uint8_t b)
{
    uint32_t h = rsp_head;
    rsp_ring[h] = b;
    DMB();
    rsp_head = (h + 1u) % RSP_RING;
}

// ------------------------------------------------------------------ output
// The answer being sent, streamed into the ring as it empties. Answers are made in
// last_buf (kept for C_RETRY), their data straight at resp_data; the few raw ones
// ("OK", "Ready" ...) in raw_buf.
static uint8_t last_buf[4 + MAX_CMD_DATA + 8];
static uint8_t *const resp_data = last_buf + 4;
static uint32_t last_len;
static uint8_t raw_buf[64];
static const uint8_t *out_p;
static uint32_t out_len, out_pos;

static void out_raw(const void *p, uint32_t n)
{
    if (n > sizeof raw_buf) n = sizeof raw_buf;
    memcpy(raw_buf, p, n);
    out_p = raw_buf;
    out_pos = 0;
    out_len = n;
}

static void out_last(void) { out_p = last_buf; out_pos = 0; out_len = last_len; }

static void out_str(const char *s) { out_raw(s, (uint32_t)strlen(s)); }

static uint32_t commands_done;

// data may already be at resp_data
static void send_response(uint8_t cmd, uint8_t rc, uint32_t n, const uint8_t *data)
{
    if (n > MAX_CMD_DATA + 8) n = MAX_CMD_DATA + 8;
    if (n && data != resp_data) memmove(resp_data, data, n);
    last_buf[0] = cmd;
    last_buf[1] = rc;
    last_buf[2] = (uint8_t)(n >> 8);
    last_buf[3] = (uint8_t)n;
    last_len = 4 + n;
    out_last();
    commands_done++;
}

static void send_quick(uint8_t cmd, uint8_t rc)
{
    last_buf[0] = cmd;
    last_buf[1] = rc;
    last_len = 2;
    out_last();
    commands_done++;
}

static void out_flush(void)
{
    while (out_pos < out_len && rsp_free()) rsp_push(out_p[out_pos++]);
    if (out_pos == out_len) out_pos = out_len = 0;
}

// ------------------------------------------------------------------ settings (RAM only)
static uint8_t cfg_nagle = 0, cfg_autoclock = 0;
static int cfg_gmt = 0;
static unsigned cfg_radio_off = 120;

// ------------------------------------------------------------------ network state
static bool net_started;

static bool net_ready(void)
{
    struct netif *n = netif_default;
    return n && ncm_net_link_up() && netif_is_up(n) && netif_is_link_up(n) &&
           !ip4_addr_isany_val(*netif_ip4_addr(n));
}

// ------------------------------------------------------------------ connections
enum { CONN_CLOSED = 0, CONN_UDP = 1, CONN_TCP_ACTIVE = 2, CONN_TCP_TLS = 4 };

typedef struct {
    uint8_t type;
    bool transient;
    // TCP
    struct altcp_pcb *tcp;
    struct pbuf *rx;                    // received, not read yet
    uint32_t rx_len;
    uint32_t unacked;                   // of rx_len: not yet given back to the TCP window
    bool established, remote_closed, failed;
    uint8_t tls_error;                  // 19 when a TLS connection broke
    uint8_t rip[4];
    uint16_t rport, lport;
    // UDP
    struct udp_pcb *udp;
    struct { struct pbuf *p; uint8_t ip[4]; uint16_t port; } dg[UDP_QUEUE];
    uint8_t dg_first, dg_count;
} conn_t;

static conn_t conns[NCONN];
static struct altcp_tls_config *tls_cfg;
static int tls_conn = -1;               // the connection that has TLS, or -1
static uint32_t tls_opens, tls_fails, tls_resumed;

// ---- TLS sessions kept per host, so the next connection to it skips the key exchange and
// the certificates (session ID or ticket): RSS goes back to the same few hosts
#define NSESS 4
static struct { char host[64]; struct altcp_tls_session s; uint8_t id[32]; size_t idlen; uint32_t used; bool ok; } sess[NSESS];
static char tls_host[64];               // the host of the TLS connection being opened
// for the status page: the last TLS connections
static uint32_t tls_t0, tls_last_ms, tls_offered, tls_save_fail, tls_set_fail;
static int tls_last_set_rc, tls_last_get_rc;
static bool tls_last_offered, tls_last_resumed;
static char tls_last_host[64];
static uint32_t sess_clock;

static int sess_find(const char *h)
{
    for (int i = 0; i < NSESS; i++) if (sess[i].ok && !strcmp(sess[i].host, h)) return i;
    return -1;
}

static void sess_save(struct altcp_pcb *pcb)
{
    if (!tls_host[0]) return;
    int i = sess_find(tls_host);
    mbedtls_ssl_context *ssl = (mbedtls_ssl_context *)altcp_tls_context(pcb);
    tls_last_ms = ncm_net_now_ms() - tls_t0;
    strncpy(tls_last_host, tls_host, sizeof tls_last_host - 1);
    tls_last_resumed = false;
    if (i >= 0 && ssl && ssl->session && sess[i].idlen && ssl->session->id_len == sess[i].idlen &&
        !memcmp(ssl->session->id, sess[i].id, sess[i].idlen))
    { tls_resumed++; tls_last_resumed = true; }   // the server took the session back
    if (i < 0)
    {
        i = 0;                          // a free one, or the least used
        for (int k = 0; k < NSESS; k++) { if (!sess[k].ok) { i = k; break; } if (sess[k].used < sess[i].used) i = k; }
    }
    if (sess[i].ok) altcp_tls_free_session(&sess[i].s);
    altcp_tls_init_session(&sess[i].s);
    {
        mbedtls_ssl_context *x = (mbedtls_ssl_context *)altcp_tls_context(pcb);
        tls_last_get_rc = x ? mbedtls_ssl_get_session(x, &sess[i].s.data) : -1;
    }
    sess[i].ok = tls_last_get_rc == 0;
    if (!sess[i].ok) tls_save_fail++;
    strncpy(sess[i].host, tls_host, sizeof sess[i].host - 1);
    sess[i].used = ++sess_clock;
    sess[i].idlen = 0;
    if (sess[i].ok && sess[i].s.data.id_len <= sizeof sess[i].id)
    {
        sess[i].idlen = sess[i].s.data.id_len;
        memcpy(sess[i].id, sess[i].s.data.id, sess[i].idlen);
    }
}

static int open_count(void)
{
    int n = 0;
    for (int i = 0; i < NCONN; i++) n += conns[i].type != CONN_CLOSED;
    return n;
}

static int free_slot(void)
{
    for (int i = 0; i < NCONN; i++)
        if (conns[i].type == CONN_CLOSED) return i;
    return -1;
}

static void tcp_detach(conn_t *c)
{
    if (!c->tcp) return;
    altcp_arg(c->tcp, NULL);
    altcp_recv(c->tcp, NULL);
    altcp_err(c->tcp, NULL);
    altcp_sent(c->tcp, NULL);
    altcp_poll(c->tcp, NULL, 0);
}

static void conn_free(int i, bool abort)
{
    conn_t *c = &conns[i];
    if (c->tcp)
    {
        tcp_detach(c);
        if (abort || altcp_close(c->tcp) != ERR_OK) altcp_abort(c->tcp);
        c->tcp = NULL;
    }
    if (c->rx) pbuf_free(c->rx);
    if (c->udp) udp_remove(c->udp);
    for (int k = 0; k < c->dg_count; k++) pbuf_free(c->dg[(c->dg_first + k) % UDP_QUEUE].p);
    if (tls_conn == i) tls_conn = -1;
    memset(c, 0, sizeof *c);
}

static void close_all(void)
{
    for (int i = 0; i < NCONN; i++)
        if (conns[i].type != CONN_CLOSED) conn_free(i, false);
}

// ------------------------------------------------------------------ requests that wait
// The ESP blocks on DNS, TCP open (and its TLS handshake) and a full send buffer. Here the
// request is parked: core 1 goes on polling the network and answers when it is done.
enum { OP_NONE, OP_WAITNET, OP_DNS, OP_TCPOPEN, OP_SEND, OP_TIME };
static int op;
static uint32_t op_deadline;
static int op_conn;
static uint8_t op_cmd;                  // DNS: 6 or 206

// the request being handled
enum { P_IDLE, P_SIZE_H, P_SIZE_L, P_DATA };
static int pstate;
static uint8_t cmd;
static uint8_t data[MAX_CMD_DATA + 1];
static uint32_t dlen;

static void process(bool waited);
static void page_start(void);

// ---- the receive window
// The window is given back for data already here, up to RX_AHEAD bytes the MSX has not read
// yet; beyond that only as the MSX reads. Otherwise, with TLS, the next 16 KB record could
// only come once the MSX had read nearly all of the last one (the window is ~1 record):
// the sender waits for the MSX, then the MSX for the sender, and the data comes in bursts.
#define RX_AHEAD (24u * 1024u)

static void rx_ack(conn_t *c)
{
    uint32_t ahead = c->rx_len - c->unacked;            // given back, not read
    if (!c->tcp || ahead >= RX_AHEAD || !c->unacked) return;
    uint32_t give = RX_AHEAD - ahead;
    if (give > c->unacked) give = c->unacked;
    if (give > 0xffffu) give = 0xffffu;
    c->unacked -= give;
    altcp_recved(c->tcp, (u16_t)give);
}

// the MSX read k bytes: those not given back yet go back now
static void rx_read(conn_t *c, uint32_t k)
{
    uint32_t ahead = c->rx_len - c->unacked;
    if (k > ahead)
    {
        uint32_t n = k - ahead;
        c->unacked -= n;
        if (c->tcp) altcp_recved(c->tcp, (u16_t)n);
    }
    c->rx_len -= k;
    rx_ack(c);
}

// ---- TCP callbacks
static err_t tcp_recv_cb(void *arg, struct altcp_pcb *pcb, struct pbuf *p, err_t err)
{
    conn_t *c = (conn_t *)arg;
    if (!c) { if (p) pbuf_free(p); return ERR_OK; }
    if (!p) { c->remote_closed = true; return ERR_OK; }
    if (err != ERR_OK) { pbuf_free(p); return ERR_OK; }
    c->rx_len += p->tot_len;
    c->unacked += p->tot_len;
    if (c->rx) pbuf_cat(c->rx, p); else c->rx = p;
    rx_ack(c);
    return ERR_OK;
}

static void tcp_err_cb(void *arg, err_t err)
{
    conn_t *c = (conn_t *)arg;
    if (!c) return;
    c->tcp = NULL;                      // lwIP has freed it
    int i = (int)(c - conns);
    if (op == OP_TCPOPEN && op_conn == i)
    {
        uint8_t reason = c->type == CONN_TCP_TLS ? 19 : 0;
        if (c->type == CONN_TCP_TLS) tls_fails++;
        conn_free(i, false);
        op = OP_NONE;
        send_response(F_TCP_OPEN, ERR_NO_CONN, 1, &reason);
        return;
    }
    c->failed = true;
    c->remote_closed = true;
    if (c->type == CONN_TCP_TLS && err != ERR_CLSD) c->tls_error = 19;
}

static err_t tcp_connected_cb(void *arg, struct altcp_pcb *pcb, err_t err)
{
    conn_t *c = (conn_t *)arg;
    if (!c) return ERR_OK;
    c->established = true;
    int i = (int)(c - conns);
    if (c->type == CONN_TCP_TLS) sess_save(pcb);
    if (op == OP_TCPOPEN && op_conn == i)
    {
        uint8_t n = (uint8_t)(i + 1);
        op = OP_NONE;
        send_response(F_TCP_OPEN, ERR_OK_, 1, &n);
    }
    return ERR_OK;
}

// ---- UDP
static void udp_recv_cb(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *addr, u16_t port)
{
    conn_t *c = (conn_t *)arg;
    if (!c || c->dg_count >= UDP_QUEUE) { pbuf_free(p); return; }
    int k = (c->dg_first + c->dg_count) % UDP_QUEUE;
    c->dg[k].p = p;
    uint32_t a = ip4_addr_get_u32(ip_2_ip4(addr));
    memcpy(c->dg[k].ip, &a, 4);         // network order, as the ESP gives it
    c->dg[k].port = port;
    c->dg_count++;
}

// ---- DNS
static void dns_cb(const char *name, const ip_addr_t *addr, void *arg)
{
    if (op != OP_DNS) return;
    op = OP_NONE;
    if (addr && !ip4_addr_isany_val(*ip_2_ip4(addr)) && ip4_addr_get_u32(ip_2_ip4(addr)) != 0xffffffffu)
    {
        uint32_t a = ip4_addr_get_u32(ip_2_ip4(addr));
        send_response(op_cmd, ERR_OK_, 4, (uint8_t *)&a);
    }
    else
        send_response(op_cmd, ERR_DNS, 0, NULL);
}

// ---- date and time (C_GET_DATETIME): one SNTP request
static struct udp_pcb *ntp_pcb;
static void ntp_done(bool ok, uint32_t secs_1900)
{
    if (ntp_pcb) { udp_remove(ntp_pcb); ntp_pcb = NULL; }
    if (op != OP_TIME) return;
    op = OP_NONE;
    if (!ok) { send_quick(C_GET_DATETIME, ERR_NO_NETWORK); return; }
    int64_t t = (int64_t)secs_1900 - 2208988800LL + (int64_t)cfg_gmt * 3600;
    // civil from days (Howard Hinnant)
    int64_t days = t / 86400, rem = t % 86400;
    if (rem < 0) { rem += 86400; days--; }
    days += 719468;
    int64_t era = (days >= 0 ? days : days - 146096) / 146097;
    unsigned doe = (unsigned)(days - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = (int64_t)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned d = doy - (153 * mp + 2) / 5 + 1;
    unsigned m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2;
    uint8_t r[7] = { (uint8_t)(rem % 60), (uint8_t)(rem / 60 % 60), (uint8_t)(rem / 3600),
                     (uint8_t)d, (uint8_t)m, (uint8_t)y, (uint8_t)(y >> 8) };
    send_response(C_GET_DATETIME, ERR_OK_, 7, r);
}

static void ntp_recv(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *addr, u16_t port)
{
    uint8_t b[48];
    bool ok = p->tot_len >= 48 && pbuf_copy_partial(p, b, 48, 0) == 48 && (b[0] & 7) == 4;
    pbuf_free(p);
    if (ok) ntp_done(true, (uint32_t)b[40] << 24 | (uint32_t)b[41] << 16 | (uint32_t)b[42] << 8 | b[43]);
}

static void ntp_dns_cb(const char *name, const ip_addr_t *addr, void *arg)
{
    if (op != OP_TIME) return;
    if (!addr) { ntp_done(false, 0); return; }
    ntp_pcb = udp_new();
    struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, 48, PBUF_RAM);
    if (!ntp_pcb || !p) { if (p) pbuf_free(p); ntp_done(false, 0); return; }
    memset(p->payload, 0, 48);
    ((uint8_t *)p->payload)[0] = 0x23;  // v4, client
    udp_recv(ntp_pcb, ntp_recv, NULL);
    udp_sendto(ntp_pcb, p, addr, 123);
    pbuf_free(p);
}

// ------------------------------------------------------------------ the requests
static bool needs_data(uint8_t c)
{
    switch (c)
    {
        case F_HTTP_OPEN: case F_HTTP_RECEIVE: case F_HTTP_CLOSE:
        case F_GET_CAPAB: case F_GET_IPINFO: case F_NET_STATE: case F_DNS_Q: case F_DNS_Q_NEW:
        case F_UDP_OPEN: case F_UDP_CLOSE: case F_UDP_STATE: case F_UDP_SEND: case F_UDP_RCV:
        case F_UDP_STATEX: case F_TCP_OPEN: case F_TCP_CLOSE: case F_TCP_ABORT: case F_TCP_STATE:
        case F_TCP_SEND: case F_TCP_RCV: case C_CONNECT_AP: case C_UPDATE_FW: case C_UPDATE_CERTS:
        case F_CONFIG_AUTOIP: case F_CONFIG_IP: case C_START_UPD: case C_START_CERT_UPD:
        case C_BLOCK_UPD: case C_TIMER_SET: case C_SET_AUTOCLOCK:
            return true;
    }
    return false;
}

static void quick(uint8_t c)
{
    switch (c)
    {
        case C_INITCERTS: send_quick(c, ERR_OK_); break;
        case C_RETRY: out_last(); break;
        case C_WARMBOOT: close_all(); op = OP_NONE; out_str("Ready\r\n"); break;
        case C_END_UPD: send_quick(c, ERR_INV_PARAM); break;
        case C_RESET: out_str("R0"); close_all(); op = OP_NONE; break;
        case C_GETAPSTS:
        {
            uint8_t r[34] = { 0 };
            r[0] = net_ready() ? 5 : (ncm_net_link_up() ? 1 : 0);  // station status: 5 got IP
            strcpy((char *)r + 1, "USB cable");
            send_response(c, ERR_OK_, 2 + (uint32_t)strlen((char *)r + 1), r);
            break;
        }
        case C_QUERY: out_str("OK"); break;
        case C_GET_DATETIME:
            cmd = c; dlen = 0;
            process(false);
            break;
        case C_HOLD: case C_RELEASE: case C_WIFI_OFF: case C_CLEAR_AP: send_quick(c, ERR_OK_); break;
        case C_RS232_OFF: send_quick(c, ERR_OK_); break;
        case C_QUERY_AUTOCLOCK:
        {
            uint8_t r[2] = { cfg_autoclock, (uint8_t)(cfg_gmt >= 0 ? cfg_gmt : (-cfg_gmt) | 0x80) };
            send_response(c, ERR_OK_, 2, r);
            break;
        }
        case C_QUERY_SETTINGS:
        {
            char s[30];
            snprintf(s, sizeof s, "%s:%u", cfg_nagle ? "ON" : "OFF", cfg_radio_off);
            send_response(c, ERR_OK_, (uint32_t)strlen(s), (uint8_t *)s);
            break;
        }
        case C_GET_VER: { uint8_t v[3] = { c, FW_MAJOR, FW_MINOR }; out_raw(v, 3); break; }
        case C_SCAN: send_quick(c, 0); break;
        case C_SCAN_R:
        {
            static const uint8_t r[] = { 's', 0, 1, 'U', 'S', 'B', ' ', 'c', 'a', 'b', 'l', 'e', 0, 'O' };
            out_raw(r, sizeof r);
            break;
        }
        case C_NO_DELAY: cfg_nagle = 0; send_quick(c, ERR_OK_); break;
        case C_DELAY: cfg_nagle = 1; send_quick(c, ERR_OK_); break;
        default: break;                 // unknown: no answer, as on the ESP
    }
}

static bool is_dotted_ip(const char *s, uint8_t ip[4])
{
    unsigned v[4], n = 0;
    const char *p = s;
    for (int k = 0; k < 4; k++)
    {
        if (*p < '0' || *p > '9') return false;
        unsigned x = 0, digits = 0;
        while (*p >= '0' && *p <= '9') { x = x * 10 + (unsigned)(*p++ - '0'); if (++digits > 3) return false; }
        if (x > 255) return false;
        v[n++] = x;
        if (k < 3) { if (*p != '.') return false; p++; }
    }
    if (*p) return false;
    for (int k = 0; k < 4; k++) ip[k] = (uint8_t)v[k];
    return true;
}

static void tcp_state(int n)
{
    conn_t *c = &conns[n - 1];
    uint8_t r[16] = { 0 };
    if (c->type != CONN_TCP_ACTIVE && c->type != CONN_TCP_TLS) { send_response(F_TCP_STATE, ERR_NO_CONN, 0, NULL); return; }
    if (c->type == CONN_TCP_TLS) r[0] = c->tls_error ? c->tls_error : 1;
    if (c->rx_len) r[1] = 4;
    else if (!c->tcp || c->remote_closed) r[1] = 7;
    else r[1] = c->established ? 4 : 2;
    uint32_t avail = c->rx_len > 0xffff ? 0xffff : c->rx_len;
    r[2] = (uint8_t)avail; r[3] = (uint8_t)(avail >> 8);
    uint32_t fs = c->tcp && c->established && !c->remote_closed ? altcp_sndbuf(c->tcp) : 0;
    if (fs > 2048) fs = 2048;
    r[6] = (uint8_t)fs; r[7] = (uint8_t)(fs >> 8);
    memcpy(r + 8, c->rip, 4);
    r[12] = (uint8_t)c->rport; r[13] = (uint8_t)(c->rport >> 8);
    r[14] = (uint8_t)c->lport; r[15] = (uint8_t)(c->lport >> 8);
    send_response(F_TCP_STATE, ERR_OK_, 16, r);
}

// TCP send: all of it or, while it does not fit, wait (the ESP blocks too)
static bool tcp_try_send(int i)
{
    conn_t *c = &conns[i];
    uint32_t n = dlen - 2;
    if (!c->tcp || !c->established || c->remote_closed) { send_response(F_TCP_SEND, ERR_CONN_STATE, 0, NULL); return true; }
    if (n == 0) { send_response(F_TCP_SEND, ERR_OK_, 0, NULL); return true; }
    if (altcp_sndbuf(c->tcp) < n) return false;
    err_t e = altcp_write(c->tcp, data + 2, (u16_t)n, TCP_WRITE_FLAG_COPY);
    if (e == ERR_MEM) return false;
    if (e != ERR_OK) { send_response(F_TCP_SEND, ERR_BUFFER, 0, NULL); return true; }
    altcp_output(c->tcp);
    send_response(F_TCP_SEND, ERR_OK_, 0, NULL);
    return true;
}

static void tcp_open(void)
{
    uint8_t ip[4] = { data[0], data[1], data[2], data[3] };
    uint16_t rport = (uint16_t)(data[4] | data[5] << 8), lport = (uint16_t)(data[6] | data[7] << 8);
    uint8_t fl = data[10];
    bool passive = fl & 1, tls = fl & 4, zero_ip = !(ip[0] | ip[1] | ip[2] | ip[3]);
    if (dlen < 11 || lport == 0 || (fl & 0xf0) || (tls && dlen < 12) || (passive && tls) ||
        (!passive && !tls && (fl & 8)) || (!passive && zero_ip) || (passive && !zero_ip))
    { send_response(cmd, ERR_INV_PARAM, 0, NULL); return; }
    if (!net_ready()) { send_response(cmd, ERR_NO_NETWORK, 0, NULL); return; }
    if (passive) { send_response(cmd, ERR_NOT_IMP, 0, NULL); return; }
    int i = free_slot();
    if (i < 0 || (tls && tls_conn >= 0)) { send_response(cmd, ERR_NO_FREE_CONN, 0, NULL); return; }

    conn_t *c = &conns[i];
    memset(c, 0, sizeof *c);
    struct altcp_pcb *pcb;
    if (tls)
    {
        tls_host[0] = 0;
        if (!tls_cfg) tls_cfg = altcp_tls_create_config_client(NULL, 0);
        pcb = tls_cfg ? altcp_tls_new(tls_cfg, IPADDR_TYPE_V4) : NULL;
        if (pcb && dlen > 12)
        {
            char host[256];
            uint32_t hl = dlen - 11 > 255 ? 255 : dlen - 11;
            memcpy(host, data + 11, hl);
            host[hl] = 0;
            if (host[0]) mbedtls_ssl_set_hostname((mbedtls_ssl_context *)altcp_tls_context(pcb), host);
            strncpy(tls_host, host, sizeof tls_host - 1);
            tls_host[sizeof tls_host - 1] = 0;
            int k = sess_find(tls_host);
            tls_last_offered = false;
            if (k >= 0)
            {
                mbedtls_ssl_context *x = (mbedtls_ssl_context *)altcp_tls_context(pcb);
                tls_last_set_rc = x ? mbedtls_ssl_set_session(x, &sess[k].s.data) : -1;
                if (tls_last_set_rc) tls_set_fail++; else { tls_offered++; tls_last_offered = true; }
                sess[k].used = ++sess_clock;
            }
        }
    }
    else
        pcb = altcp_tcp_new_ip_type(IPADDR_TYPE_V4);
    if (!pcb) { uint8_t r = tls ? 19 : 0; send_response(cmd, ERR_NO_CONN, 1, &r); return; }

    c->type = tls ? CONN_TCP_TLS : CONN_TCP_ACTIVE;
    c->transient = !(fl & 2);
    c->tcp = pcb;
    memcpy(c->rip, ip, 4);
    c->rport = rport;
    if (tls) { tls_conn = i; tls_opens++; tls_t0 = ncm_net_now_ms(); }
    altcp_arg(pcb, c);
    altcp_recv(pcb, tcp_recv_cb);
    altcp_err(pcb, tcp_err_cb);
    if (!cfg_nagle) altcp_nagle_disable(pcb);
    if (lport != 0xffff) altcp_bind(pcb, IP4_ADDR_ANY, lport);
    ip_addr_t a;
    IP_ADDR4(&a, ip[0], ip[1], ip[2], ip[3]);
    op = OP_TCPOPEN;
    op_conn = i;
    op_deadline = ncm_net_now_ms() + 30000;
    err_t e = altcp_connect(pcb, &a, rport, tcp_connected_cb);
    if (e != ERR_OK)
    {
        op = OP_NONE;
        conn_free(i, true);
        uint8_t r = tls ? 19 : 0;
        send_response(cmd, ERR_NO_CONN, 1, &r);
        return;
    }
    c->lport = altcp_get_port(pcb, 1);  // the local port, for TCP_STATE
}

static void process(bool waited)
{
    // requests that want the network first wait for it (the ESP waits up to 10 s)
    if (!waited && !net_ready() &&
        (cmd == F_GET_IPINFO || cmd == F_DNS_Q || cmd == F_DNS_Q_NEW || cmd == F_TCP_OPEN || cmd == C_GET_DATETIME))
    {
        op = OP_WAITNET;
        op_deadline = ncm_net_now_ms() + (cmd == C_GET_DATETIME ? 6500 : 10000);
        return;
    }

    switch (cmd)
    {
        case C_GET_DATETIME:
            if (!net_ready()) { send_quick(cmd, ERR_NO_NETWORK); break; }
            {
                ip_addr_t a;
                op = OP_TIME;
                op_deadline = ncm_net_now_ms() + 6500;
                err_t e = dns_gethostbyname("pool.ntp.org", &a, ntp_dns_cb, NULL);
                if (e == ERR_OK) ntp_dns_cb(NULL, &a, NULL);
                else if (e != ERR_INPROGRESS) ntp_done(false, 0);
            }
            break;

        case C_START_UPD: case C_START_CERT_UPD: case C_BLOCK_UPD: case C_UPDATE_FW: case C_UPDATE_CERTS:
            send_quick(cmd, ERR_INV_PARAM);
            break;

        case C_SET_AUTOCLOCK:
            if (dlen != 2 || data[0] > 3 || (data[1] > 12 && (data[1] < 129 || data[1] > 140)))
                send_quick(cmd, ERR_INV_PARAM);
            else
            {
                cfg_autoclock = data[0];
                cfg_gmt = data[1] > 12 ? -(int)(data[1] & 0x0f) : data[1];
                send_quick(cmd, ERR_OK_);
            }
            break;

        case C_TIMER_SET:
            if (dlen != 2) send_quick(cmd, ERR_INV_PARAM);
            else
            {
                unsigned t = (unsigned)data[0] * 256u + data[1];
                if (t > 600) t = 600;
                if (t && t < 30) t = 30;
                cfg_radio_off = t;
                send_quick(cmd, ERR_OK_);
            }
            break;

        case C_CONNECT_AP:
            send_quick(cmd, dlen < 3 ? ERR_INV_PARAM : (net_ready() ? ERR_OK_ : ERR_NO_NETWORK));
            break;

        case F_CONFIG_AUTOIP:
            if (dlen != 2 || data[0] > 1 || (data[0] == 1 && (data[1] > 3 || data[1] == 2)))
                send_response(cmd, ERR_INV_PARAM, 0, NULL);
            else { uint8_t r = 3; send_response(cmd, ERR_OK_, 1, &r); }   // DHCP, always
            break;

        case F_CONFIG_IP:
            if (dlen != 5 || data[0] == 0 || data[0] == 2 || data[0] > 6) send_response(cmd, ERR_INV_PARAM, 0, NULL);
            else send_response(cmd, ERR_OK_, 0, NULL);                      // (ignored)
            break;

        case F_GET_CAPAB:
            if (dlen != 1 || data[0] == 0 || data[0] > 4) { send_response(cmd, ERR_INV_PARAM, 0, NULL); break; }
            switch (data[0])
            {
                case 1: { uint8_t r[5] = { 0x2c, 0x44, 0x96, 0x1c, 4 }; send_response(cmd, 0, 5, r); break; }
                case 2:
                {
                    uint8_t f = (uint8_t)(NCONN - open_count());
                    uint8_t r[6] = { NCONN, NCONN, f, f, 0, 0 };
                    send_response(cmd, 0, 6, r);
                    break;
                }
                case 3: { uint8_t r[4] = { 1500 & 255, 1500 >> 8, 2048 & 255, 2048 >> 8 }; send_response(cmd, 0, 4, r); break; }
                default: { uint8_t r[5] = { 0xf7, 0x01, 0, 0, 0 }; send_response(cmd, 0, 5, r); break; }
            }
            break;

        case F_GET_IPINFO:
            if (dlen != 1 || data[0] == 0 || data[0] > 6) { send_response(cmd, ERR_INV_PARAM, 0, NULL); break; }
            {
                uint32_t a = 0;
                struct netif *n = netif_default;
                if (n) switch (data[0])
                {
                    case 1: a = ip4_addr_get_u32(netif_ip4_addr(n)); break;
                    case 3: a = ip4_addr_get_u32(netif_ip4_netmask(n)); break;
                    case 4: a = ip4_addr_get_u32(netif_ip4_gw(n)); break;
                    case 5: case 6: a = ip4_addr_get_u32(ip_2_ip4(dns_getserver((u8_t)(data[0] - 5)))); break;
                }
                send_response(cmd, ERR_OK_, 4, (uint8_t *)&a);
            }
            break;

        case F_NET_STATE:
            if (dlen) { send_response(cmd, ERR_INV_PARAM, 0, NULL); break; }
            { uint8_t s = net_ready() ? 2 : (ncm_net_link_up() ? 1 : 0); send_response(cmd, ERR_OK_, 1, &s); }
            break;

        case F_DNS_Q:
        case F_DNS_Q_NEW:
        {
            uint32_t off = cmd == F_DNS_Q_NEW ? 1 : 0;
            uint8_t flags = cmd == F_DNS_Q_NEW ? data[0] : 0;
            if (dlen < off + 1 || (flags & 0xf8)) { send_response(cmd, ERR_INV_PARAM, 0, NULL); break; }
            data[dlen] = 0;
            const char *name = (const char *)data + off;
            uint8_t ip[4];
            bool isip = is_dotted_ip(name, ip);
            if ((flags & 2) && !isip) { send_response(cmd, ERR_INV_IP, 0, NULL); break; }
            if (isip) { send_response(cmd, ERR_OK_, 4, ip); break; }
            if (!net_ready()) { send_response(cmd, ERR_DNS, 0, NULL); break; }
            ip_addr_t a;
            op = OP_DNS;
            op_cmd = cmd;
            op_deadline = ncm_net_now_ms() + 20000;
            err_t e = dns_gethostbyname(name, &a, dns_cb, NULL);
            if (e == ERR_OK) dns_cb(name, &a, NULL);
            else if (e != ERR_INPROGRESS) dns_cb(name, NULL, NULL);
            break;
        }

        case F_TCP_OPEN:
            tcp_open();
            break;

        case F_TCP_CLOSE:
        case F_TCP_ABORT:
        {
            uint8_t n = data[0];
            if (dlen != 1) { send_response(cmd, ERR_INV_PARAM, 0, NULL); break; }
            if (n > NCONN) { send_response(cmd, ERR_NO_CONN, 0, NULL); break; }
            if (n)
            {
                conn_t *c = &conns[n - 1];
                if (c->type == CONN_TCP_ACTIVE || c->type == CONN_TCP_TLS)
                { conn_free(n - 1, cmd == F_TCP_ABORT); send_response(cmd, ERR_OK_, 0, NULL); }
                else send_response(cmd, ERR_NO_CONN, 0, NULL);
            }
            else
            {
                for (int i = 0; i < NCONN; i++)
                    if ((conns[i].type == CONN_TCP_ACTIVE || conns[i].type == CONN_TCP_TLS) && conns[i].transient)
                        conn_free(i, cmd == F_TCP_ABORT);
                send_response(cmd, ERR_OK_, 0, NULL);
            }
            break;
        }

        case F_TCP_STATE:
            if (dlen != 1) send_response(cmd, ERR_INV_PARAM, 0, NULL);
            else if (data[0] == 0 || data[0] > NCONN) send_response(cmd, ERR_NO_CONN, 0, NULL);
            else tcp_state(data[0]);
            break;

        case F_TCP_SEND:
            if (dlen < 3 || (data[1] & 0xfc)) send_response(cmd, ERR_INV_PARAM, 0, NULL);
            else if (!net_ready()) send_response(cmd, ERR_NO_NETWORK, 0, NULL);
            else if (data[0] == 0 || data[0] > NCONN ||
                     (conns[data[0] - 1].type != CONN_TCP_ACTIVE && conns[data[0] - 1].type != CONN_TCP_TLS))
                send_response(cmd, ERR_NO_CONN, 0, NULL);
            else if (!tcp_try_send(data[0] - 1))
            {
                op = OP_SEND;
                op_conn = data[0] - 1;
                op_deadline = ncm_net_now_ms() + 10000;
            }
            break;

        case F_TCP_RCV:
        {
            if (dlen != 3) { send_response(cmd, ERR_INV_PARAM, 0, NULL); break; }
            uint8_t n = data[0];
            uint32_t want = (uint32_t)(data[1] | data[2] << 8);
            if (want > MAX_RCV) want = MAX_RCV;
            if (n == 0 || n > NCONN || (conns[n - 1].type != CONN_TCP_ACTIVE && conns[n - 1].type != CONN_TCP_TLS))
            { send_response(cmd, ERR_NO_CONN, 0, NULL); break; }
            conn_t *c = &conns[n - 1];
            uint32_t k = c->rx_len < want ? c->rx_len : want;
            uint8_t *rb = resp_data;
            rb[0] = rb[1] = 0;                  // urgent data: none
            if (k)
            {
                pbuf_copy_partial(c->rx, rb + 2, (u16_t)k, 0);
                c->rx = pbuf_free_header(c->rx, (u16_t)k);
                rx_read(c, k);
                send_response(cmd, ERR_OK_, k + 2, rb);
            }
            else
                send_response(cmd, ERR_OK_, 0, rb);
            break;
        }

        case F_UDP_OPEN:
        {
            uint16_t lp = (uint16_t)(data[0] | data[1] << 8);
            if (dlen != 3 || lp == 0 || (lp >= 0xfff0 && lp != 0xffff) || data[2] > 1)
            { send_response(cmd, ERR_INV_PARAM, 0, NULL); break; }
            if (!net_ready()) { send_response(cmd, ERR_NO_NETWORK, 0, NULL); break; }
            int i = free_slot();
            if (i < 0) { send_response(cmd, ERR_NO_FREE_CONN, 0, NULL); break; }
            struct udp_pcb *u = udp_new_ip_type(IPADDR_TYPE_V4);
            if (!u || udp_bind(u, IP4_ADDR_ANY, lp == 0xffff ? 0 : lp) != ERR_OK)
            { if (u) udp_remove(u); send_response(cmd, ERR_CONN_EXISTS, 0, NULL); break; }
            conn_t *c = &conns[i];
            memset(c, 0, sizeof *c);
            c->type = CONN_UDP;
            c->udp = u;
            c->lport = u->local_port;
            c->transient = data[2];
            udp_recv(u, udp_recv_cb, c);
            uint8_t r = (uint8_t)(i + 1);
            send_response(cmd, ERR_OK_, 1, &r);
            break;
        }

        case F_UDP_CLOSE:
        {
            uint8_t n = data[0];
            if (dlen != 1) { send_response(cmd, ERR_INV_PARAM, 0, NULL); break; }
            if (n > NCONN) { send_response(cmd, ERR_NO_CONN, 0, NULL); break; }
            if (n)
            {
                if (conns[n - 1].type == CONN_UDP) { conn_free(n - 1, false); send_response(cmd, ERR_OK_, 0, NULL); }
                else send_response(cmd, ERR_NO_CONN, 0, NULL);
            }
            else
            {
                for (int i = 0; i < NCONN; i++)
                    if (conns[i].type == CONN_UDP && conns[i].transient) conn_free(i, false);
                send_response(cmd, ERR_OK_, 0, NULL);
            }
            break;
        }

        case F_UDP_STATE:
        case F_UDP_STATEX:
        {
            uint8_t n = data[0];
            if (dlen != 1) { send_response(cmd, ERR_INV_PARAM, 0, NULL); break; }
            if (n == 0 || n > NCONN || conns[n - 1].type != CONN_UDP) { send_response(cmd, ERR_NO_CONN, 0, NULL); break; }
            conn_t *c = &conns[n - 1];
            uint16_t len = 0, port = 0;
            uint8_t ip[4] = { 0 };
            if (c->dg_count)
            {
                len = c->dg[c->dg_first].p->tot_len;
                port = c->dg[c->dg_first].port;
                memcpy(ip, c->dg[c->dg_first].ip, 4);
            }
            if (cmd == F_UDP_STATE)
            {
                uint8_t r[5] = { (uint8_t)c->lport, (uint8_t)(c->lport >> 8), (uint8_t)(c->dg_count ? 1 : 0),
                                 (uint8_t)len, (uint8_t)(len >> 8) };
                send_response(cmd, ERR_OK_, 5, r);
            }
            else
            {
                uint8_t r[9] = { (uint8_t)(c->dg_count ? 1 : 0), (uint8_t)len, (uint8_t)(len >> 8),
                                 ip[0], ip[1], ip[2], ip[3], (uint8_t)port, (uint8_t)(port >> 8) };
                send_response(cmd, ERR_OK_, 9, r);
            }
            break;
        }

        case F_UDP_SEND:
        {
            uint8_t n = data[0];
            if (dlen < 8) { send_response(cmd, ERR_INV_PARAM, 0, NULL); break; }
            if (n == 0 || n > NCONN || conns[n - 1].type != CONN_UDP) { send_response(cmd, ERR_NO_CONN, 0, NULL); break; }
            if (!net_ready()) { send_response(cmd, ERR_NO_NETWORK, 0, NULL); break; }
            uint32_t len = dlen - 7;
            struct pbuf *p = pbuf_alloc(PBUF_TRANSPORT, (u16_t)len, PBUF_RAM);
            if (!p) { send_response(cmd, ERR_BUFFER, 0, NULL); break; }
            memcpy(p->payload, data + 7, len);
            ip_addr_t a;
            IP_ADDR4(&a, data[1], data[2], data[3], data[4]);
            udp_sendto(conns[n - 1].udp, p, &a, (u16_t)(data[5] | data[6] << 8));
            pbuf_free(p);
            send_response(cmd, ERR_OK_, 0, NULL);
            break;
        }

        case F_UDP_RCV:
        {
            uint8_t n = data[0];
            uint32_t want = (uint32_t)(data[1] | data[2] << 8);
            if (dlen != 3) { send_response(cmd, ERR_INV_PARAM, 0, NULL); break; }
            if (n == 0 || n > NCONN || conns[n - 1].type != CONN_UDP) { send_response(cmd, ERR_NO_CONN, 0, NULL); break; }
            conn_t *c = &conns[n - 1];
            if (!c->dg_count) { send_response(cmd, ERR_NO_DATA, 0, NULL); break; }
            uint8_t *r = resp_data;
            int k = c->dg_first;
            uint32_t len = c->dg[k].p->tot_len;
            if (len > MAX_CMD_DATA) len = MAX_CMD_DATA;
            memcpy(r, c->dg[k].ip, 4);
            r[4] = (uint8_t)c->dg[k].port; r[5] = (uint8_t)(c->dg[k].port >> 8);
            pbuf_copy_partial(c->dg[k].p, r + 6, (u16_t)len, 0);
            if (len > want) len = want;
            pbuf_free(c->dg[k].p);
            c->dg_first = (uint8_t)((k + 1) % UDP_QUEUE);
            c->dg_count--;
            if (len) send_response(cmd, ERR_OK_, len + 6, r);
            else send_response(cmd, ERR_NO_DATA, 0, NULL);
            break;
        }

        case F_HTTP_OPEN: case F_HTTP_RECEIVE: case F_HTTP_CLOSE:
            send_response(cmd, ERR_NOT_IMP, 0, NULL);
            break;

        default:
            send_response(cmd, ERR_NOT_IMP, 0, NULL);
            break;
    }
}

// ------------------------------------------------------------------ the parser
static uint32_t dpos, last_byte_ms;

static void parse_byte(uint16_t e)
{
    uint32_t now = ncm_net_now_ms();
    if (e == 0x100u) { pstate = P_IDLE; out_pos = out_len = 0; return; }    // the MSX cleared
    if (pstate != P_IDLE && now - last_byte_ms > 250u) pstate = P_IDLE;
    last_byte_ms = now;
    uint8_t b = (uint8_t)e;
    switch (pstate)
    {
        case P_IDLE:
            cmd = b;
            if (needs_data(b)) pstate = P_SIZE_H;
            else quick(b);
            break;
        case P_SIZE_H: dlen = (uint32_t)b << 8; pstate = P_SIZE_L; break;
        case P_SIZE_L:
            dlen |= b;
            dpos = 0;
            if (dlen > MAX_CMD_DATA - 1) { pstate = P_IDLE; send_response(cmd, ERR_INV_PARAM, 0, NULL); }
            else if (dlen) pstate = P_DATA;
            else { pstate = P_IDLE; process(false); }
            break;
        case P_DATA:
            data[dpos++] = b;
            if (dpos == dlen) { pstate = P_IDLE; process(false); }
            break;
    }
}

// ------------------------------------------------------------------ which way: USB or the ESP-01
// USB while the PC has the adapter enabled (not suspended, i.e. the cable is in and the PC
// awake) and there is a lease, or the lease is still being waited for (ncm_usb_grace_ms
// after the link came up). Otherwise the ESP-01: core 1 passes the bytes on unchanged.
// The way changes only between requests: USB -> ESP-01 once a request is answered (the
// USB connections are dropped: they are gone with the cable), ESP-01 -> USB after 500 ms
// without a byte either way.
uint32_t ncm_usb_grace_ms = 15000;
static volatile bool via_wifi;
static bool uart_on, link_was_up;
static uint32_t link_up_ms, wifi_last_ms;

static bool want_usb(void)
{
    uint32_t now = ncm_net_now_ms();
    bool up = ncm_net_link_up();
    if (up && !link_was_up) link_up_ms = now;
    link_was_up = up;
    return up && (net_ready() || now - link_up_ms < ncm_usb_grace_ms);
}

void ncm_esp_uart_rx(uint8_t b)         // (the UART interrupt, core 1)
{
    if (!via_wifi || !rsp_free()) return;
    rsp_push(b);
    wifi_last_ms = ncm_net_now_ms();
}

static void to_wifi(void)
{
    if (!uart_on) { uart_on = true; ncm_uart_start(); }
    close_all();
    pstate = P_IDLE;
    out_pos = out_len = 0;
    ncm_uart_drain();
    wifi_last_ms = ncm_net_now_ms();
    via_wifi = true;
}

// the bytes of the waiting request again, for the ESP-01 (a request parked until the
// network came up, when the network went the other way)
static void resend_to_wifi(void)
{
    ncm_uart_put(cmd);
    if (!needs_data(cmd)) return;
    ncm_uart_put((uint8_t)(dlen >> 8));
    ncm_uart_put((uint8_t)dlen);
    for (uint32_t i = 0; i < dlen; i++) ncm_uart_put(data[i]);
}

static void wifi_poll(void)
{
    while (cmd_tail != cmd_head)
    {
        uint32_t t = cmd_tail;
        DMB();
        uint16_t e = cmd_ring[t];
        cmd_tail = (t + 1u) % CMD_RING;
        if (e == 0x100u) ncm_uart_drain();      // the MSX cleared: what the ESP sent before goes
        else ncm_uart_put((uint8_t)e);
        wifi_last_ms = ncm_net_now_ms();
    }
}

// ------------------------------------------------------------------ core 1
void ncm_esp_poll(void)
{
    if (!net_started)
    {
        net_started = true;
        ncm_net_start();
        link_up_ms = ncm_net_now_ms();
        page_start();
    }
    ncm_net_poll();

    bool usb = want_usb();
    if (via_wifi)
    {
        if (usb && cmd_tail == cmd_head && !ncm_esp_rx_ready() &&
            ncm_net_now_ms() - wifi_last_ms > 500u)
            via_wifi = false;                   // back to USB, between requests
        else
        {
            wifi_poll();
            return;
        }
    }
    else if (!usb && pstate == P_IDLE && out_pos == out_len &&
             (op == OP_NONE || op == OP_WAITNET))
    {
        bool parked = op == OP_WAITNET;
        op = OP_NONE;
        to_wifi();
        if (parked) resend_to_wifi();
        wifi_poll();
        return;
    }

    uint32_t now = ncm_net_now_ms();
    switch (op)
    {
        case OP_WAITNET:
            if (net_ready() || (int32_t)(now - op_deadline) >= 0) { op = OP_NONE; process(true); }
            break;
        case OP_DNS:
            if ((int32_t)(now - op_deadline) >= 0) { op = OP_NONE; send_response(op_cmd, ERR_DNS, 0, NULL); }
            break;
        case OP_TCPOPEN:
            if ((int32_t)(now - op_deadline) >= 0)
            {
                uint8_t r = conns[op_conn].type == CONN_TCP_TLS ? 19 : 0;
                if (r) tls_fails++;
                op = OP_NONE;
                conn_free(op_conn, true);
                send_response(F_TCP_OPEN, ERR_NO_CONN, 1, &r);
            }
            break;
        case OP_SEND:
            if (tcp_try_send(op_conn)) op = OP_NONE;
            else if ((int32_t)(now - op_deadline) >= 0) { op = OP_NONE; send_response(F_TCP_SEND, ERR_BUFFER, 0, NULL); }
            break;
        case OP_TIME:
            if ((int32_t)(now - op_deadline) >= 0) ntp_done(false, 0);
            break;
    }

    // new requests once the last one is answered (one at a time, as on the ESP)
    while (op == OP_NONE && out_pos == out_len && cmd_tail != cmd_head)
    {
        uint32_t t = cmd_tail;
        DMB();
        uint16_t e = cmd_ring[t];
        cmd_tail = (t + 1u) % CMD_RING;
        parse_byte(e);
    }
    // ... and the "clear UART" marks even while one waits
    if (op != OP_NONE || out_pos != out_len)
    {
        while (cmd_tail != cmd_head && cmd_ring[cmd_tail] == 0x100u)
        {
            cmd_tail = (cmd_tail + 1u) % CMD_RING;
            if (op == OP_NONE) out_pos = out_len = 0;
            pstate = P_IDLE;
        }
    }
    out_flush();
}

// ------------------------------------------------------------------ the status page
// http://<the cartridge's address>/ from the PC (192.168.137.x): what the cartridge is doing.
static struct tcp_pcb *page_pcb;

static err_t page_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err)
{
    if (!p) { tcp_close(pcb); return ERR_OK; }
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    if (arg) return ERR_OK;             // (answered already)
    tcp_arg(pcb, (void *)1);
    static char t[1400];
    int open = 0;
    for (int i = 0; i < NCONN; i++) open += conns[i].type != CONN_CLOSED;
    uint32_t a = netif_default ? ip4_addr_get_u32(netif_ip4_addr(netif_default)) : 0;
    int n = snprintf(t, sizeof t,
        "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\nConnection: close\r\n\r\n"
        "PicoVerse USB network adapter (CDC-NCM, lib_pico_usb)\n"
        "USB network adapter solution by JZZY & CLAUDE 2026\n\n"
        "way now:        %s\n"
        "address:        %u.%u.%u.%u\n"
        "requests:       %u\n"
        "connections:    %d open\n"
        "TLS opened:     %u, failed %u\n"
        "TLS resumed:    %u (sessions offered %u, not offered %u, not saved %u)\n"
        "last TLS:       %s, %u ms, %s%s (set %d, get %d)\n"
        "lwIP heap:      %u of %u bytes used, most %u\n"
        "uptime:         %u s\n",
        via_wifi ? "the ESP-01 (WiFi)" : "the USB cable",
        (unsigned)(a & 255), (unsigned)(a >> 8 & 255), (unsigned)(a >> 16 & 255), (unsigned)(a >> 24),
        (unsigned)commands_done, open, (unsigned)tls_opens, (unsigned)tls_fails,
        (unsigned)tls_resumed, (unsigned)tls_offered, (unsigned)tls_set_fail, (unsigned)tls_save_fail,
        tls_last_host[0] ? tls_last_host : "-", (unsigned)tls_last_ms,
        tls_last_offered ? "session offered" : "no session offered",
        tls_last_resumed ? ", resumed" : "", tls_last_set_rc, tls_last_get_rc,
#if MEM_STATS
        (unsigned)lwip_stats.mem.used, (unsigned)lwip_stats.mem.avail, (unsigned)lwip_stats.mem.max,
#else
        0u, 0u, 0u,
#endif
        (unsigned)(ncm_net_now_ms() / 1000u));
    tcp_write(pcb, t, (u16_t)n, TCP_WRITE_FLAG_COPY);
    tcp_output(pcb);
    tcp_close(pcb);
    return ERR_OK;
}

static err_t page_accept(void *arg, struct tcp_pcb *pcb, err_t err)
{
    if (err != ERR_OK || !pcb) return ERR_VAL;
    tcp_arg(pcb, NULL);
    tcp_recv(pcb, page_recv);
    return ERR_OK;
}

static void page_start(void)
{
    struct tcp_pcb *p = tcp_new_ip_type(IPADDR_TYPE_V4);
    if (!p || tcp_bind(p, IP4_ADDR_ANY, 80) != ERR_OK) { if (p) tcp_close(p); return; }
    page_pcb = tcp_listen(p);
    if (page_pcb) tcp_accept(page_pcb, page_accept);
}

void ncm_esp_get_status(ncm_esp_status_t *s)
{
    memset(s, 0, sizeof *s);
    s->link_up = ncm_net_link_up();
    s->via_wifi = via_wifi;
    s->have_ip = net_ready();
    if (netif_default)
    {
        uint32_t a = ip4_addr_get_u32(netif_ip4_addr(netif_default));
        memcpy(s->ip, &a, 4);
    }
    s->commands = commands_done;
    s->tls_opens = tls_opens;
    s->tls_fails = tls_fails;
    s->tls_resumed = tls_resumed;
#if MEM_STATS
    s->heap_free = (uint32_t)(lwip_stats.mem.avail - lwip_stats.mem.used);
#endif
}
