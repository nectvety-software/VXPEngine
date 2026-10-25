"""Emit C literal rows for the shipped VxpToneMap2D regression test.

Every byte here comes from the shader's own maths on exact rationals
(Posterize.gdshaderinc:21-27: round(v*colors +/- d) / colors, stored to a byte by
nearest-and-clamp, then narrowed to the channel's code grid). The port is not
involved, so these literals are a genuine expectation rather than a snapshot of
the code under test. tmp/tonemap_oracle.py is the same maths diffed against the
running port; this file freezes a subset of it into the shipped test.
"""
from fractions import Fraction

WIDEN5 = [(i * 255 + 15) // 31 for i in range(32)]
WIDEN6 = [(i * 255 + 31) // 63 for i in range(64)]


def frac_to_byte(fr):
    scaled = fr * 255
    num, den = scaled.numerator, scaled.denominator
    b = (2 * num + den) // (2 * den) if num >= 0 else -((-2 * num + den) // (2 * den))
    return 0 if b < 0 else (255 if b > 255 else b)


def row(colors, dq8, width, shift, plus):
    out = []
    for code in width:
        v = Fraction(code, 255) * colors + (Fraction(dq8, 512) if plus else -Fraction(dq8, 512))
        n, d = v.numerator, v.denominator
        # GLSL round(): half away from zero.
        level = (2 * n + d) // (2 * d) if n >= 0 else -((-2 * n + d) // (2 * d))
        out.append(frac_to_byte(Fraction(level, colors)) >> shift)
    return out


def emit(label, colors, dq8, width, shift, per_line):
    for plus, name in ((0, "minus"), (1, "plus")):
        r = row(colors, dq8, width, shift, plus)
        body = ", ".join(str(x) for x in r)
        items = body.split(", ")
        print("    /* %s d%d %s */" % (label, dq8, name))
        for i in range(0, len(items), per_line):
            print("    " + ", ".join(items[i:i + per_line]) +
                  ("," if i + per_line < len(items) else ""))


for colors, dq8 in ((2, 256), (3, 0), (4, 128), (8, 64), (16, 256)):
    tag = "kPost%d_%d" % (colors, dq8)
    print("static const uint8_t %s_r5[2][32] = {" % tag)
    emit(tag, colors, dq8, WIDEN5, 3, 16)
    print("};")
    print("static const uint8_t %s_g6[2][64] = {" % tag)
    emit(tag, colors, dq8, WIDEN6, 2, 16)
    print("};")
    print()
