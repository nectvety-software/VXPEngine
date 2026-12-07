"""Build PixeloramaLab for ARM, boot it in VXPEmu and gate the seven Pixelorama modules.

The sample is a 240x320 lab with two modes.

LIVE (default): panel 0 runs the focused module at the selected option, panel 1
sweeps the whole option space, the readout prints that module's law plus the
selfcheck bits.  The frame carries the tick, so live frames are semantic only.

CARD (OK key): all six arms at their canonical option, no tick anywhere, the
animation cursor pinned to one frame - a static fixture that can be hashed.
In this mode digits 1..6 replace one module with its identity (COPY/255 blit,
plain fill, no remap, body only, no recolour, first frame), so the fixture also
carries a built-in per-primitive sensitivity proof: if a module's off-frame is
not a golden of its own, that module never reached the framebuffer.

VXPTest drives keys/pen and writes <label>.hash; the gate compares them with the
goldens in examples/PixeloramaLab/tests/frame_hashes.json.

Checks:
  * ARM build through examples/PixeloramaLab/scripts/build_arm.bat exits 0 and
    writes a non-empty .vxp
  * VXPEmu core boots the VXP (loadError empty, frames > 0, state not Error)
  * live frames differ from each other, so the app really animates
  * card == card-again == card-after-tap, so the fixture is deterministic and a
    pen tap that restores the state restores the pixels
  * card and the six off-frames are pairwise different (seven distinct frames)
  * card-tapA equals card-off-a: one tap toggles exactly one module (rule 11)
  * every labelled frame matches its golden

Run with `--update` after an intentional rendering change to rewrite the goldens,
and with `--shots` to keep PNG copies plus a contact sheet under
reports/pixelorama_lab/ for by-eye review.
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

PROJECT = ROOT / "examples" / "PixeloramaLab"
GOLDEN = PROJECT / "tests" / "frame_hashes.json"
SHOTS = ROOT / "reports" / "pixelorama_lab"
APP_NAME = "pixelorama_lab"

# The static fixture and the six identity substitutions it is built from.
OFF = tuple(f"card-off-{i + 1}" for i in range(6))
FIXTURE = ("card", *OFF, "card-again", "card-tapA", "card-tap-back")
LIVE = ("live-a", "live-b", "live-c", "live-d", "live-e", "live-f")

# MRE key codes: -5 OK, -1 UP, 49..54 NUM1..NUM6.
# Panel 0 (arm A) spans x 2..117, y 16..111, so (60,60) is inside it.
SCRIPT = """\
wait 2600
hash live-a
key 50
wait 500
hash live-b
key 51
wait 500
hash live-c
key 52
wait 500
hash live-d
key 53
wait 500
hash live-e
key 54
wait 500
hash live-f
key -5
wait 500
hash card
key 49
wait 400
hash card-off-1
key 49
wait 400
hash card-off-1-restored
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
key 53
wait 400
hash card-off-5
key 53
wait 400
key 54
wait 400
hash card-off-6
key 54
wait 400
tap 60 60
wait 400
hash card-tapA
tap 60 60
wait 400
hash card-tap-back
key -5
wait 900
key 49
wait 300
key 49
wait 300
key -5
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


def run_emulator(artifact: Path, vxptest: Path) -> tuple[dict[str, str], Path, str]:
    (ROOT / "tmp").mkdir(exist_ok=True)
    outdir = Path(tempfile.mkdtemp(prefix="pixelorama_lab_", dir=str(ROOT / "tmp")))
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
    print(f"OK  boot: state={info.get('state')} frames={info.get('frames')} "
          f"fps={info.get('fps')}")
    hashes = read_hashes(outdir)
    missing = [n for n in (*LIVE, *FIXTURE, "card-off-1-restored") if n not in hashes]
    assert not missing, f"missing frame hashes: {missing}"
    return hashes, outdir, report


