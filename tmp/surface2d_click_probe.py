"""Probe whether real mouse clicks reach the screen-only VXPEmu window."""
import ctypes
import os
import subprocess
import time

from PIL import Image

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32
try:
    ctypes.windll.shcore.SetProcessDpiAwareness(2)
except Exception:
    user32.SetProcessDPIAware()

EMU = r"D:\MRE\VXPEmu\build\Release\VXPEmu.exe"
VXP = r"D:\MRE\VXPEngine\examples\Surface2DLab\build-arm-pkg\main\surface2d_lab.vxp"
OUT = r"D:\MRE\VXPEngine\tmp\surface2d_lab"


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
    w, h = rc.r, rc.b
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
    img = Image.frombytes("RGBA", (w, h), buf, "raw", "BGRA").convert("RGB")
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mem)
    user32.ReleaseDC(hwnd, dc)
    img.resize((240, 320), Image.NEAREST).save(path)
    return img.resize((240, 320), Image.NEAREST)


def diff(a, b):
    pa, pb = a.load(), b.load()
    return sum(1 for y in range(320) for x in range(240) if pa[x, y] != pb[x, y])


def click(hwnd, x, y):
    rc = RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rc))
    px = x * rc.r // 240
    py = y * rc.b // 320
    user32.ShowWindow(hwnd, 5)
    user32.BringWindowToTop(hwnd)
    user32.SetForegroundWindow(hwnd)
    user32.SetWindowPos(hwnd, -1, 0, 0, 0, 0, 0x0001 | 0x0002)
    time.sleep(0.3)
    user32.SetCursorPos(px, py)
    time.sleep(0.2)
    print("  cursor:", px, py, "actual:", POINT(*[0, 0]))
    user32.mouse_event(0x0002, 0, 0, 0, 0)
    time.sleep(0.12)
    user32.mouse_event(0x0004, 0, 0, 0, 0)
    time.sleep(0.4)


def main():
    subprocess.call(["taskkill", "/IM", "VXPEmu.exe", "/F"],
                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(1.0)
    subprocess.Popen([EMU, VXP, "--screen-only", "--autostart"], cwd=os.path.dirname(EMU))
    hwnd = 0
    for _ in range(40):
        time.sleep(0.5)
        hwnd = user32.FindWindowW(None, "VXPEmu Screen")
        if hwnd:
            break
    if not hwnd:
        print("no window")
        return 1
    time.sleep(0.3)
    rc = RECT()
    user32.GetClientRect(hwnd, ctypes.byref(rc))
    print("client", rc.r, rc.b)
    a = grab(hwnd, os.path.join(OUT, "probe-a.png"))
    time.sleep(0.5)
    b = grab(hwnd, os.path.join(OUT, "probe-b.png"))
    print("idle diff", diff(a, b))
    click(hwnd, 60, 90)
    c = grab(hwnd, os.path.join(OUT, "probe-center.png"))
    print("after center click diff", diff(b, c))
    click(hwnd, 120, 300)
    d = grab(hwnd, os.path.join(OUT, "probe-bottom.png"))
    print("after bottom click diff", diff(c, d))
    click(hwnd, 120, 300)
    e = grab(hwnd, os.path.join(OUT, "probe-bottom2.png"))
    print("after second bottom click diff", diff(d, e))
    user32.SetWindowPos(hwnd, -2, 0, 0, 0, 0, 0x0001 | 0x0002)
    subprocess.call(["taskkill", "/IM", "VXPEmu.exe", "/F"],
                    stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
