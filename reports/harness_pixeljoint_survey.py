"""Re-measure what Pixel Joint front-page pixel art actually asks of a renderer.

The graphics core's pixel-art modules (VxpPalette2D, the Bayer dither paths and
VxpSubpix2D) are justified by community practice, not by taste, so the practice
has to be a number someone can re-run. This harness walks the front page of
https://pixeljoint.com/, takes the newest N full-size front-page pieces, and
measures each one's own PNG bytes:

  * palette size        - distinct RGB triplets, exact, no quantiser involved
  * top-10 coverage     - share of pixels held by the ten most frequent colours
  * ramp ends           - saturation at the darkest and lightest *chromatic*
                          colour of those ten, and the hue drift inside the
                          largest hue cluster of that set (a shading ramp lives
                          in one hue neighbourhood, so the drift is measured
                          between the darkest and lightest member of a cluster
                          rather than between two unrelated objects)

Definitions that the numbers depend on, stated here because they are choices:

  * "front page" is whatever https://pixeljoint.com/ lists, in page order, so the
    sample follows the site's own curation rather than a hand-picked gallery.
  * Achromatic colours are dropped before the ramp ends are read: near-black
    outlines and near-white speculars are in almost every piece and comparing
    them would report a drift of zero for the wrong reason. Chromatic means
    HSL saturation >= 0.10.
  * Hue clusters are built by walking the chromatic hues in order and cutting
    where the circular gap exceeds 45 degrees, the circle being rotated at its
    widest gap first.

Artwork files are downloaded to a scratch directory and never committed - only
the measurements and the page URL of each piece go into the JSON report, which
is the artifact the documentation cites.

Run:
  python reports/harness_pixeljoint_survey.py [--count 10] [--out reports/pixeljoint-survey]
"""
import argparse
import colorsys
import hashlib
import json
import re
import statistics
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
FFMPEG = ROOT / "libs" / "ffmpeg.exe"
BASE = "https://pixeljoint.com"
AGENT = "VXPEngine-pixel-survey/1.0 (core renderer measurements; contact: repo owner)"
FRONT_PAGE_RE = re.compile(r"/pixelart/(\d+)\.htm")
MAIN_IMG_RE = re.compile(r"<img id='mainimg' src=\"([^\"]+)\"[^>]*width='(\d+)'\s+height='(\d+)'",
                         re.IGNORECASE)
TITLE_RE = re.compile(r"<img id='mainimg' src=\"[^\"]+\"[^>]*alt=\"([^\"]*)\"", re.IGNORECASE)
SATURATION_FLOOR = 0.10


def fetch(url: str, binary: bool = False, retries: int = 3) -> bytes:
    last = None
    for attempt in range(retries):
        try:
            request = urllib.request.Request(url, headers={"User-Agent": AGENT})
            with urllib.request.urlopen(request, timeout=30) as response:
                return response.read()
        except (urllib.error.URLError, OSError) as exc:      # transient DNS/HTTP blips
            last = exc
            time.sleep(1.5 * (attempt + 1))
    raise SystemExit(f"fetch failed: {url}: {last}")


def front_page_ids(count: int) -> list[str]:
    html = fetch(BASE + "/").decode("utf-8", "replace")
    ids = []
    for match in FRONT_PAGE_RE.finditer(html):
        if match.group(1) not in ids:
            ids.append(match.group(1))
        if len(ids) >= count:
            break
    return ids


def main_image_url(art_id: str) -> tuple[str, str, int, int]:
    html = fetch(f"{BASE}/pixelart/{art_id}.htm").decode("utf-8", "replace")
    image = MAIN_IMG_RE.search(html)
    if not image:
        raise RuntimeError(f"art {art_id}: no mainimg tag found")
    title = TITLE_RE.search(html)
    return (BASE + image.group(1),
            (title.group(1) if title else "").strip(),
            int(image.group(2)), int(image.group(3)))


