"""Build FixedPointLab for ARM, boot it in VXPEmu and gate the Q14 graphics proof.

The sample is a 240x320 lab that draws a gas giant in two passes: geometry from
a 362-vertex sphere transformed with vxpe_q14_* matrices and rasterised by
VxpSoft3D, then a per-pixel integer Lambert + Blinn-Phong pass that rebuilds the
normal with vxpe_q14_isqrt, rotates it with vxpe_q14_mat3_apply and shades only
the pixels the depth buffer says belong to the globe.

LIVE (default): auto-spin, orbiting light, tick and FPS printed.  The header
carries the tick, so live frames are semantic only - but the scene rectangle
(y 30..236) has no text in it, so hashing just that strip proves the globe
really moves instead of only the counter changing.

CARD (OK key): canonical pose, fixed light, no tick and no FPS anywhere - a
static fixture that can be hashed.  In this mode digits 1..4 replace one stage
with its identity (1 identity rotation, 2 flat light, 3 no specular, 4 no
per-pixel pass), so the fixture also carries a built-in per-stage sensitivity
proof: if a stage's off-frame is not a golden of its own, that stage never
reached the framebuffer.

VXPTest drives keys/pen and writes <label>.hash; the gate compares them with the
goldens in examples/FixedPointLab/tests/frame_hashes.json.

Checks:
  * ARM build through examples/FixedPointLab/scripts/build_arm.bat exits 0 and
    writes a non-empty .vxp
  * VXPEmu core boots the VXP (loadError empty, frames > 0, state not Error)
  * the scene strip (no text) of two live frames differs, so the globe and the
    light really animate, not just the printed tick
  * card == card-again, so leaving and re-entering the fixture restores pixels
  * card and the four off-frames are pairwise different (five distinct frames)
  * card-tap4 equals card-off-4: one pen tap on the globe toggles exactly the
    per-pixel pass, and a second tap restores the card
  * every labelled fixture frame matches its golden

Run with `--update` after an intentional rendering change to rewrite the goldens,
and with `--shots` to keep PNG copies plus a contact sheet under
reports/fixed_point_lab/ for by-eye review.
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

PROJECT = ROOT / "examples" / "FixedPointLab"
GOLDEN = PROJECT / "tests" / "frame_hashes.json"
SHOTS = ROOT / "reports" / "fixed_point_lab"
APP_NAME = "fixed_point_lab"

# The static fixture and the four identity substitutions it is built from.
OFF = tuple(f"card-off-{i + 1}" for i in range(4))
FIXTURE = ("card", *OFF, "card-tap4", "card-tap-back", "card-again")
LIVE = ("live-a", "live-b", "live-c")

# MRE key codes: -5 OK, 49..52 NUM1..NUM4.  The globe's native centre is
# (GCX*2, GCY*2) = (120, 144), inside the tap radius on the device.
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
key 52
wait 400
hash card-off-4
key 52
wait 400
tap 120 144
wait 400
hash card-tap4
tap 120 144
wait 400
hash card-tap-back
key -5
wait 700
hash live-c
key -5
wait 500
hash card-again
"""

# Everything above the strip and below the header is scene only: no text, no
# plate, so a digest of it changes only when the globe or the light moves.
SCENE_TOP = 30
SCENE_BOTTOM = 236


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
    """sha256 of the scene rows of a 24-bpp BMP, parsed with the stdlib so the
    gate does not need Pillow just to prove the picture moves."""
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
    outdir = Path(tempfile.mkdtemp(prefix="fixed_point_lab_", dir=str(ROOT / "tmp")))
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
    # The scene strip has no text in it, so this cannot pass on the printed tick.
    live_scene = {n: bmp_scene_digest(outdir / f"{n}.bmp") for n in LIVE}
    assert live_scene["live-a"] != live_scene["live-b"], \
        ("the live scene did not change between two frames: the globe or the "
         "light is frozen (only the tick text moved)")
    assert live_scene["live-a"] != live_scene["live-c"], \
        "the scene did not resume animating after leaving and re-entering live"

    # A static fixture must survive leaving and re-entering it.
    assert hashes["card"] == hashes["card-again"], \
        ("the card changed between entries: the fixture still reads a "
         "frame-dependent value (tick, live yaw, light azimuth)")

    # Every stage must be observably load-bearing, and the four substitutions
    # must be four different pictures, not one generic blank globe.
    seen = {}
    for name in OFF:
        digest = hashes[name]
        assert digest not in seen, (
            f"{name} is the same frame as {seen[digest]}: two stages' identity "
            "paths coincide, so one of them is dead code")
        seen[digest] = name
        assert digest != hashes["card"], \
            f"{name} equals the card: stage {name[-1]} draws nothing extra"
    for name in (*OFF, "card"):
        assert hashes[name] != hashes["live-a"], \
            f"{name} matches a live frame - the card did not freeze the lab"

    # Pen contract: one tap = one stage, and the second tap restores the pixels.
    assert hashes["card-tap4"] == hashes["card-off-4"], \
        ("a tap on the globe does not match the key-4 off-frame: the pen event "
         "arrived twice, missed, or landed outside the globe")
    assert hashes["card-tap-back"] == hashes["card"], \
        "the second tap did not restore the card: pen events are doubled"

    print("OK  semantics: live scene animating, 5 distinct card frames, "
          "card deterministic, pen = one toggle")


def save_shots(outdir: Path) -> list[str]:
    """Convert the labelled BMPs to PNG so the gate can be judged by eye."""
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
                              SHOTS / f"fixed_point_lab_{label}.png", cols)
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
            "note": "Static card of examples/FixedPointLab: the canonical pose "
                    "(yaw 40, pitch 18, tilt -12) lit from azimuth -45 / "
                    "elevation 16, then each Q14 stage replaced by its identity "
                    "with digits 1..4 (card-off-N: 1 identity rotation, 2 flat "
                    "light, 3 no specular, 4 no per-pixel pass). card-tap4 is the "
                    "pen proof (one tap on the globe = the key-4 substitution); "
                    "card-tap-back restores the card and card-again re-enters it "
                    "after a live excursion and must equal card. Regenerate with "
                    "`python reports/harness_fixed_point_lab.py --update`. The "
                    "live-* frames are deliberately not goldens: the header prints "
                    "the tick and FPS by design, so they only have to differ from "
                    "each other in the text-free scene strip (y 30..236).",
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
