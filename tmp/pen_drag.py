"""Check that a pointer drag is delivered as MRE pen MOVE events.

Surface2DLab follows pen MOVE by recentring the radar core, so a drag across the
viewport shifts far more pixels than the idle animation does.
"""
import ctypes
import os
import subprocess
import sys
import time

from PIL import Image

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32
ctypes.windll.shcore.SetProcessDpiAwareness(2)

EMU = r"D:\MRE\VXPEmu\build-new\VXPEmu.exe"
VXP = r"D:\MRE\VXPEngine\examples\Surface2DLab\build-arm\main\surface2d_lab.vxp"
OUT = r"D:\MRE\VXPEngine\tmp\pen_drag"
TITLE = "VXPEmu Screen"


class RECT(ctypes.Structure):
    _fields_ = [("l", ctypes.c_long), ("t", ctypes.c_long),
                ("r", ctypes.c_long), ("b", ctypes.c_long)]


class POINT(ctypes.Structure):
    _fields_ = [("x", ctypes.c_long), ("y", ctypes.c_long)]


class BIH(ctypes.Structure):
    _fields_ = [("biSize", ctypes.c_uint32), ("biWidth", ctypes.c_long),
                ("biHeight", ctypes.c_long), ("biPlanes", ctypes.c_uint16),
                ("biBitCount", ctypes.c_uint16), ("biCompression", ctypes.c_uint32),
                ("biSizeImage", ctypes.c_uint32), ("bxpp", ctypes.c_long),
                ("bypp", ctypes.c_long), ("biClrUsed", ctypes.c_uint32),
                ("biClrImportant", ctypes.c_uint32)]


def grab(hwnd, path):
    rc = RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rc))
    w, h = rc.r - rc.l, rc.b - rc.t
    dc = user32.GetWindowDC(hwnd)
    mem = gdi32.CreateCompatibleDC(dc)
    bmp = gdi32.CreateCompatibleBitmap(dc, w, h)
    gdi32.SelectObject(mem, bmp)
    user32.PrintWindow(hwnd, mem, 2)
    hdr = BIH()
    hdr.biSize = ctypes.sizeof(hdr)
    hdr.biWidth, hdr.biHeight, hdr.biPlanes = w, -h, 1
    hdr.biBitCount = 32
    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mem, bmp, 0, h, buf, ctypes.byref(hdr), 0)
    img = Image.frombytes("RGBA", (w, h), buf, "raw", "BGRA")
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mem)
    user32.ReleaseDC(hwnd, dc)
    out = img.convert("RGB").resize((240, 320), Image.NEAREST)
    out.save(path)
    return out


def diff(a, b):
    pa, pb = a.load(), b.load()
    return sum(1 for y in range(320) for x in range(240) if pa[x, y] != pb[x, y])


def device_to_screen(hwnd, dx, dy):
    rc = RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rc))
    w, h = rc.r - rc.l, rc.b - rc.t
    p = POINT(dx * w // 240, dy * h // 320)
    user32.ClientToScreen(hwnd, ctypes.byref(p))
    return p


def drag(hwnd, path):
    user32.SetWindowPos(hwnd, -1, 0, 0, 0, 0, 0x0001 | 0x0002)
    user32.SetForegroundWindow(hwnd)
    start = device_to_screen(hwnd, path[0][0], path[0][1])
    user32.SetCursorPos(start.x, start.y)
    time.sleep(0.2)
    user32.mouse_event(0x0002, 0, 0, 0, 0)
    for dx, dy in path[1:]:
        p = device_to_screen(hwnd, dx, dy)
        user32.SetCursorPos(p.x, p.y)
        time.sleep(0.12)
    user32.mouse_event(0x0004, 0, 0, 0, 0)
    time.sleep(0.45)


def main():
    os.makedirs(OUT, exist_ok=True)
    subprocess.call(["taskkill", "/IM", "VXPEmu.exe", "/F"],
                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.2)
    subprocess.Popen([EMU, VXP, "--screen-only", "--autostart"],
                     cwd=os.path.dirname(EMU))
    hwnd = 0
    for _ in range(40):
        time.sleep(0.5)
        hwnd = user32.FindWindowW(None, TITLE)
        if hwnd:
            break
    if not hwnd:
        print("FAIL: no window")
        return 1
    time.sleep(3.0)
    # First click only activates the window; spend it in the viewport.
    drag(hwnd, [(120, 150)])
    time.sleep(0.5)

    a = grab(hwnd, os.path.join(OUT, "a.png"))
    time.sleep(0.45)
    b = grab(hwnd, os.path.join(OUT, "b.png"))
    idle = diff(a, b)
    drag(hwnd, [(40, 150), (90, 155), (140, 160), (200, 165)])
    c = grab(hwnd, os.path.join(OUT, "c.png"))
    moved = diff(b, c)
    print("idle animation diff:", idle, "| drag diff:", moved)
    ok = moved > idle * 2
    print("OK: drag reached the app as pen MOVE" if ok else
          "FAIL: drag did not move the app core")
    subprocess.call(["taskkill", "/IM", "VXPEmu.exe", "/F"],
                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
