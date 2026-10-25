"""VampireVeilDemo device tour: drives the ARM build in VXPEmu with real
keyboard messages and grabs the phone screen with PrintWindow.

Pen zones are deliberately absent here - VXPEmu has no mouse-to-pen path, so the
pad is judged by the host harness (tmp/veil_shots.c) instead. This pass exists to
answer the questions a host build cannot: does the 485 KB module load on the
device ABI, does the tilemap atlas survive the ARM byte order, and does the game
still answer the handset keys after a minute of play.

The splash self-advances 2.4 s after VM_MSG_CREATE, so the boot is sampled as a
burst of grabs instead of one timed shot; whichever frames still hold the title
screen are the evidence. ASCII output only (cp1252 console).
"""
import ctypes
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import tactics_emu_test as T
from PIL import ImageStat

T.VXP = (r"D:\MRE\VXPEngine\examples\VampireVeilDemo"
         r"\build-arm\main\vampire_veil.vxp")
T.OUT = r"D:\MRE\VXPEngine\tmp\veil_emu"

# The base module only maps the direction pad and 2-9; the veil flow also needs
# Enter (VM_KEY_OK) and 1 (VM_KEY_NUM1, the back key).
KEYS = dict(T.VK)
KEYS["RETURN"] = (0x0D, 0x1C, False)
KEYS["NP1"] = (0x31, 0x02, False)
KEYS["NP0"] = (0x30, 0x0B, False)

HWND = 0
PREV = [None]
STALL = [0]


def key_down(name):
    vk, sc, ext = KEYS[name]
    lp = 1 | (sc << 16) | (0x40000000 if ext else 0)
    user32 = ctypes.windll.user32
    user32.PostMessageW(HWND, T.WM_KEYDOWN, vk, ctypes.c_uint(lp).value)


def key_up(name):
    vk, sc, ext = KEYS[name]
    lp = 1 | (sc << 16) | (0x40000000 if ext else 0) | 0xC0000000
    user32 = ctypes.windll.user32
    user32.PostMessageW(HWND, T.WM_KEYUP, vk, ctypes.c_uint(lp & 0xFFFFFFFF).value)


def tap(name, hold=0.06):
    key_down(name)
    time.sleep(hold)
    key_up(name)
    time.sleep(0.02)


def hold(name, seconds):
    key_down(name)
    time.sleep(seconds)
    key_up(name)
    time.sleep(0.05)


def hold_two(a, b, seconds):
    key_down(a)
    key_down(b)
    time.sleep(seconds)
    key_up(b)
    key_up(a)
    time.sleep(0.05)


def shot(name, note=""):
    path = os.path.join(T.OUT, name + ".png")
    img = T.grab(HWND, path)
    if img is None:
        print("FAIL: empty client rect at %s" % name)
        return None
    motion = -1 if PREV[0] is None else T.diff(PREV[0], img)
    PREV[0] = img
    # A handset title screen always animates, so a pixel-identical grab across a
    # whole second means the VM is gone and PrintWindow is replaying its last
    # frame - vm_exit_app() looks exactly like a paused game from the outside.
    STALL[0] = 0 if motion else STALL[0] + 1
    if STALL[0] == 3:
        print("WARN: screen unchanged for %d grabs, the VM is probably dead"
              % STALL[0])
    print("%-16s motion %4d px  mean %5.1f  %s"
          % (name, motion, ImageStat.Stat(img.convert("RGB")).mean[0], note))
    return img


def wait_boot():
    """Poll until the layer actually shows something: a black client rect means
    the module is still loading and every later timing would be off."""
    for i in range(60):
        time.sleep(0.25)
        img = T.grab(HWND, os.path.join(T.OUT, "_boot.png"))
        if img is not None and ImageStat.Stat(img.convert("RGB")).mean[0] > 6.0:
            print("boot frame after %.2f s" % ((i + 1) * 0.25))
            return True
    print("WARN: screen stayed black for 15 s")
    return False


def launch():
    """Kill any live emulator, then bring this module up and wait for pixels.

    VXPEmu is single-instance: a stale process keeps serving whatever .vxp it
    already loaded, so every pass has to prove the window is gone before it can
    trust the frames it grabs.
    """
    os.makedirs(T.OUT, exist_ok=True)
    subprocess.call(["taskkill", "/IM", "VXPEmu.exe", "/F"],
                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(20):
        time.sleep(0.25)
        if not T.find_window():
            break
    time.sleep(1.0)
    st = os.stat(T.VXP)
    print("vxp %d bytes, mtime %s"
          % (st.st_size, time.strftime("%H:%M:%S", time.localtime(st.st_mtime))))
    t0 = time.time()
    subprocess.Popen([T.EMU, T.VXP, "--screen-only", "--autostart"])
    for _ in range(40):
        time.sleep(0.25)
        globals()["HWND"] = T.find_window()
        if HWND:
            break
    if not HWND:
        raise RuntimeError("emulator window not found")
    print("window %x after %.2f s" % (HWND, time.time() - t0))
    wait_boot()
    return t0


def main():
    t0 = launch()
    # Burst across the splash so at least one frame lands inside its 2.4 s life.
    for i in range(7):
        shot("boot_%d" % i, "splash/menu self-advance")
        time.sleep(0.28)

    tap("RETURN")
    time.sleep(0.7)
    shot("menu", "cursor on NIGHT HUNT")
    tap("NP8")
    time.sleep(0.35)
    shot("menu_down", "cursor moved to HOW TO PLAY")
    tap("RETURN")
    time.sleep(0.5)
    shot("help", "controls page")
    tap("RETURN")
    time.sleep(0.5)
    shot("menu_back", "back from help")

    tap("RETURN")
    time.sleep(0.9)
    shot("hunt_start", "first frames of the night hunt")
    for i in range(3):
        time.sleep(0.35)
        shot("anim_%d" % i, "attract-free world keeps animating")

    hold("RIGHT", 1.6)
    shot("run_east", "hero moved east, camera followed")
    tap("NP5")
    time.sleep(0.10)
    shot("whip_mid", "crescent inside the 70-200 ms active window")
    time.sleep(0.16)
    shot("whip_late", "swing over")
    tap("RETURN")
    time.sleep(0.16)
    shot("jump", "airborne pose (OK is the jump key)")
    time.sleep(0.6)

    hold_two("UP", "RIGHT", 5.0)
    shot("climb_east", "ladder traversal while running east")
    hold("RIGHT", 4.0)
    shot("deep_east", "9 s of eastbound play")

    tap("NP9")
    time.sleep(0.5)
    shot("pause", "PAUSED panel holds the last frame")
    tap("NP1")
    time.sleep(0.6)
    shot("menu_after_pause", "hunt abandoned, menu reached")
    tap("NP8")
    time.sleep(0.3)
    shot("menu_state", "cursor moved: keys still answered")

    print("grabs done in %.1f s" % (time.time() - t0))
    print("OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
