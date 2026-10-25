"""Package-sign PocketGearDemo: the engine's per-app identity, then the retail cert100 build.

Two signatures, two different promises, so the script labels them instead of
printing one "signed" verdict:

  pocket_gear-signed.vxp   RSA-512/SHA-1 with the private key VXPEngine generated
                           for this App ID + Vendor, kept in the engine's per-user
                           store. Runs on dev phones and in VXPEmu; `vxpsign info`
                           calls it S30+ PASS but retail firmware REFUSES it,
                           because the ROM decrypts with the cert100 public key.

  pocket_gear-retail.vxp   RSA-512/MD5 with the engine's cert100 key, i.e. the
                           file a Nokia 225/220/230 actually opens. Byte-identical
                           to the package apart from the 64-byte signature and the
                           cert-id tag byte.

Neither private key is ever read from, or written into, this project: the retail
key is passed to vxpsign as a bare filename with the keystore as the working
directory. Point at another keystore with VXPE_KEYSTORE / VXPE_RETAIL_KEY.
"""
import json
import os
import subprocess
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[1]
engine = root.parents[1]
sys.path.insert(0, str(engine / "app"))
from signing_service import read_app_id, signer_arguments  # noqa: E402

KEYSTORE = Path(os.environ.get("VXPE_KEYSTORE", r"D:\MRE\keystore\signing"))
KEY_NAME = os.environ.get("VXPE_RETAIL_KEY", "s30-retail-cert100.pem")
VXPSIGN = KEYSTORE / "vxpsign" / "vxpsign.exe"


def prune_backups(target: Path, keep: int = 1) -> int:
    """The signer copies the previous output aside on every run; a build folder
    that is re-signed by the test gate would otherwise grow one 395 KB backup per
    run forever. Keep the newest `keep` as the rollback copy and drop the rest."""
    stale = sorted(target.parent.glob(target.name + ".backup-*"), reverse=True)[keep:]
    for path in stale:
        path.unlink(missing_ok=True)
    return len(stale)


source = root / "build-arm/main/pocket_gear.vxp"
dev_output = root / "build-arm-signed/main/pocket_gear-signed.vxp"
retail_output = root / "build-arm-signed/main/pocket_gear-retail.vxp"

if not source.is_file():
    raise SystemExit("Chay scripts/build_arm.bat truoc de dong goi pocket_gear.vxp")
dev_output.parent.mkdir(parents=True, exist_ok=True)


def vxpsign(*args) -> str:
    result = subprocess.run([str(VXPSIGN), *[str(a) for a in args]], cwd=str(KEYSTORE),
                            capture_output=True, text=True, errors="replace", timeout=180)
    return (result.stdout or "") + (result.stderr or "")


def verdict(path: Path) -> str:
    for line in vxpsign("will-run", path).splitlines():
        if line.startswith("VERDICT"):
            return line.split(":", 1)[1].strip()
    return "khong doc duoc verdict"


print(f"[1/2] Ban dev  - khoa RSA-512 rieng cua App ID {read_app_id(root)} / certid 100")
subprocess.run([sys.executable, *signer_arguments(source, dev_output, root)], check=True)
prune_backups(dev_output)
print(f"      {dev_output.name}: {verdict(dev_output)}")

ram = str(json.loads((root / "project.vxp.json").read_text(encoding="utf-8"))
          .get("mre", {}).get("ram_kb", "800"))
if not VXPSIGN.is_file() or not (KEYSTORE / KEY_NAME).is_file():
    print(f"[2/2] Bo qua ban retail: khong thay {VXPSIGN} hoac khoa {KEY_NAME} "
          f"trong {KEYSTORE}.")
    print("      Ban dev chi chay tren VXPEmu va may dev; S30+ ban le se TU CHOI.")
    raise SystemExit(0)

print(f"[2/2] Ban retail - cert100, App ID {read_app_id(root)}, RAM {ram}KB")
go = vxpsign("go", source, retail_output, "--key", KEY_NAME,
             "--appid", read_app_id(root), "--ram", ram)
print("      " + [line for line in go.splitlines() if line.strip()][-1])
print(f"      {retail_output.name}: {verdict(retail_output)}")
