"""Mutation gate for vxpe_tonemap2d_regression: rewrite one primitive of
VxpToneMap2D.cpp at a time, rebuild the test against the mutated translation unit
and require that the shipped gates report a failure (and name the right one).

Run from tmp/. Each mutation is a single exact-string replacement; if the string is
not found the script aborts rather than reporting a vacuous pass.

Both tone-map gates are driven: the C++ regression must print FAILURES and the C99
header gate must exit non-zero. A mutant the C++ gate catches but the C gate walks
past is a primitive the header contract does not really watch, and vice versa.
"""
import subprocess
import sys

SRC = "../engine/coremre/src/graphics/VxpToneMap2D.cpp"
base = open(SRC, encoding="utf-8").read()

GXX = r"C:\msys64\mingw64\bin\g++.exe"
GCC = r"C:\msys64\mingw64\bin\gcc.exe"
CAPITEST = "../engine/coremre/tests/vxpe_tonemap2d_c_api.c"
CPPTEST = "../engine/coremre/tests/vxpe_tonemap2d_regression.cpp"
LIB = ["../engine/coremre/src/graphics/VxpRender2D.cpp",
       "../engine/coremre/src/graphics/VxpPalette2D.cpp",
       "../engine/coremre/src/graphics/VxpBlend2D.cpp",
       "../engine/coremre/src/graphics/VxpDitherPattern.cpp"]

MUTANTS = [
    ("luma drops its +128 rounding bias",
     "55 * r + 183 * g + 18 * b + 128) >> 8", "55 * r + 183 * g + 18 * b) >> 8"),
    ("ramp index rounds instead of flooring",
     "int index = (int)luma * (int)count / 255;",
     "int index = ((int)luma * (int)count * 2 + 255) / 510;"),
    ("posterise swaps the two parity halves",
     "const int p = parity & 1;", "const int p = (parity + 1) & 1;"),
    ("posterise drops the half-integer rounding bias",
     "int num = code8 * colors * 512 + 65280;",
     "int num = code8 * colors * 512 + 32640;"),
    ("red/blue narrowed on the green shift",
     "fx->r[0][i] = (uint8_t)posterize_code(code, colors, dither_q8, 0, 3);",
     "fx->r[0][i] = (uint8_t)posterize_code(code, colors, dither_q8, 0, 2);"),
    ("dither lattice keyed to the column only",
     "vxpe_posterize_color(fx, line[col], col + row)",
     "vxpe_posterize_color(fx, line[col], col)"),
    ("ramp index stops clamping the top edge",
     "if (index > (int)count - 1) {", "if (false) {"),
    ("in-place palette remap reads what it just wrote",
     "out->color[i] = map->ramp[vxpe_gradient_map_index(luma, map->count)];",
     "out->color[i] = map->ramp[vxpe_gradient_map_index("
     "vxpe_luma709_565(out->color[i]), map->count)];"),
    ("gradient rect wraps instead of clamping",
     "*x1 = right > fb_w ? fb_w : (int)right;", "*x1 = (int)right % (fb_w + 1);"),
    ("shared clip wraps the bottom edge",
     "*y1 = bottom > fb_h ? fb_h : (int)bottom;",
     "*y1 = (int)bottom % (fb_h + 1);"),
    ("shared clip stops clamping the left edge",
     "*x0 = x < 0 ? 0 : x;", "*x0 = x;"),
    ("shared clip stops clamping the top edge",
     "*y0 = y < 0 ? 0 : y;", "*y0 = y;"),
    # The fully-offscreen early-out is deliberately not mutated: every case it
    # rejects (right <= 0, x >= fb_w, fb_w <= 0) also fails the surviving
    # x0 < x1 comparison, so removing it cannot change any observable result.
    ("luma weights swap red and blue",
     "55 * r + 183 * g + 18 * b + 128", "18 * r + 183 * g + 55 * b + 128"),
    ("5-bit widening truncates instead of rounding",
     "return (code * 255 + 15) / 31;", "return (code * 255) / 31;"),
    ("6-bit widening truncates instead of rounding",
     "return (code * 255 + 31) / 63;", "return (code * 255) / 63;"),
    ("ramp lerp truncates the red channel",
     "widen5((b >> 11) & 31u) * rem + (steps >> 1)) / steps",
     "widen5((b >> 11) & 31u) * rem) / steps"),
    ("posterise clamps the top level one band dark",
     "    } else if (level > colors) {\n        level = colors;",
     "    } else if (level > colors) {\n        level = colors - 1;"),
]

