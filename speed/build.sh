#!/bin/sh
# SPEED.COM - by JZZY & CLAUDE 2026 (CC BY-NC-SA 4.0)
# speed.asm uses the MSX RSS reader's screen and network code (sys.asm, net.asm), so it is
# assembled next to them:   speed/build.sh   (needs git and sjasmplus)
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
W=${WORK:-$HERE/../work}/msx-rss-reader
[ -d "$W/.git" ] || git clone -q --depth 1 https://github.com/Jzzy-dev/msx-rss-reader "$W"
cp "$HERE/speed.asm" "$W/src/speed.asm"
cd "$W/src" && ${SJASMPLUS:-sjasmplus} --nologo --msg=war --raw="$HERE/../bin/SPEED.COM" speed.asm