def decode_rgb(data: bytes, path: Path) -> tuple[int, int, bytes]:
    """Return (width, height, rgb24) for PNG/GIF bytes, decoded by ffmpeg."""
    path.write_bytes(data)
    raw = path.with_suffix(".rgb")
    probe = subprocess.run(
        [str(FFMPEG), "-v", "error", "-i", str(path), "-frames:v", "1",
         "-f", "rawvideo", "-pix_fmt", "rgb24", str(raw)],
        capture_output=True, text=True, errors="replace", timeout=120)
    assert probe.returncode == 0, f"ffmpeg could not decode {path.name}: {probe.stderr[-300:]}"
    blob = raw.read_bytes()
    size = subprocess.run(
        [str(FFMPEG), "-hide_banner", "-i", str(path), "-frames:v", "1",
         "-f", "null", "-"], capture_output=True, text=True, errors="replace", timeout=120)
    dim = re.search(r"(\d{1,5})x(\d{1,5})\[", size.stderr or "")
    if not dim:
        dim = re.search(r"Video:.*?(\d{1,5})x(\d{1,5})", size.stderr or "", re.DOTALL)
    assert dim, f"{path.name}: no frame size reported\n{(size.stderr or '')[-400:]}"
    w, h = int(dim.group(1)), int(dim.group(2))
    assert len(blob) == w * h * 3, f"{path.name}: decoded {len(blob)} B, expected {w*h*3}"
    raw.unlink()
    return w, h, blob


def hue_clusters(chromatic: list[tuple[float, float, float, bytes]]) -> list[list]:
    """Group chromatic colours by hue, cutting the circle at its widest gap.

    A shading ramp lives in one hue neighbourhood, so the drift that matters is
    measured inside a cluster. Comparing the darkest and lightest chromatic
    colour of a whole piece instead would score the distance between a face and
    a sky as if it were a ramp.
    """
    pts = sorted(chromatic, key=lambda c: c[1])
    if len(pts) < 2:
        return [pts] if pts else []
    gaps = [((pts[(i + 1) % len(pts)][1] - pts[i][1]) % 360.0, i) for i in range(len(pts))]
    _, cut = max(gaps)
    order = pts[cut + 1:] + pts[:cut + 1]
    clusters = [[order[0]]]
    for point in order[1:]:
        if point[1] - clusters[-1][-1][1] > 45.0:
            clusters.append([point])
        else:
            clusters[-1].append(point)
    return clusters


def cluster_span(cluster: list) -> float:
    """Hue distance between the darkest and lightest member of one cluster."""
    cluster = sorted(cluster, key=lambda c: c[0])
    low, high = cluster[0], cluster[-1]
    if low is high or low[3] == high[3]:
        return 0.0
    drift = abs(high[1] - low[1]) % 360.0
    return min(drift, 360.0 - drift)


