"""Vampire Veil device pass 3: reach the Stone Warden with keyboard jumps.

Pass 2 got the bot to the crypt wall and pinned it there for the rest of the run
(score frozen at 0095, only the owls moving). The host harness clears that wall
with a pen tap on the sky, and VXPEmu has no mouse-to-pen path, so the same hop
has to come from the jump key here.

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
    time.sleep(3.4)                 # the splash hands over to the menu at 2.4 s
    V.shot("c00_menu", "menu reached, cursor on NIGHT HUNT")
    V.tap("RETURN")
    time.sleep(1.0)
    V.shot("c01_hunt", "hunt live")

    V.key_down("RIGHT")
    V.key_down("UP")
    for i in range(46):
        # A whip press and a jump press per half second: the swing itself costs
        # 390 ms, so anything faster is thrown away by the combat module.
        V.tap("NP5", 0.05)
        time.sleep(0.20)
        V.tap("RETURN", 0.10)
        time.sleep(0.24)
        if i % 6 == 5:
            V.shot("c02_run_%02d" % i, "traversal %.1f s" % ((i + 1) * 0.64))
    V.key_up("UP")
    V.shot("c03_court", "UP released")

    for i in range(10):
        V.tap("NP5", 0.05)
        time.sleep(0.20)
        V.tap("RETURN", 0.08)
        time.sleep(0.22)
        V.shot("c03_boss_%d" % i, "court sample")
    V.key_up("RIGHT")
    time.sleep(1.8)
    V.shot("c04_verdict", "verdict")
    time.sleep(0.5)
    V.tap("RETURN")
    time.sleep(0.6)
    V.shot("c05_menu", "menu with the run recorded")
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
