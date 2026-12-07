// PicoVerse USB network adapter - by JZZY & CLAUDE 2026
// This work is licensed under a "Creative Commons Attribution-NonCommercial-ShareAlike 4.0
// International License". https://creativecommons.org/licenses/by-nc-sa/4.0/
// Uses lib_pico_usb by Serialcomms (BSD-3-Clause), lwIP (BSD) and mbedTLS (Apache-2.0); the
// request protocol is Oduvaldo Pavan Junior's ESP8266 UNAPI firmware's. See THIRD_PARTY_NOTICES.md.
//
// test_esp.c - drives ncm_esp.c the way the MSX's WiFi BIOS does (bytes in, bytes out),
// against the host stack and servers of host_net.c.
//   test_esp <folder with the feeds>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ncm_esp.h"
#include "lwip/stats.h"

extern const char *host_files;
extern int host_link;
extern int fake_esp_bytes;
void host_set_ip(int on);
static int fails, checks;

#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void pump(void) { ncm_esp_poll(); }

static int rd(unsigned ms)
{
    uint32_t until = ncm_net_now_ms() + ms;
    uint8_t b;
    do { if (ncm_esp_get(&b)) return b; pump(); } while ((int32_t)(ncm_net_now_ms() - until) < 0);
    return -1;
}

static void wr(const void *p, int n) { for (int i = 0; i < n; i++) ncm_esp_put(((const uint8_t *)p)[i]); }

// a regular request: [cmd][size][data] -> rc, answer data (size bytes follow the rc)
static int request(uint8_t cmd, const void *d, int n, uint8_t *ans, int *alen, unsigned ms)
{
    ncm_esp_clear();
    uint8_t h[3] = { cmd, (uint8_t)(n >> 8), (uint8_t)n };
    wr(h, 3);
    wr(d, n);
    int b;
    while ((b = rd(ms)) >= 0 && b != cmd) {}
    if (b < 0) return -1;
    int rc = rd(ms);
    int sh = rd(ms), sl = rd(ms);
    if (rc < 0 || sh < 0 || sl < 0) return -1;
    int len = sh << 8 | sl;
    for (int i = 0; i < len; i++) { int c = rd(ms); if (c < 0) return -1; if (ans) ans[i] = (uint8_t)c; }
    if (alen) *alen = len;
    return rc;
}

static int quick_rc(uint8_t cmd)
{
    ncm_esp_clear();
    wr(&cmd, 1);
    int b;
    while ((b = rd(2000)) >= 0 && b != cmd) {}
    return b < 0 ? -1 : rd(2000);
}

static int expect_text(uint8_t cmd, const char *want)
{
    ncm_esp_clear();
    wr(&cmd, 1);
    for (const char *p = want; *p; p++) { int b = rd(2000); if (b != (uint8_t)*p) return 0; }
    return 1;
}

static uint8_t *load(const char *name, long *len)
{
    char fn[512];
    snprintf(fn, sizeof fn, "%s/%s", host_files, name);
    FILE *f = fopen(fn, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END); *len = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *p = malloc(*len + 1);
    if (fread(p, 1, *len, f) != (size_t)*len) *len = 0;
    fclose(f);
    return p;
}

static int resolve(const char *name, uint8_t ip[4])
{
    uint8_t q[300];
    q[0] = 0;
    int n = (int)strlen(name);
    memcpy(q + 1, name, n);
    uint8_t a[16];
    int al = 0;
    int rc = request(206, q, n + 1, a, &al, 20000);
    if (rc == 0 && al == 4) memcpy(ip, a, 4);
    return rc;
}

