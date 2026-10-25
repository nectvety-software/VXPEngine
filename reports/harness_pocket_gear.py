"""Build PocketGearDemo for ARM, boot it in VXPEmu's core and gate its display modes.

The sample renders the whole game into a 160x144 INDEX PLANE and presents it into
a 160x128 LCD window in the two modes the ESPboy_GameGear reference ships
(Fullscreen Scaled, Pixel-Perfect Crop with the ESPBOY_Y_OFFSET anchors 0/8/16).
Key 7 freezes the console on a static card - mode, anchor, player, camera, score,
lives, timer, animation phase and the four PSG bars are all pinned - so the
presented frame stops depending on the tick and can be hashed.

VXPTest drives the keys and writes <label>.hash for each frame this script asks
for; the gate compares them with the goldens in
examples/PocketGearDemo/tests/frame_hashes.json.

Checks:
  * ARM build through examples/PocketGearDemo/scripts/build_arm.bat exits 0 and
    writes a non-empty .vxp
  * VXPEmu core boots the VXP (loadError empty, frames > 0, state not Error)
  * the live frames differ from each other, so the app really animates
  * card == card-again, so the fixture is deterministic across entry points
  * card, crop-y8, crop-y16 and crop-y0 are pairwise different, so both
    presentation paths and all three crop anchors reach the framebuffer
  * every presentation and card label matches its golden (the live frames are
    semantic only, see the note written into the goldens)

Run with `--update` after an intentional presentation change to rewrite the
goldens, and with `--shots` to keep PNG copies of every labelled frame under
reports/pocketgear/ for by-eye review.

Limitation kept honest: the reference's LFT+RGT latch (ESPboy_GameGear.ino:114-144)
needs two keys held at once, which the headless script cannot express - `key`
presses and releases one code for 180 ms. The gate therefore drives the single
pointer equivalent (ACT_MODE) and the combo path is verified by hand only.
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

os.environ.setdefault("PYTHONIOENCODING", "utf-8")
sys.stdout.reconfigure(encoding="utf-8", errors="replace")

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "app"))

from sdk_layout import vxpemu_executable  # noqa: E402

PROJECT = ROOT / "examples" / "PocketGearDemo"
GOLDEN = PROJECT / "tests" / "frame_hashes.json"
SHOTS = ROOT / "reports" / "pocketgear"
APP_NAME = "pocket_gear"

# Labels whose frames must all be pairwise different: the two display modes and
# the three crop anchors are four genuinely different presentations of one
# console frame.
PRESENTATION = ("card", "crop-y8", "crop-y16", "crop-y0")
# Determinism pair: the card is entered twice, 500 ms of live simulation apart.
STABLE = ("card", "card-again")
LIVE = ("live-a", "live-b")

SCRIPT = """\
wait 3000
hash live-a
wait 700
hash live-b
key 55
wait 500
hash card
key -6
wait 500
hash crop-y8
key 48
wait 500
hash crop-y16
key 48
wait 500
hash crop-y0
key -6
wait 400
key 55
wait 600
key 55
wait 500
hash card-again
"""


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
                            timeout=600)
    tail = (result.stdout or "")[-1200:] + (result.stderr or "")[-600:]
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


def run_emulator(artifact: Path, vxptest: Path) -> tuple[dict[str, str], Path, str]:
    (ROOT / "tmp").mkdir(exist_ok=True)
    outdir = Path(tempfile.mkdtemp(prefix="pocket_gear_", dir=str(ROOT / "tmp")))
    script = outdir / "frames.script"
    script.write_text(SCRIPT, encoding="utf-8")
    result = subprocess.run(
        [str(vxptest), str(artifact.resolve()), "12", str(outdir), str(script)],
        capture_output=True, text=True, errors="replace", timeout=180,
    )
    report = (outdir / "report.txt").read_text(encoding="utf-8", errors="replace") \
        if (outdir / "report.txt").is_file() else ""
    info = report_info(report)
    assert result.returncode == 0, f"VXPTest failed ({result.returncode})\n{report[-800:]}"
    assert not info.get("loadError"), f"emulator load error: {info['loadError']}"
    assert info.get("state") != "Error", report[-800:]
    assert int(info.get("frames") or 0) > 0, f"no frames rendered\n{report[-800:]}"
    print(f"OK  boot: state={info.get('state')} frames={info.get('frames')} "
          f"fps={info.get('fps')}")
    hashes = read_hashes(outdir)
    missing = [n for n in (*LIVE, *PRESENTATION, *STABLE) if n not in hashes]
    assert not missing, f"missing frame hashes: {missing}"
    return hashes, outdir, report


def check_semantics(hashes: dict[str, str]) -> None:
    assert hashes["live-a"] != hashes["live-b"], \
        "the running game produced the same frame twice - it is not simulating"
    assert hashes["card"] == hashes["card-again"], \
        ("the static card changed between entries: the fixture still reads a "
         "frame-dependent value (tick, animation phase, blip decay, timer)")
    seen = {}
    for name in PRESENTATION:
        digest = hashes[name]
        assert digest not in seen, (
            f"{name} and {seen[digest]} are the same frame: one presentation "
            "path never reached the framebuffer")
        seen[digest] = name
    for name in PRESENTATION:
        assert hashes[name] != hashes["live-a"], \
            f"{name} matches a live frame - the card did not freeze the console"
    print(f"OK  semantics: 4 distinct presentations, card deterministic, "
          f"live frames animating")


def save_shots(outdir: Path) -> list[str]:
    """Convert the labelled BMPs to PNG so the gate can be judged by eye."""
    from PIL import Image
    SHOTS.mkdir(parents=True, exist_ok=True)
    written = []
    for name in (*LIVE, *PRESENTATION):
        bmp = outdir / f"{name}.bmp"
        if not bmp.is_file():
            continue
        Image.open(bmp).convert("RGB").save(SHOTS / f"{name}.png")
        written.append(name)
    sheet = contact_sheet([n for n in written if (SHOTS / f"{n}.png").is_file()])
    if sheet:
        print(f"OK  shots: {SHOTS.relative_to(ROOT)} ({len(written)} frames + {sheet.name})")
    return written


def contact_sheet(names: list[str]) -> Path | None:
    """One row per frame, labelled, so a reviewer sees the crop cut the HUD and
    the scaled blend soften the digit strokes without opening five files."""
    from PIL import Image, ImageDraw
    tiles = []
    for name in names:
        path = SHOTS / f"{name}.png"
        if not path.is_file():
            continue
        img = Image.open(path).convert("RGB")
        img.thumbnail((240, 320))
        tiles.append((name, img))
    if not tiles:
        return None
    pad, label_h = 8, 16
    width = len(tiles) * (tiles[0][1].width + pad) + pad
    height = tiles[0][1].height + label_h + pad
    sheet = Image.new("RGB", (width, height), (16, 18, 24))
    draw = ImageDraw.Draw(sheet)
    for i, (name, img) in enumerate(tiles):
        x = pad + i * (img.width + pad)
        sheet.paste(img, (x, label_h))
        draw.text((x + 2, 3), name, fill=(232, 232, 232))
        draw.rectangle([x - 1, label_h - 1, x + img.width, label_h + img.height],
                       outline=(90, 96, 116))
    out = SHOTS / "pocketgear_presentations.png"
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
        # VXPEmu is a separate checkout; the SDK build gate has no emulator to
        # hash frames with, so report the gap instead of failing the pipeline.
        print("SKIP  frame hashes: VXPTest.exe not found (set VXPE_VXPTEST)")
        return 0
    hashes, outdir, report = run_emulator(artifact, vxptest)
    check_semantics(hashes)
    if shots:
        save_shots(outdir)
        SHOTS.mkdir(parents=True, exist_ok=True)
        (SHOTS / "vxptest_report.txt").write_text(report, encoding="utf-8")

    if update:
        info = report_info(report)
        GOLDEN.parent.mkdir(parents=True, exist_ok=True)
        GOLDEN.write_text(json.dumps({
            "vxp": f"{APP_NAME}.vxp",
            "vxp_bytes": artifact.stat().st_size,
            "screen": "240x320",
            "boot": {key: info.get(key, "")
                     for key in ("state", "frames", "fps", "seconds")},
            "note": "Static card (key 7) of examples/PocketGearDemo presented in "
                    "both display modes and at all three crop anchors; regenerate "
                    "with `python reports/harness_pocket_gear.py --update`. The "
                    "live-* frames are deliberately not goldens: the simulation "
                    "advances per tick and VXPTest's tick count at a fixed wall "
                    "clock offset varies between runs (49..64 frames over 12 s), "
                    "so they only have to differ from each other.",
            "frames": {k: hashes[k] for k in sorted(set(PRESENTATION) | set(STABLE))},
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