misses = []
# Sanity first: with no mutation at all both gates must be green, otherwise a
# uniformly failing C gate would report every mutant as caught.
open("mut.cpp", "w", encoding="utf-8").write(base)
base_cpp = subprocess.run(
    [GXX, "-std=c++17", "-O2", "-I../engine/coremre/include", "-o", "mut.exe",
     CPPTEST, "mut.cpp"] + LIB, capture_output=True, text=True)
base_c = subprocess.run(
    [GCC, "-std=c99", "-Wall", "-Wextra", "-Werror",
     "-I../engine/coremre/include", "-c", CAPITEST, "-o", "mut_capi.o"],
    capture_output=True, text=True)
base_link = subprocess.run([GXX, "-I../engine/coremre/include", "-o", "mut_capi.exe",
                            "mut_capi.o", "mut.cpp"] + LIB,
                           capture_output=True, text=True)
b1 = subprocess.run(["mut.exe"], capture_output=True, text=True)
b2 = subprocess.run(["mut_capi.exe"], capture_output=True, text=True)
if (base_cpp.returncode or base_c.returncode or base_link.returncode
        or b1.returncode or b2.returncode):
    print("ABORT: the unmutated build is not green (cpp=%d c=%d run=%d/%d)"
          % (base_cpp.returncode, base_c.returncode, b1.returncode, b2.returncode))
    sys.exit(2)
print("baseline: both tone-map gates green on the unmutated source")

for name, old, new in MUTANTS:
    if base.count(old) != 1:
        print("ABORT: pattern for '%s' matched %d times" % (name, base.count(old)))
        sys.exit(2)
    path = "mut.cpp"
    open(path, "w", encoding="utf-8").write(base.replace(old, new))
    exe = "mut.exe"
    build = subprocess.run(
        [GXX, "-std=c++17", "-O2", "-I../engine/coremre/include", "-o", exe,
         CPPTEST, path] + LIB,
        capture_output=True, text=True)
    if build.returncode != 0:
        print("ABORT: mutation '%s' did not compile: %s" % (name, build.stderr[:400]))
        sys.exit(2)
    run = subprocess.run([exe], capture_output=True, text=True)
    out = run.stdout
    caught = run.returncode != 0 and "FAILURES" in out
    lines = [l for l in out.splitlines() if l.startswith("FAIL:")]
    print("%-46s caught=%s exit=%d gates=%d" % (name, caught, run.returncode, len(lines)))
    for l in lines[:3]:
        print("      %s" % l)
    if len(lines) > 3:
        print("      ... and %d more" % (len(lines) - 3))
    if not caught:
        misses.append((name, "cpp"))

    # The C99 header gate, compiled as C with no warnings allowed.
    cbuild = subprocess.run(
        [GCC, "-std=c99", "-Wall", "-Wextra", "-Werror",
         "-I../engine/coremre/include", "-c", CAPITEST, "-o", "mut_capi.o"],
        capture_output=True, text=True)
    if cbuild.returncode != 0:
        print("ABORT: mutation '%s' broke the C99 compile: %s"
              % (name, cbuild.stderr[:400]))
        sys.exit(2)
    clink = subprocess.run([GXX, "-I../engine/coremre/include", "-o", "mut_capi.exe",
                            "mut_capi.o", path] + LIB,
                           capture_output=True, text=True)
    if clink.returncode != 0:
        print("ABORT: mutation '%s' did not link the C gate: %s"
              % (name, clink.stderr[:400]))
        sys.exit(2)
    crun = subprocess.run(["mut_capi.exe"], capture_output=True, text=True)
    ccaught = crun.returncode != 0
    print("%-46s c_gate=caught=%s code=%d" % ("", ccaught, crun.returncode))
    if not ccaught:
        misses.append((name, "c99"))

for name, gate in misses:
    print("MISSED by %s: %s" % (gate, name))
print("uncaught mutant/gate pairs: %d over %d mutants"
      % (len(misses), len(MUTANTS)))
sys.exit(1 if misses else 0)
