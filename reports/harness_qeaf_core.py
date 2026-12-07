"""Gate the coremre-as-app-side-core integration inside VXPQeaf.

VXPQeaf is a second, independent host for the same guest binaries: Unicorn ARM
Thumb emulation with the firmware dispatched by *exported symbol name* through a
~215-entry func_map, while VXPEmu is the engine's own emulator. An app built
against the signed coremre package has to render identically on both, otherwise
the package is only usable by the engine that produced it.

Default (headless) checks:
  * tools/verify_core.py accepts the selected package (RSA signature + per-file
    SHA-256), and the package really carries the headers the sample includes plus
    the ones the newest core release ships -
    two packages can share a version string with different contents, so the
    manifest digest is what identifies one
  * every archived VXPQeaf framebuffer still matches its VXPEmu golden pixel for
    pixel (tools/verify_qeaf_capture.py), which is what the numbers quoted in
    docs/QEAF_INTEGRATION.md trace back to
  * a one-pixel mutation of a capture FAILS the comparison, so a match is not
    the tool being asleep
  * ShotRec::capture() still writes its PNG with red and blue exchanged, so the
    verifier's rb_swapped column is the honest reading and not a silent fix

`--build` adds the cross-build: VXPQeaf's tools/build_core_app.ps1 configures the
sample with -DCOREMRE_PACKAGE_DIR (never the engine work tree) and produces a
.vxp whose digest is compared with the recorded one *only when the recorded one
came from the same package manifest*; a new core release re-baselines instead of
failing, and a digest change under an unchanged manifest is a real
non-determinism bug.

`--live` additionally boots that .vxp on VXPQeaf through tools/run_core_app.ps1,
presses key 7 to freeze the card and captures the framebuffer from the emulator
window. This needs a desktop session and is therefore opt-in.

Limitation kept honest: VXPQeaf has no headless mode - core/VXPQeafEmu.cpp opens
the SFML window unconditionally - so `--live` cannot run in a CI shell, and the
archived captures under reports/qeaf/ are the durable evidence between runs.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

os.environ.setdefault("PYTHONIOENCODING", "utf-8")
sys.stdout.reconfigure(encoding="utf-8", errors="replace")

ROOT = Path(__file__).resolve().parents[1]
PY = ROOT / ".venv" / "Scripts" / "python.exe"
QEAF = Path("D:/MRE/VXPQeaf Emu")
PKG = ROOT / "packaging" / "coremre" / "2.0.0"
SAMPLE = ROOT / "examples" / "PocketGearDemo"
REPORTS = ROOT / "reports" / "qeaf"
STATE = REPORTS / "integration.json"

# Headers the sample compiles against; a package missing any of these is not
# the core the sample was written for, whatever its version string says.
REQUIRE = [
    "include/graphics/VxpPalette2D.h",
    "include/graphics/VxpSubpix2D.h",
    "include/graphics/VxpBlend2D.h",
    "include/graphics/VxpToneMap2D.h",
    "include/graphics/VxpOutline2D.h",
    "include/graphics/VxpAnim2D.h",
    "include/action2d/VxpTilemap2D.h",
]

# capture png -> golden png, both relative to this repo
PAIRS = {
    "vxpqeaf-pocketgear-card.png": ROOT / "reports" / "pocketgear" / "card.png",
    "vxpqeaf-packagebuild-card.png": ROOT / "reports" / "pocketgear" / "card.png",
    "vxpqeaf-live-capture.png": ROOT / "reports" / "pocketgear" / "card.png",
}

FAILURES: list[str] = []


def fail(msg: str) -> None:
    FAILURES.append(msg)
    print(f"FAIL {msg}")


def ok(msg: str) -> None:
    print(f"ok   {msg}")


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def run(cmd: list[str], cwd: Path | None = None) -> subprocess.CompletedProcess[str]:
    return subprocess.run(cmd, cwd=cwd, capture_output=True, text=True,
                          encoding="utf-8", errors="replace")


def differing(text: str) -> int:
    m = re.search(r"differing=(\d+)", text)
    return int(m.group(1)) if m else -1


def resolve_package() -> dict | None:
    """Ask VXPQeaf's resolver which signed package an app build would get."""
    proc = run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass",
                "-File", str(QEAF / "tools" / "coremre_sdk.ps1"),
                "-Require", ",".join(REQUIRE)])
    for line in proc.stdout.splitlines():
        if line.startswith("COREMRE_PACKAGE_DIR="):
            path = Path(line.split("=", 1)[1].strip())
            row = next((l for l in proc.stdout.splitlines()
                        if "SELECTED" in l and str(path) in l), "")
            files = int(re.search(r"files=(\d+)", row).group(1)) if row else -1
            digest = re.search(r"manifest=([0-9a-f]+)", row).group(1) if row else ""
            ok(f"resolver selected {path} (files={files} manifest={digest})")
            return {"path": path.as_posix(), "files": files, "manifest_prefix": digest}
    fail("coremre_sdk.ps1 selected no usable package")
    print(proc.stdout)
    return None


