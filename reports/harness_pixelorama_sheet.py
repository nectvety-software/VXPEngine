"""Render the Pixelorama module contact sheet (A-F) to a reviewable PNG, with a fresh benchmark log.

The six Pixelorama-derived modules - A the RGB565 layer blend-mode set, B the
generalised dither-pattern library, C gradient map and posterise, D sprite
outline and drop shadow, E the tolerance recolour, F the animation cursor with
tags, duration scale and onion skinning - are documented against numbers, and a
number needs an artifact. This harness makes both artifacts reproducible:

  * the sheet probe (engine/coremre/tests/vxpe_pixelorama_sheet.cpp) draws eight
    320x240 panels and exits non-zero when its own invariants fail. Those are
    law-based checks, not re-implementations of the core loops: a blend mode may
    not exceed its backdrop where the formula forbids it, an ordered dither may
    not invent a colour off the backdrop/source pair, a square kernel on a solid
    block inflates it to exactly side + 2*width and eats a band of exactly width,
    a recolour run twice is a no-op, and the same art stored as indices and as
    RGB565 has to come out pixel for pixel identical. A green sheet is therefore
    evidence of a different kind from a green regression test.
  * the image itself is what a person judges, so it is converted from the PPM
    with stdlib only (struct + zlib). The bytes, and so the sha256 the docs
    quote, do not depend on which ffmpeg build happens to be installed.

Checks:
  * the probe exits 0 and prints `pixelorama_sheet: OK`
  * the PPM is a 640x1024 8-bit P6 file
  * each of the eight panels still contains pixels away from the sheet
    background, because a panel that silently stopped drawing would otherwise
    produce a file that opens and looks plausible
  * the probe's own census lines are recorded beside the image they describe, in
    reports/graphics-benchmark/pixelorama_sheet_log.txt
  * --benchmark rebuilds vxpe_graphics_benchmark, runs it from the repo root (it
    writes its PPMs relative to the cwd) and records stdout verbatim in
    reports/graphics-benchmark/pixelorama_run_log.txt. That log is the whole
    benchmark run, one binary covering the older suites too: it is kept under
    this name so a later run of another harness cannot move the numbers the
    Pixelorama docs cite. The benchmark returns 3 if any pixelorama census is
    wrong, so a recorded log is a passing log.
  * every timing figure the log reports (any pixelorama line carrying an "ns/"
    unit) is non-zero, because a 0.0 is a clock that failed to resolve rather
    than work that cost nothing - the module F cursor arm shipped that way until
    its per-step calls were batched

Run:
  python reports/harness_pixelorama_sheet.py
  python reports/harness_pixelorama_sheet.py --benchmark [--frames 16]
"""
import hashlib
import os
import re
import struct
import subprocess
import sys
import zlib
from collections import Counter
from pathlib import Path

os.environ.setdefault("PYTHONIOENCODING", "utf-8")
sys.stdout.reconfigure(encoding="utf-8", errors="replace")

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "reports" / "graphics-benchmark"
BUILD = ROOT / "engine" / "coremre" / "build-vxpgdx-tests"
SRC = ROOT / "engine" / "coremre" / "tests"
MINGW = Path("D:/MRE/lib/w64devkit/bin")

SHEET_W, SHEET_H = 640, 1024
PANEL_W, PANEL_H, CAPTION_H = 320, 240, 16
ROW_H = PANEL_H + CAPTION_H
PANEL_COUNT = 8
SHEET_PPM = OUT / "pixelorama_sheet.ppm"
SHEET_PNG = OUT / "pixelorama_sheet.png"
SHEET_LOG = OUT / "pixelorama_sheet_log.txt"
LOG = OUT / "pixelorama_run_log.txt"


def _skip_whitespace(data: bytes, i: int) -> int:
    while i < len(data) and data[i:i + 1] in (b" ", b"\t", b"\r", b"\n"):
        i += 1
    return i


def read_ppm(path: Path) -> tuple[int, int, bytes]:
    """Return (width, height, RGB triplets) for a binary P6 file."""
    data = path.read_bytes()
    assert data.startswith(b"P6\n"), f"{path.name} is not a binary PPM"
    i = 2
    fields = []
    for _ in range(3):  # width, height, maxval
        i = _skip_whitespace(data, i)
        start = i
        while i < len(data) and data[i:i + 1] not in (b" ", b"\t", b"\r", b"\n"):
            i += 1
        fields.append(int(data[start:i]))
    pixels = data[_skip_whitespace(data, i):]
    w, h, maxval = fields
    assert maxval == 255, f"{path.name} is {maxval}-bit per channel, expected 8"
    assert len(pixels) == w * h * 3, f"{path.name} truncated: {len(pixels)} != {w*h*3}"
    return w, h, pixels


def shell_env() -> dict:
    env = dict(os.environ)
    if MINGW.is_dir():
        env["PATH"] = str(MINGW) + os.pathsep + env.get("PATH", "")
    return env


def build(target: str) -> Path:
    exe = BUILD / f"{target}.exe"
    if exe.exists():
        exe.unlink()  # a stale binary would otherwise let a broken tree "pass"
    if not (BUILD / "CMakeCache.txt").is_file():
        r = subprocess.run(["cmake", "-S", str(SRC), "-B", str(BUILD),
                            "-G", "MinGW Makefiles"], cwd=str(ROOT), env=shell_env(),
                           capture_output=True, text=True, errors="replace", timeout=900)
        assert r.returncode == 0, f"configure failed ({r.returncode})\n{r.stdout[-1500:]}{r.stderr[-800:]}"
    r = subprocess.run(["cmake", "--build", str(BUILD), "--target", target],
                       cwd=str(ROOT), env=shell_env(), capture_output=True,
                       text=True, errors="replace", timeout=1800)
    tail = (r.stdout or "")[-1500:] + (r.stderr or "")[-800:]
    assert r.returncode == 0, f"build of {target} failed ({r.returncode})\n{tail}"
    assert exe.is_file(), f"{target} built but {exe} is missing\n{tail}"
    print(f"OK  build: {exe.relative_to(ROOT)}")
    return exe


