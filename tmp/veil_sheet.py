"""Turn the VampireVeilDemo host harness's raw RGB565 dumps into labelled contact
sheets, grouped by screen so each sheet stays readable at 2x: the attract title,
the menu and help page, the hunter's states, the pen pad, and the long run east
that has to cross the terrace, trench, ledges, crypt wall and chasm. Judged by
eye, like the sprite sheets."""
import array
import glob
import os
import re
from collections import OrderedDict

from PIL import Image, ImageDraw, ImageFont

SCALE = 2
W, H = 240, 320
BG = (18, 20, 28)
LABEL_H = 15
GUTTER = 6
PER_SHEET = 12
DIR = "tmp/vshots"

# Prefix families, in the order the harness produces them. The run is one long
# film strip, so it splits across sheets four frames at a time.
GROUPS = OrderedDict([
    ("title", ["splash"]),
    ("menu", ["menu_", "help_"]),
    ("hero", ["game_start", "hero_", "whip_", "whipr_"]),
    ("pen", ["mp_earned", "pen_"]),
    ("run", ["run_"]),
    ("boss", ["warden_"]),
    ("end", ["verdict_", "hunt_restart", "pause", "quit"]),
])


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


def index(p):
    return int(re.match(r"(\d+)_", os.path.basename(p)).group(1))


files = sorted(glob.glob(os.path.join(DIR, "*.565")), key=index)
by_tag = {re.match(r"\d+_(.+)\.565$", os.path.basename(p)).group(1): p for p in files}

taken, plan = set(), []
for name, prefixes in GROUPS.items():
    tags = [t for t in by_tag if t not in taken and
            any(t.startswith(p) for p in prefixes)]
    tags.sort(key=lambda t: index(by_tag[t]))
    taken.update(tags)
    step = PER_SHEET if name != "run" else 8
    for i in range(0, len(tags), step):
        plan.append(("%s_%d" % (name, i // step) if len(tags) > step else name,
                     tags[i:i + step]))

missing = sorted(set(by_tag) - taken, key=lambda t: index(by_tag[t]))
if missing:
    print("UNGROUPED:", ",".join(missing))

font = ImageFont.load_default()
for name, tags in plan:
    cols = 4 if len(tags) > 4 else max(1, len(tags))
    rows = (len(tags) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * (W * SCALE + GUTTER) + GUTTER,
                              rows * (H * SCALE + LABEL_H + GUTTER) + GUTTER), BG)
    draw = ImageDraw.Draw(sheet)
    for i, tag in enumerate(tags):
        img = load565(by_tag[tag]).resize((W * SCALE, H * SCALE), Image.NEAREST)
        x = GUTTER + (i % cols) * (W * SCALE + GUTTER)
        y = GUTTER + (i // cols) * (H * SCALE + LABEL_H + GUTTER)
        sheet.paste(img, (x, y))
        draw.text((x + 3, y + H * SCALE + 3), tag, fill=(205, 210, 228), font=font)
    path = "tmp/veil_sheet_%s.png" % name
    sheet.save(path)
    print("sheet %-24s %s  %d panels" % (os.path.basename(path), sheet.size, len(tags)))
print("total %d frames" % len(files))