// GET a file the way RSS.COM does: DNS, TCP_OPEN, SEND, STATE/RCV until closed
static int fetch(const char *host, const char *path, int tls, uint8_t *body, long *blen, int rcv_size)
{
    uint8_t ip[4];
    if (resolve(host, ip)) return -10;
    uint8_t o[11 + 64] = { 0 };
    memcpy(o, ip, 4);
    uint16_t port = tls ? 443 : 80;
    o[4] = (uint8_t)port; o[5] = (uint8_t)(port >> 8);
    o[6] = 0xff; o[7] = 0xff;           // any local port
    o[8] = 0; o[9] = 0;                 // user timeout
    o[10] = tls ? 4 : 0;                // active, transient, TLS
    int ol = 11;
    if (tls) { int hl = (int)strlen(host); memcpy(o + 11, host, hl + 1); ol = 11 + hl + 1; }
    uint8_t a[2100];
    int al;
    int rc = request(13, o, ol, a, &al, 60000);
    if (rc) { printf("  TCP_OPEN rc %d reason %d\n", rc, al ? a[0] : -1); return -20 - rc; }
    uint8_t conn = a[0];
    char req[512];
    int rl = snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: %s\r\n\r\n", path, host);
    uint8_t s[600] = { conn, 1 };
    memcpy(s + 2, req, rl);
    if ((rc = request(17, s, rl + 2, NULL, NULL, 10000))) return -40 - rc;
    // receive everything
    static uint8_t all[1 << 20];
    long got = 0;
    for (int spins = 0; spins < 200000; spins++)
    {
        uint8_t st[16];
        if ((rc = request(16, &conn, 1, st, &al, 5000))) return -60 - rc;
        int avail = st[2] | st[3] << 8;
        if (tls) CHECK(st[0] == 1, "TLS flag %d", st[0]);
        if (avail)
        {
            uint8_t r[3] = { conn, (uint8_t)rcv_size, (uint8_t)(rcv_size >> 8) };
            if ((rc = request(18, r, 3, a, &al, 5000))) return -80 - rc;
            CHECK(al >= 2 && al - 2 <= rcv_size, "RCV size %d", al);
            if (al > 2) { memcpy(all + got, a + 2, al - 2); got += al - 2; }
        }
        else if (st[1] == 7) break;
    }
    if ((rc = request(14, &conn, 1, NULL, NULL, 5000))) return -100 - rc;
    char *e = strstr((char *)all, "\r\n\r\n");
    if (!e) return -120;
    long hl = (long)((uint8_t *)e + 4 - all);
    memcpy(body, all + hl, got - hl);
    *blen = got - hl;
    return 0;
}

static void test_fetch(const char *file, int tls, int rcv)
{
    char path[256];
    snprintf(path, sizeof path, "/%s", file);
    static uint8_t body[1 << 20];
    long bl = 0, fl = 0;
    uint8_t *want = load(file, &fl);
    uint32_t t0 = ncm_net_now_ms();
    int rc = fetch("feeds.test", path, tls, body, &bl, rcv);
    uint32_t t1 = ncm_net_now_ms();
    CHECK(rc == 0, "%s %s: rc %d", tls ? "https" : "http", file, rc);
    if (!rc) CHECK(bl == fl && !memcmp(body, want, fl), "%s %s: %ld bytes, want %ld", tls ? "https" : "http", file, bl, fl);
    printf("  %-5s %-10s %6ld bytes, %u ms (receive %d)\n", tls ? "https" : "http", file, bl, t1 - t0, rcv);
    free(want);
}

