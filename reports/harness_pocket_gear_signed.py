"""Gate the packaged PocketGearDemo signature: container integrity, retail verdict, behaviour.

Signing is supposed to be the last thing that touches a package, so this gate
proves three separate claims instead of asserting one:

  * **Container** - the retail-signed file is byte-identical to the package it
    came from apart from the 64-byte signature field and the single cert-id byte
    in the tag table, and its size does not change. A size delta means something
    re-packed the file, not that it was signed. The engine's own signer is
    *not* byte-neutral - it rewrites the IMSI tag to `*` as well, which shrinks
    the package by the length difference - so the gate measures both and holds
    each route to its own contract.
  * **Retail verdict** - `vxpsign will-run` is the only verdict that counts: it
    RSA-decrypts the signature with the in-ROM retail key the way the firmware
    does. `vxpsign info` prints `S30+: PASS` for the engine's per-app key too,
    because it only reads certid and non-zero bytes, so the gate records both and
    requires them to disagree for the dev build.
  * **Behaviour** - the signed package is booted in VXPEmu's headless core with
    the same VXPTest tour the unsigned gate uses, and its five golden frames must
    still match. If signing changed the payload the hashes would move.

The retail private key never enters the project or the repository: it lives in
the keystore and is passed to vxpsign as a bare filename with the keystore as
the working directory. Override the location with `VXPE_KEYSTORE` /
`VXPE_RETAIL_KEY`; with no keystore on this machine the gate reports SKIP.

Run: `python reports/harness_pocket_gear_signed.py`
"""
import hashlib
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

os.environ.setdefault("PYTHONIOENCODING", "utf-8")
sys.stdout.reconfigure(encoding="utf-8", errors="replace")

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "app"))
sys.path.insert(0, str(ROOT / "reports"))

import harness_pocket_gear as pg  # noqa: E402
import signing_service as ss  # noqa: E402

KESTORE = Path(os.environ.get("VXPE_KEYSTORE", r"D:\MRE\keystore\signing"))
RETAIL_KEY_NAME = os.environ.get("VXPE_RETAIL_KEY", "s30-retail-cert100.pem")
VXPSIGN = KESTORE / "vxpsign" / "vxpsign.exe"

PROJECT = pg.PROJECT
UNSIGNED = PROJECT / "build-arm" / "main" / f"{pg.APP_NAME}.vxp"
DEV_SIGNED = PROJECT / "build-arm-signed" / "main" / f"{pg.APP_NAME}-signed.vxp"
RETAIL_SIGNED = PROJECT / "build-arm-signed" / "main" / f"{pg.APP_NAME}-retail.vxp"
REPORT = ROOT / "reports" / "pocketgear" / "signing.json"
SHOTS = ROOT / "reports" / "pocketgear" / "signed"
TRAILER = 86
CERTID_TAG_VALUE = 0x64  # 100


def run(args, cwd=None) -> str:
    result = subprocess.run([str(a) for a in args],
                            cwd=str(cwd) if cwd else None,
                            capture_output=True, text=True, errors="replace",
                            timeout=180)
    return (result.stdout or "") + (result.stderr or "")


def line_value(text: str, prefix: str) -> str:
    for line in text.splitlines():
        if line.startswith(prefix):
            return line.split(":", 1)[1].strip()
    return ""


def verdict(path: Path) -> str:
    text = run([VXPSIGN, "will-run", path], cwd=KESTORE)
    found = line_value(text, "VERDICT")
    assert found, f"no VERDICT from will-run:\n{text}"
    return found


def info(path: Path) -> dict:
    """Parse the signer's own report so no field name is hard-coded here."""
    text = run([VXPSIGN, "info", path], cwd=KESTORE)
    fields = {}
    for line in text.splitlines():
        key, sep, value = line.partition(":")
        if sep and key.strip() and not key.startswith(" "):
            fields[key.strip()] = value.strip()
    return fields


