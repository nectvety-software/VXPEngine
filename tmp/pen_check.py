"""Verify VXPEmu mouse input reaches MRE pen events (TAP then RELEASE).

Boots Surface2DLab, grabs the framebuffer, clicks the bottom panel (which the
app toggles clip on for a TAP), and checks the clip state changed exactly once:
a duplicated TAP from the RELEASE event would toggle it back.
"""
import ctypes
import os
import subprocess
import sys
import time

from PIL import Image

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32
try:
    ctypes.windll.shcore.SetProcessDpiAwareness(2)
except Exception:
    user32.SetProcessDPIAware()

EMU = r"D:\MRE\VXPEmu\build-new\VXPEmu.exe"
VXP = r"D:\MRE\VXPEngine\examples\Surface2DLab\build-arm\main\surface2d_lab.vxp"
OUT = r"D:\MRE\VXPEngine\tmp\pen_check"
TITLE = "VXPEmu Screen"

MOUSEEVENTF_LEFTDOWN, MOUSEEVENTF_LEFTUP = 0x0002, 0x0004


class RECT(ctypes.Structure):
    _fields_ = [("l", ctypes.c_long), ("t", ctypes.c_long),
                ("r", ctypes.c_long), ("b", ctypes.c_long)]


class POINT(ctypes.Structure):
    _fields_ = [("x", ctypes.c_long), ("y", ctypes.c_long)]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", ctypes.c_uint32), ("biWidth", ctypes.c_long),
                ("biHeight", ctypes.c_long), ("biPlanes", ctypes.c_uint16),
                ("biBitCount", ctypes.c_uint16), ("biCompression", ctypes.c_uint32),
                ("biSizeImage", ctypes.c_uint32), ("bxpp", ctypes.c_long),
                ("bypp", ctypes.c_long), ("biClrUsed", ctypes.c_uint32),
                ("biClrImportant", ctypes.c_uint32)]


def find_window():
    return user32.FindWindowW(None, TITLE)


def grab(hwnd, path):
    rc = RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rc))
    w, h = rc.r - rc.l, rc.b - rc.t
    if w <= 0 or h <= 0:
        return None
    hwnd_dc = user32.GetWindowDC(hwnd)
    mem_dc = gdi32.CreateCompatibleDC(hwnd_dc)
    bmp = gdi32.CreateCompatibleBitmap(hwnd_dc, w, h)
    gdi32.SelectObject(mem_dc, bmp)
    user32.PrintWindow(hwnd, mem_dc, 2)
    hdr = BITMAPINFOHEADER()
    hdr.biSize = ctypes.sizeof(hdr)
    hdr.biWidth, hdr.biHeight, hdr.biPlanes = w, -h, 1
    hdr.biBitCount, hdr.biCompression = 32, 0
    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mem_dc, bmp, 0, h, buf, ctypes.byref(hdr), 0)
    img = Image.frombytes("RGBA", (w, h), buf, "raw", "BGRA")
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mem_dc)
    user32.ReleaseDC(hwnd, hwnd_dc)
    dev = img.convert("RGB").resize((240, 320), Image.NEAREST)
    dev.save(path)
    return dev


def click(hwnd, x, y):
    rc = RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rc))
    width, height = rc.r - rc.l, rc.b - rc.t
    user32.SetWindowPos(hwnd, -1, 0, 0, 0, 0, 0x0001 | 0x0002)
    user32.SetForegroundWindow(hwnd)
    point = POINT(x * width // 240, y * height // 320)
    user32.ClientToScreen(hwnd, ctypes.byref(point))
    restore = POINT()
    user32.GetCursorPos(ctypes.byref(restore))
    user32.SetCursorPos(point.x, point.y)
    time.sleep(0.15)
    user32.mouse_event(MOUSEEVENTF_LEFTDOWN, 0, 0, 0, 0)
    time.sleep(0.12)
    user32.mouse_event(MOUSEEVENTF_LEFTUP, 0, 0, 0, 0)
    time.sleep(0.45)
    user32.SetCursorPos(restore.x, restore.y)


def grid_row(img, y=236):
    """Bright pixels on the strip below the viewport: only the unclipped grid
    reaches this row, so the count jumps from ~50 to ~235 when clip turns off."""
    px = img.load()
    return sum(1 for x in range(240) if max(px[x, y]) >= 60)


def main():
    os.makedirs(OUT, exist_ok=True)
    if not (os.path.isfile(EMU) and os.path.isfile(VXP)):
        print("FAIL: missing emulator or artifact")
        return 1
    subprocess.call(["taskkill", "/IM", "VXPEmu.exe", "/F"],
                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.2)
    proc = subprocess.Popen([EMU, VXP, "--screen-only", "--autostart"],
                            cwd=os.path.dirname(EMU))
    hwnd = 0
    for _ in range(40):
        time.sleep(0.5)
        hwnd = find_window()
        if hwnd:
            break
    if not hwnd:
        print("FAIL: no VXPEmu window")
        proc.kill()
        return 1
    time.sleep(3.0)
    # The first click after the window appears only activates it, so spend it on
    # the viewport (a TAP there just moves the core) before measuring.
    click(hwnd, 120, 150)
    time.sleep(0.6)

    before = grab(hwnd, os.path.join(OUT, "before.png"))
    click(hwnd, 120, 300)  # bottom panel: TAP toggles clip off
    after = grab(hwnd, os.path.join(OUT, "after.png"))

    before_grid, after_grid = grid_row(before), grid_row(after)
    print("row 236 grid pixels before/after click:", before_grid, after_grid)
    ok = True
    if before_grid > 120:
        print("FAIL: clip did not start ON")
        ok = False
    if after_grid < 200:
        print("FAIL: pen TAP did not toggle clip")
        ok = False
    # A duplicated TAP (press and release both delivered as TAP) would toggle
    # back and leave the row at the clip-ON count, so this covers it too.
    if ok:
        print("OK: mouse press/release delivered TAP + RELEASE (single toggle)")
    if proc.poll() is None:
        proc.kill()
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
