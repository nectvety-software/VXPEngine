"""Vampire Veil device pass 4: the host bot's exact cadence, driven by keys.

Pass 3 jumped twice as often as the host harness and for a shorter hold, and the
hero died of hazard knockback on the crypt ledges before the Warden. This copies
the 792 ms cycle that the host bot clears the whole map with: whip press at 0 and
429 ms, a 165 ms hop at 200 ms, RIGHT and UP held the entire time so every ladder
is grabbed automatically.

UP is released before the court block. Held through a death it also walks the menu
cursor into LEAVE THE VEIL, and pass 3 quit the app that way.

The mean-luminance guard is the only state the harness can read from outside: the
verdict and pause panels scrim the whole screen down to ~20, live play never drops
below 36, so a low grab means the run is over and further taps would only navigate
menus.

ASCII output only (cp1252 console).
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tactics_emu_test as T
import veil_emu_tour as V
from PIL import ImageStat


def mean(img):
    return ImageStat.Stat(img.convert("RGB")).mean[0]


def cycle(hop):
    """One ~792 ms host-bot cycle. `hop` is how long the jump key stays down:
    the mover gives a variable-height leap, and the host harness's pen tap is a
    full one, so a short key hop drops the hero into the trench it should clear."""
    V.key_down("NP5")
    time.sleep(0.07)
    V.key_up("NP5")
    time.sleep(0.13)
    V.key_down("RETURN")
    time.sleep(hop)
    V.key_up("RETURN")
    time.sleep(max(0.0, 0.23 - hop))
    V.key_down("NP5")
    time.sleep(0.07)
    V.key_up("NP5")
    time.sleep(0.30)


def main():
    hop = float(sys.argv[1]) if len(sys.argv) > 1 else 0.17
    os.makedirs(T.OUT, exist_ok=True)
    print("hop %.2f s" % hop)
    V.launch()
    time.sleep(3.4)
    V.shot("d00_menu", "menu, cursor on NIGHT HUNT")
    V.tap("RETURN")
    time.sleep(1.0)
    V.shot("d01_hunt", "hunt live")

    V.key_down("RIGHT")
    V.key_down("UP")
    dead = False
    for i in range(30):
        cycle(hop)
        if i % 4 == 3:
            img = V.shot("d02_run_%02d" % i, "traversal %.1f s" % ((i + 1) * 0.79))
            if img is not None and mean(img) < 30:
                print("  run ended early at %.1f s" % ((i + 1) * 0.79))
                dead = True
                break
    V.key_up("UP")
    if not dead:
        V.shot("d03_court", "UP released at the court")
        for i in range(12):
            V.tap("NP5", 0.05)
            time.sleep(0.20)
            img = V.shot("d04_boss_%02d" % i, "court sample")
            if img is not None and mean(img) < 30:
                dead = True
                break
    V.key_up("RIGHT")
    time.sleep(1.6)
    V.shot("d05_verdict", "verdict after the death animation")
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
