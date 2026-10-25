"""Measure pixel-art technique statistics of downloaded Pixel Joint references.

Every number quoted in docs/PIXEL_JOINT_TECHNIQUE.md must come from this script's
output, so the core upgrade is justified by measured art practice rather than by
an opinion about what pixel art 'usually' looks like.
"""
from PIL import Image
import colorsys
import glob
import math
import os
from collections import Counter

TOL = 6  # per-channel tolerance when testing "is this colour a blend of two others"


def effective_scale(img):
    """Largest integer s for which every s x s block is a single colour."""
    w, h = img.size
    px = img.load()
    best = 1
    for s in (2, 3, 4, 5, 6, 8):
        if w % s or h % s:
            continue
        uniform = 0
        total = 0
        for y in range(0, h, s):
            for x in range(0, w, s):
                total += 1
                c = px[x, y]
                if all(px[x + dx, y + dy] == c
                       for dy in range(s) for dx in range(s)):
                    uniform += 1
        if total and uniform / total > 0.995:
            best = s
    return best


def lum(c):
    return 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2]


def hue(c):
    return colorsys.rgb_to_hls(c[0] / 255, c[1] / 255, c[2] / 255)[0] * 360.0


def sat(c):
    return colorsys.rgb_to_hls(c[0] / 255, c[1] / 255, c[2] / 255)[1]


def midpoint_colors(freq):
    """Colours that sit (within TOL) at the arithmetic mean of two other used
    colours: the fingerprint of alpha-blended AA or of a dither pair."""
    cols = sorted(freq)
    n = len(cols)
    blend = set()
    for i in range(n):
        a = cols[i]
        for j in range(i + 1, n):
            b = cols[j]
            m = ((a[0] + b[0]) // 2, (a[1] + b[1]) // 2, (a[2] + b[2]) // 2)
            for c in cols:
                if abs(c[0] - m[0]) <= TOL and abs(c[1] - m[1]) <= TOL and abs(c[2] - m[2]) <= TOL:
                    if c != a and c != b:
                        blend.add(c)
                    break
    return blend


def main():
    out = []
    for path in sorted(glob.glob(os.path.join(os.path.dirname(__file__), "pj_ref", "*"))):
        try:
            im = Image.open(path)
        except Exception as exc:  # noqa: BLE001
            print("SKIP", os.path.basename(path), exc)
            continue
        frames = getattr(im, "n_frames", 1)
        im.seek(0)
        rgb = im.convert("RGB")
        w, h = rgb.size
        s = effective_scale(rgb)
        art_w, art_h = w // s, h // s
        small = rgb if s == 1 else rgb.resize((art_w, art_h), Image.NEAREST)
        px = small.load()
        freq = Counter(small.getdata())
        total = sum(freq.values())
        cols = list(freq)
        blend = midpoint_colors(freq)
        blend_px = sum(freq[c] for c in blend)
        # hue / saturation drift across the luminance range
        ranked = sorted(cols, key=lum)
        q = max(1, len(ranked) // 4)
        dark = ranked[:q]
        light = ranked[-q:]
        dh = min(abs(hue(a) - hue(b)) for a in dark for b in light)
        dh = min(dh, 360 - dh)
        # edge pixels and how many of them are blend colours (AA evidence)
        edge = 0
        edge_blend = 0
        for y in range(art_h):
            for x in range(art_w):
                c = px[x, y]
                nb = []
                if x + 1 < art_w:
                    nb.append(px[x + 1, y])
                if y + 1 < art_h:
                    nb.append(px[x, y + 1])
                if x > 0:
                    nb.append(px[x - 1, y])
                if y > 0:
                    nb.append(px[x, y - 1])
                if any(n != c for n in nb):
                    edge += 1
                    if c in blend:
                        edge_blend += 1
        top10 = sum(c for _, c in freq.most_common(10)) / total
        row = dict(
            file=os.path.basename(path), frames=frames, disp=f"{w}x{h}",
            scale=s, art=f"{art_w}x{art_h}", colors=len(cols),
            colors_le32=int(len(cols) <= 32), blend_colors=len(blend),
            blend_pct=round(100.0 * blend_px / total, 1),
            edge_px=edge, edge_blend_pct=round(100.0 * edge_blend / max(1, edge), 1),
            hue_drift=round(dh, 1), sat_dark=round(sum(sat(c) for c in dark) / len(dark), 3),
            sat_light=round(sum(sat(c) for c in light) / len(light), 3),
            top10_pct=round(100.0 * top10, 1),
        )
        out.append(row)
        print(row)

    if out:
        def avg(key):
            return round(sum(r[key] for r in out) / len(out), 2)
        print()
        print("N =", len(out))
        print("avg colors            ", avg("colors"))
        print("median colors         ", sorted(r["colors"] for r in out)[len(out) // 2])
        print("art <=32 colors       ", sum(r["colors_le32"] for r in out), "/", len(out))
        print("avg blend-color count ", avg("blend_colors"))
        print("avg blend pixel %%     ", avg("blend_pct"))
        print("avg edge blend %%      ", avg("edge_blend_pct"))
        print("avg hue drift deg     ", avg("hue_drift"))
        print("avg sat dark/light    ", avg("sat_dark"), avg("sat_light"))
        print("avg top10 coverage %%  ", avg("top10_pct"))
        print("art sizes             ", [r["art"] for r in out])
        print("scales                ", [r["scale"] for r in out])


if __name__ == "__main__":
    main()