int main(int argc, char **argv)
{
    if (argc > 1) host_files = argv[1];
    uint8_t a[2100];
    int al, rc;

    // presence, warm reset, version
    CHECK(expect_text('?', "OK"), "query");
    CHECK(expect_text('W', "Ready\r\n"), "warm reset");
    { ncm_esp_clear(); uint8_t c = 'V'; wr(&c, 1); int v0 = rd(2000), v1 = rd(2000), v2 = rd(2000);
      CHECK(v0 == 'V' && v1 == 1 && v2 == 6, "version %d %d %d", v0, v1, v2); }

    // the BIOS's start: auto clock settings
    ncm_esp_clear(); { uint8_t c = 'c'; wr(&c, 1); }
    CHECK(rd(2000) == 'c' && rd(2000) == 0 && rd(2000) == 0 && rd(2000) == 2, "autoclock header");
    rd(2000); rd(2000);

    // capabilities: TLS in the secondary flags
    uint8_t p = 4;
    rc = request(1, &p, 1, a, &al, 2000);
    CHECK(rc == 0 && al == 5 && (a[1] & 1), "capab 4: rc %d len %d", rc, al);
    p = 2;
    rc = request(1, &p, 1, a, &al, 2000);
    CHECK(rc == 0 && al == 6 && a[2] == 4, "capab 2: free %d", a[2]);

    rc = request(3, NULL, 0, a, &al, 2000);
    CHECK(rc == 0 && a[0] == 2, "net state %d", a[0]);
    p = 1;
    rc = request(2, &p, 1, a, &al, 2000);
    CHECK(rc == 0 && a[0] == 10 && a[3] == 2, "local ip");

    // DNS: a name, a dotted address, an unknown name
    uint8_t ip[4];
    CHECK(resolve("feeds.test", ip) == 0 && ip[0] == 10 && ip[3] == 2, "dns feeds.test");
    CHECK(resolve("192.168.137.5", ip) == 0 && ip[3] == 5, "dns dotted");
    CHECK(resolve("nothing.invalid", ip) == 8, "dns unknown: rc %d", resolve("nothing.invalid", ip));
    { uint8_t q[] = { 2, 'a', '.', 'b' }; CHECK(request(206, q, 4, a, &al, 2000) == 6, "dns ip only"); }

    // retry: the last answer again
    p = 1;
    request(2, &p, 1, a, &al, 2000);
    ncm_esp_clear(); { uint8_t c = 'r'; wr(&c, 1); }
    CHECK(rd(2000) == 2 && rd(2000) == 0 && rd(2000) == 0 && rd(2000) == 4, "retry header");
    CHECK(rd(2000) == 10, "retry data");
    for (int i = 0; i < 3; i++) rd(500);

    // feeds over http and https, small and full-size receives
    printf("fetches:\n");
    test_fetch("bbc.xml", 0, 256);
    test_fetch("guard.xml", 0, 2048);
    test_fetch("bbc.xml", 1, 256);
    test_fetch("many.xml", 1, 2048);
    test_fetch("guard.xml", 1, 256);
    test_fetch("dw.rdf", 1, 1024);

    // a missing file still reads to the end
    { static uint8_t b[4096]; long bl; CHECK(fetch("feeds.test", "/none.xml", 1, b, &bl, 512) == 0 && bl == 0, "404"); }

    // TLS refused: nothing listens on 444 -> NO_CONN, reason 19; plain to 81 -> reason 0
    {
        uint8_t o[11 + 12] = { 10, 0, 0, 2, 444 & 255, 444 >> 8, 0xff, 0xff, 0, 0, 4 };
        memcpy(o + 11, "feeds.test", 11);
        rc = request(13, o, 22, a, &al, 60000);
        CHECK(rc == 11 && al == 1 && a[0] == 19, "tls refused: rc %d reason %d", rc, al ? a[0] : -1);
        uint8_t o2[11] = { 10, 0, 0, 2, 81, 0, 0xff, 0xff, 0, 0, 0 };
        rc = request(13, o2, 11, a, &al, 60000);
        CHECK(rc == 11 && al == 1 && a[0] == 0, "tcp refused: rc %d", rc);
    }

    // invalid opens
    { uint8_t o[11] = { 0, 0, 0, 0, 80, 0, 0xff, 0xff, 0, 0, 0 }; CHECK(request(13, o, 11, a, &al, 2000) == 4, "zero ip"); }
    { uint8_t o[11] = { 10, 0, 0, 2, 80, 0, 0xff, 0xff, 0, 0, 1 }; CHECK(request(13, o, 11, a, &al, 2000) == 4, "passive with ip"); }

    // one TLS connection at a time; four connections in all; close all transient (0)
    {
        uint8_t o[23] = { 10, 0, 0, 2, 443 & 255, 443 >> 8, 0xff, 0xff, 0, 0, 4 };
        memcpy(o + 11, "feeds.test", 11);
        rc = request(13, o, 22, a, &al, 60000);
        CHECK(rc == 0, "tls open 1: rc %d", rc);
        rc = request(13, o, 22, a, &al, 60000);
        CHECK(rc == 9, "second tls: rc %d", rc);
        uint8_t o2[11] = { 10, 0, 0, 2, 80, 0, 0xff, 0xff, 0, 0, 0 };
        int ok = 0;
        for (int i = 0; i < 3; i++) ok += request(13, o2, 11, a, &al, 10000) == 0;
        CHECK(ok == 3, "three more: %d", ok);
        CHECK(request(13, o2, 11, a, &al, 10000) == 9, "a fifth");
        uint8_t z = 0;
        CHECK(request(15, &z, 1, NULL, NULL, 2000) == 0, "abort all");
        p = 2;
        request(1, &p, 1, a, &al, 2000);
        CHECK(a[2] == 4, "all free again: %d", a[2]);
    }

    // UDP to itself
    {
        uint8_t o[3] = { 0x39, 0x30, 1 };                       // port 12345
        rc = request(8, o, 3, a, &al, 2000);
        CHECK(rc == 0, "udp open %d", rc);
        uint8_t c = a[0];
        uint8_t s[7 + 5] = { c, 10, 0, 0, 2, 0x39, 0x30, 'h', 'e', 'l', 'l', 'o' };
        CHECK(request(11, s, 12, NULL, NULL, 2000) == 0, "udp send");
        for (int i = 0; i < 50; i++) pump();
        CHECK(request(10, &c, 1, a, &al, 2000) == 0 && a[2] == 1 && (a[3] | a[4] << 8) == 5, "udp state");
        uint8_t r[3] = { c, 0, 4 };
        rc = request(12, r, 3, a, &al, 2000);
        CHECK(rc == 0 && al == 11 && a[0] == 10 && !memcmp(a + 6, "hello", 5), "udp rcv rc %d len %d", rc, al);
        CHECK(request(12, r, 3, a, &al, 2000) == 3, "udp nothing left");
        CHECK(request(9, &c, 1, NULL, NULL, 2000) == 0, "udp close");
    }

    // a link without a lease: requests that need the network wait 10 s, then say so
    host_set_ip(0);
    ncm_usb_grace_ms = 60000;
    {
        uint32_t t0 = ncm_net_now_ms();
        uint8_t o[11] = { 10, 0, 0, 2, 80, 0, 0xff, 0xff, 0, 0, 0 };
        rc = request(13, o, 11, a, &al, 20000);
        CHECK(rc == 2 && ncm_net_now_ms() - t0 >= 9900, "open without network: rc %d after %u ms", rc, ncm_net_now_ms() - t0);
        CHECK(fake_esp_bytes == 0, "nothing to the ESP-01 yet");
    }
    // ... and when the lease does not come, the waiting request goes to the ESP-01
    ncm_usb_grace_ms = 3000;
    host_link = 0;
    { uint32_t t0 = ncm_net_now_ms(); while (ncm_net_now_ms() - t0 < 100) pump(); }
    host_link = 1;                      // the link (again): 3 s for a lease
    { uint32_t t0 = ncm_net_now_ms(); while (ncm_net_now_ms() - t0 < 700) pump(); }
    p = 1;
    {
        ncm_esp_status_t st;
        ncm_esp_get_status(&st);
        CHECK(!st.via_wifi, "USB while waiting for the lease");
    }
    int fb = fake_esp_bytes;
    rc = request(2, &p, 1, a, &al, 20000);
    CHECK(fake_esp_bytes == fb + 4, "the parked request went over whole: %d bytes", fake_esp_bytes - fb);
    CHECK(rc == 0 && al == 4 && a[0] == 9, "parked request answered by the ESP-01: rc %d ip %d", rc, a[0]);
    rc = request(3, NULL, 0, a, &al, 2000);
    CHECK(rc == 0 && a[0] == 0x77, "then the ESP-01: %02x", a[0]);
    host_set_ip(1);
    ncm_usb_grace_ms = 15000;
    { uint32_t t0 = ncm_net_now_ms(); while (ncm_net_now_ms() - t0 < 700) pump(); }
    rc = request(3, NULL, 0, a, &al, 2000);
    CHECK(rc == 0 && a[0] == 2, "the lease came: USB again (%02x)", a[0]);

    // the cable out: the ESP-01 at once; in again: USB after 500 ms without traffic
    {
        uint8_t o[11] = { 10, 0, 0, 2, 80, 0, 0xff, 0xff, 0, 0, 0 };
        CHECK(request(13, o, 11, a, &al, 10000) == 0, "a USB connection");
        host_link = 0;
        int before = fake_esp_bytes;
        CHECK(expect_text('?', "OK"), "query via the ESP-01");
        CHECK(fake_esp_bytes == before + 1, "it went to the ESP-01");
        rc = request(3, NULL, 0, a, &al, 2000);
        CHECK(rc == 0 && a[0] == 0x77, "net state via the ESP-01: %02x", a[0]);
        ncm_esp_status_t st;
        ncm_esp_get_status(&st);
        CHECK(st.via_wifi, "status: via the ESP-01");
        host_link = 1;
        { uint32_t t0 = ncm_net_now_ms(); while (ncm_net_now_ms() - t0 < 300) pump(); }
        rc = request(3, NULL, 0, a, &al, 2000);
        CHECK(rc == 0 && a[0] == 0x77, "still the ESP-01 within 500 ms");
        { uint32_t t0 = ncm_net_now_ms(); while (ncm_net_now_ms() - t0 < 700) pump(); }
        rc = request(3, NULL, 0, a, &al, 2000);
        CHECK(rc == 0 && a[0] == 2, "USB again: %02x", a[0]);
        p = 2;
        request(1, &p, 1, a, &al, 2000);
        CHECK(a[2] == 4, "the USB connection was dropped with the cable: free %d", a[2]);
    }
    CHECK(quick_rc('H') == 0, "hold");

    // a request cut short is forgotten after 250 ms
    {
        ncm_esp_clear();
        uint8_t h[4] = { 16, 0, 1 };
        wr(h, 3);
        uint32_t t0 = ncm_net_now_ms();
        while (ncm_net_now_ms() - t0 < 300) pump();
        CHECK(expect_text('?', "OK"), "after a timeout");
    }

    ncm_esp_status_t st;
    ncm_esp_get_status(&st);
    CHECK(st.tls_resumed >= 3, "TLS sessions resumed: %u of %u", st.tls_resumed, st.tls_opens);
    printf("TLS: %u opened, %u resumed\n", st.tls_opens, st.tls_resumed);
    printf("%d checks, %d failed; %u requests; lwIP heap max %u of %u\n", checks, fails, st.commands,
           (unsigned)lwip_stats.mem.max, (unsigned)lwip_stats.mem.avail);
    return fails != 0;
}
