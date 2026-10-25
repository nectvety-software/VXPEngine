"""Dump single VampireVeilDemo harness frames full-size so the eye can judge
them, plus a cheap per-frame statistic (how much of the play area is lit at all)
that separates "the hero was never blitted" from "the sheet was downsampled"."""
import array
import os
import re
import sys

from PIL import Image

W, H = 240, 320
DIR = "tmp/vshots"
OUT = "tmp/vone"


def load565(path):
    src = array.array("H", open(path, "rb").read())
    out = bytearray(len(src) * 3)
    for i, v in enumerate(src):
        r, g, b = (v >> 11) & 31, (v >> 5) & 63, v & 31
        o = i * 3
        out[o] = (r << 3) | (r >> 2)
        out[o + 1] = (g << 2) | (g >> 3)
        out[o + 2] = (b << 3) | (b >> 2)
    return Image.frombytes("RGB", (W, H), bytes(out))


def tag_of(path):
    return re.match(r"\d+_(.+)\.565$", os.path.basename(path)).group(1)


os.makedirs(OUT, exist_ok=True)
by_tag = {}
for p in os.listdir(DIR):
    if p.endswith(".565"):
        by_tag[tag_of(p)] = os.path.join(DIR, p)

for arg in sys.argv[1:]:
    img = load565(by_tag[arg])
    img.save(os.path.join(OUT, arg + ".png"))
    px = img.load()
    lit = set()
    bright = 0
    for y in range(60, 250):
        for x in range(0, W):
            r, g, b = px[x, y]
            if (r | g | b) > 90:
                bright += 1
            lit.add((r >> 3, g >> 3, b >> 3))
    print("%-18s lit_px=%5d colors=%4d" % (arg, bright, len(lit)))
