"""Grab the already-running installed VXPEngine window using the proven recipe."""
import ctypes
from ctypes import wintypes
import os
import sys
import time

from PIL import Image, ImageStat

user32 = ctypes.windll.user32
gdi32 = ctypes.windll.gdi32
try:
    ctypes.windll.shcore.SetProcessDpiAwareness(2)
except Exception:
    user32.SetProcessDPIAware()

OUTDIR = r"D:\MRE\VXPEngine\tmp\installed_ide"
os.makedirs(OUTDIR, exist_ok=True)
ProcType = ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM)


def title(h):
    n = user32.GetWindowTextLengthW(h)
    b = ctypes.create_unicode_buffer(n + 1)
    user32.GetWindowTextW(h, b, n + 1)
    return b.value


def windows_of(pid):
    out = []

    def cb(h, _):
        p = wintypes.DWORD()
        user32.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid and user32.IsWindowVisible(h):
            out.append(h)
        return True

    user32.EnumWindows(ProcType(cb), 0)
    kids = []

    def kb(h, _):
        if user32.IsWindowVisible(h):
            kids.append(h)
        return True

    for h in list(out):
        user32.EnumChildWindows(h, ProcType(kb), 0)
    return out + kids


class RECT(ctypes.Structure):
    _fields_ = [("l", ctypes.c_long), ("t", ctypes.c_long),
                ("r", ctypes.c_long), ("b", ctypes.c_long)]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [("biSize", ctypes.c_uint32), ("biWidth", ctypes.c_long),
                ("biHeight", ctypes.c_long), ("biPlanes", ctypes.c_uint16),
                ("biBitCount", ctypes.c_uint16), ("biCompression", ctypes.c_uint32),
                ("biSizeImage", ctypes.c_uint32), ("bxpp", ctypes.c_long),
                ("bypp", ctypes.c_long), ("biClrUsed", ctypes.c_uint32),
                ("biClrImportant", ctypes.c_uint32)]


def grab(hwnd, path, use_client=True):
    rc = RECT()
    if use_client:
        user32.GetClientRect(hwnd, ctypes.byref(rc))
    else:
        user32.GetWindowRect(hwnd, ctypes.byref(rc))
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
    img = Image.frombytes("RGBA", (w, h), buf, "raw", "BGRA").convert("RGB")
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mem_dc)
    user32.ReleaseDC(hwnd, hwnd_dc)
    img.save(path)
    return img


def main(pid):
    deadline = time.time() + 60
    best = None
    while time.time() < deadline:
        hs = windows_of(pid)
        for h in hs:
            img = grab(h, os.path.join(OUTDIR, "top_%s.png" % h))
            if img is None:
                continue
            mean = ImageStat.Stat(img).mean
            print("hwnd %s client %-10s %s title=%r mean=%s"
                  % (h, img.size, "ok", title(h), [round(m, 1) for m in mean]))
            if best is None or sum(mean) > sum(best[2]):
                best = (h, img.size, mean)
        if best and sum(best[2]) > 12:
            break
        time.sleep(1.0)
    if not best:
        print("NO non-black capture")
        return 1
    print("BEST hwnd=%s size=%s mean=%s" % (best[0], best[1], [round(m, 1) for m in best[2]]))
    return 0


if __name__ == "__main__":
    sys.exit(main(int(sys.argv[1])))