def check_signature(pkg: Path) -> None:
    proc = run([str(PY), str(ROOT / "tools" / "verify_core.py"), str(pkg)])
    if proc.returncode != 0:
        fail(f"verify_core.py rejected {pkg}: {proc.stdout.strip()} {proc.stderr.strip()}")
    else:
        ok("package signature " + proc.stdout.strip())


def check_headers(pkg: Path) -> None:
    missing = [h for h in REQUIRE if not (pkg / h).is_file()]
    if missing:
        fail(f"package {pkg} lacks headers the sample and the current core "
             f"release need: {', '.join(missing)}")
    else:
        ok(f"package carries all {len(REQUIRE)} required headers")


def compare(capture: Path, golden: Path, json_out: Path | None) -> dict:
    cmd = [str(PY), str(ROOT / "tools" / "verify_qeaf_capture.py"),
           "--capture", str(capture), "--golden", str(golden)]
    if json_out:
        cmd += ["--json", str(json_out)]
    proc = run(cmd)
    out = {}
    for line in proc.stdout.splitlines():
        if " " in line and "=" in line:
            k, _, v = line.partition(" ")
            out[k] = v.strip()
    return {"exit": proc.returncode, "fields": out, "stdout": proc.stdout.strip()}


def check_archived_captures() -> None:
    for name, golden in PAIRS.items():
        cap = REPORTS / name
        if not cap.is_file():
            fail(f"missing archived capture reports/qeaf/{name}")
            continue
        res = compare(cap, golden, None)
        swapped = differing(res["fields"].get("rb_swapped", ""))
        as_saved = differing(res["fields"].get("as_saved", ""))
        if res["exit"] != 0 or swapped != 0:
            fail(f"{name} vs {golden.name}: differing={swapped}")
        else:
            ok(f"{name} == {golden.name} pixel for pixel "
               f"({as_saved} differ as saved, {swapped} after the R/B exchange)")


def check_mutant() -> None:
    """Prove the comparison can fail: perturb one pixel of a matching capture."""
    from PIL import Image

    src = REPORTS / "vxpqeaf-packagebuild-card.png"
    if not src.is_file():
        fail("no capture to mutate")
        return
    tmp = Path(os.environ.get("TEMP", ".")) / "qeaf_mutant.png"
    im = Image.open(src).convert("RGB")
    r, g, b = im.getpixel((100, 100))
    im.putpixel((100, 100), ((r + 1) & 255, g, b))
    im.save(tmp)
    res = compare(tmp, ROOT / "reports" / "pocketgear" / "card.png", None)
    tmp.unlink(missing_ok=True)
    if res["exit"] == 0:
        fail("one-pixel mutation still reported MATCH - the comparison proves nothing")
    else:
        ok("one-pixel mutation rejected: " + res["fields"].get("rb_swapped", "?"))


def check_shotrec_channel_order() -> None:
    """The rail screenshot is still B,G,R while sf::Image wants R,G,B."""
    src = QEAF / "core" / "ShotRec.cpp"
    if not src.is_file():
        fail(f"cannot read {src}")
        return
    text = src.read_text(encoding="utf-8", errors="replace")
    writes_bgra = re.search(r"dst\[i \* 4 \+ 0\][^\n]*blue", text) is not None
    feeds_image = "img.create" in text
    if writes_bgra and feeds_image:
        ok("ShotRec::capture() still hands sf::Image B,G,R bytes - captures need the R/B exchange")
    else:
        fail("ShotRec::capture() channel order changed - re-check verify_qeaf_capture.py "
             "before trusting reports/qeaf/*")


