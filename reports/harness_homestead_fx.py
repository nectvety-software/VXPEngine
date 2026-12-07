"""Build HomesteadFX for ARM, boot it in VXPEmu and gate the three families of
VxpHomestead2D.

The sample is one 240x320 screen with three scenes that village/life-sim games
keep redrawing by hand:

  pond   water band with two-sine surface, float on the same wave, ripple
         ellipses and a rod line whose sag straightens on the six-second bite
  beds   six cells on one VxpeGrowClock, one watering at 5 s, stage shoots,
         per-cell tint, a 1.5 s wet sheen and a ripe pulse
  fire   layered flame, rising steam, browning on the food and a doneness arc

LIVE (default) advances and prints tick/FPS in the 30 px header only.  CARD
(OK key) freezes time at 1200 ms, growth at 6000 ms and doneness at 150, with no
tick and no FPS, so whole frames can be hashed.  Digits 1..3 replace one family
with a flat identity (1 flat pond, 2 flat bed, 3 no fire/steam/arc); 0 clears
them.  A tap on the pond is the pen proof: it must equal key 1.

Checks:
  * ARM build through examples/HomesteadFX/scripts/build_arm.bat exits 0 and
    writes a non-empty .vxp
  * VXPEmu boots it (loadError empty, frames > 0, state not Error)
  * the text-free scene strip (y 30..320) of two live frames differs, so the
    pond/fire/growth really animate, not just the header
  * card == card-again, so leaving and re-entering the fixture restores pixels
  * card and the three off-frames are pairwise different in the scene strip:
    each family contributes visible pixels, not only a header label
  * card-tap1 == card-off-1 and card-tap-back == card: one pen tap is one
    water toggle
  * every labelled fixture frame matches its golden

Run with `--update` after an intentional rendering change and `--shots` to keep
PNG copies plus contact sheets under reports/homestead_fx/.
"""
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

os.environ.setdefault("PYTHONIOENCODING", "utf-8")
sys.stdout.reconfigure(encoding="utf-8", errors="replace")

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "app"))

from sdk_layout import vxpemu_executable  # noqa: E402

PROJECT = ROOT / "examples" / "HomesteadFX"
GOLDEN = PROJECT / "tests" / "frame_hashes.json"
SHOTS = ROOT / "reports" / "homestead_fx"
APP_NAME = "homestead_fx"

OFF = tuple(f"card-off-{i + 1}" for i in range(3))
FIXTURE = ("card", *OFF, "card-tap1", "card-tap-back", "card-again")
LIVE = ("live-a", "live-b", "live-c")

# MRE key codes: -5 OK, 49..51 NUM1..NUM3.  (120, 90) is inside the pond.
SCRIPT = """\
wait 2600
hash live-a
wait 1200
hash live-b
key -5
wait 600
hash card
key 49
wait 400
hash card-off-1
key 49
wait 400
key 50
wait 400
hash card-off-2
key 50
wait 400
key 51
wait 400
hash card-off-3
key 51
wait 400
tap 120 90
wait 400
hash card-tap1
tap 120 90
wait 400
hash card-tap-back
key -5
wait 700
hash live-c
key -5
wait 500
hash card-again
"""

# Everything below the header is scene only, so the digest cannot pass on the
# printed tick or FPS.
SCENE_TOP = 30
SCENE_BOTTOM = 320


def resolve_vxptest() -> Path | None:
    configured = os.environ.get("VXPE_VXPTEST", "").strip()
    candidates = [
        Path(configured) if configured else None,
        vxpemu_executable().with_name("VXPTest.exe"),
        Path("D:/MRE/VXPEmu/build-new/VXPTest.exe"),
        Path("D:/MRE/VXPEmu/deploy/stage/VXPTest.exe"),
    ]
    for candidate in candidates:
        if candidate and candidate.is_file():
            return candidate
    return None


def build_arm() -> Path:
    build_bat = PROJECT / "scripts" / "build_arm.bat"
    result = subprocess.run(["cmd", "/c", str(build_bat)], cwd=str(PROJECT),
                            capture_output=True, text=True, errors="replace",
                            timeout=900)
    tail = (result.stdout or "")[-1500:] + (result.stderr or "")[-600:]
    assert result.returncode == 0, f"ARM build failed ({result.returncode})\n{tail}"
    artifact = PROJECT / "build-arm" / "main" / f"{APP_NAME}.vxp"
    assert artifact.is_file() and artifact.stat().st_size > 0, artifact
    print(f"OK  build: {artifact.relative_to(ROOT)} ({artifact.stat().st_size} bytes)")
    return artifact


