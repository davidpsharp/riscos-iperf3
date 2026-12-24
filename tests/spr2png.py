#!/usr/bin/env python3
"""Turn a *ScreenSave sprite file (32bpp) into a PNG: spr2png.py <in> <out.png> [x,y,w,h]
A screen saved by RISC OS itself is one moment, so a window that's being redrawn isn't caught half way.
RISC OS port, copyright David Sharp 2026."""
import struct, subprocess, sys
d = open(sys.argv[1], 'rb').read()
first = struct.unpack_from('<I', d, 4)[0] - 4
w, h, lb, rb, img = struct.unpack_from('<5I', d, first + 16)
mode = struct.unpack_from('<I', d, first + 40)[0]
w = (w + 1) * 4; h += 1
assert rb == 31 and lb == 0, 'not a 32bpp sprite: mode &%X' % mode
order = 'BGR0' if mode >> 27 == 6 and mode & 0xC000 == 0x4000 else 'RGB0'
raw = bytearray(d[first + img:first + img + w * h])
raw[3::4] = b'\xff' * (len(raw) // 4)
if order == 'BGR0': raw[0::4], raw[2::4] = raw[2::4], raw[0::4]
crop = []
if len(sys.argv) > 3:
    x, y, cw, ch = sys.argv[3].split(','); crop = ['-crop', f'{cw}x{ch}+{x}+{y}', '+repage']
subprocess.run(['magick', '-size', f'{w//4}x{h}', '-depth', '8', 'rgba:-', *crop, '-alpha', 'off', sys.argv[2]], input=bytes(raw), check=True)
print(f'{w//4}x{h}, mode &{mode:X}, {order}')
