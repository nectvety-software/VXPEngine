"""Device pass 7: read the HUD's own paint-cost probe.

The game prints "MS n" at the bottom-left of every live frame, so the frame budget
is legible from a screenshot. This grabs the probe at several points of a real run
- village, crypt, ladder, court - and crops each one 4x into a single strip.

ASCII output only (cp1252 console).
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tactics_emu_test as T
import veil_emu_tour as V
from PIL import Image


def main():
    os.makedirs(T.OUT, exist_ok=True)
    V.launch()
    time.sleep(3.4)
    V.tap("RETURN")
    time.sleep(1.0)
    V.key_down("RIGHT")
    V.key_down("UP")
    marks = [1, 4, 8, 12, 16, 20, 24, 28]
    for i in range(marks[-1]):
        V.tap("NP5", 0.05)
        time.sleep(0.20)
        V.tap("RETURN", 0.34)
        time.sleep(0.25)
        if (i + 1) in marks:
            V.shot("f%02d_ms" % (i + 1), "paint probe at %.1f s" % ((i + 1) * 0.9))
    V.key_up("UP")
    V.key_up("RIGHT")

    tiles = []
    for i in marks:
        p = os.path.join(T.OUT, "f%02d_ms.png" % i)
        if os.path.exists(p):
            tiles.append((str(i), Image.open(p).convert("RGB").crop((0, 300, 70, 320))))
    if not tiles:
        print("FAIL: no probe frames")
        return 1
    S = 4
    w, h = 70 * S, 20 * S
    strip = Image.new("RGB", (len(tiles) * (w + 6) + 6, h + 20), (16, 16, 20))
    from PIL import ImageDraw
    d = ImageDraw.Draw(strip)
    for k, (label, im) in enumerate(tiles):
        x = 6 + k * (w + 6)
        strip.paste(im.resize((w, h), Image.NEAREST), (x, 18))
        d.text((x, 2), label + "s", fill=(230, 230, 230))
    strip.save(r"D:\MRE\VXPEngine\tmp\veil_ms_probe.png")
    print("wrote tmp/veil_ms_probe.png", strip.size)
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
