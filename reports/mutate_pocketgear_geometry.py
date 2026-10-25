"""Mutate PocketGearDemo's new geometry one number at a time and see what bites.

The panel resize moved the crop offset, the pick tables and the blend tap, so the
frame-hash gate has to be re-proven against each of them separately: a mutation
that changes nothing means that path never reaches the framebuffer.

Restores src/main.c and rebuilds the pristine source before exiting.
"""
import shutil
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "reports"))
import harness_pocket_gear as pg  # noqa: E402

SRC = pg.PROJECT / "src" / "main.c"
ORIGINAL = SRC.read_text(encoding="utf-8")

MUTATIONS = [
    ("CROP_X +1 column",
     "#define CROP_X ((FW - LCD_W) / 2)      /* 0: nothing to cut sideways */",
     "#define CROP_X ((FW - LCD_W) / 2 + 1)"),
    ("LCD_W 160 -> 156",
     "#define LCD_W 160                      /* the panel takes the plane's full width */",
     "#define LCD_W 156"),
    ("Y pick +1 row",
     "g_sy[i] = (uint8_t)((i * FH) / LCD_H);",
     "g_sy[i] = (uint8_t)((i * FH) / LCD_H + 1);"),
    ("scaled AA removed",
     "dst[i] = (a == b) ? a : (uint16_t)BLEND_50(a, b);",
     "dst[i] = a;"),
]


def differing(golden: dict, actual: dict) -> list[str]:
    return [name for name in golden if golden[name] != actual.get(name)]


def main() -> int:
    golden = pg.load_golden()["frames"]
    vxptest = pg.resolve_vxptest()
    assert vxptest, "VXPTest.exe not found"
    rows = []
    try:
        for label, old, new in MUTATIONS:
            assert ORIGINAL.count(old) == 1, f"{label}: anchor matched {ORIGINAL.count(old)}x"
            SRC.write_text(ORIGINAL.replace(old, new), encoding="utf-8")
            artifact = pg.build_arm()
            hashes, outdir, _ = pg.run_emulator(artifact, vxptest)
            try:
                pg.check_semantics(hashes)
                semantic = ""
            except AssertionError as exc:
                # A mutation that collapses two presentations is a hit, not a
                # broken run: record it and keep going.
                semantic = " | semantics: " + str(exc).splitlines()[0]
            bad = sorted(differing(golden, hashes))
            rows.append((label, bad, semantic))
            print(f"MUT   {label}: differs on {bad if bad else 'NOTHING'}{semantic}")
            shutil.rmtree(outdir, ignore_errors=True)
    finally:
        SRC.write_text(ORIGINAL, encoding="utf-8")
        artifact = pg.build_arm()
        hashes, outdir, _ = pg.run_emulator(artifact, vxptest)
        back = differing(golden, hashes)
        print(f"RESTORE {'clean: pristine source matches all 5 goldens' if not back else 'BROKEN: ' + str(back)}")
        shutil.rmtree(outdir, ignore_errors=True)
    print("\nlabel                     frames that moved")
    for label, bad, semantic in rows:
        print(f"{label:<25} {', '.join(bad) if bad else '(nothing - path is dead)'}{semantic}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