def build_against_package(pkg: Path) -> dict | None:
    build = ROOT / "tmp" / "qeaf_build"
    shutil.rmtree(build, ignore_errors=True)  # a clean tree: an incremental no-op would time at ~2 s
    started = time.time()
    proc = run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass",
                "-File", str(QEAF / "tools" / "build_core_app.ps1"),
                "-Project", str(SAMPLE), "-BuildDir", str(build),
                "-Require", ",".join(REQUIRE)])
    tail = "\n".join(proc.stdout.splitlines()[-6:])
    vxp = build / "main" / "pocket_gear.vxp"
    if proc.returncode != 0 or not vxp.is_file():
        fail("package cross-build failed:\n" + tail + "\n" + proc.stderr[-800:])
        return None
    manifest_prefix = sha256(pkg / "manifest.json")[:16]
    info = {
        "vxp": vxp.as_posix(),
        "bytes": vxp.stat().st_size,
        "sha256": sha256(vxp),
        "seconds": round(time.time() - started, 1),
        "package": pkg.as_posix(),
        "package_manifest": manifest_prefix,
    }
    ok(f"clean cross-build produced {vxp.name} ({info['bytes']} B in {info['seconds']} s) "
       f"from package manifest {manifest_prefix}")
    previous = {}
    if STATE.is_file():
        try:
            previous = json.loads(STATE.read_text(encoding="utf-8")).get("package_build", {})
        except (ValueError, OSError):
            previous = {}
    # "Reproducible" means the same *inputs* give the same bytes. A new core
    # release changes the inputs on purpose, so the recorded digest is only a
    # comparison when the package manifest is still the one that produced it -
    # otherwise every release trips a gate that is really asking a different
    # question, and a genuine non-determinism bug hides inside the expected
    # churn it just caused.
    if previous.get("sha256") and previous.get("package_manifest") == manifest_prefix:
        if previous["sha256"] != info["sha256"]:
            fail("same package manifest, different .vxp digest: the cross-build is "
                 f"not deterministic ({previous['sha256'][:16]}... -> "
                 f"{info['sha256'][:16]}...)")
        else:
            ok("cross-build reproduced the recorded .vxp digest for this manifest")
    elif previous.get("sha256"):
        ok(f"package manifest changed ({previous.get('package_manifest', '?')[:16]} -> "
           f"{manifest_prefix}), so {previous['sha256'][:16]}... -> "
           f"{info['sha256'][:16]}... is a new baseline, not a regression")
    return info


def live_boot() -> dict | None:
    build_vxp = ROOT / "tmp" / "qeaf_build" / "main" / "pocket_gear.vxp"
    if not build_vxp.is_file():
        fail(f"--live needs a built vxp, not found: {build_vxp}")
        return None
    out = REPORTS / "vxpqeaf-live-capture.png"
    proc = run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass",
                "-File", str(QEAF / "tools" / "run_core_app.ps1"),
                "-Vxp", str(build_vxp), "-Press", "7", "-Shot", str(out)])
    if proc.returncode != 0 or not out.is_file():
        fail("live boot failed:\n" + proc.stdout[-800:] + "\n" + proc.stderr[-500:])
        return None
    res = compare(out, ROOT / "reports" / "pocketgear" / "card.png", None)
    info = {"shot": out.as_posix(), "bytes": out.stat().st_size,
            "verdict": "match" if res["exit"] == 0 else "mismatch",
            "window": next((l for l in proc.stdout.splitlines() if l.startswith("WINDOW")), "")}
    if res["exit"] != 0:
        fail("live capture does not match the golden")
    else:
        ok(f"live capture == golden ({info['window']})")
    return info


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", action="store_true", help="also cross-build the sample against the package")
    ap.add_argument("--live", action="store_true", help="also boot it on VXPQeaf and capture (needs a desktop)")
    args = ap.parse_args()

    if not PY.is_file():
        fail(f"missing {PY}")
        return 1

    # The suite runs on machines without the second emulator installed; that is
    # an absent host, not a broken core, so it must not turn the gate red.
    if not (QEAF / "tools" / "coremre_sdk.ps1").is_file():
        print(f"SKIP - VXPQeaf not installed at {QEAF}")
        return 0

    picked = resolve_package()
    if not picked:
        return 1
    pkg = Path(picked["path"])
    check_signature(pkg)
    check_headers(pkg)
    check_archived_captures()
    check_mutant()
    check_shotrec_channel_order()

    state = {"package": picked,
             "captures": {name: str(PAIRS[name].name) for name in PAIRS}}
    # A run without --build must not drop the recorded digest: the reproducibility
    # check reads it back on the next --build.
    if STATE.is_file():
        try:
            for key in ("package_build", "live"):
                carried = json.loads(STATE.read_text(encoding="utf-8")).get(key)
                if carried:
                    state[key] = carried
        except (ValueError, OSError):
            pass
    if args.build:
        built = build_against_package(pkg)
        if built:
            state["package_build"] = built
    if args.live:
        live = live_boot()
        if live:
            state["live"] = live

    REPORTS.mkdir(parents=True, exist_ok=True)
    STATE.write_text(json.dumps(state, indent=2) + "\n", encoding="utf-8")
    ok("wrote " + STATE.as_posix())

    print(("PASS" if not FAILURES else f"FAIL ({len(FAILURES)})") + " - harness_qeaf_core")
    return 0 if not FAILURES else 1


if __name__ == "__main__":
    sys.exit(main())
