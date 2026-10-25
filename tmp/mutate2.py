import io, os, subprocess

SRC = os.path.join('src', 'graphics', 'VxpBlend2D.cpp')
base = io.open(SRC, encoding='utf-8', newline='').read()
OUT = os.path.join('..', '..', 'tmp', 'mut')
if not os.path.isdir(OUT): os.makedirs(OUT)

MASK_TAIL = "            }\n            uint16_t* dst = row + dx;\n            if (op->dither) {"
PAL_TAIL  = "            }\n            uint16_t* dst = row + dx;\n            const uint16_t source"
mask_old = "if ((op->mask[bit >> 3] & static_cast<uint8_t>(0x80u >> (bit & 7))) == 0) {\n                    continue;\n                }\n"

MUTS = [
    ("overlay dark branch loses its factor two",
     "return clamp_i((2 * b * s + (M >> 1)) / M, 0, M);",
     "return clamp_i((b * s + (M >> 1)) / M, 0, M);"),
    ("overlay light branch loses its factor two",
     "return clamp_i(M - (2 * (M - b) * (M - s) + (M >> 1)) / M, 0, M);",
     "return clamp_i(M - ((M - b) * (M - s) + (M >> 1)) / M, 0, M);"),
    ("hard light reads the base instead of the blend",
     "case VXPE_BLEND_HARD_LIGHT: return overlay_chan(b, s, M, false);",
     "case VXPE_BLEND_HARD_LIGHT: return overlay_chan(b, s, M, true);"),
    ("soft light never takes the sqrt branch",
     "if (2 * b < M) {\n        /* 2xy", "if (true) {\n        /* 2xy"),
    ("soft light never takes the square branch",
     "if (2 * b < M) {\n        /* 2xy", "if (false) {\n        /* 2xy"),
    ("color burn stops inverting",
     "return clamp_i(M - t, 0, M);", "return clamp_i(t, 0, M);"),
    ("screen is computed as multiply",
     "case VXPE_BLEND_SCREEN: return screen_chan(b, s, M);",
     "case VXPE_BLEND_SCREEN: return mul_chan(b, s, M);"),
    ("exclusion drops its factor two",
     "case VXPE_BLEND_EXCLUSION: return clamp_i(b + s - 2 * mul_chan(b, s, M), 0, M);",
     "case VXPE_BLEND_EXCLUSION: return clamp_i(b + s - mul_chan(b, s, M), 0, M);"),
    ("linear burn forgets to subtract the range",
     "case VXPE_BLEND_LINEAR_BURN: return clamp_i(b + s - M, 0, M);",
     "case VXPE_BLEND_LINEAR_BURN: return clamp_i(b + s, 0, M);"),
    ("divide leaves an empty channel as the base",
     "if (s <= 0) return b > 0 ? M : 0;", "if (s <= 0) return b;"),
    ("luminosity takes the blend's saturation",
     "case VXPE_BLEND_LUMINOSITY: a.l = b.l; break;",
     "case VXPE_BLEND_LUMINOSITY: a.s = b.s; break;"),
    ("hue takes the base's own hue",
     "case VXPE_BLEND_HUE:        a.h_q10 = b.h_q10; break;",
     "case VXPE_BLEND_HUE:        break;"),
    ("coverage blends backwards",
     "const int inv = 256 - coverage;", "const int inv = coverage;"),
    ("zero coverage draws anyway",
     "if (coverage == 0u) return backdrop;", "if (0) return backdrop;"),
    ("full coverage re-blends the result",
     "if (coverage >= 255u) return result;", "if (0) return result;"),
    ("dither phase reads layer coordinates",
     "if (!dither_owned(dx, dy, op->coverage)) continue;\n                *dst = vxpe_blend565(*dst, srow[sx], op->mode);",
     "if (!dither_owned(sx, sy, op->coverage)) continue;\n                *dst = vxpe_blend565(*dst, srow[sx], op->mode);"),
    ("dithered cells keep partial coverage",
     "*dst = vxpe_blend565(*dst, srow[sx], op->mode);",
     "*dst = vxpe_blend_cover565(*dst, srow[sx], op->mode, op->coverage);"),
    ("an id past the table falls back to the target",
     "if (mode > VXPE_BLEND_LUMINOSITY) return blend;",
     "if (mode > VXPE_BLEND_LUMINOSITY) return backdrop;"),
    ("the RGB565 layer's mask test is inverted",
     mask_old + MASK_TAIL,
     mask_old.replace("== 0", "!= 0") + MASK_TAIL),
    ("the indexed layer's mask test is inverted",
     mask_old + PAL_TAIL,
     mask_old.replace("== 0", "!= 0") + PAL_TAIL),
    ("an out-of-range palette index is drawn",
     "if (idx == transparent || idx >= palette->count) continue;",
     "if (idx == transparent) continue;"),
    ("the layer rectangle is not clipped to the framebuffer",
     "if (x1 > fb_w) x1 = fb_w;\n    int y1 = y + src_h;\n    if (y1 > fb_h) y1 = fb_h;",
     "if (0) x1 = fb_w;\n    int y1 = y + src_h;\n    if (0) y1 = fb_h;"),
]

gxx = "C:/msys64/mingw64/bin/g++.exe"
survivors, skipped = [], []
for i, (label, needle, repl) in enumerate(MUTS):
    n = base.count(needle)
    if n != 1:
        skipped.append("%s (occurrences=%d)" % (label, n)); continue
    path = os.path.join(OUT, "m%d.cpp" % i)
    io.open(path, "w", encoding="utf-8", newline="").write(base.replace(needle, repl))
    exe = os.path.join(OUT, "m%d.exe" % i)
    cmd = [gxx, "-std=c++11", "-Iinclude", "-o", exe,
           "tests/vxpe_blend2d_regression.cpp", path,
           "src/graphics/VxpRender2D.cpp", "src/graphics/VxpPalette2D.cpp"]
    p = subprocess.run(cmd, capture_output=True, text=True)
    if p.returncode != 0:
        survivors.append(label + " [build failed]")
        print("BUILD-FAIL %s" % label); print(p.stderr[:400]); continue
    r = subprocess.run([os.path.abspath(exe)], capture_output=True, text=True)
    first = next((l for l in (r.stdout or "").splitlines() if l.startswith("FAIL")), "")
    print("%s  %s   %s" % ("RED " if r.returncode else "GREEN(missed!)", label, first[:90]))
    if r.returncode == 0: survivors.append(label)
print("MUTATIONS: %d  survivors: %d  skipped: %d" % (len(MUTS), len(survivors), len(skipped)))
for s in survivors + skipped: print("  !", s)
