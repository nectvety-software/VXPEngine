#!/usr/bin/env python3
"""VxpPosterize2D lab harness - the visual proof for the photo-to-pixel-art pass.

Feeds a real video frame (the "lost memories" timelapse, or any image) through
the vxpe_po_frame pipeline and assembles a before/after contact sheet plus a
census (distinct colours, palette size, stage timing). Byte artefacts stay in
tmp/; the sheet, the log and the frame digest are the committed evidence.
"""
from __future__ import annotations

import hashlib
import shutil
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
TESTS = REPO / "engine" / "coremre" / "tests"
BUILD = TESTS / "build-posterize"
TMP = REPO / "tmp" / "posterize_lab"
OUT_SHEET = REPO / "reports" / "graphics-benchmark" / "posterize_sheet.png"
OUT_LOG = REPO / "reports" / "graphics-benchmark" / "posterize_sheet_log.txt"

VIDEO = Path(
    r"C:\Users\doxuanhop\Documents\DLanatils"
    r"\aleha_84 - Scene ＂Lost memories＂ timelapse Downtown Binary - Oort "
    r"[2114028459735330817].mp4"
)
FRAME_SECONDS = 23.0  # final detailed frame of the timelapse
W, H = 240, 320


def grab_frame(video: Path, dst_ppm: Path) -> str:
    """One frame off the timelapse via the bundled ffmpeg, centre-cropped."""
    try:
        import imageio_ffmpeg

        ffmpeg = imageio_ffmpeg.get_ffmpeg_exe()
    except ImportError:
        return "no-ffmpeg"
    cmd = [
        ffmpeg, "-y", "-loglevel", "error",
        "-ss", str(FRAME_SECONDS), "-i", str(video),
        "-frames:v", "1",
        # centre-crop to 3:4 then scale to QVGA portrait
        "-vf", f"crop='min(iw,ih*3/4)':'min(ih,iw*4/3)',scale={W}:{H}",
        "-pix_fmt", "rgb24", "-f", "rawvideo", "-",
    ]
    # ffmpeg writes raw RGB to stdout; wrap it into a P6 header ourselves.
    raw = subprocess.run(cmd, capture_output=True).stdout
    if len(raw) < W * H * 3:
        return "no-frame"
    dst_ppm.write_bytes(b"P6\n%d %d\n255\n" % (W, H) + raw[: W * H * 3])
    return "ok"


def synthetic_frame(dst_ppm: Path) -> None:
    """Fallback source when the video is unavailable: procedural photo."""
    import random

    rng = random.Random(7)
    rows = []
    for y in range(H):
        t = y * 255 // (H - 1)
        for x in range(W):
            if y < 140:  # sky
                r = 0x9E + (0xD7 - 0x9E) * t // 140
                g = 0xC8 + (0xEB - 0xC8) * t // 140
                b = 0xF0
                if (x * 31 + y * 17) % 53 < 3:  # cloud wisps
                    r, g, b = min(255, r + 18), min(255, g + 18), 255
            elif y < 250:  # block + windows
                if 40 < x < 170 and (x - 48) % 22 < 12 and (y - 150) % 26 < 14:
                    r, g, b = 0x4A, 0x46, 0x40
                else:
                    r, g, b = 0xC9, 0xBF, 0xA8
            else:  # foliage
                r, g, b = 0x3E, 0x5B, 0x2A
                n = rng.randint(-14, 14)
                g = max(0, min(255, g + n))
                b = max(0, min(255, b + n // 2))
            n = rng.randint(-4, 4)
            rows.append(bytes(
                (max(0, min(255, v + n)) for v in (r, g, b))
            ))
    dst_ppm.write_bytes(b"P6\n%d %d\n255\n" % (W, H) + b"".join(rows))


def read_ppm(path: Path):
    data = path.read_bytes()
    assert data.startswith(b"P6")
    parts = data.split(b"\n", 3)
    w, h = map(int, parts[1].split())
    px = parts[3]
    return w, h, px


def distinct(px: bytes) -> int:
    return len({px[i : i + 3] for i in range(0, len(px), 3)})


def png_write(path: Path, w: int, h: int, rgb: bytes) -> None:
    import struct, zlib

    def chunk(tag: bytes, payload: bytes) -> bytes:
        return (
            struct.pack(">I", len(payload)) + tag + payload
            + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)
        )

    raw = b"".join(
        b"\x00" + rgb[y * w * 3 : (y + 1) * w * 3] for y in range(h)
    )
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw, 9))
        + chunk(b"IEND", b"")
    )


def main() -> int:
    TMP.mkdir(parents=True, exist_ok=True)
    OUT_SHEET.parent.mkdir(parents=True, exist_ok=True)

    if BUILD.name and not (BUILD / "CMakeCache.txt").exists():
        subprocess.run(
            ["cmake", "-S", str(TESTS), "-B", str(BUILD),
             "-G", "Visual Studio 17 2022", "-A", "Win32"],
            check=True,
        )
    lab_exe = BUILD / "Release" / "vxpe_posterize2d_lab.exe"
    if lab_exe.exists():
        lab_exe.unlink()  # stale binary must never dress a gate up as a pass
    subprocess.run(
        ["cmake", "--build", str(BUILD), "--config", "Release",
         "--target", "vxpe_posterize2d_lab"],
        check=True,
    )

    in_ppm = TMP / "frame_in.ppm"
    src = "video-frame"
    if VIDEO.exists():
        status = grab_frame(VIDEO, in_ppm)
        if status != "ok":
            print(f"[harness] frame grab {status}; synthetic fallback")
            src = "synthetic"
    else:
        src = "synthetic"
    if src == "synthetic":
        synthetic_frame(in_ppm)

    out_ppm = TMP / "frame_out.ppm"
    run = subprocess.run(
        [str(lab_exe), str(in_ppm), str(out_ppm), "24"],
        capture_output=True, text=True, check=True,
    )
    print(run.stdout.strip())

    w, h, src_px = read_ppm(in_ppm)
    _, _, art_px = read_ppm(out_ppm)
    digest_in = hashlib.sha256(src_px).hexdigest()[:16]

    # Side-by-side contact sheet.
    sheet = bytearray(w * 2 * 3 * h)
    for y in range(h):
        row_in = src_px[y * w * 3 : (y + 1) * w * 3]
        row_art = art_px[y * w * 3 : (y + 1) * w * 3]
        sheet[(y * w * 2) * 3 : (y * w * 2 + w) * 3] = row_in
        sheet[(y * w * 2 + w) * 3 : (y * w * 2 + 2 * w) * 3] = row_art
    png_write(OUT_SHEET, w * 2, h, bytes(sheet))

    lines = [
        f"source={src} digest_in={digest_in}",
        f"palette_line={run.stdout.strip().splitlines()[0]}",
        f"colours_in={distinct(src_px)} colours_out={distinct(art_px)}",
        f"sheet={OUT_SHEET}",
    ]
    OUT_LOG.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print("\n".join(lines))
    if "palette=0" in run.stdout:
        print("[harness] FAIL: empty palette")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