def container_diff(signed: Path) -> dict:
    """Describe exactly what the signature wrote, without asserting yet."""
    before, after = UNSIGNED.read_bytes(), signed.read_bytes()
    trailer = len(after) - TRAILER
    # A re-packed file (the engine route) shifts the tail, so positional diffs are
    # only meaningful over the bytes both files actually have.
    common = min(len(before), len(after))
    diffs = [i for i in range(common) if before[i] != after[i]]
    pre = [i for i in diffs if i < trailer]
    post = [i for i in diffs if i >= trailer]
    sig_lo, sig_hi = trailer + 10, trailer + 74
    return {"bytes": len(after), "size_delta": len(after) - len(before),
            "tag_diff_count": len(pre),
            "tag_diffs": [(i, before[i], after[i]) for i in pre[:12]],
            "certid_tag_set": any(value == CERTID_TAG_VALUE
                                  for _i, _from, value in [(i, before[i], after[i]) for i in pre]),
            "signature_bytes_changed": len(post),
            "wrote_outside_signature_field": [i for i in post
                                              if not sig_lo <= i < sig_hi]}


def main_gate(check: list[str], label: str, ok: bool, detail: str) -> None:
    print(f"{'OK  ' if ok else 'FAIL'}  {label}: {detail}")
    if not ok:
        check.append(label)


def sign_with_engine() -> dict:
    """Produce the engine's own per-app-identity build, the IDE menu's output."""
    DEV_SIGNED.parent.mkdir(parents=True, exist_ok=True)
    args = ss.signer_arguments(UNSIGNED, DEV_SIGNED, PROJECT)
    result = subprocess.run([sys.executable, *[str(a) for a in args]],
                            capture_output=True, text=True, errors="replace", timeout=180)
    assert result.returncode == 0, result.stdout + result.stderr
    # The signer copies the previous output aside on every run; this gate re-signs
    # on every `run_windows.bat test`, so keep one rollback copy and drop the rest.
    stale = sorted(DEV_SIGNED.parent.glob(DEV_SIGNED.name + ".backup-*"), reverse=True)[1:]
    for path in stale:
        path.unlink(missing_ok=True)
    return {"identity": ss.identity_dir(PROJECT).name,
            "output": DEV_SIGNED.relative_to(ROOT).as_posix()}


def sign_retail() -> dict:
    if not VXPSIGN.is_file() or not (KESTORE / RETAIL_KEY_NAME).is_file():
        raise AssertionError(f"retail signing unavailable: need {VXPSIGN} and "
                             f"{KESTORE / RETAIL_KEY_NAME}")
    RETAIL_SIGNED.parent.mkdir(parents=True, exist_ok=True)
    go = run([VXPSIGN, "go", UNSIGNED, RETAIL_SIGNED, "--key", RETAIL_KEY_NAME,
              "--appid", ss.read_app_id(PROJECT), "--ram", "800"], cwd=KESTORE)
    assert RETAIL_SIGNED.is_file(), f"vxpsign go wrote nothing:\n{go}"
    check = run([VXPSIGN, "check-key", RETAIL_KEY_NAME], cwd=KESTORE)
    assert "KEY RETAIL" in check, f"the configured key is not the retail key:\n{check}"
    return {"result": [line for line in go.splitlines() if line.strip()][-1],
            "check_key": line_value(check, "VERDICT")}


def behaviour_gate(vxptest: Path, shots: bool) -> dict:
    hashes, outdir, report = pg.run_emulator(RETAIL_SIGNED, vxptest)
    pg.check_semantics(hashes)
    golden = pg.load_golden()["frames"]
    failures = [name for name in golden if golden[name] != hashes.get(name)]
    kept = ""
    if shots:
        # Keep the signed build's own frames so a reviewer can look at them and
        # confirm the signature did not cost anything visible.
        from PIL import Image
        SHOTS.mkdir(parents=True, exist_ok=True)
        for name in (*pg.LIVE, *pg.PRESENTATION):
            bmp = outdir / f"{name}.bmp"
            if bmp.is_file():
                Image.open(bmp).convert("RGB").save(SHOTS / f"signed-{name}.png")
        (SHOTS / "signed-vxptest_report.txt").write_text(report, encoding="utf-8")
        kept = SHOTS.relative_to(ROOT).as_posix()
    shutil.rmtree(outdir, ignore_errors=True)
    assert not failures, [f"{name}: golden={golden[name]} signed={hashes[name]}"
                          for name in failures]
    return {"frames_matched": len(golden), "frames": golden, "shots": kept}


