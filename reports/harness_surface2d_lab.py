"""Build Surface2DLab for ARM, boot it in VXPEmu's core and hash its fixture frames.

The sample draws a static primitive card (key 7) built only from VxpSurface2D
calls with fixed colours and no tick input, so its framebuffer is stable across
runs. VXPTest drives the keys, dumps each card frame as a BMP and writes the
sha256 of the RGB32 pixels; this harness compares those hashes with the goldens
in examples/Surface2DLab/tests/frame_hashes.json.

Checks:
  * ARM build through examples/Surface2DLab/build_arm.bat exits 0 and writes a
    non-empty .vxp
  * VXPEmu core boots the VXP (loadError empty, frames > 0, state not Error)
  * card / card-clip-off / card-palette hashes match the recorded goldens

Run with `--update` after an intentional primitive change to rewrite the goldens.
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

PROJECT = ROOT / "examples" / "Surface2DLab"
GOLDEN = PROJECT / "tests" / "frame_hashes.json"
APP_NAME = "surface2d_lab"

# Key 7 opens the card, 5 toggles clip, 0 cycles palette. The palette frame must
# hash the same as the plain card: the fixture deliberately ignores the palette.
SCRIPT = """\
wait 1200
key 55
wait 400
hash card
key 53
wait 400
hash card-clip-off
key 53
wait 400
key 48
wait 400
hash card-palette
"""


def resolve_vxptest() -> Path | None:
    configured = os.environ.get("VXPE_VXPTEST", "").strip()
    candidates = [
        Path(configured) if configured else None,
        vxpemu_executable().with_name("VXPTest.exe"),
        ROOT.parent / "VXPEmu" / "build-new" / "VXPTest.exe",
        Path("D:/MRE/VXPEmu/build-new/VXPTest.exe"),
        Path("D:/MRE/VXPEmu/deploy/stage/VXPTest.exe"),
    ]
    for candidate in candidates:
        if candidate and candidate.is_file():
            return candidate
    return None


def build_arm() -> Path:
    build_bat = PROJECT / "build_arm.bat"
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


def run_emulator(artifact: Path, vxptest: Path) -> tuple[dict[str, str], Path, str]:
    (ROOT / "tmp").mkdir(exist_ok=True)
    outdir = Path(tempfile.mkdtemp(prefix="surface2d_lab_", dir=str(ROOT / "tmp")))
    script = outdir / "frames.script"
    script.write_text(SCRIPT, encoding="utf-8")
    result = subprocess.run(
        [str(vxptest), str(artifact.resolve()), "8", str(outdir), str(script)],
        capture_output=True, text=True, errors="replace", timeout=180,
    )
    report = (outdir / "report.txt").read_text(encoding="utf-8", errors="replace") \
        if (outdir / "report.txt").is_file() else ""
    info = {}
    for line in report.splitlines():
        if "=" in line:
            key, _, value = line.partition("=")
            info[key] = value
    assert result.returncode == 0, f"VXPTest failed ({result.returncode})\n{report[-800:]}"
    assert not info.get("loadError"), f"emulator load error: {info['loadError']}"
    assert info.get("state") != "Error", report[-800:]
    assert int(info.get("frames") or 0) > 0, f"no frames rendered\n{report[-800:]}"
    print(f"OK  boot: state={info.get('state')} frames={info.get('frames')}")
    hashes = read_hashes(outdir)
    missing = [name for name in ("card", "card-clip-off", "card-palette")
               if name not in hashes]
    assert not missing, f"missing frame hashes: {missing}"
    assert hashes["card"] == hashes["card-palette"], \
        "card fixture changed with the palette; it must be palette independent"
    assert hashes["card"] != hashes["card-clip-off"], \
        "clip toggle did not change the fixture frame"
    return hashes, outdir, report


def load_golden() -> dict:
    assert GOLDEN.is_file(), f"missing goldens: {GOLDEN}"
    return json.loads(GOLDEN.read_text(encoding="utf-8"))


def main() -> int:
    update = "--update" in sys.argv[1:]
    artifact = build_arm()
    vxptest = resolve_vxptest()
    if vxptest is None:
        # VXPEmu is a separate checkout; the SDK build gate has no emulator to
        # hash frames with, so report the gap instead of failing the pipeline.
        print("SKIP  frame hashes: VXPTest.exe not found (set VXPE_VXPTEST)")
        return 0
    hashes, outdir, _ = run_emulator(artifact, vxptest)

    if update:
        GOLDEN.parent.mkdir(parents=True, exist_ok=True)
        GOLDEN.write_text(json.dumps({
            "vxp": f"{APP_NAME}.vxp",
            "screen": "240x320",
            "note": "Static primitive card (key 7) of examples/Surface2DLab; "
                    "regenerate with `python reports/harness_surface2d_lab.py --update`.",
            "frames": hashes,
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
    shutil.rmtree(outdir, ignore_errors=True)
    print("PASS_ALL")
    return 0


if __name__ == "__main__":
    sys.exit(main())
