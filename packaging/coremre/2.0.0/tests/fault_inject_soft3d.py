"""Fault injection: prove each new soft3d test is falsifiable.

For every fault, patch VxpSoft3D.cpp, rebuild, run the regression, record the
assertion that fires, then restore the file byte for byte.
"""
import shutil
import subprocess
import sys
import os

SRC = r"D:\MRE\VXPEngine\engine\coremre\src\graphics\VxpSoft3D.cpp"
BAK = SRC + ".faultbak"
BUILD = r"D:\MRE\VXPEngine\engine\coremre\build-regression"

FAULTS = [
    (
        "clip disabled (whole-triangle reject returns)",
        """    int n = clip_plane(bufA, 3, bufB, (int64_t)cam->near_z, 1);
    if (n < 3) return 0;
    n = clip_plane(bufB, n, bufA, (int64_t)cam->far_z, 0);
    if (n < 3) return 0;""",
        """    int n = 3; /* FAULT: no clipping */""",
    ),
    (
        "cull sign inverted",
        "if (m->cull_backface && signed_area2(pj, n) <= 0) return 0;",
        "if (m->cull_backface && signed_area2(pj, n) >= 0) return 0;",
    ),
    (
        "wrap flag ignored",
        "sh.illum = flat_illum;\n        sh.wrap_uv = m->wrap_uv;",
        "sh.illum = flat_illum;\n        sh.wrap_uv = 0; /* FAULT */",
    ),
    (
        "billboard wound backwards",
        """    int total = draw_tri(t, cam, bl, tl, tr, tex, m, 0, illum);
    total += draw_tri(t, cam, bl, tr, br, tex, m, 0, illum);""",
        """    int total = draw_tri(t, cam, bl, tr, tl, tex, m, 0, illum);
    total += draw_tri(t, cam, bl, br, tr, tex, m, 0, illum);""",
    ),
    # The fill loop interpolates by carrying the division remainder instead of
    # dividing per pixel. Without the carry the value drifts by one unit every
    # few pixels and the error grows with the triangle, which is what section 10
    # measures against a floating-point barycentric oracle.
    (
        "DDA carry dropped",
        "if (rem >= aa) { rem -= aa; v += 1; }",
        "if (rem >= aa) { rem -= aa; } /* FAULT */",
    ),
    # div255 is exact only because of its +1 carry; without it 255 is no longer
    # a no-op, so full illumination stops reproducing the albedo (section 11).
    (
        "div255 carry dropped",
        "return (v + 1u + (v >> 8)) >> 8;",
        "return (v + (v >> 8)) >> 8; /* FAULT */",
    ),
]

ENV = dict(os.environ)
ENV["PATH"] = r"D:\MRE\lib\w64devkit\bin;" + ENV["PATH"]

shutil.copy2(SRC, BAK)
orig = open(SRC, encoding="utf-8").read()
results = []
try:
    for name, old, new in FAULTS:
        if orig.count(old) != 1:
            results.append((name, "PATCH-FAILED (anchor count=%d)" % orig.count(old)))
            continue
        open(SRC, "w", encoding="utf-8").write(orig.replace(old, new))
        b = subprocess.run(["cmake", "--build", BUILD, "--target",
                            "vxpe_soft3d_regression"],
                           capture_output=True, text=True, env=ENV)
        if b.returncode != 0:
            results.append((name, "BUILD-FAILED: " + b.stdout[-300:]))
            continue
        r = subprocess.run([BUILD + r"\vxpe_soft3d_regression.exe"],
                           capture_output=True, text=True)
        if r.returncode == 0:
            results.append((name, "NOT FALSIFIED (test still passed)"))
        else:
            msg = (r.stderr or r.stdout).strip().splitlines()
            results.append((name, msg[0] if msg else "exit %d" % r.returncode))
finally:
    # copy2 preserves the backup's mtime, which would leave the restored source
    # OLDER than the object file built from the last fault -- make would then
    # skip the rebuild and silently keep the broken object in the library.
    # Restore, then stamp a fresh mtime, then rebuild to a clean state.
    shutil.copy2(BAK, SRC)
    os.remove(BAK)
    os.utime(SRC, None)
    subprocess.run(["cmake", "--build", BUILD, "--target",
                    "vxpe_soft3d_regression"], capture_output=True, env=ENV)

for name, outcome in results:
    print("%-42s -> %s" % (name, outcome))

bad = [n for n, o in results if "NOT FALSIFIED" in o or "FAILED" in o]
print()
print("ALL FAULTS CAUGHT" if not bad else "PROBLEM: " + ", ".join(bad))
sys.exit(1 if bad else 0)
