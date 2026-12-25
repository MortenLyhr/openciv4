#!/usr/bin/env python3
"""The largest picture of a Windows .ico whose pictures are PNGs (apps/oc4core/openciv4.ico is).

    ico_to_png.py <in.ico> <out.png>"""
import struct
import sys

data = open(sys.argv[1], 'rb').read()
count = struct.unpack('<HHH', data[:6])[2]
best = None
for i in range(count):
    w, h, _, _, _, _, size, offset = struct.unpack('<BBBBHHII', data[6 + 16 * i:22 + 16 * i])
    w = w or 256
    if data[offset:offset + 4] == b'\x89PNG' and (best is None or w > best[0]):
        best = (w, data[offset:offset + size])
if best is None:
    sys.exit('no PNG picture in ' + sys.argv[1])
open(sys.argv[2], 'wb').write(best[1])
