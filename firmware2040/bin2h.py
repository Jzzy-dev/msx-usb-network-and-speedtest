#!/usr/bin/env python3
# bin2h.py <file> <name> <out.h> - a file as a C array (PicoVerse 2040 USB network, by JZZY & CLAUDE 2026)
import sys
d = open(sys.argv[1], 'rb').read()
with open(sys.argv[3], 'w') as f:
    f.write('static const unsigned char %s[%d] = {\n' % (sys.argv[2], len(d)))
    for i in range(0, len(d), 16):
        f.write('  ' + ', '.join('0x%02x' % b for b in d[i:i + 16]) + ',\n')
    f.write('};\n')