def check_semantics(hashes: dict[str, str]) -> None:
    # The live tour walks the six arms; consecutive arms must differ, otherwise a
    # key never reached the app or an arm draws the same picture as its neighbour.
    for a, b in zip(LIVE, LIVE[1:]):
        assert hashes[a] != hashes[b], f"{a} and {b} are identical: the live tour is frozen"

    # A static fixture must survive leaving and re-entering it.
    assert hashes["card"] == hashes["card-again"], \
        ("the card changed between entries: the fixture still reads a "
         "frame-dependent value (tick, animation cursor, sweep state)")
    assert hashes["card-off-1"] != hashes["card-off-1-restored"], \
        "toggling module A off did not change the frame - arm A draws nothing"
    assert hashes["card-off-1-restored"] == hashes["card"], \
        "toggling module A back on did not restore the card"

    # Every module must be observably load-bearing, and the six substitutions must
    # be six different pictures, not one generic blank panel.
    seen = {}
    for name in OFF:
        digest = hashes[name]
        assert digest not in seen, (
            f"{name} is the same frame as {seen[digest]}: two modules' identity "
            "paths coincide, so one of them is dead code")
        seen[digest] = name
    for name in OFF:
        assert hashes[name] != hashes["card"], \
            f"{name} equals the card: module {name[-1]} draws nothing extra"

    # Pen contract (rule 11): one tap = one state change, and the second tap
    # restores the exact pixels of the hashed golden.
    assert hashes["card-tapA"] == hashes["card-off-1"], \
        ("tap on panel A does not match the key-1 off-frame: the pen event "
         "arrived twice, not at all, or hit the wrong panel")
    assert hashes["card-tap-back"] == hashes["card"], \
        "the second tap did not restore the card: pen events are doubled"

    for name in (*OFF, "card"):
        assert hashes[name] != hashes["live-a"], \
            f"{name} matches a live frame - the card did not freeze the lab"
    print("OK  semantics: 6 live arms animating, 7 distinct card frames, "
          "card deterministic, pen = one toggle")


def save_shots(outdir: Path) -> list[str]:
    """Convert the labelled BMPs to PNG so the gate can be judged by eye."""
    from PIL import Image
    SHOTS.mkdir(parents=True, exist_ok=True)
    written = []
    for name in (*LIVE, *FIXTURE, "card-off-1-restored"):
        bmp = outdir / f"{name}.bmp"
        if not bmp.is_file():
            continue
        Image.open(bmp).convert("RGB").save(SHOTS / f"{name}.png")
        written.append(name)
    for group, label in ((LIVE, "live_arms"), (FIXTURE, "card_fixture")):
        sheet = contact_sheet([n for n in group if (SHOTS / f"{n}.png").is_file()],
                              SHOTS / f"pixelorama_lab_{label}.png")
        if sheet:
            print(f"OK  sheet: {sheet.relative_to(ROOT)}")
    print(f"OK  shots: {SHOTS.relative_to(ROOT)} ({len(written)} frames)")
    return written


def contact_sheet(names: list[str], out: Path, cols: int = 4) -> Path | None:
    """Tiles at 1:1 so a reviewer can see the outline ring, the dither screen and
    the onion ghosts without opening a dozen files."""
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
    check_semantics(hashes)
    if shots:
        save_shots(outdir)
        SHOTS.mkdir(parents=True, exist_ok=True)
        (SHOTS / "vxptest_report.txt").write_text(report, encoding="utf-8")

    wanted = {k: hashes[k] for k in (*FIXTURE, "card-off-1-restored")}
    if update:
        info = report_info(report)
        GOLDEN.parent.mkdir(parents=True, exist_ok=True)
        GOLDEN.write_text(json.dumps({
            "vxp": f"{APP_NAME}.vxp",
            "vxp_bytes": artifact.stat().st_size,
            "screen": "240x320",
            "boot": {key: info.get(key, "")
                     for key in ("state", "frames", "fps", "seconds")},
            "note": "Static card of examples/PixeloramaLab: all six Pixelorama "
                    "arms at their canonical option, then each arm replaced by its "
                    "identity with digits 1..6 (card-off-N). card-tapA/card-tap-back "
                    "are the pen proof (one tap on panel A = the key-1 substitution, "
                    "a second tap restores the card); card-again re-enters the card "
                    "after a live tour and must equal card. Regenerate with "
                    "`python reports/harness_pixelorama_lab.py --update`. The "
                    "live-* frames are deliberately not goldens: the readout prints "
                    "the tick and arm F prints the animation cursor, so they change "
                    "every frame by design and only have to differ from each other.",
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