def main() -> int:
    failed: list[str] = []
    shots = "--shots" in sys.argv[1:]
    if not UNSIGNED.is_file():
        pg.build_arm()
    if not VXPSIGN.is_file() or not (KESTORE / RETAIL_KEY_NAME).is_file():
        print(f"SKIP  retail signing: keystore not found at {KESTORE} "
              "(set VXPE_KEYSTORE / VXPE_RETAIL_KEY)")
        return 0

    package_size = UNSIGNED.stat().st_size
    engine = sign_with_engine()
    engine_info = info(DEV_SIGNED)
    engine_diff = container_diff(DEV_SIGNED)
    engine_verdict = verdict(DEV_SIGNED)
    main_gate(failed, "engine certid", engine_info.get("S30+", "").startswith("PASS"),
              f"{engine['output']} info={engine_info.get('S30+')}")
    main_gate(failed, "engine is dev-only", "REFUSES" in engine_verdict,
              f"will-run: {engine_verdict}")
    print(f"NOTE  engine signer rewrote {engine_diff['tag_diff_count']} tag bytes and "
          f"shifted the package by {engine_diff['size_delta']} bytes (IMSI -> '*'); "
          f"this route is not byte-neutral")

    unsigned_verdict = verdict(UNSIGNED)
    main_gate(failed, "package starts unsigned", "UNSIGNED" in unsigned_verdict,
              f"will-run: {unsigned_verdict}")

    retail = sign_retail()
    retail_info = info(RETAIL_SIGNED)
    retail_diff = container_diff(RETAIL_SIGNED)
    retail_verdict = verdict(RETAIL_SIGNED)
    main_gate(failed, "retail byte-neutral size", retail_diff["size_delta"] == 0,
              f"{retail_diff['bytes']} bytes == package {package_size}")
    main_gate(failed, "retail touched only cert-id tag",
              retail_diff["tag_diff_count"] == 1 and retail_diff["certid_tag_set"],
              f"tag diffs {retail_diff['tag_diffs']}")
    main_gate(failed, "retail wrote only the signature field",
              not retail_diff["wrote_outside_signature_field"]
              and 0 < retail_diff["signature_bytes_changed"] <= 64,
              f"{retail_diff['signature_bytes_changed']} of 64 sig bytes changed")
    main_gate(failed, "retail certid 100", retail_info.get("S30+", "").startswith("PASS"),
              f"info={retail_info.get('S30+')}")
    main_gate(failed, "retail will run", "RETAIL WILL OPEN" in retail_verdict,
              f"will-run: {retail_verdict}")

    vxptest = pg.resolve_vxptest()
    if vxptest is None:
        behaviour = {"skipped": "VXPTest.exe not found (set VXPE_VXPTEST)"}
        print("SKIP  behaviour: no VXPTest.exe on this machine")
    else:
        behaviour = behaviour_gate(vxptest, shots)
        main_gate(failed, "behaviour neutral", True,
                  f"signed package matches all {behaviour['frames_matched']} golden frames"
                  + (f", shots in {behaviour['shots']}" if behaviour['shots'] else ""))

    REPORT.parent.mkdir(parents=True, exist_ok=True)
    REPORT.write_text(json.dumps({
        "package": {"path": UNSIGNED.relative_to(ROOT).as_posix(),
                    "bytes": package_size,
                    "sha256": hashlib.sha256(UNSIGNED.read_bytes()).hexdigest()},
        "app_id": ss.read_app_id(PROJECT), "vendor": ss.read_vendor(PROJECT),
        "unsigned_will_run": unsigned_verdict,
        "engine_signed": {**engine, "info": engine_info, "will_run": engine_verdict,
                          "container": engine_diff,
                          "byte_neutral": engine_diff["size_delta"] == 0},
        "retail_signed": {"path": RETAIL_SIGNED.relative_to(ROOT).as_posix(), **retail,
                          "info": retail_info, "will_run": retail_verdict,
                          "container": retail_diff},
        "behaviour": behaviour,
        "failed": failed,
    }, indent=2) + "\n", encoding="utf-8")
    print(f"OK  report: {REPORT.relative_to(ROOT)}")
    if failed:
        print("FAILURES: " + ", ".join(failed))
        return 1
    print("PASS_ALL")
    return 0


if __name__ == "__main__":
    sys.exit(main())