def read_hashes(outdir: Path) -> dict[str, str]:
    hashes = {}
    for path in sorted(outdir.glob("*.hash")):
        for line in path.read_text(encoding="utf-8").splitlines():
            if line.startswith("sha256="):
                hashes[path.stem] = line.split("=", 1)[1].strip()
    return hashes


def report_info(report: str) -> dict[str, str]:
    info = {}
    for line in report.splitlines():
        if "=" in line:
            key, _, value = line.partition("=")
            info[key.strip()] = value.strip()
    return info


def bmp_scene_digest(path: Path) -> str:
    """sha256 of the scene rows of a 24-bpp BMP, stdlib only."""
    data = path.read_bytes()
    assert data[:2] == b"BM", f"{path.name}: not a BMP"
    offset = struct.unpack_from("<I", data, 10)[0]
    width, height = struct.unpack_from("<ii", data, 18)
    bpp = struct.unpack_from("<H", data, 28)[0]
    assert bpp == 24, f"{path.name}: expected 24-bpp, got {bpp}"
    stride = ((width * 3 + 3) // 4) * 4
    h = abs(height)
    rows = []
    for y in range(SCENE_TOP, SCENE_BOTTOM):
        src = offset + (h - 1 - y if height > 0 else y) * stride
        rows.append(data[src:src + width * 3])
    return hashlib.sha256(b"".join(rows)).hexdigest()


def run_emulator(artifact: Path, vxptest: Path) -> tuple[dict[str, str], Path, str]:
    (ROOT / "tmp").mkdir(exist_ok=True)
    outdir = Path(tempfile.mkdtemp(prefix="homestead_fx_", dir=str(ROOT / "tmp")))
    script = outdir / "frames.script"
    script.write_text(SCRIPT, encoding="utf-8")
    result = subprocess.run(
        [str(vxptest), str(artifact.resolve()), "34", str(outdir), str(script)],
        capture_output=True, text=True, errors="replace", timeout=300,
    )
    report = (outdir / "report.txt").read_text(encoding="utf-8", errors="replace") \
        if (outdir / "report.txt").is_file() else ""
    info = report_info(report)
    assert result.returncode == 0, f"VXPTest failed ({result.returncode})\n{report[-800:]}"
    assert not info.get("loadError"), f"emulator load error: {info['loadError']}"
    assert info.get("state") != "Error", report[-800:]
    assert int(info.get("frames") or 0) > 0, f"no frames rendered\n{report[-800:]}"
    print(f"OK  boot: state={info.get('state')} frames={info.get('frames')}")
    hashes = read_hashes(outdir)
    missing = [n for n in (*LIVE, *FIXTURE) if n not in hashes]
    assert not missing, f"missing frame hashes: {missing}"
    return hashes, outdir, report


def check_semantics(hashes: dict[str, str], outdir: Path) -> None:
    live_scene = {n: bmp_scene_digest(outdir / f"{n}.bmp") for n in LIVE}
    assert live_scene["live-a"] != live_scene["live-b"], \
        ("the live scene did not change between two frames: water, fire and "
         "growth are frozen (only the header moved)")
    assert live_scene["live-a"] != live_scene["live-c"], \
        "the scene did not resume animating after leaving and re-entering live"

    assert hashes["card"] == hashes["card-again"], \
        ("the card changed between entries: the fixture still reads a "
         "frame-dependent value (tick, time or doneness)")

    card_scene = bmp_scene_digest(outdir / "card.bmp")
    seen = {}
    for name in OFF:
        digest = bmp_scene_digest(outdir / f"{name}.bmp")
        assert digest != card_scene, \
            f"{name} has the same scene as the card: that family draws nothing"
        assert digest not in seen, \
            f"{name} is the same scene as {seen[digest]}: two families coincide"
        seen[digest] = name

    assert hashes["card-tap1"] == hashes["card-off-1"], \
        ("a tap on the pond does not match the key-1 off-frame: the pen event "
         "arrived twice, missed, or landed outside the pond")
    assert hashes["card-tap-back"] == hashes["card"], \
        "the second tap did not restore the card: pen events are doubled"

    print("OK  semantics: live animating, 4 distinct card scenes, "
          "card deterministic, pen = one water toggle")


def save_shots(outdir: Path) -> list[str]:
    from PIL import Image
    SHOTS.mkdir(parents=True, exist_ok=True)
    written = []
    for name in (*LIVE, *FIXTURE):
        bmp = outdir / f"{name}.bmp"
        if not bmp.is_file():
            continue
        Image.open(bmp).convert("RGB").save(SHOTS / f"{name}.png")
        written.append(name)
    for group, label, cols in ((LIVE, "live", 3), (FIXTURE, "card_fixture", 3)):
        sheet = contact_sheet([n for n in group if (SHOTS / f"{n}.png").is_file()],
                              SHOTS / f"homestead_fx_{label}.png", cols)
        if sheet:
            print(f"OK  sheet: {sheet.relative_to(ROOT)}")
    print(f"OK  shots: {SHOTS.relative_to(ROOT)} ({len(written)} frames)")
    return written


def contact_sheet(names: list[str], out: Path, cols: int = 4) -> Path | None:
    from PIL import Image, ImageDraw
    tiles = []
    for name in names:
        path = SHOTS / f"{name}.png"
        if not path.is_file():
            continue
        tiles.append((name, Image.open(path).convert("RGB")))
    if not tiles:
        return None
    pad, label_h = 8, 16
    tw, th = tiles[0][1].width, tiles[0][1].height
    rows = (len(tiles) + cols - 1) // cols
    sheet = Image.new("RGB", (cols * (tw + pad) + pad,
                              rows * (th + label_h + pad) + pad), (16, 18, 24))
    draw = ImageDraw.Draw(sheet)
    for i, (name, img) in enumerate(tiles):
        x = pad + (i % cols) * (tw + pad)
        y = pad + (i // cols) * (th + label_h + pad)
        sheet.paste(img, (x, y + label_h))
        draw.text((x + 2, y + 3), name, fill=(232, 232, 232))
        draw.rectangle([x - 1, y + label_h - 1, x + tw, y + label_h + th],
                       outline=(90, 96, 116))
    sheet.save(out)
    return out


def load_golden() -> dict:
    assert GOLDEN.is_file(), f"missing goldens: {GOLDEN}"
    return json.loads(GOLDEN.read_text(encoding="utf-8"))


def main() -> int:
    args = sys.argv[1:]
    update = "--update" in args
    shots = "--shots" in args or update
    artifact = build_arm()
    vxptest = resolve_vxptest()
    if vxptest is None:
        print("SKIP  frame hashes: VXPTest.exe not found (set VXPE_VXPTEST)")
        return 0
    hashes, outdir, report = run_emulator(artifact, vxptest)
    check_semantics(hashes, outdir)
    if shots:
        save_shots(outdir)
        SHOTS.mkdir(parents=True, exist_ok=True)
        (SHOTS / "vxptest_report.txt").write_text(report, encoding="utf-8")

    wanted = {k: hashes[k] for k in FIXTURE}
    if update:
        info = report_info(report)
        GOLDEN.parent.mkdir(parents=True, exist_ok=True)
        GOLDEN.write_text(json.dumps({
            "vxp": f"{APP_NAME}.vxp",
            "vxp_bytes": artifact.stat().st_size,
            "screen": "240x320",
            "boot": {key: info.get(key, "")
                     for key in ("state", "frames", "fps", "seconds")},
            "note": "Static card of examples/HomesteadFX at time 1200 ms, "
                    "growth elapsed 6000 ms (79/255 after the 5 s watering) and "
                    "doneness 150, with no tick/FPS text. Digits 1..3 replace one "
                    "family with a flat identity (card-off-1 flat pond, "
                    "card-off-2 flat bed, card-off-3 no fire/steam/arc). "
                    "card-tap1 is the pen proof (one tap on the pond = key 1); "
                    "card-tap-back restores the card and card-again re-enters it "
                    "after a live excursion. Regenerate with `python "
                    "reports/harness_homestead_fx.py --update`. The live-* frames "
                    "are not goldens: the header prints tick/FPS by design, so "
                    "they only have to differ in the text-free scene strip "
                    "(y 30..320).",
            "frames": wanted,
        }, indent=2) + "\n", encoding="utf-8")
        print(f"UPDATED  {GOLDEN.relative_to(ROOT)}")
        shutil.rmtree(outdir, ignore_errors=True)
        return 0

    golden = load_golden()["frames"]
    failures = [name for name in golden if golden[name] != hashes.get(name)]
    if failures:
        for name in failures:
            print(f"FAIL  {name}: golden={golden[name]} actual={hashes.get(name)}")
        print(f"      frames kept in {outdir.relative_to(ROOT)} (card*.bmp)")
        return 1
    print(f"OK  frame hashes match goldens ({len(golden)} frames)")
    if not shots:
        shutil.rmtree(outdir, ignore_errors=True)
    print("PASS_ALL")
    return 0


if __name__ == "__main__":
    sys.exit(main())
