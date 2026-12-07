#!/bin/sh
# PicoVerse USB network adapter - by JZZY & CLAUDE 2026 (CC BY-NC-SA 4.0)
# Host test of ncm_esp.c: lwIP, mbedTLS and the emulator built for this PC, and test_esp
# speaking the ESP protocol to it like the MSX's WiFi BIOS. The feeds come from the RSS
# reader's test fixtures.
#   test/run.sh <pico-sdk> <lib_pico_usb> <folder with feeds>
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
SDK=${1:-$PICO_SDK_PATH}
LPU=${2:-$HERE/../../lib/lib_pico_usb}
FILES=${3:-}
if [ -z "$FILES" ] || [ ! -d "$FILES" ]; then
    # made-up feeds of the sizes the test wants (its names are those of the RSS reader's fixtures)
    FILES=${TMPDIR:-/tmp}/ncm_esp_feeds
    mkdir -p "$FILES"
    python3 - "$FILES" <<'PY'
import sys, random
random.seed(1)
for name, size in (("bbc.xml", 17900), ("guard.xml", 41134), ("many.xml", 31393), ("dw.rdf", 3952)):
    words = ["MSX", "PicoVerse", "network", "cable", "story", "news", "the", "and", "Z80", "feed"]
    t = '<?xml version="1.0"?><rss><channel><title>Test</title>'
    while len(t) < size - 40:
        t += "<item><title>" + " ".join(random.choice(words) for _ in range(8)) + "</title></item>"
    t = (t + "</channel></rss>")[:size]
    open(sys.argv[1] + "/" + name, "w").write(t)
PY
fi
L=$SDK/lib/lwip
M=$SDK/lib/mbedtls
OUT=${TMPDIR:-/tmp}/ncm_esp_test
mkdir -p "$OUT/obj"
# mbedTLS once (slow), the rest every time
if [ ! -f "$OUT/libmbed.a" ] || [ "$HERE/host_mbedtls_config.h" -nt "$OUT/libmbed.a" ] || [ "$HERE/../mbedtls_config.h" -nt "$OUT/libmbed.a" ]; then
    rm -f "$OUT"/obj/*.o
    for f in "$M"/library/*.c; do
        cc -c -O1 -w -I"$HERE" -I"$M/include" -I"$M/library" -DNCM_ESP_HOST \
           -DMBEDTLS_CONFIG_FILE='"host_mbedtls_config.h"' "$f" -o "$OUT/obj/$(basename "$f" .c).o" &
    done
    wait
    ar rcs "$OUT/libmbed.a" "$OUT"/obj/*.o
fi
cc -std=gnu11 -g -O1 -Wall -Wno-unused-parameter -Wno-unused-function -fsanitize=address,undefined \
   -DNCM_ESP_HOST -DPICO_USB_HOST_TEST=1 -DPICO_USB_NCM_LWIP_ADDRESSING=2 \
   -DPICO_USB_NCM_LWIPOPTS_EXTRA='"host_lwipopts_extra.h"' -DMBEDTLS_CONFIG_FILE='"host_mbedtls_config.h"' \
   -I"$HERE" -I"$HERE/.." -I"$LPU/lib_pico_usb/lwip" -I"$LPU/lib_pico_usb/include" -I"$LPU/test/host/stubs" \
   -I"$L/src/include" -I"$L/src/apps/altcp_tls" -I"$M/include" \
   "$HERE/../ncm_esp.c" "$HERE/host_net.c" "$HERE/test_esp.c" \
   "$L"/src/core/*.c "$L"/src/core/ipv4/*.c "$L/src/netif/ethernet.c" \
   "$SDK/src/rp2_common/pico_lwip/altcp_tls_mbedtls.c" "$L/src/apps/altcp_tls/altcp_tls_mbedtls_mem.c" \
   "$OUT/libmbed.a" -o "$OUT/test_esp"
"$OUT/test_esp" "$FILES"
