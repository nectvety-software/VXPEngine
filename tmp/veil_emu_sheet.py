"""Contact sheet for the Vampire Veil device tour (tmp/veil_emu/*.png).

PrintWindow grabs the whole phone client area, so the 240x320 frames are downscaled
only slightly; labels are the file names, grouped in tour order. ASCII output.
"""
import glob
import os

from PIL import Image, ImageDraw

OUT = r"D:\MRE\VXPEngine\tmp\veil_emu"
SHEET = r"D:\MRE\VXPEngine\tmp\veil_sheet_emu.png"
SCALE = 2
COLS = 5
PAD, LABEL = 6, 16

order = ["boot_0", "boot_2", "boot_4", "boot_5", "boot_6",
         "menu", "menu_down", "help", "menu_back", "hunt_start",
         "anim_1", "run_east", "whip_mid", "whip_late", "jump",
         "climb_east", "deep_east", "pause", "menu_after_pause", "menu_state"]
files = {os.path.basename(p)[:-4]: p for p in glob.glob(os.path.join(OUT, "*.png"))}
names = [n for n in order if n in files]

w, h = 240 * SCALE, 320 * SCALE
rows = (len(names) + COLS - 1) // COLS
sheet = Image.new("RGB", (COLS * (w + PAD) + PAD, rows * (h + LABEL + PAD) + PAD), (16, 16, 20))
draw = ImageDraw.Draw(sheet)
for i, name in enumerate(names):
    img = Image.open(files[name]).convert("RGB")
    if img.size != (240, 320):
        img = img.resize((240, 320), Image.NEAREST)
    img = img.resize((w, h), Image.NEAREST)
    cx, cy = i % COLS, i // COLS
    x = PAD + cx * (w + PAD)
    y = PAD + cy * (h + LABEL + PAD)
    sheet.paste(img, (x, y + LABEL))
    draw.text((x + 2, y + 2), name, fill=(230, 230, 230))
sheet.save(SHEET)
print("wrote", SHEET, sheet.size, "frames", len(names))
missing = [n for n in order if n not in files]
print("missing:", ",".join(missing) if missing else "none")
