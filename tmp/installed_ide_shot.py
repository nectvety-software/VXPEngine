"""Boot the installed VXPEngine.exe and capture its real window with PrintWindow."""
import ctypes
from ctypes import wintypes
import subprocess
import sys
import time

from PIL import Image

EXE = r"C:\Program Files\VXPEngine\VXPEngine.exe"
OUT = r"D:\MRE\VXPEngine\tmp\installed_ide.png"

u = ctypes.windll.user32
g = ctypes.windll.gdi32
k = ctypes.windll.kernel32

u.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
u.GetWindowThreadProcessId.restype = wintypes.DWORD
ProcType = ctypes.WINFUNCTYPE(ctypes.c_bool, wintypes.HWND, wintypes.LPARAM)


def title(h):
    n = u.GetWindowTextLengthW(h)
    b = ctypes.create_unicode_buffer(n + 1)
    u.GetWindowTextW(h, b, n + 1)
    return b.value


def find(pid, deadline):
    found = []

    def cb(h, _):
        p = wintypes.DWORD()
        u.GetWindowThreadProcessId(h, ctypes.byref(p))
        if p.value == pid and u.IsWindowVisible(h) and u.GetWindowTextLengthW(h) > 0:
            r = wintypes.RECT()
            u.GetWindowRect(h, ctypes.byref(r))
            if (r.right - r.left) > 200 and (r.bottom - r.top) > 150:
                found.append((h, title(h), (r.left, r.top, r.right, r.bottom)))
        return True

    while time.time() < deadline and not found:
        u.EnumWindows(ProcType(cb), 0)
        if not found:
            time.sleep(0.5)
    return found


def capture(h):
    r = wintypes.RECT()
    u.GetWindowRect(h, ctypes.byref(r))
    w, hh = r.right - r.left, r.bottom - r.top
    hdc = u.GetDC(h)
    mem = g.CreateCompatibleDC(hdc)
    bmp = g.CreateCompatibleBitmap(hdc, w, hh)
    old = g.SelectObject(mem, bmp)
    flags = 2  # PW_RENDERFULLCONTENT
    ok = u.PrintWindow(h, mem, flags)
    g.BitBlt(mem, 0, 0, w, hh, hdc, 0, 0, 0x00CC0020)

    class BI(ctypes.Structure):
        _fields_ = [
            ("biSize", wintypes.DWORD), ("biWidth", ctypes.c_long),
            ("biHeight", ctypes.c_long), ("biPlanes", wintypes.WORD),
            ("biBitCount", wintypes.WORD), ("biCompression", wintypes.DWORD),
            ("biSizeImage", wintypes.DWORD), ("xpelsPerMeter", ctypes.c_long),
            ("ypelsPerMeter", ctypes.c_long), ("biClrUsed", wintypes.DWORD),
            ("biClrImportant", wintypes.DWORD),
        ]

    bmi = BI()
    bmi.biSize = ctypes.sizeof(BI)
    bmi.biWidth, bmi.biHeight = w, -hh
    bmi.biPlanes, bmi.biBitCount, bmi.biCompression = 1, 32, 0
    buf = ctypes.create_string_buffer(w * hh * 4)
    got = g.GetDIBits(mem, bmp, 0, hh, buf, ctypes.byref(bmi), 0)
    g.SelectObject(mem, old)
    g.DeleteObject(bmp)
    g.DeleteDC(mem)
    u.ReleaseDC(h, hdc)
    img = Image.frombytes("RGBA", (w, hh), buf.raw, "raw", "BGRA")
    return bool(ok), got, img.convert("RGB")


def main():
    proc = subprocess.Popen([EXE], cwd=str(r"C:\Program Files\VXPEngine"))
    print("pid", proc.pid)
    deadline = time.time() + 90
    wins = find(proc.pid, deadline)
    if not wins:
        print("NO WINDOW within 90 s; returncode=", proc.poll())
        return 1
    print("windows:", wins)
    for h, name, rect in wins:
        ok, lines, img = capture(h)
        path = OUT if len(wins) == 1 else OUT.replace(".png", f"_{h}.png")
        img.save(path)
        print(f"captured PrintWindow={ok} lines={lines} size={img.size} -> {path}")
    time.sleep(1)
    print("alive:", proc.poll() is None, "returncode:", proc.poll())
    return 0


if __name__ == "__main__":
    sys.exit(main())
