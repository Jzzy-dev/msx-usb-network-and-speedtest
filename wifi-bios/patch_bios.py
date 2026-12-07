#!/usr/bin/env python3
# PicoVerse USB network adapter - by JZZY & CLAUDE 2026 (CC BY-NC-SA 4.0)
# ESP8266P.ROM (the PicoVerse WiFi BIOS by Oduvaldo Pavan Junior) -> ESP8266P-NCM.ROM:
#   rcvwin.bin at 6C00h: TCP_RCV copies with LDIR from the firmware's read window (7000h-77FFh)
#   banner.bin at 6C80h: the boot screen's credit line, and the redraw two lines lower
# Both go into the RET padding after the BIOS's code; every patched spot is checked first.
#   patch_bios.py ESP8266P.rom rcvwin.bin banner.bin ESP8266P-NCM.ROM
import sys
rom, rcv, ban, out = sys.argv[1:5]
a = bytearray(open(rom, 'rb').read())
assert len(a) == 16384, 'not a 16 KB ROM'
def put(addr, data):
    o = addr - 0x4000
    assert all(x == 0xC9 for x in a[o:o + len(data)]), 'not free at %04X' % addr
    a[o:o + len(data)] = data
def word(at, old, new):                     # "ld hl,nn" at a ROM address
    o = at - 0x4000
    assert a[o:o + 3] == bytes([0x21, old & 255, old >> 8]), 'unexpected code at %04X' % at
    a[o + 1], a[o + 2] = new & 255, new >> 8
r = open(rcv, 'rb').read()
b = open(ban, 'rb').read()
put(0x6C00, r)
o = 0x5855 - 0x4000                         # TCP_RCV: "ld b,e / dec de / inc d" -> jp 6C00h
assert a[o:o + 3] == bytes([0x43, 0x1B, 0x14]), 'unexpected code at 5855'
a[o:o + 3] = bytes([0xC3, 0x00, 0x6C])
put(0x6C80, b)
nxt = 0x6C80 + b.index(bytes([11, 10]))
word(0x40B5, 0x5E0D, 0x6C80)                # WELCOME_SF (power on)
word(0x4276, 0x5E0D, 0x6C80)                # WELCOME_SF (setup)
word(0x4285, 0x5E73, nxt)                   # WELCOME_NEXT
open(out, 'wb').write(a)
print('%s: receive window and boot line patched' % out)
