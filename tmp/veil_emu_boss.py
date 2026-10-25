"""Vampire Veil device pass 2: the ladder route east and the Stone Warden.

Pass 1 (tmp/veil_emu_tour.py) proved the screens; its menu presses landed in the
hunt because the splash self-advances, so this pass waits out the 2.4 s title
first and then walks the whole help -> hunt -> boss -> verdict chain.

VXPEmu has no mouse-to-pen path, so the jump here is the OK key rather than a sky
tap. That is safe only while the hunt is live: the verdict screen reads the same
key as confirm, so every key is released before the death animation ends.

ASCII output only (cp1252 console).
"""
import os
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tactics_emu_test as T
import veil_emu_tour as V


def main():
    os.makedirs(T.OUT, exist_ok=True)
    V.launch()
    # The splash gives way to the menu 2.4 s after the app is created.
    time.sleep(3.4)
    V.shot("b00_menu", "splash already advanced")
    # NP2 is DOWN. The first pass used NP8 here and hit LEAVE THE VEIL instead:
    # row 0 wraps upward to the last item, and confirming that quits the app, so
    # every later grab was a stale frame of a dead VM.
    V.tap("NP2")
    time.sleep(0.35)
    V.shot("b01_menu_help", "cursor on HOW TO PLAY")
    V.tap("RETURN")
    time.sleep(0.45)
    V.shot("b02_help", "controls page on device")
    V.tap("RETURN")
    time.sleep(0.45)
    V.shot("b03_menu_back", "back from help")
    V.tap("NP8")
    time.sleep(0.3)
    V.tap("RETURN")
    time.sleep(1.0)
    V.shot("b04_hunt", "night hunt live")

    # --- the ladder route east -------------------------------------------
    # RIGHT and UP stay held: the mover grabs a ladder column the instant it
    # touches one, which is the only way a blind bot clears the spike trench.
    V.key_down("RIGHT")
    V.key_down("UP")
    for i in range(38):
        time.sleep(0.52)
        V.tap("NP5", 0.05)
        if i % 5 == 4:
            V.shot("b05_run_%02d" % i, "traversal %.1f s" % ((i + 1) * 0.6))
    V.key_up("UP")
    V.shot("b06_court", "UP released at the east court")

    # --- the Warden -------------------------------------------------------
    for i in range(8):
        V.tap("NP5", 0.05)
        time.sleep(0.40)
        V.shot("b07_warden_%d" % i, "fight sample")
    V.key_up("RIGHT")
    time.sleep(1.8)
    V.shot("b08_verdict", "death animation over")
    time.sleep(0.4)
    V.shot("b09_verdict_b", "verdict holds")
    V.tap("RETURN")
    time.sleep(0.6)
    V.shot("b10_menu_after", "menu, with the run recorded")
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