def measure(rgb: bytes) -> dict:
    counts = Counter(rgb[i:i + 3] for i in range(0, len(rgb), 3))
    total = sum(counts.values())
    top = counts.most_common(10)
    chromatic = []
    for triplet, _ in top:
        r, g, b = (c / 255 for c in triplet)
        h_deg, s, l = colorsys.rgb_to_hls(r, g, b)
        if s >= SATURATION_FLOOR:
            chromatic.append((l, h_deg * 360.0, s, triplet))
    row = {
        "colors": len(counts),
        "top10_coverage": round(sum(n for _, n in top) / total, 4),
        "pixels": total,
    }
    if len(chromatic) >= 2:
        by_light = sorted(chromatic)
        dark, light = by_light[0], by_light[-1]
        drift = abs(light[1] - dark[1]) % 360.0
        clusters = [c for c in hue_clusters(chromatic) if len(c) >= 2]
        spans = sorted((cluster_span(c) for c in clusters), reverse=True)
        biggest = max(clusters, key=lambda c: (len(c), cluster_span(c))) if clusters else None
        row.update({
            "ramp_dark_sat": round(dark[2], 3),
            "ramp_light_sat": round(light[2], 3),
            "chromatic_span_deg": round(min(drift, 360.0 - drift), 2),
            "ramp_clusters": len(clusters),
            "ramp_span_main_deg": round(cluster_span(biggest), 2) if biggest else None,
            "ramp_span_widest_deg": round(spans[0], 2) if spans else None,
        })
    else:
        row.update({"ramp_dark_sat": None, "ramp_light_sat": None,
                    "chromatic_span_deg": None, "ramp_clusters": 0,
                    "ramp_span_main_deg": None, "ramp_span_widest_deg": None})
    return row


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--count", type=int, default=10)
    parser.add_argument("--out", default="reports/pixeljoint-survey")
    args = parser.parse_args()
    if not FFMPEG.is_file():
        raise SystemExit(f"missing decoder: {FFMPEG}")
    out_dir = ROOT / args.out
    out_dir.mkdir(parents=True, exist_ok=True)
    scratch = Path(tempfile.mkdtemp(prefix="pixeljoint_", dir=str(ROOT / "tmp")))

    ids = front_page_ids(args.count)
    print(f"front page: {len(ids)} pieces -> {', '.join(ids)}")
    rows = []
    for art_id in ids:
        url, title, w, h = main_image_url(art_id)
        data = fetch(url)
        local = scratch / f"{art_id}.img"
        dw, dh, rgb = decode_rgb(data, local)
        row = {"art_id": art_id, "page": f"{BASE}/pixelart/{art_id}.htm",
               "image": url, "title": title, "declared": f"{w}x{h}", "decoded": f"{dw}x{dh}",
               "sha256": hashlib.sha256(data).hexdigest()}
        row.update(measure(rgb))
        rows.append(row)
        print(f"  {art_id} {row['declared']:>9}  colors {row['colors']:3}  "
              f"top10 {row['top10_coverage'] * 100:5.1f}%  "
              f"ramp {row['ramp_span_main_deg']} deg  "
              f"sat {row['ramp_dark_sat']}->{row['ramp_light_sat']}  "
              f"{title[:32]}")
        time.sleep(0.4)

    mains = [r["ramp_span_main_deg"] for r in rows if r["ramp_span_main_deg"] is not None]
    spans = [r["chromatic_span_deg"] for r in rows if r["chromatic_span_deg"] is not None]
    summary = {
        "sampled": len(rows),
        "palette_median": statistics.median(r["colors"] for r in rows),
        "palette_min": min(r["colors"] for r in rows),
        "palette_max": max(r["colors"] for r in rows),
        "at_or_under_32": sum(1 for r in rows if r["colors"] <= 32),
        "top10_coverage_mean": round(statistics.fmean(r["top10_coverage"] for r in rows), 4),
        "ramp_dark_sat_mean": round(statistics.fmean(r["ramp_dark_sat"] for r in rows
                                                     if r["ramp_dark_sat"] is not None), 3),
        "ramp_light_sat_mean": round(statistics.fmean(r["ramp_light_sat"] for r in rows
                                                      if r["ramp_light_sat"] is not None), 3),
        "ramp_span_main_mean_deg": round(statistics.fmean(mains), 2) if mains else None,
        "ramp_span_main_max_deg": round(max(mains), 2) if mains else None,
        "ramp_span_main_max_in": next((r["title"] for r in rows
                                       if r["ramp_span_main_deg"] == max(mains)), None)
                                      if mains else None,
        "chromatic_span_mean_deg": round(statistics.fmean(spans), 2) if spans else None,
        "chromatic_span_max_deg": round(max(spans), 2) if spans else None,
        "saturation_floor": SATURATION_FLOOR,
        "hue_cluster_gap_deg": 45.0,
    }
    report = {"source": BASE, "method": __doc__.strip().splitlines()[0],
              "measured_utc": time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()),
              "summary": summary, "pieces": rows}
    target = out_dir / "survey.json"
    target.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8", newline="\n")
    print("summary:", json.dumps(summary, indent=2))
    print(f"OK  wrote {target.relative_to(ROOT)}")
    print(f"note: artwork bytes stayed in {scratch.relative_to(ROOT)} (not committed)")
    return 0


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.exit(main())