def panel_checks(w: int, h: int, pixels: bytes) -> None:
    # The background is the sheet fill, so it is whatever the file is mostly made
    # of. Deriving it instead of hard-coding RGB565 round-trip values keeps this
    # check honest when the probe's backdrop changes.
    counts = Counter(pixels[i:i + 3] for i in range(0, len(pixels), 3))
    bg, bg_n = counts.most_common(1)[0]
    print(f"OK  ppm: {w}x{h}, {len(counts)} distinct colours, backdrop {bg.hex()} "
          f"covers {100 * bg_n // (w * h)}% of the sheet")
    for index in range(PANEL_COUNT):
        ox = (index % 2) * PANEL_W
        oy = (index // 2) * ROW_H
        away = 0
        for y in range(oy, oy + PANEL_H):
            row = y * w * 3
            for x in range(ox, ox + PANEL_W):
                p = row + x * 3
                if pixels[p:p + 3] != bg:
                    away += 1
        assert away > 1000, f"panel {index + 1} at ({ox},{oy}) drew only {away} non-background pixels"
        print(f"OK  panel {index + 1} at ({ox:3d},{oy:3d}): {away:6d} non-background pixels")


def write_png(w: int, h: int, pixels: bytes, path: Path) -> None:
    raw = b"".join(b"\x00" + pixels[y * w * 3:(y + 1) * w * 3] for y in range(h))

    def chunk(kind: bytes, body: bytes) -> bytes:
        return (struct.pack(">I", len(body)) + kind + body
                + struct.pack(">I", zlib.crc32(kind + body) & 0xFFFFFFFF))

    png = (b"\x89PNG\r\n\x1a\n"
           + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(raw, 9))
           + chunk(b"IEND", b""))
    path.write_bytes(png)
    print(f"OK  png: {path.relative_to(ROOT)} ({len(png)} B) sha256={hashlib.sha256(png).hexdigest()}")


def sheet() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    exe = build("vxpe_pixelorama_sheet")
    r = subprocess.run([str(exe), str(SHEET_PPM.resolve())], cwd=str(ROOT),
                       env=shell_env(), capture_output=True, text=True,
                       errors="replace", timeout=300)
    print((r.stdout or "").rstrip())
    if (r.stderr or "").strip():
        print("stderr:", r.stderr.strip()[-600:])
    assert r.returncode == 0, f"sheet probe exited {r.returncode}"
    assert "pixelorama_sheet: OK" in (r.stdout or ""), "probe did not report OK"
    # The panel census lines are the artifact the documentation quotes, so they
    # are recorded next to the image they describe.
    SHEET_LOG.write_text((r.stdout or "").rstrip() + "\n", encoding="utf-8", newline="\n")
    print(f"OK  log: {SHEET_LOG.relative_to(ROOT)}")
    w, h, pixels = read_ppm(SHEET_PPM)
    assert (w, h) == (SHEET_W, SHEET_H), f"sheet is {w}x{h}, expected {SHEET_W}x{SHEET_H}"
    panel_checks(w, h, pixels)
    write_png(w, h, pixels, SHEET_PNG)


def benchmark(frames: int) -> None:
    exe = build("vxpe_graphics_benchmark")
    r = subprocess.run([str(exe), str(frames)], cwd=str(ROOT), env=shell_env(),
                       capture_output=True, text=True, errors="replace", timeout=3600)
    out = r.stdout or ""
    if r.returncode == 3:
        # The benchmark's own verdict on the Pixelorama censuses; show it rather
        # than describe it.
        print("\n".join(line for line in out.splitlines() if "pixelorama" in line))
    assert r.returncode == 0, (f"benchmark exited {r.returncode}\n"
                               f"{out[-800:]}{(r.stderr or '')[-600:]}")
    assert "VXPE GRAPHICS BENCHMARK" in out, "benchmark produced no header line"
    assert "pixelorama" in out, "benchmark ran no Pixelorama section"
    assert "nan" not in out and "inf" not in out, "benchmark printed a non-finite timing"
    # A timing that reads 0.0 is a clock that failed to resolve, not free work -
    # the module F cursor arm shipped exactly that way until its calls were
    # batched. Census lines are allowed their zeros; a line reporting ns is not.
    timed = [line for line in out.splitlines()
             if line.startswith("pixelorama") and "ns/" in line]
    for line in timed:
        dead = [t for t in re.findall(r"\b\d+\.\d+\b", line) if float(t) == 0.0]
        assert not dead, f"unresolved timing {dead} in: {line[:90]}"
    LOG.write_text(out, encoding="utf-8", newline="\n")
    px = [line for line in out.splitlines() if line.startswith("pixelorama")]
    print(f"OK  log: {LOG.relative_to(ROOT)} ({len(out.splitlines())} lines at {frames} frames, "
          f"{len(px)} of them pixelorama, {len(timed)} of those timings all resolved)")


def main() -> int:
    args = sys.argv[1:]
    frames = int(args[args.index("--frames") + 1]) if "--frames" in args else 16
    if "--benchmark" in args:
        benchmark(frames)
    sheet()
    print("PASS_ALL")
    return 0


if __name__ == "__main__":
    sys.exit(main())
