"""Diff the integer tone-map port against an exact transcription of the upstream
Godot shader maths (float for the shader's own ops, Fraction where the port is
allowed to differ only by quantization). Scratch verification for Module C; the
numbers it prints are what docs and the survey artifact cite."""
import subprocess
import sys
from fractions import Fraction
from math import floor, ceil

OUT = subprocess.run([r"D:\MRE\VXPEngine\tmp\tonemap_probe.exe"],
                     capture_output=True, text=True).stdout.splitlines()

WIDEN5 = [(i * 255 + 15) // 31 for i in range(32)]
WIDEN6 = [(i * 255 + 31) // 63 for i in range(64)]


def glsl_round(x):
    """GLSL round(): half away from zero."""
    return floor(x + 0.5) if x >= 0 else ceil(x - 0.5)


def to_byte(v):
    """float 0..1 stored into an 8-bit channel: nearest, clamped."""
    b = glsl_round(float(v) * 255.0)
    return 0 if b < 0 else (255 if b > 255 else int(b))


def frac_to_byte(fr):
    """Exact rational 0..1 to the byte a nearest-and-clamp store produces."""
    scaled = fr * 255
    num, den = scaled.numerator, scaled.denominator
    b = (2 * num + den) // (2 * den)          # floor(x + 1/2), exact
    return 0 if b < 0 else (255 if b > 255 else b)


def channels565(code):
    return (WIDEN5[(code >> 11) & 31], WIDEN6[(code >> 5) & 63],
            WIDEN5[code & 31])


def pack565(r, g, b):
    return ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)


luma_rows, grad_rows, post_rows, col_rows, ramp_rows, bw_rows, hue_rows, inv = \
    [], [], [], [], [], [], [], []
for line in OUT:
    if line.startswith("#") or not line.strip():
        continue
    p = line.split()
    if p[0] == "L":
        luma_rows.append((int(p[1]), int(p[2])))
    elif p[0] == "G":
        grad_rows.append((int(p[1]), int(p[2]), int(p[3])))
    elif p[0] == "P":
        post_rows.append((int(p[1]), int(p[2]), p[3], int(p[4]),
                          int(p[5]), int(p[6])))
    elif p[0] == "C":
        col_rows.append((int(p[1]), int(p[2], 16), int(p[3], 16)))
    elif p[0] == "R":
        ramp_rows.append((p[1], int(p[2]), int(p[3], 16)))
    elif p[0] == "B":
        bw_rows.append((int(p[1]), int(p[2]), int(p[3], 16)))
    elif p[0] == "H":
        hue_rows.append((int(p[1]), int(p[3 - 1], 16)))
    elif p[0] == "X":
        inv.append(int(p[2]))

print("parsed luma=%d grad=%d post=%d colour=%d ramp=%d bw=%d hue=%d" %
      (len(luma_rows), len(grad_rows), len(post_rows), len(col_rows),
       len(ramp_rows), len(bw_rows), len(hue_rows)))

# --- luma: the shader's float Rec.709 on the same widened channels ----------
def port_int(code, round_bias):
    r, g, b = channels565(code)
    return (55 * r + 183 * g + 18 * b + round_bias) >> 8


for code, port in luma_rows:
    assert port == port_int(code, 128), (code, port)

for label, bias in (("shipped (+128 round)", 128), ("variant (+0 trunc)", 0)):
    worst, off1, detail = 0, 0, None
    for code, _ in luma_rows:
        port = port_int(code, bias)
        r, g, b = channels565(code)
        ref = glsl_round((0.2126 * r / 255.0 + 0.7152 * g / 255.0 +
                          0.0722 * b / 255.0) * 255.0)
        d = abs(ref - port)
        off1 += 1 if d == 1 else 0
        if d > worst:
            worst, detail = d, (code, ref, port)
    print("luma %s: max |delta| = %d  off-by-one = %d of %d (%.1f%%)  worst %s" %
          (label, worst, off1, len(luma_rows), 100.0 * off1 / len(luma_rows), detail))
lum = dict(luma_rows)
print("luma corners: white(0xFFFF)=%d black(0x0000)=%d pureR=%d pureG=%d pureB=%d" %
      (lum[0xFFFF], lum[0x0000], lum[0xF800], lum[0x07E0], lum[0x001F]))

# --- gradient map index -----------------------------------------------------
mm = {}
for count, luma, port in grad_rows:
    ref = min(count - 1, int(floor(luma / 255.0 * count)))
    if ref != port:
        mm[count] = mm.get(count, 0) + 1
print("gradient map index vs nearest-texel law on the same luma: exact %s %s" %
      (not mm, mm))
print("index at luma 255 must be count-1 (repeat_disable clamp): %s" %
      {c: p for c, l, p in grad_rows if l == 255})
print("index at luma 0: %s" % sorted({p for c, l, p in grad_rows if l == 0}))

# Bin drift the 8-bit luma causes against the shader's float luma. At a count
# near 256 every colour sits within half a luma code of a bin edge, so about half
# of them can move: that is the quantization seam of an 8-bit luma, not an error.
print("gradient map bin drift vs float luma, shipped rounding (of %d colours):" %
      len(luma_rows))
for count in (2, 3, 5, 8, 16, 32, 64, 128, 255):
    drift = 0
    for code, _ in luma_rows:
        r, g, b = channels565(code)
        v = Fraction(0, 1)
        for w, ch in ((Fraction(2126, 10000), r), (Fraction(7152, 10000), g),
                      (Fraction(722, 10000), b)):
            v += w * Fraction(ch, 255)
        ref = min(count - 1, int(v * count))
        got = min(count - 1, int(Fraction(port_int(code, 128), 255) * count))
        drift += 1 if ref != got else 0
    print("   count=%3d drift=%5d (%.3f%%)" %
          (count, drift, 100.0 * drift / len(luma_rows)))

# --- posterize LUT vs the shader rows ---------------------------------------
worst_byte = {"r5": 0, "g6": 0, "b5": 0}
bad = 0
for colors, dq8, chan, code, lo, hi in post_rows:
    width = WIDEN5 if chan != "g6" else WIDEN6
    shift = 3 if chan != "g6" else 2
    v = Fraction(width[code], 255)
    d = Fraction(dq8, 512)
    for parity, port in ((0, lo), (1, hi)):
        signed = d if parity == 1 else -d
        x = v * colors + signed
        # GLSL round(): half away from zero, on the exact rational argument.
        level = floor(x + Fraction(1, 2)) if x >= 0 else -floor(-x + Fraction(1, 2))
        ref_full = frac_to_byte(Fraction(level, colors))
        if (ref_full >> shift) != port:
            bad += 1
            print("  MISMATCH colors=%d dq8=%d chan=%s code=%d parity=%d "
                  "ref=%d port=%d" % (colors, dq8, chan, code, parity,
                                      ref_full >> shift, port))
        gap = abs(ref_full - (port << shift))
        if gap > worst_byte[chan]:
            worst_byte[chan] = gap
print("posterize: cells compared=%d mismatches=%d %s" %
      (len(post_rows) * 2, bad, "exact against the shader maths" if bad == 0 else ""))
print("posterize: widest gap between the shader byte and this port's narrowed "
      "byte: red/blue=%d (5-bit step 8) green=%d (6-bit step 4)" %
      (worst_byte["r5"], worst_byte["g6"]))

seen = {}
for colors, dq8, chan, code, lo, hi in post_rows:
    if chan != "r5":
        continue
    if dq8 == 0:
        assert lo == hi, "parity halves must agree at dither 0"
        seen.setdefault(colors, set()).add(lo)
print("posterize distinct red levels (expected min(colors+1, 32)):")
ok = True
for colors in sorted(seen):
    n, exp = len(seen[colors]), min(colors + 1, 32)
    ok = ok and n == exp
    print("   colors=%3d levels=%3d expected=%3d %s" % (colors, n, exp, n == exp))
print("posterize level law holds: %s" % ok)

# both parities must actually differ once there is an offset - and, as it turns
# out, only while the level spacing still fits the channel's own code grid.
alt = {}
for colors, dq8, chan, code, lo, hi in post_rows:
    if dq8 == 0:
        continue
    alt.setdefault((chan, colors), [0, 0])
    alt[(chan, colors)][0] += 1
    if lo != hi:
        alt[(chan, colors)][1] += 1
print("posterize parity alternation by channel width (cells differing / total):")
for (chan, colors) in sorted(alt, key=lambda k: (k[0], k[1])):
    tot, n = alt[(chan, colors)]
    print("   %s colors=%3d %4d/%4d cells alternate%s" %
          (chan, colors, n, tot, "  <-- dither is invisible here" if n == 0 else ""))

# --- full colour round trip --------------------------------------------------
ident = sum(1 for c, a, b in col_rows if a == b)
print("colour pass colors=2 dq8=128: both parities agree on %d of %d colours" %
      (ident, len(col_rows)))
black = [c for c, a, b in col_rows if a == 0 and b == 0]
print("   maps to black on both parities: %d colours; white on both: %d" %
      (len(black), sum(1 for c, a, b in col_rows if a == 0xFFFF and b == 0xFFFF)))

# --- ramp from keys: exact rational lerp ------------------------------------
KEYS = [pack565(0, 0, 0), pack565(255, 0, 0), pack565(0, 0, 255),
        pack565(255, 255, 255)]
by_size = {}
single_key = {}
for size, idx, val in ramp_rows:
    if size == "1key":
        single_key[idx] = val
        continue
    by_size.setdefault(size, {})[idx] = val
fail = 0
for size, entries in sorted(by_size.items(), key=lambda kv: int(kv[0])):
    n = int(size)
    if n == 1:
        if entries[0] != KEYS[0]:
            print("  ramp size 1 gave %04x, expected the first key %04x" %
                  (entries[0], KEYS[0]))
            fail += 1
        continue
    if len(entries) != n:
        print("  ramp size %d produced %d entries" % (n, len(entries)))
        fail += 1
        continue
    steps, k1 = n - 1, len(KEYS) - 1
    for i in range(n):
        pos = Fraction(i * k1, steps)
        seg = int(pos)
        rem = pos - seg
        a, b = KEYS[seg], KEYS[min(seg + 1, k1)]
        exp = []
        for shift, mask, wd, narrow in ((11, 31, WIDEN5, 3), (5, 63, WIDEN6, 2),
                                        (0, 31, WIDEN5, 3)):
            va = wd[(a >> shift) & mask]
            vb = wd[(b >> shift) & mask]
            v = frac_to_byte(Fraction(va, 255) + (Fraction(vb - va, 255)) * rem)
            exp.append(v >> narrow)
        want = (exp[0] << 11) | (exp[1] << 5) | exp[2]
        if want != entries[i]:
            print("  ramp size %d entry %d: got %04x exact-lerp %04x" %
                  (n, i, entries[i], want))
            fail += 1
print("ramp-from-keys vs exact rational lerp: failures=%d  sizes=%s" %
      (fail, sorted(int(s) for s in by_size)))
print("single-key ramp: %d entries, uniform=%s value=%04x (expected 0a1e-ish "
      "pack of (10,20,30))" % (len(single_key),
                               len(set(single_key.values())) == 1,
                               next(iter(single_key.values()))))

# brightness ramp: monotone per channel, endpoints exact, and within one 5-bit
# step of grey (the 565 grid cannot hold an exact grey at every level).
bw_fail = 0
bw_by_size = {}
for size, idx, val in bw_rows:
    bw_by_size.setdefault(size, {})[idx] = val
worst_spread = 0
for size, entries in sorted(bw_by_size.items()):
    prev = [-1, -1, -1]
    for i in range(size):
        codes = [(entries[i] >> 11) & 31, (entries[i] >> 5) & 63,
                 entries[i] & 31]
        if any(codes[k] < prev[k] for k in range(3)):
            print("  bw ramp size %d entry %d decreases: %s after %s" %
                  (size, i, tuple(codes), tuple(prev)))
            bw_fail += 1
        prev = codes
        w = [WIDEN5[codes[0]], WIDEN6[codes[1]], WIDEN5[codes[2]]]
        spread = max(w) - min(w)
        if spread > worst_spread:
            worst_spread = spread
        if spread > 8:
            print("  bw ramp size %d entry %d is not near-grey: %04x spread %d" %
                  (size, i, entries[i], spread))
            bw_fail += 1
    if entries[0] != 0x0000 or entries[size - 1] != 0xFFFF:
        print("  bw ramp size %d endpoints %04x %04x" %
              (size, entries[0], entries[size - 1]))
        bw_fail += 1
print("black->white ramp: per-channel monotone, exact endpoints, near-grey: "
      "failures=%d  worst channel spread=%d (5-bit step is 8)" %
      (bw_fail, worst_spread))

hue = [v for _, v in sorted(hue_rows)]
print("red->blue 5-entry ramp (the per-channel desaturated midpoint): %s" %
      ["%04x" % h for h in hue])

print("invalid-argument returns (all must be 0): %s -> %s" %
      (inv, all(v == 0 for v in inv)))
