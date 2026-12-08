#!/bin/sh
# PicoVerse USB network adapter - by JZZY & CLAUDE 2026 (CC BY-NC-SA 4.0)
#
# Builds everything in bin/ from the sources here and the projects it builds on:
#   the firmware (LoadROM of msx-picoverse-public + firmware/loadrom-ncm.patch + firmware/ncm),
#   the WiFi BIOS with its patches (wifi-bios/), the LoadROM tool with both inside, the UF2s,
#   and the PicoVerse 2040's network-only firmware (firmware2040/).
#
# Needs: git, cmake, ninja, gcc, python3, arm-none-eabi-gcc (14.2), sjasmplus,
#        PICO_SDK_PATH (Raspberry Pi Pico SDK 2.3.1, with lib/lwip, lib/mbedtls),
#        PICO_EXTRAS_PATH (pico-extras); optional MINGW_GCC (x86_64-w64-mingw32-gcc) for the .exe.
#   ./build.sh            (work in ./work, results in ./bin)
#   ./build.sh test       (also the host test of the network code)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
W=${WORK:-$HERE/work}
OUT=$HERE/bin
SJASMPLUS=${SJASMPLUS:-sjasmplus}

PICOVERSE=https://github.com/cristianoag/msx-picoverse-public
PICOVERSE_COMMIT=d03ab8734a9e5584f1bf83382cfc96c53d9641a9
LIB_PICO_USB=https://github.com/Serialcomms/lib_pico_usb_Preview
LIB_PICO_USB_COMMIT=be15052fb6bbfc4442adee75fcdcdfa791f64cf2
FATFS=https://github.com/carlk3/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico
FATFS_COMMIT=d5e453404cdbfaa55ab30d285b6ab0b730e84a05

: "${PICO_SDK_PATH:?set PICO_SDK_PATH (Pico SDK 2.3.1)}"
: "${PICO_EXTRAS_PATH:?set PICO_EXTRAS_PATH (pico-extras)}"
mkdir -p "$W" "$OUT"

fetch() {   # fetch <url> <commit> <dir>
    [ -d "$3/.git" ] && return 0
    git init -q "$3"
    git -C "$3" remote add origin "$1"
    git -C "$3" fetch -q --depth 1 origin "$2"
    git -C "$3" checkout -q FETCH_HEAD
}
fetch "$PICOVERSE" "$PICOVERSE_COMMIT" "$W/picoverse"
fetch "$LIB_PICO_USB" "$LIB_PICO_USB_COMMIT" "$W/lib_pico_usb"
fetch "$FATFS" "$FATFS_COMMIT" "$W/fatfs"

# ---- the firmware
L=$W/picoverse/2350/software/loadrom.pio/pico/loadrom
if [ ! -d "$L/ncm" ]; then
    git -C "$W/picoverse" apply "$HERE/firmware/loadrom-ncm.patch"
fi
rm -rf "$L/ncm"
cp -r "$HERE/firmware/ncm" "$L/ncm"
mkdir -p "$L/lib"
ln -sfn "$W/fatfs" "$L/lib/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico"
ln -sfn "$W/lib_pico_usb" "$L/lib/lib_pico_usb"
cmake -S "$L" -B "$W/build" -G Ninja -DPICO_SDK_PATH="$PICO_SDK_PATH" \
      -DPICO_EXTRAS_PATH="$PICO_EXTRAS_PATH" -DCMAKE_BUILD_TYPE=Release -DPICOVERSE_NCM=ON >/dev/null
ninja -C "$W/build" | tail -4

# ---- the WiFi BIOS
"$SJASMPLUS" --nologo --raw="$W/rcvwin.bin" "$HERE/wifi-bios/rcvwin.asm" >/dev/null
"$SJASMPLUS" --nologo --raw="$W/banner.bin" "$HERE/wifi-bios/banner.asm" >/dev/null
python3 "$HERE/wifi-bios/patch_bios.py" "$W/picoverse/2350/software/wifi/bios/ESP8266P.rom" \
        "$W/rcvwin.bin" "$W/banner.bin" "$OUT/ESP8266P-NCM.ROM"

# ---- the LoadROM tool with both inside
T=$W/tool
rm -rf "$T"
cp -r "$W/picoverse/2350/software/loadrom.pio/tool/src" "$T"
python3 - "$W/build/loadrom.bin" "$OUT/ESP8266P-NCM.ROM" "$T" <<'EOF'
import sys
def hdr(path, name, data):
    with open(path, 'w') as f:
        f.write('unsigned char %s[] = {\n' % name)
        for i in range(0, len(data), 12):
            f.write('  ' + ', '.join('0x%02x' % b for b in data[i:i + 12]) + (',\n' if i + 12 < len(data) else '\n'))
        f.write('};\nunsigned int %s_len = %d;\n' % (name, len(data)))
hdr(sys.argv[3] + '/loadrom.h', '___pico_loadrom_dist_loadrom_bin', open(sys.argv[1], 'rb').read())
hdr(sys.argv[3] + '/esp8266p_rom.h', '______wifi_bios_ESP8266P_rom', open(sys.argv[2], 'rb').read())
EOF
gcc -O1 -w -DAPP_VERSION=\"v2.80-ncm\" "$T/loadrom.c" -o "$W/loadrom-ncm"
if [ -n "$MINGW_GCC" ]; then
    "$MINGW_GCC" -O1 -w -DAPP_VERSION=\"v2.80-ncm\" "$T/loadrom.c" -o "$OUT/loadrom-ncm.exe"
fi

# ---- the PicoVerse 2040: a network-only firmware with the BIOS inside
cmake -S "$HERE/firmware2040" -B "$W/build2040" -G Ninja -DPICO_SDK_PATH="$PICO_SDK_PATH" \
      -DLIB_PICO_USB_PATH="$W/lib_pico_usb" -DBIOS_ROM="$OUT/ESP8266P-NCM.ROM" -DCMAKE_BUILD_TYPE=Release >/dev/null
ninja -C "$W/build2040" | tail -4
cp "$W/build2040/picoverse2040_net.uf2" "$OUT/PICOVERSE2040-NCM-NETWORK.UF2"

# ---- the UF2s
(cd "$OUT" && "$W/loadrom-ncm" -s1 -w -o PICOVERSE-NCM-NEXTOR.UF2 >/dev/null &&
              "$W/loadrom-ncm" -m1 -w -o PICOVERSE-NCM-NEXTOR-MAPPER.UF2 >/dev/null)
ls -la "$OUT"

if [ "$1" = test ]; then
    sh "$HERE/firmware/ncm/test/run.sh" "$PICO_SDK_PATH" "$W/lib_pico_usb" "${FEEDS:-}"
fi
