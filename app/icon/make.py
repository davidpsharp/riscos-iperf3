#!/usr/bin/env python3
"""Draw !iPerf3's icon and write !Sprites, !Sprites22 and !Sprites11.  Copyright David Sharp 2026.
The sprite layout follows riscos-kb's lesson of 2026-12-20 (a size for each kind of mode)."""
import os, struct
from PIL import Image, ImageDraw
HERE = os.path.dirname(os.path.abspath(__file__)); APP = os.path.join(HERE, '..', '!iPerf3')
N = 1088
im = Image.new('RGBA', (N, N), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
d.rounded_rectangle((24, 56, N - 24, N - 56), 150, fill=(148, 170, 200, 255))
d.rounded_rectangle((56, 88, N - 56, N - 88), 122, fill=(11, 22, 42, 255))
for y in (350, 560, 770): d.rectangle((130, y - 9, N - 130, y + 9), fill=(38, 56, 86, 255))
def curve(p, k=24):
    out = []
    for i in range(len(p) - 1):
        for j in range(k):
            t = j / k; s = t * t * (3 - 2 * t)
            out.append((p[i][0] + (p[i + 1][0] - p[i][0]) * t, p[i][1] + (p[i + 1][1] - p[i][1]) * s))
    return out + [p[-1]]
a = curve([(130, 800), (330, 430), (540, 560), (760, 270), (958, 330)])
g = Image.new('RGBA', (N, N), (0, 0, 0, 0)); gd = ImageDraw.Draw(g)
gd.polygon(a + [(958, 890), (130, 890)], fill=(56, 189, 248, 105)); im.alpha_composite(g)
def thick(p, w, c):
    for x, y in curve(p, 160): d.ellipse((x - w, y - w, x + w, y + w), fill=c)
thick([(130, 860), (360, 730), (600, 780), (800, 610), (958, 650)], 34, (251, 146, 60, 255))
thick([(130, 800), (330, 430), (540, 560), (760, 270), (958, 330)], 44, (56, 189, 248, 255))
im.save(os.path.join(HERE, 'icon.png'))
def sprite(name, w, h, dx, dy):
    q = im.convert('RGBa').resize((w, h), Image.LANCZOS).convert('RGBA'); px = q.load()
    img, mask = bytearray(), bytearray()
    for y in range(h):
        row = bytearray((w + 31) // 32 * 4)
        for x in range(w):
            r, g, b, al = px[x, y]
            img += struct.pack('<I', r | g << 8 | b << 16)
            if al > 127: row[x >> 3] |= 1 << (x & 7)
        mask += row
    return struct.pack('<i12siiiiiii', 44 + len(img) + len(mask), name.encode().ljust(12, b'\0'), w - 1, h - 1, 0, 31, 44, 44 + len(img),
                       6 << 27 | dy << 14 | dx << 1 | 1) + bytes(img) + bytes(mask)
def save(leaf, *s):
    body = b''.join(s); open(os.path.join(APP, leaf), 'wb').write(struct.pack('<iii', len(s), 16, 16 + len(body)) + body)
save('!Sprites,ff9', sprite('!iperf3', 34, 17, 90, 45), sprite('sm!iperf3', 18, 9, 90, 45))
save('!Sprites22,ff9', sprite('!iperf3', 34, 34, 90, 90), sprite('sm!iperf3', 18, 18, 90, 90))
save('!Sprites11,ff9', sprite('!iperf3', 68, 68, 180, 180), sprite('sm!iperf3', 36, 36, 180, 180))
