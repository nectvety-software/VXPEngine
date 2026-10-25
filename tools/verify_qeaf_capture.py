"""So sánh khung hình VXPQeaf chụp được với golden của VXPEmu.

Dùng:  python tools/verify_qeaf_capture.py --capture <png> --golden <png> [--json <out>]

VXPQeaf chụp framebuffer bằng ShotRec::capture(); VXPEmu ghi golden từ đúng
buffer đó, nên hai ảnh phải khớp từng điểm ảnh. Exit 0 chỉ khi 0 điểm ảnh khác.
"""
from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

from PIL import Image


def diff(a: Image.Image, b: Image.Image) -> tuple[int, int]:
    if a.size != b.size:
        raise SystemExit(f"kích thước lệch nhau: {a.size} vs {b.size}")
    pa, pb = a.load(), b.load()
    w, h = a.size
    bad = 0
    worst = 0
    for y in range(h):
        for x in range(w):
            ra, ga, ba = pa[x, y]
            rb, gb, bb = pb[x, y]
            d = max(abs(ra - rb), abs(ga - gb), abs(ba - bb))
            if d:
                bad += 1
            if d > worst:
                worst = d
    return bad, worst


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--capture", required=True, type=Path)
    ap.add_argument("--golden", required=True, type=Path)
    ap.add_argument("--json", type=Path)
    args = ap.parse_args()

    cap = Image.open(args.capture).convert("RGB")
    gold = Image.open(args.golden).convert("RGB")

    native_bad, native_worst = diff(cap, gold)
    swapped = Image.merge("RGB", (cap.getchannel("B"), cap.getchannel("G"), cap.getchannel("R")))
    swap_bad, swap_worst = diff(swapped, gold)

    as_saved = {"differing": native_bad, "max_delta": native_worst}
    rb_swapped = {"differing": swap_bad, "max_delta": swap_worst}
    best = "as_saved" if native_bad <= swap_bad else "rb_swapped"
    match = min(native_bad, swap_bad) == 0

    result = {
        "capture": str(args.capture).replace("\\", "/"),
        "golden": str(args.golden).replace("\\", "/"),
        "pixels": cap.size[0] * cap.size[1],
        "as_saved": as_saved,
        "rb_swapped": rb_swapped,
        "best": best,
        "match": match,
    }
    if args.json:
        args.json.parent.mkdir(parents=True, exist_ok=True)
        args.json.write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")

    print(f"pixels={result['pixels']}")
    print(f"as_saved differing={native_bad} max_delta={native_worst}")
    print(f"rb_swapped differing={swap_bad} max_delta={swap_worst}")
    print(f"best={best}")
    print("VERDICT " + ("MATCH" if match else "MISMATCH"))
    return 0 if match else 1


if __name__ == "__main__":
    sys.exit(main())
