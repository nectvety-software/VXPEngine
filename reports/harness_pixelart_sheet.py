"""Render the pixel-art contact sheet to a reviewable PNG, optionally with a fresh benchmark log.

The sheet probe (engine/coremre/tests/vxpe_pixelart_sheet.cpp) draws the six
paired panels that the pixel-art documentation talks about - blend against
ordered dither, dusk fade, gradient banding, palette re-skin, palette lock, and
floor-against-rounded subpixel presentation - and it exits non-zero when its own
invariants fail (an ordered dither must invent no colour, a palette lock must
land every pixel on the palette, a re-skin must actually repaint). Those
assertions prove the arithmetic; the image is what a person judges, so this
harness exists to make the image reproducible rather than a one-off screenshot.

Checks:
  * the probe exits 0 and prints `pixelart_sheet: OK`
  * the PPM is a 640x768 8-bit P6 file
  * each of the six panels still contains pixels away from the sheet background,
    because a panel that silently stopped drawing would otherwise produce a
    file that opens and looks plausible
  * the PNG is written from the PPM with stdlib only (struct + zlib), so the
    bytes - and therefore the sha256 the docs quote - do not depend on which
    ffmpeg build happens to be installed, and the probe's panel census is
    recorded in reports/graphics-benchmark/pixelart_sheet_log.txt beside it
  * --benchmark rebuilds vxpe_graphics_benchmark, runs it from the repo root
    (it writes its PPMs relative to the cwd) and records stdout verbatim in
    reports/graphics-benchmark/pixelart_run_log.txt

Run:
  python reports/harness_pixelart_sheet.py
  python reports/harness_pixelart_sheet.py --benchmark [--frames 16]
"""
import hashlib
import os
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

SHEET_W, SHEET_H = 640, 768
PANEL_W, PANEL_H, CAPTION_H = 320, 240, 16
ROW_H = PANEL_H + CAPTION_H
SHEET_PPM = OUT / "pixelart_sheet.ppm"
SHEET_PNG = OUT / "pixelart_sheet.png"
SHEET_LOG = OUT / "pixelart_sheet_log.txt"
LOG = OUT / "pixelart_run_log.txt"
# Only the panels this session added. The older 2.5D/3D PNGs are the artifacts
# their own README run documented, so this harness must not quietly rewrite them.
PIXELART_PPM = ("pixelart_blit", "pixelart_fade_blended",
                "pixelart_fade_dithered", "pixelart_sky_dithered")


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
    for index in range(6):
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


def convert(path: Path) -> None:
    w, h, pixels = read_ppm(path)
    write_png(w, h, pixels, path.with_suffix(".png"))


def sheet() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    exe = build("vxpe_pixelart_sheet")
    r = subprocess.run([str(exe), str(SHEET_PPM.resolve())], cwd=str(ROOT),
                       env=shell_env(), capture_output=True, text=True,
                       errors="replace", timeout=300)
    print((r.stdout or "").rstrip())
    if (r.stderr or "").strip():
        print("stderr:", r.stderr.strip()[-600:])
    assert r.returncode == 0, f"sheet probe exited {r.returncode}"
    assert "pixelart_sheet: OK" in (r.stdout or ""), "probe did not report OK"
    # The panel census lines are the artifact the documentation quotes, so they
    # are recorded next to the image they describe.
    SHEET_LOG.write_text((r.stdout or "").rstrip() + "\n", encoding="utf-8", newline="\n")
    print(f"OK  log: {SHEET_LOG.relative_to(ROOT)}")
    w, h, pixels = read_ppm(SHEET_PPM)
    assert (w, h) == (SHEET_W, SHEET_H), f"sheet is {w}x{h}, expected {SHEET_W}x{SHEET_H}"
    panel_checks(w, h, pixels)
    write_png(w, h, pixels, SHEET_PNG)
    for stem in PIXELART_PPM:
        ppm = OUT / f"{stem}.ppm"
        if ppm.is_file():
            convert(ppm)


def benchmark(frames: int) -> None:
    exe = build("vxpe_graphics_benchmark")
    r = subprocess.run([str(exe), str(frames)], cwd=str(ROOT), env=shell_env(),
                       capture_output=True, text=True, errors="replace", timeout=3600)
    assert r.returncode == 0, f"benchmark exited {r.returncode}\n{(r.stdout or '')[-800:]}"
    out = r.stdout or ""
    assert "VXPE GRAPHICS BENCHMARK" in out, "benchmark produced no header line"
    assert "nan" not in out and "inf" not in out, "benchmark printed a non-finite timing"
    LOG.write_text(out, encoding="utf-8", newline="\n")
    print(f"OK  log: {LOG.relative_to(ROOT)} ({len(out.splitlines())} lines at {frames} frames)")
    for stem in PIXELART_PPM:
        ppm = OUT / f"{stem}.ppm"
        if ppm.is_file():
            convert(ppm)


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
