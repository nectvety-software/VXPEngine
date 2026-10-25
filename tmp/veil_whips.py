"""Whip-swing filmstrip: the 12 sampled frames cropped around the hero so the
crescent can be judged against the 70/130/190 ms attack windows."""
import sys
from PIL import Image

PREFIX = sys.argv[1] if len(sys.argv) > 1 else "whip"
SRC = "tmp/vshots"
OUT = "tmp/vone/whips_%s.png" % PREFIX
CW, CH, S = 80, 44, 3

import array
import glob


def path(k):
    return glob.glob(f'{SRC}/*_{PREFIX}_s{k:02d}.565')[0]


def load(k):
    src = array.array("H", open(path(k), 'rb').read())
    out = bytearray(len(src) * 3)
    for i, v in enumerate(src):
        r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
        o = i * 3
        out[o] = (r << 3) | (r >> 2)
        out[o + 1] = (g << 2) | (g >> 3)
        out[o + 2] = (b << 3) | (b >> 2)
    return Image.frombytes("RGB", (240, 320), bytes(out))


def centroid(img):
    px = img.load()
    pts = [(x, y) for y in range(60, 250) for x in range(240)
           if px[x, y][0] > 140 and px[x, y][1] < 80 and px[x, y][2] < 90]
    if not pts:
        return 46, 208
    return sum(p[0] for p in pts) // len(pts), sum(p[1] for p in pts) // len(pts)


sheet = Image.new('RGB', (4 * CW * S + 20, 3 * CH * S + 16), (16, 18, 26))
for k in range(12):
    img = load(k)
    cx, cy = centroid(img)
    x0 = max(0, min(240 - CW, cx - CW // 2))
    y0 = max(0, min(320 - CH, cy - CH // 2))
    crop = img.crop((x0, y0, x0 + CW, y0 + CH)).resize((CW * S, CH * S), Image.NEAREST)
    sheet.paste(crop, (6 + (k % 4) * (CW * S + 2), 6 + (k // 4) * (CH * S + 2)))
sheet.save(OUT)
print(OUT, sheet.size)
