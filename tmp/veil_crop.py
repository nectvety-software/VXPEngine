"""Crop one region out of several harness frames and stack them at 6x so a pose
or a few pixels of travel is actually visible."""
import os
import sys

from PIL import Image

OUT = "tmp/vone"
REGION = tuple(int(v) for v in sys.argv[1].split(","))
TAGS = sys.argv[2:]
SCALE = 6

w = REGION[2] - REGION[0]
h = REGION[3] - REGION[1]
sheet = Image.new("RGB", (len(TAGS) * (w * SCALE + 4) + 4, h * SCALE + 18), (16, 18, 26))
x = 4
for tag in TAGS:
    img = Image.open(os.path.join(OUT, tag + ".png"))
    img.crop(REGION).resize((w * SCALE, h * SCALE), Image.NEAREST)
    sheet.paste(img.crop(REGION).resize((w * SCALE, h * SCALE), Image.NEAREST), (x, 16))
    x += w * SCALE + 4
sheet.save(os.path.join(OUT, "crop.png"))
print(sheet.size)
