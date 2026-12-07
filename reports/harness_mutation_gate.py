#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Mutation gate for the Pixelorama-derived graphics modules.

A regression test that passes proves nothing until it is shown to fail when the
thing it guards is broken. This harness rebuilds each module's test against a
deliberately wrong copy of its source - one primitive at a time - and requires
every mutation to turn the run red. A mutation that survives is either a hole in
the test or an equivalent mutant (a change that cannot alter any observable
result); the harness prints which, and the survivor list is written to JSON so a
later run can be compared against it.

Usage:
    python reports/harness_mutation_gate.py            # every module
    python reports/harness_mutation_gate.py --module A # one module
    python reports/harness_mutation_gate.py --cxx <g++>

Exit code 0 only when no mutation survived and every needle matched exactly the
expected number of sites. Requires the host C++ toolchain; the repo's ARM compiler
is not used, these are host-side logic gates.

Every documented number about module coverage cites reports/mutation-gate/mutation.json.
"""

import argparse
import datetime
import hashlib
import io
import json
import os
import shutil
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CORE = os.path.join(REPO, "engine", "coremre")
OUT_DIR = os.path.join(REPO, "reports", "mutation-gate")

GXX_DEFAULT = "C:/msys64/mingw64/bin/g++.exe"
GCC_DEFAULT = "C:/msys64/mingw64/bin/gcc.exe"

# ----------------------------------------------------------------------------
# Module A - VxpBlend2D: Pixelorama's blend cases at RGB565 channel depth.
#
# Each entry: (label, needle, replacement, expected_sites, equivalent)
# `equivalent` marks a mutation the test is not expected to catch because the
# wrong form computes identical results; those must be justified in `why`.
# ----------------------------------------------------------------------------

MASK_TEST = (
    "if ((op->mask[bit >> 3] & static_cast<uint8_t>(0x80u >> (bit & 7))) == 0) {\n"
    "                    continue;\n"
    "                }\n"
)
RGB_TAIL = "            }\n            uint16_t* dst = row + dx;\n            if (op->dither) {"
PAL_TAIL = ("            }\n            uint16_t* dst = row + dx;\n"
            "            const uint16_t source")
CLIP_BOTH = "if (x1 > fb_w) x1 = fb_w;\n    if (y1 > fb_h) y1 = fb_h;"
CLIP_RGB = CLIP_BOTH + "\n\n    for (int dy = y0; dy < y1; ++dy) {\n        const int sy = dy - y;\n        uint16_t* row = fb + static_cast<size_t>(dy) * fb_w;\n        const uint16_t* srow"
CLIP_PAL = CLIP_BOTH + "\n\n    for (int dy = y0; dy < y1; ++dy) {\n        const int sy = dy - y;\n        uint16_t* row = fb + static_cast<size_t>(dy) * fb_w;\n        const uint8_t* irow"

MUTATIONS = {
    "A": {
        "source": os.path.join("src", "graphics", "VxpBlend2D.cpp"),
        "test": os.path.join("tests", "vxpe_blend2d_regression.cpp"),
        "extra": [os.path.join("src", "graphics", "VxpRender2D.cpp"),
                  os.path.join("src", "graphics", "VxpPalette2D.cpp"),
                  os.path.join("src", "graphics", "VxpDitherPattern.cpp")],
        "cases": [
            ("overlay dark branch loses its factor two",
             "return clamp_i((2 * b * s + (M >> 1)) / M, 0, M);",
             "return clamp_i((b * s + (M >> 1)) / M, 0, M);", 1, False,
             "BlendLayers.gdshader case 10 mixes 2.0*prev*cur; the undoubled form is plain multiply."),
            ("overlay light branch loses its factor two",
             "return clamp_i(M - (2 * (M - b) * (M - s) + (M >> 1)) / M, 0, M);",
             "return clamp_i(M - ((M - b) * (M - s) + (M >> 1)) / M, 0, M);", 1, False,
             "case 10's other branch is 1 - 2.0*(1-cur)*(1-prev), not screen."),
            ("hard light reads the base instead of the blend",
             "case VXPE_BLEND_HARD_LIGHT: return overlay_chan(b, s, M, false);",
             "case VXPE_BLEND_HARD_LIGHT: return overlay_chan(b, s, M, true);", 1, False,
             "case 12 rounds current_color, case 10 rounds prev_color - the asymmetry is the mode."),
            ("soft light never takes the sqrt branch",
             "if (2 * b < M) {\n        /* 2xy", "if (true) {\n        /* 2xy", 1, False,
             "case 11 picks sqrt(x)*(2y-1)+2x(1-y) once round(x) is 1."),
            ("soft light never takes the square branch",
             "if (2 * b < M) {\n        /* 2xy", "if (false) {\n        /* 2xy", 1, False,
             "the dark half of case 11 is 2xy + x^2*(1-2y)."),
            ("color burn stops inverting",
             "return clamp_i(M - t, 0, M);", "return clamp_i(t, 0, M);", 1, False,
             "case 4 is 1.0 - (1.0 - prev)/current."),
            ("screen is computed as multiply",
             "case VXPE_BLEND_SCREEN: return screen_chan(b, s, M);",
             "case VXPE_BLEND_SCREEN: return mul_chan(b, s, M);", 1, False,
             "case 7 is 1.0 - (1.0 - prev)*(1.0 - current)."),
            ("exclusion drops its factor two",
             "case VXPE_BLEND_EXCLUSION: return clamp_i(b + s - 2 * mul_chan(b, s, M), 0, M);",
             "case VXPE_BLEND_EXCLUSION: return clamp_i(b + s - mul_chan(b, s, M), 0, M);", 1, False,
             "case 14 is prev + current - 2.0*prev*current."),
            ("linear burn forgets to subtract the range",
             "case VXPE_BLEND_LINEAR_BURN: return clamp_i(b + s - M, 0, M);",
             "case VXPE_BLEND_LINEAR_BURN: return clamp_i(b + s, 0, M);", 1, False,
             "case 5 is prev + current - 1.0."),
            ("divide leaves an empty channel as the base",
             "if (s <= 0) return b > 0 ? M : 0;", "if (s <= 0) return b;", 1, False,
             "an empty divisor saturates; keeping the base would make divide a no-op on black pixels."),
            ("luminosity takes the blend's saturation",
             "case VXPE_BLEND_LUMINOSITY: a.l = b.l; break;",
             "case VXPE_BLEND_LUMINOSITY: a.s = b.s; break;", 1, False,
             "case 20 keeps the base hue and saturation and takes only the blend's luma."),
            ("hue takes the base's own hue",
             "case VXPE_BLEND_HUE:        a.h_q10 = b.h_q10; break;",
             "case VXPE_BLEND_HUE:        break;", 1, False,
             "case 17 is hsl(current.h, prev.s, prev.l)."),
            ("dither phase reads layer coordinates",
             "if (!dither_owned(dx, dy, op->coverage, pattern)) continue;\n"
             "                *dst = vxpe_blend565(*dst, srow[sx], op->mode);",
             "if (!dither_owned(sx, sy, op->coverage, pattern)) continue;\n"
             "                *dst = vxpe_blend565(*dst, srow[sx], op->mode);",
             1, False, "one screen phase per frame: a layer-anchored matrix beats against the layers under it."),
            ("dithered cells keep partial coverage",
             "*dst = vxpe_blend565(*dst, srow[sx], op->mode);",
             "*dst = vxpe_blend_cover565(*dst, srow[sx], op->mode, op->coverage);", 1, False,
             "a dithered pixel is owned outright, otherwise the fade invents in-between colours."),
            ("coverage blends backwards",
             "const int inv = 256 - coverage;", "const int inv = coverage;", 1, False,
             "the shader composes mix(prev, result, cur.a)."),
            ("an id past the table falls back to the target",
             "if (mode > VXPE_BLEND_LUMINOSITY) return blend;",
             "if (mode > VXPE_BLEND_LUMINOSITY) return backdrop;", 1, False,
             "the editor's switch default is NORMAL: the blend lands on the target."),
            ("the RGB565 layer's mask test is inverted",
             MASK_TEST + RGB_TAIL,
             MASK_TEST.replace("== 0", "!= 0") + RGB_TAIL, 1, False,
             "a set mask bit means visible, MSB first, like VxpeSprite565."),
            ("the indexed layer's mask test is inverted",
             MASK_TEST + PAL_TAIL, (MASK_TEST.replace("== 0", "!= 0") + PAL_TAIL), 1, False,
             "the indexed entry point carries its own copy of the mask read."),
            ("an out-of-range palette index is drawn",
             "if (idx == transparent || idx >= palette->count) continue;",
             "if (idx == transparent) continue;", 1, False,
             "reading past the palette end is an out-of-bounds read of the struct."),
            ("clipping to the frame's right/bottom removed in both entry points",
             CLIP_BOTH, "if (0) x1 = fb_w;\n    if (0) y1 = fb_h;", 2, False,
             "the guard-band assertions in the test see the write land outside the buffer."),
            ("the RGB565 entry point alone loses its right/bottom clip",
             CLIP_RGB, CLIP_RGB.replace("if (x1 > fb_w)", "if (0)").replace("if (y1 > fb_h)", "if (0)"),
             1, False, "the two entry points each carry their own copy of the four clamps."),
            ("the indexed entry point alone loses its right/bottom clip",
             CLIP_PAL, CLIP_PAL.replace("if (x1 > fb_w)", "if (0)").replace("if (y1 > fb_h)", "if (0)"),
             1, False, "same, for vxpe2d_blend_rect_pal."),
            ("a zero stride is taken literally in the RGB565 layer",
             "if (src_stride <= 0) src_stride = src_w;", "/* mutated away */", 1, False,
             "stride 0 means packed rows, which only shows with row-varying content."),
            ("a zero stride is taken literally in the indexed layer",
             "if (stride <= 0) stride = src_w;", "/* mutated away */", 1, False,
             "same rule, second copy."),
            # Expected-equivalent mutations: listed so a survivor here is a fact
            # about the maths, not a hole nobody looked at.
            ("full coverage takes the lerp instead of the shortcut",
             "if (coverage >= 255u) return result;", "if (0) return result;", 1, True,
             "cover565 at 255 is (b*1 + r*255 + 128)>>8 = r for every 565 channel triple, so the guard is a speed path only."),
            ("zero coverage takes the lerp instead of the shortcut",
             "if (coverage == 0u) return backdrop;", "if (0) return backdrop;", 1, True,
             "cover565 at 0 is (b*256 + r*0 + 128)>>8 = b, so the guard is a speed path only."),
        ],
    },
    # ------------------------------------------------------------------------
    # Module B - VxpDitherPattern: Pixelorama's matrices as byte thresholds.
    # ------------------------------------------------------------------------
    "B": {
        "source": os.path.join("src", "graphics", "VxpDitherPattern.cpp"),
        "test": os.path.join("tests", "vxpe_dither_pattern_regression.cpp"),
        "extra": [os.path.join("src", "graphics", "VxpBlend2D.cpp"),
                  os.path.join("src", "graphics", "VxpRender2D.cpp"),
                  os.path.join("src", "graphics", "VxpPalette2D.cpp")],
        "cases": [
            ("bayer4's first two cells transposed",
             "      0, 128,  32, 160,\n    192,  64, 224,  96,",
             "    128,   0,  32, 160,\n    192,  64, 224,  96,", 1, False,
             "the tables are transcriptions of bayer4.png (sha 29505e17), not derivations."),
            ("the ownership step goes strict",
             "    return value >= vxpe_dither_pattern_cell(pattern, x, y);",
             "    return value > vxpe_dither_pattern_cell(pattern, x, y);", 1, False,
             "Gradient.gdshaderinc:86 is `modified_uv < threshold ? 0.0 : 1.0` - a tie takes the upper level."),
            ("an empty draw owns the zero-threshold cell",
             "    if (value == 0u) {\n        return 0;\n    }",
             "    if (0) {\n        return 0;\n    }", 1, False,
             "the documented deviation from the editor: coverage 0 must paint nothing on a framebuffer."),
            ("a dithered fill with no coverage paints one cell per tile",
             "    if (coverage == 0u) {\n        return;\n    }",
             "    if (0) {\n        return;\n    }", 1, False,
             "the fill's own empty guard, which the per-cell loop cannot supply for the 0-threshold cell."),
            ("tiling takes a remainder instead of a mask",
             "inline int row_of(int size, int mask, int y) {\n    return (y & mask) * size;\n}",
             "inline int row_of(int size, int mask, int y) {\n    (void)mask;\n    return (y % size) * size;\n}",
             1, False,
             "a remainder is negative for negative rows, and the editor's texture repeat is a modulo lattice."),
            ("the fill indexes its column without masking",
             "            if (coverage >= p.cells[base + (dx & p.mask)]) {",
             "            if (coverage >= p.cells[base + dx]) {", 1, False,
             "past the end of a 4-cell table on the fifth column - the read has to stay inside the pattern."),
            ("the 4x4 descriptor's level shift is wrong",
             '    vxpe_dither_bayer4, 4, 3, 4, "Bayer 4x4"};',
             '    vxpe_dither_bayer4, 4, 3, 2, "Bayer 4x4"};', 1, False,
             "byte == level << level_shift is the identity that keeps one table serving both accessors."),
            ("ok() stops requiring self-consistency",
             "    if (pattern->mask != static_cast<uint8_t>(pattern->size - 1)) {\n        return 0;\n    }",
             "    if (0) {\n        return 0;\n    }", 1, False,
             "the tiling is (y & mask) * size, so a mask wider than the size reads past the caller's table."),
            ("init accepts a size that cannot tile by masking",
             "        default:\n            out->cells = nullptr;",
             "        case 32:\n            shift = 0;\n            break;\n        default:\n            out->cells = nullptr;",
             1, False, "32x32 needs 1024 thresholds and a 3x3 needs a divide; ARMv5TE has neither cheaply."),
            ("the fill loses its right/bottom clip",
             "    if (x1 > fb_w) {\n        x1 = fb_w;\n    }\n    if (y1 > fb_h) {\n        y1 = fb_h;\n    }",
             "    if (0) {\n        x1 = fb_w;\n    }\n    if (0) {\n        y1 = fb_h;\n    }", 1, False,
             "the guard bands around the test's framebuffer are the only thing that can observe the overrun."),
            ("the fill loses its left/top clamp",
             "    int x0 = x < 0 ? 0 : x;\n    int y0 = y < 0 ? 0 : y;",
             "    int x0 = x;\n    int y0 = y;", 1, False,
             "a negative origin then writes at negative indices - clipped, never wrapped."),
            # Expected-equivalent: recorded so the survivor is a stated fact about
            # the maths rather than a hole nobody looked at.
            ("the full-coverage shortcut in owned() removed",
             "    if (value >= 255u) {\n        return 1;\n    }",
             "    if (0) {\n        return 1;\n    }", 1, True,
             "every cell is a uint8_t threshold, so 255 >= cell already owns - the guard is a speed path only."),
        ],
    },
    # ------------------------------------------------------------------------
    # Module B2 - the same library reached through the blend module, because the
    # pattern only matters if the blitter honours the argument it was handed.
    # ------------------------------------------------------------------------
    "B2": {
        "source": os.path.join("src", "graphics", "VxpBlend2D.cpp"),
        "test": os.path.join("tests", "vxpe_dither_pattern_regression.cpp"),
        "extra": [os.path.join("src", "graphics", "VxpDitherPattern.cpp"),
                  os.path.join("src", "graphics", "VxpRender2D.cpp"),
                  os.path.join("src", "graphics", "VxpPalette2D.cpp")],
        "cases": [
            ("both blend bodies ignore the pattern argument",
             "                if (!dither_owned(dx, dy, op->coverage, pattern)) continue;",
             "                if (!dither_owned(dx, dy, op->coverage, nullptr)) continue;",
             2, False, "the patterned entry points would be a no-op wrapper over the legacy rule."),
            ("an unusable pattern is trusted anyway",
             "    if (pattern != nullptr && vxpe_dither_pattern_ok(pattern)) {",
             "    if (pattern != nullptr) {", 1, False,
             "a hand-filled struct that contradicts its own size must degrade to the frame's existing phase."),
            ("the RGB565 wrapper drops the pattern",
             "    blend_rect_impl(fb, fb_w, fb_h, src, src_w, src_h, src_stride, x, y, op, pattern);",
             "    blend_rect_impl(fb, fb_w, fb_h, src, src_w, src_h, src_stride, x, y, op, nullptr);",
             1, False, "the wrapper is the only thing threading the matrix into the loop."),
            ("the indexed wrapper drops the pattern",
             "                        transparent, x, y, op, pattern);",
             "                        transparent, x, y, op, nullptr);", 1, False,
             "a re-skinned layer has to dither on the same matrix as an RGB565 one."),
        ],
    },
    # ------------------------------------------------------------------------
    # Module C - VxpToneMap2D: Pixelorama's Gradient Map and Posterize as integer
    # RGB565 tone operations, plus the indexed ramp-integrated form.
    #
    # Two runs of the same source: "C" reaches it through the C++ regression,
    # "C99" through the C twin. The twin re-transcribes the reference constants by
    # hand, so a mutation that survives one still has to be caught by the other.
    # ------------------------------------------------------------------------
    "C": {
        "source": os.path.join("src", "graphics", "VxpToneMap2D.cpp"),
        "test": os.path.join("tests", "vxpe_tonemap2d_regression.cpp"),
        "extra": [os.path.join("src", "graphics", "VxpRender2D.cpp"),
                  os.path.join("src", "graphics", "VxpPalette2D.cpp"),
                  os.path.join("src", "graphics", "VxpBlend2D.cpp"),
                  os.path.join("src", "graphics", "VxpDitherPattern.cpp")],
        "cases": [
            ("luma drops its rounding half",
             "    return (uint8_t)((55 * r + 183 * g + 18 * b + 128) >> 8);",
             "    return (uint8_t)((55 * r + 183 * g + 18 * b) >> 8);", 1, False,
             "measured on all 65536 codes: truncating is up to 2 below the float luma and moves every gradient-map bin."),
            ("luma swaps the green and blue weights",
             "55 * r + 183 * g + 18 * b + 128", "55 * r + 18 * g + 183 * b + 128", 1, False,
             "Rec.709 is 0.2126 / 0.7152 / 0.0722 (GradientMap.gdshaderinc:13); swapped, every pixel lands in another band."),
            ("luma reads green as a 5-bit field",
             "    const int g = widen6((color565 >> 5) & 63u);",
             "    const int g = widen6((color565 >> 5) & 31u);", 1, False,
             "green is the 6-bit middle field - dropping its top bit halves every mid-tone."),
            ("red widens like green",
             "static inline int widen5(int code) {\n    return (code * 255 + 15) / 31;\n}",
             "static inline int widen5(int code) {\n    return (code * 255 + 31) / 63;\n}", 1, False,
             "VxpColorGrade.cpp:20-25 is the 565 <-> 8-bit mapping the colour grade uses; a posterise LUT on another one disagrees with the grade on the same frame."),
            ("the band index loses its repeat_disable clamp",
             "    if (index > (int)count - 1) {\n        index = (int)count - 1;\n    }",
             "    if (0) {\n        index = (int)count - 1;\n    }", 1, False,
             "GradientMap.gdshaderinc:14 samples at value 1.0, i.e. luma 255 = count, one texel past the ramp."),
            ("the band index divides by 256",
             "    int index = (int)luma * (int)count / 255;",
             "    int index = (int)luma * (int)count / 256;", 1, False,
             "floor((luma/255)*count) is the texel a point sampler picks; /256 moves every band edge and makes the last entry unreachable."),
            ("the band index trusts a zero count",
             "    if (count == 0u) {\n        return 0u;\n    }",
             "    if (0) {\n        return 0u;\n    }", 1, True,
             "luma*0/255 is already 0, so the guard is the documented contract that a caller cannot index nothing, not an observable branch."),
            ("the window lets the right edge overrun",
             "    *x1 = right > fb_w ? fb_w : (int)right;", "    *x1 = (int)right;", 1, False,
             "the guard bands around the test surfaces are the only thing that can see the write land outside the buffer."),
            ("the window lets the bottom edge overrun",
             "    *y1 = bottom > fb_h ? fb_h : (int)bottom;", "    *y1 = (int)bottom;", 1, False,
             "same rule one row at a time: a bottom overrun writes past the end of the framebuffer."),
            ("the window accepts an empty or empty-sized target",
             "    if (w <= 0 || h <= 0 || fb_w <= 0 || fb_h <= 0) {\n        return 0;\n    }",
             "    if (0) {\n        return 0;\n    }", 1, True,
             "the half-open test subsumes it: w 0 leaves x1 == x0, and a non-positive fb_w or fb_h is already caught by x >= fb_w."),
            ("the RGB565 map writes one ramp entry everywhere",
             "            line[col] = map->ramp[vxpe_gradient_map_index(\n                vxpe_luma709_565(line[col]), map->count)];",
             "            line[col] = map->ramp[map->count - 1];", 1, False,
             "the effect is a per-pixel luma lookup; a constant write is what a caller that forgot the lookup gets."),
            ("the palette remap stores the band index",
             "        out->color[i] = map->ramp[vxpe_gradient_map_index(luma, map->count)];",
             "        out->color[i] = vxpe_gradient_map_index(luma, map->count);", 1, False,
             "an index is not a colour - the golden palette tables fail on the first entry."),
            ("the ramp builder accepts an unreachable length",
             "    if (n > 255 || key_count > 255) {\n        return 0;\n    }",
             "    if (0) {\n        return 0;\n    }", 1, False,
             "a uint8_t count cannot reach entries past 255, so a longer ramp is a caller error, not a finer gradient."),
            ("the ramp builder stops interpolating",
             "        const int rem = pos % steps;", "        const int rem = 0;", 1, False,
             "Gradient.gdshaderinc:134-135 is the no-interpolation branch; the between-key colours are the whole point of the helper."),
            ("the ramp builder loses its last-key clamp",
             "        const uint16_t b = keys[segment + 1 < key_count ? segment + 1\n                                                        : key_count - 1];",
             "        const uint16_t b = keys[segment + 1];", 1, True,
             "at i = n-1 the weight on b is rem = 0, so the read never enters the mix; the ternary is an out-of-bounds-read guard, not a value guard."),
            # ---- the indexed, ramp-integrated form (the Module C gap #53 named)
            ("the indexed map skips the palette snap",
             "        fx->index_of[i] = vxpe_pal_index(dst, want);",
             "        fx->index_of[i] = (uint8_t)(want & 31u);", 1, False,
             "without the nearest search the LUT holds the low bits of a colour as an index, which is not the ramp entry the luma picked."),
            ("the indexed map leaves its LUT tail undefined",
             "        fx->index_of[i] = (uint8_t)i;", "        fx->index_of[i] = 0u;", 1, False,
             "a legal R8 plane can hold 255 and the table is 256 wide, so an unresolved byte still has to answer with itself."),
            ("the indexed map samples the ramp one band short",
             "            fx->ramp[vxpe_gradient_map_index(luma, (uint8_t)n)];",
             "            fx->ramp[vxpe_gradient_map_index(luma, (uint8_t)(n - 1))];",
             1, False, "the golden 4-per-band LUT is the band law, so a short count moves the top bands of every source colour."),
            ("the indexed map clamps its ramp length to the request",
             "    int n = ramp_count > VXPE_PALETTE_MAX ? VXPE_PALETTE_MAX : ramp_count;",
             "    int n = ramp_count;", 1, False,
             "a 64-step request writes past fx->ramp - the clamp is what keeps the struct fixed-capacity."),
            ("the indexed map resolves past the source palette",
             "    int sn = src->count > VXPE_PALETTE_MAX ? VXPE_PALETTE_MAX : src->count;",
             "    int sn = src->count;", 1, False,
             "a palette claiming 33 entries reads color[32] out of bounds and echoes a count the header forbids."),
            ("the indexed map drops the transparent pin",
             "        fx->index_of[transparent] = (uint8_t)transparent;",
             "        /* mutated away */", 1, False,
             "a hole has no colour to sample; without the pin the byte the blitter skips becomes a ramp entry."),
            ("the indexed map pins any index it is named",
             "    if (transparent >= 0 && transparent < VXPE_PALETTE_MAX) {",
             "    if (transparent >= 0) {", 1, False,
             "naming a hole outside the palette must leave the resolved entries alone - the test asks for 200 and still expects index 0 to map."),
            ("the indexed map accessor ignores the table",
             "    return fx == nullptr ? index : fx->index_of[index];", "    return index;",
             1, False, "the one-index entry point is how a game recolours a single pixel; identity makes it a no-op wrapper."),
            ("the indexed plane loop ignores the table",
             "            dline[col] = fx->index_of[sline[col]];", "            dline[col] = sline[col];",
             1, False, "'every byte of the window moves' is exactly this assertion."),
            ("the indexed rect aliases a narrow stride",
             "    if (row_bytes < width) {", "    if (0) {", 1, False,
             "the test draws with a stride under the width and requires the plane left untouched."),
            ("the indexed rect takes stride 0 literally",
             "    const int row_bytes = stride > 0 ? stride : width;",
             "    const int row_bytes = stride;", 1, False,
             "stride 0 means packed rows as in VxpeSpritePal; taken literally the guard rejects the draw and the implicit and explicit strides disagree."),
            # ---- posterize
            ("the posterise dither applies both offsets",
             "    num += plus ? offset : -offset;", "    num += offset;", 1, False,
             "Posterize.gdshaderinc:21-27 mixes a +it and a -it row by the parity; one sign collapses the 2x2 checker to a single level map."),
            ("the posterise level loses its top clamp",
             "    } else if (level > colors) {\n        level = colors;\n    }",
             "    } else if (0) {\n        level = colors;\n    }", 1, False,
             "v = 1.0 with the plus offset rounds colors + 0.5 up to colors + 1; the clamp is the port of the shader's float-to-byte store."),
            ("the posterise level back-conversion truncates",
             "    const int byte = (level * 510 + colors) / (2 * colors);",
             "    const int byte = (level * 510) / (2 * colors);", 1, False,
             "round(level*255/colors): the folded +colors/2 is the rounding, and without it a fifth of the red codes sit one step low."),
            ("the posterise red table narrows like green",
             "        fx->r[0][i] = (uint8_t)posterize_code(code, colors, dither_q8, 0, 3);",
             "        fx->r[0][i] = (uint8_t)posterize_code(code, colors, dither_q8, 0, 2);",
             1, False, "red and blue are 5-bit fields (>>3) and green 6-bit (>>2); the golden LUTs are transcribed per field."),
            ("the posterise green table narrows like red",
             "        fx->g[0][i] = (uint8_t)posterize_code(code, colors, dither_q8, 0, 2);",
             "        fx->g[0][i] = (uint8_t)posterize_code(code, colors, dither_q8, 0, 3);",
             1, False, "the other half of the same asymmetry, on the 64-entry table."),
            ("the posterise init accepts an out-of-range offset",
             "    if (colors < 1 || colors > 255 || dither_q8 < 0 || dither_q8 > 256) {",
             "    if (colors < 1 || colors > 255) {", 1, False,
             "hint_range(0.0, 0.5) caps the uniform, so 257 is an offset past half a level - the case the header says must be refused."),
            ("the posteriser ignores the pixel parity",
             "    const int p = parity & 1;", "    const int p = 0;", 1, False,
             "the plus half exists only to be selected by (x + y) & 1; forcing 0 makes a dithered posterise a plain one."),
            ("the posteriser reads the blue table for red",
             "    return (uint16_t)((fx->r[p][(color >> 11) & 31u] << 11) |",
             "    return (uint16_t)((fx->b[p][(color >> 11) & 31u] << 11) |", 1, True,
             "measured over all 65535 settings init accepts: fx.r and fx.b are byte-identical every time, because both 5-bit fields resolve from the same widen5(code). No test can see this cross-read - and that is a fact about the struct, not coverage nobody looked for."),
            ("the rectangle phase keys on the column alone",
             "            line[col] = vxpe_posterize_color(fx, line[col], col + row);",
             "            line[col] = vxpe_posterize_color(fx, line[col], col);", 1, False,
             "Posterize.gdshaderinc:17-19 is mod(floor(mod(x,2)) + floor(mod(y,2)), 2); column-only breaks the screen lattice a sprite shares with its background."),
        ],
    },
    "C99": {
        "source": os.path.join("src", "graphics", "VxpToneMap2D.cpp"),
        "test": os.path.join("tests", "vxpe_tonemap2d_c_api.c"),
        "extra": [os.path.join("src", "graphics", "VxpRender2D.cpp"),
                  os.path.join("src", "graphics", "VxpPalette2D.cpp"),
                  os.path.join("src", "graphics", "VxpBlend2D.cpp"),
                  os.path.join("src", "graphics", "VxpDitherPattern.cpp")],
        "cases": [
            ("twin: the indexed map skips the palette snap",
             "        fx->index_of[i] = vxpe_pal_index(dst, want);",
             "        fx->index_of[i] = (uint8_t)(want & 31u);", 1, False,
             "the twin hand-restates the 2dR2+4dG2+dB2 metric, so it fails on a different assertion than the C++ test."),
            ("twin: the indexed map leaves its LUT tail undefined",
             "        fx->index_of[i] = (uint8_t)i;", "        fx->index_of[i] = 0u;", 1, False,
             "the twin fills a full R8 plane, so a byte past the palette is read through the tail."),
            ("twin: the indexed map samples the ramp one band short",
             "            fx->ramp[vxpe_gradient_map_index(luma, (uint8_t)n)];",
             "            fx->ramp[vxpe_gradient_map_index(luma, (uint8_t)(n - 1))];",
             1, False, "the twin's reference LUTs are hand-typed, so an off-by-one band count cannot be hidden by sharing code."),
            ("twin: the indexed map drops the transparent pin",
             "        fx->index_of[transparent] = (uint8_t)transparent;",
             "        /* mutated away */", 1, False, "the twin names a hole and asserts the byte keeps itself."),
            ("twin: the indexed plane loop ignores the table",
             "            dline[col] = fx->index_of[sline[col]];", "            dline[col] = sline[col];",
             1, False, "the twin's geometry counts (moved / touched) are cell-by-cell, so an identity plane fails immediately."),
            ("twin: the indexed rect aliases a narrow stride",
             "    if (row_bytes < width) {", "    if (0) {", 1, False,
             "the twin draws with a short stride and requires every byte left at the sentinel."),
            ("twin: the band index loses its clamp",
             "    if (index > (int)count - 1) {\n        index = (int)count - 1;\n    }",
             "    if (0) {\n        index = (int)count - 1;\n    }", 1, False,
             "the twin samples at luma 255, where the unclamped index is one past the ramp."),
            ("twin: luma drops its rounding half",
             "    return (uint8_t)((55 * r + 183 * g + 18 * b + 128) >> 8);",
             "    return (uint8_t)((55 * r + 183 * g + 18 * b) >> 8);", 1, False,
             "the twin restates the weights independently, so the two tests are not the same transcription."),
            ("twin: the posterise dither applies both offsets",
             "    num += plus ? offset : -offset;", "    num += offset;", 1, False,
             "the twin carries hand-typed golden LUTs for the plus half at colors 2 and 16."),
            ("twin: the posteriser ignores the pixel parity",
             "    const int p = parity & 1;", "    const int p = 0;", 1, False,
             "the twin counts the cells that actually alternate, so a single-parity table zeroes that count."),
        ],
    },
    # --------------------------------------------------------------------------
    # Module D - VxpOutline2D: OutlineInline's two boolean tests and DropShadow's
    # shifted silhouette, as blits. Both gates mutate the same source because both
    # restate the same shader: the C++ test with a float-derived kernel table and an
    # early-exit scan, the twin with a cross-multiplied circle identity, a counted
    # window and a rebased composite.
    # --------------------------------------------------------------------------
    "D": {
        "source": os.path.join("src", "graphics", "VxpOutline2D.cpp"),
        "test": os.path.join("tests", "vxpe_outline2d_regression.cpp"),
        "extra": [os.path.join("src", "graphics", "VxpRender2D.cpp"),
                  os.path.join("src", "graphics", "VxpPalette2D.cpp"),
                  os.path.join("src", "graphics", "VxpBlend2D.cpp"),
                  os.path.join("src", "graphics", "VxpDitherPattern.cpp"),
                  os.path.join("src", "graphics", "VxpToneMap2D.cpp")],
        "cases": [
            ("the circle brush loses its +width term",
             "half = outline_isqrt(width * width + width - i * i);",
             "half = outline_isqrt(width * width - i * i);", 1, False,
             "OutlineInline.gdshaderinc:22 is floor(sqrt(pow(width+0.5,2)-i*i)); the +width is what carries the quarter."),
            ("the circle brush rounds up instead",
             "half = outline_isqrt(width * width + width - i * i);",
             "half = outline_isqrt(width * width + width + 1 - i * i);", 1, False,
             "n + 1 crosses (k+1)^2 on exactly the rows where n was one below it, which is the rim of the disc."),
            ("the restoring square root shifts the wrong way",
             "            result = (result >> 1) + bit;",
             "            result = (result >> 1) + (bit >> 1);", 1, False,
             "the digit-pair step returns result + bit, not half of it; every circle row comes out short."),
            ("the dilate loop stops one row short",
             "    for (int i = -width; i <= width; ++i) {",
             "    for (int i = -width; i < width; ++i) {", 1, False,
             "rows is 2*width+1, so the last slot keeps whatever the caller's stack held."),
            ("the kernel table is written one slot high",
             "        k->half[i + width] = (int8_t)half;",
             "        k->half[i + width + 1] = (int8_t)half;", 1, False,
             "radius is subtracted from the row index at read time, so a high write shifts the whole kernel."),
            ("the diamond brush stops folding the sign of i",
             "            half = width - (i < 0 ? -i : i);",
             "            half = width - i;", 1, False,
             "line 20 is width - abs(i): the unmirrored form is a triangle, so the ring leans one way."),
            ("the square brush grows one column short",
             "            half = width;", "            half = width - 1;", 1, False,
             "line 24 is width outright; at width 0 it also stores the negative extent the rows law forbids."),
            ("the kernel's row count loses its centre row",
             "    k->rows = (uint8_t)(2 * width + 1);",
             "    k->rows = (uint8_t)(2 * width);", 1, False,
             "rows is the scan bound, so one short skips the row the shape's own pixel sits on."),
            ("the kernel's radius is one short",
             "    k->radius = (int8_t)width;",
             "    k->radius = (int8_t)(width - 1);", 1, False,
             "radius centres the row index; shortening it reads the table one row up and never reaches the last."),
            ("init accepts a brush id past the three",
             "    if (width < 0 || width > VXPE_OUTLINE_MAX_WIDTH ||\n"
             "        (brush != VXPE_OUTLINE_DIAMOND && brush != VXPE_OUTLINE_CIRCLE &&\n"
             "         brush != VXPE_OUTLINE_SQUARE)) {",
             "    if (width < 0 || width > VXPE_OUTLINE_MAX_WIDTH) {", 1, False,
             "hint_enum(Diamond, Circle, Square) has no fourth case, and an id past it must not select the else branch."),
            ("init leaves a rejected kernel uninitialised",
             "        memset(k, 0, sizeof(*k));\n        return 0;",
             "        return 0;", 1, False,
             "the header promises a zeroed table so a caller that ignores the return value reads rows 0 rather than a stale kernel."),
            ("the paint test forgets the body",
             "    if (body != inside) {\n        return 0;\n    }",
             "    if (0) {\n        return 0;\n    }", 2, False,
             "line 54 is (output.a > 0.0) == inside && contrary_neighbour; without the first operand every pixel with a contrary neighbour paints."),
            ("the 565 neighbour test inverts its polarity",
             "            if (cover565_at(sprite, lx + j, ny) != inside) {",
             "            if (cover565_at(sprite, lx + j, ny) == inside) {", 1, False,
             "line 30 ORs (neighbour_empty == inside); flipped, an outside ring needs an empty neighbour - which every pixel has."),
            ("the indexed neighbour test inverts its polarity",
             "            if (cover_pal_at(sprite, palette, lx + j, ny) != inside) {",
             "            if (cover_pal_at(sprite, palette, lx + j, ny) == inside) {", 1, False,
             "the same test on the other coverage form: one flip leaves the indexed ring invisible while the RGB565 ring grows."),
            ("the row offset loses its centring",
             "        const int ny = ly + (r - radius);",
             "        const int ny = ly + r;", 2, False,
             "the table is stored for i = -radius..+radius, so an uncentred row reads the kernel width rows too low."),
            ("the hole mask is indexed by the plane's stride",
             "const uint32_t bit = (uint32_t)ly * s->width + (uint32_t)lx;",
             "const uint32_t bit = (uint32_t)ly * s->stride + (uint32_t)lx;", 2, False,
             "VxpRender2D.cpp:52-56 indexes the 1-bit mask by the sprite's width while the pixel plane uses its stride; the outline has to ring the same holes the blit skips."),
            ("the hole mask reads LSB-first",
             "0x80u >> (bit & 7u)", "0x01u << (bit & 7u)", 2, False,
             "the packer writes MSB-first, so a flipped bit order rings the shape's own holes."),
            ("out of bounds stops reading as empty",
             "    if (lx < 0 || ly < 0 || lx >= s->width || ly >= s->height) {\n        return 0;\n    }",
             "    if (lx < 0 || ly < 0 || lx >= s->width || ly >= s->height) {\n        return 1;\n    }", 2, False,
             "the shader samples the texture with clamp and the border term zeroes it; here an off-sprite neighbour is empty, which is what stops an outside ring wrapping past the edge."),
            ("the opaque flag stops meaning covered",
             "    if (s->opaque || s->mask == nullptr) {",
             "    if (s->mask == nullptr) {", 1, False,
             "mask_visible's first clause: a solid sprite that still carries a mask is opaque, and the outline must agree with the blit that draws it."),
            ("a stale palette index becomes a colour",
             "    if (idx == s->transparent || idx >= p->count) {",
             "    if (idx == s->transparent) {", 1, False,
             "an index past the count is a read past the 32-entry table, not a colour - the rule VxpBlend2D.cpp:334 applies and vxpe_pal_blit does not."),
            ("the indexed mask stops vetoing",
             "    if (s->mask != nullptr) {", "    if (0) {", 1, False,
             "the index plane and the 1-bit mask are two conditions on one pixel; dropping the second draws a ring around a cell the blit would skip."),
            ("the body colour is read from the unpadded plane",
             "const uint16_t stride = s->stride ? s->stride : s->width;\n    return s->pixels[(uint32_t)ly * stride + (uint32_t)lx];",
             "const uint16_t stride = s->stride ? s->stride : s->width;\n    return s->pixels[(uint32_t)ly * s->width + (uint32_t)lx];",
             1, False, "the pixel plane is stride-padded, and the inside ring mixes the body's own colour, so a width-indexed read tints it from the wrong cell."),
            ("border-only keeps the body anyway",
             "            if (body && !op->border_only) {", "            if (body) {", 2, False,
             "lines 63-64 set output.a to 0 when keep_border_only is on, so the body stays exactly as the screen had it."),
            ("the inside ring composites over the framebuffer",
             "                if (inside) {", "                if (0) {", 2, False,
             "line 55 is mix(body_rgb, color.rgb, color.a) when inside; compositing over the screen instead turns an eaten border into a grown one."),
            ("the window inflates on the wrong side",
             "    const int inflate = inside ? 0 : (int)k.width;",
             "    const int inflate = inside ? (int)k.width : 0;", 2, False,
             "an outside ring reaches width past the sprite on every side; an inside one lives on the sprite's own pixels - swapping them clips the ring the shader draws."),
            ("the window stops clamping the far edge",
             "    if (right > fb_w) {\n        right = fb_w;\n    }",
             "    if (0) {\n        right = fb_w;\n    }", 1, False,
             "the request is the sprite rectangle plus the ring margin, so an unclamped right edge walks off the surface."),
            ("the window stops clamping the near edge",
             "    if (left < 0) {\n        left = 0;\n    }",
             "    if (0) {\n        left = 0;\n    }", 1, False,
             "a negative origin with a wide inflate is the case the int64 bounds were added for; unclamped, it writes before the framebuffer."),
            ("an empty clip stops meaning the whole surface",
             "    if (clip_w > 0 && clip_h > 0) {", "    if (true) {", 1, False,
             "the VxpeBlitPal convention is that clip 0 means no clip; treating it as a zero-size box draws nothing at all."),
            ("the shadow stops erasing itself under the body",
             "            if (cover565_at(sprite, blx, bly)) {\n"
             "                continue; /* line 17: the shadow is erased under the body */\n"
             "            }",
             "            if (0) {\n                continue;\n            }", 1, False,
             "DropShadow.gdshaderinc:17 is mix(shadow, 0.0, original.a): the shadow must not show through the body it belongs to."),
            ("the shadow samples forward instead of back",
             "            const int sx0 = bx0 - op->dx;",
             "            const int sx0 = bx0 + op->dx;", 2, False,
             "the silhouette is read at -offset so it lands at +offset; the sign is the direction of the light."),
            ("the shadow window is the unshifted rectangle",
             "    if (!fx_window(fb_w, fb_h, op->dst_x + op->dx, op->dst_y + op->dy, sw, sh,",
             "    if (!fx_window(fb_w, fb_h, op->dst_x, op->dst_y, sw, sh,", 2, False,
             "only the shifted rectangle can hold a shadow pixel - the border term of lines 19-29 arriving by construction rather than by a multiply."),
            ("the shadow refuses a full-coverage draw",
             "op->alpha == 0u", "op->alpha == 255u", 2, False,
             "the guard is on zero coverage; refusing 255 drops the opaque shadow and keeps the invisible one."),
            ("the outline ignores the horizontal flip",
             "            const int lx = op->flip_x ? (sw - 1 - lx0) : lx0;",
             "            const int lx = lx0;", 2, False,
             "the flip belongs on the base position, not on the kernel offsets; ignoring it draws the unflipped art's ring on a flipped sprite."),
        ],
    },
    "D99": {
        "source": os.path.join("src", "graphics", "VxpOutline2D.cpp"),
        "test": os.path.join("tests", "vxpe_outline2d_c_api.c"),
        "extra": [os.path.join("src", "graphics", "VxpRender2D.cpp"),
                  os.path.join("src", "graphics", "VxpPalette2D.cpp"),
                  os.path.join("src", "graphics", "VxpBlend2D.cpp"),
                  os.path.join("src", "graphics", "VxpDitherPattern.cpp"),
                  os.path.join("src", "graphics", "VxpToneMap2D.cpp")],
        "cases": [
            ("twin: the kernel records a width one past the request",
             "    k->width = (uint8_t)width;", "    k->width = (uint8_t)(width + 1);", 1, False,
             "the twin reads the four bookkeeping fields as integers, and the width is what the outside window is inflated by."),
            ("twin: the diamond brush mirrors the wrong way",
             "            half = width - (i < 0 ? -i : i);",
             "            half = width - (i > 0 ? i : 0);", 1, False,
             "the twin's diamond law is width - abs(i) on both halves, so a kernel that only folds the positive side fails the closed-form total 2w^2+2w+1."),
            ("twin: the circle table is graded by the float path",
             "half = outline_isqrt(width * width + width - i * i);",
             "half = outline_isqrt(width * width + width - i * i - 1);", 1, False,
             "the twin proves each row against 4k^2 <= 4n+1 < 4(k+1)^2 and against hand-emitted rows, neither of which a shifted n can satisfy."),
            ("twin: the ring scan counts the centre twice",
             "        for (int j = -half; j <= half; ++j) {",
             "        for (int j = -half; j <= half + 1; ++j) {", 2, False,
             "the twin's reference counts total samples over the kernel and compares against the opaque ones, so a one-wide window disagrees with the closed forms."),
            ("twin: the body gate keeps empty pixels",
             "    if (body != inside) {\n        return 0;\n    }",
             "    if (body == inside && body) {\n        return 0;\n    }", 2, False,
             "the twin sweeps the differential on both planes and the inside ring mixes a colour read at the body's own cell."),
            ("twin: the hole mask is indexed by the stride",
             "const uint32_t bit = (uint32_t)ly * s->width + (uint32_t)lx;",
             "const uint32_t bit = (uint32_t)ly * s->stride + (uint32_t)lx;", 2, False,
             "the twin's planes are padded (SPITCH 8, width 6) and it rebuilds the mask with / and %, so a stride-indexed mask cannot match its own grid."),
            ("twin: the stale-index rule is dropped",
             "    if (idx == s->transparent || idx >= p->count) {",
             "    if (idx == s->transparent) {", 1, False,
             "the twin fills a plane with 200 over a 31-entry palette and requires nothing to be drawn, in both modes and in the shadow."),
            ("twin: the indexed mask veto is dropped",
             "    if (s->mask != nullptr) {", "    if (0) {", 1, False,
             "the twin voids one covered pixel through the mask and requires the shape to lose it."),
            ("twin: the inside ring stops reading the body's colour",
             "                if (inside) {", "                if (0) {", 2, False,
             "the twin's first shadow law is that colour never changes a shadow while it always changes an inside ring; both arms are graded."),
            ("twin: the outside window is not inflated",
             "    const int inflate = inside ? 0 : (int)k.width;",
             "    const int inflate = 0;", 2, False,
             "the twin counts a one-pixel sprite's ring at width 10 as exactly 440 painted cells, which needs the full 21x21 window."),
            ("twin: the shadow ignores the flip",
             "            const int blx = op->flip_x ? (sw - 1 - bx0) : bx0;",
             "            const int blx = bx0;", 2, False,
             "the twin's flipped-shadow arms run both axes on both planes, because the erasure and the sample are two separate flipped reads."),
            ("twin: the opaque flag stops meaning covered",
             "    if (s->opaque || s->mask == nullptr) {",
             "    if (s->mask == nullptr) {", 1, False,
             "the twin's third arm in the shape section draws a holed mask under "
             "opaque 1 and demands the solid rectangle's cell count, then the same "
             "mask under opaque 0 and counts the mask bits it kept."),
            ("twin: the shadow's source read is not flipped",
             "            const int Slx = op->flip_x ? (sw - 1 - sx0) : sx0;",
             "            const int Slx = sx0;", 2, False,
             "erasing under the body without flipping the sample leaves a shadow whose bite does not follow the art it silhouettes."),
            ("twin: the far edge stops being clamped",
             "    if (right > fb_w) {\n        right = fb_w;\n    }",
             "    if (0) {\n        right = fb_w;\n    }", 1, False,
             "the twin wraps the surface in a sentinel band, and its offscreen arms put the sprite one pixel past the right edge."),
        ],
    },
    # ------------------------------------------------------------------ Module E
    # VxpReplace2D: the tolerance box, the band scan, the two indexed forms.
    "E": {
        "source": os.path.join("src", "graphics", "VxpReplace2D.cpp"),
        "test": os.path.join("tests", "vxpe_replace2d_regression.cpp"),
        "extra": [os.path.join("src", "graphics", "VxpRender2D.cpp"),
                  os.path.join("src", "graphics", "VxpPalette2D.cpp"),
                  os.path.join("src", "graphics", "VxpBlend2D.cpp"),
                  os.path.join("src", "graphics", "VxpDitherPattern.cpp"),
                  os.path.join("src", "graphics", "VxpToneMap2D.cpp")],
        "cases": [
            ("the red field is extracted one bit low",
             "(color >> 11) & 31u", "(color >> 10) & 31u", 1, False,
             "RGB565 red is bits 15..11; the regression sweeps all 65536 colours against the widened tables, so a shifted read disagrees with the box on every colour."),
            ("the green field is read as five bits",
             "(color >> 5) & 63u", "(color >> 5) & 31u", 1, False,
             "green is the six-bit field; masking it to 31 splits the band and the golden counts (13x25x13 at tolerance 100) fall."),
            ("the blue field keeps a shift",
             "channel_delta(color & 31u, fx->lo_b) < fx->n_b",
             "channel_delta((color >> 1) & 31u, fx->lo_b) < fx->n_b", 1, False,
             "blue is bits 4..0 verbatim; the predicate-is-the-box arm tests every colour against the per-channel abs law."),
            ("the half-open range becomes inclusive",
             "channel_delta((color >> 11) & 31u, fx->lo_r) < fx->n_r",
             "channel_delta((color >> 11) & 31u, fx->lo_r) <= fx->n_r", 1, False,
             "[lo, lo+n) is what makes the zero struct match nothing; <= accepts the code one past the band and breaks the golden volumes."),
            ("a code below the band origin counts as inside",
             "return (uint32_t)(code - lo);",
             "return (uint32_t)(code < lo ? 0 : code - lo);", 1, False,
             "the wrap is the whole test: saturating at zero accepts every darker colour, which the brute-force band scan sees immediately."),
            ("the scan skips code zero",
             "for (int code = 0; code <= max_code; ++code) {",
             "for (int code = 1; code <= max_code; ++code) {", 1, False,
             "black-at-100 is [0,13) on red and blue; starting at 1 moves the origin and the golden bands name the origin."),
            ("the scan stops one code early",
             "for (int code = 0; code <= max_code; ++code) {",
             "for (int code = 0; code < max_code; ++code) {", 1, False,
             "tolerance 255 must cover 32, 64 and 32 codes; dropping the top code gives 31, 63 and 31."),
            ("the band length excludes its last code",
             "*n = (uint8_t)(last - first + 1);",
             "*n = (uint8_t)(last - first);", 1, False,
             "the count is inclusive of both edges; every golden volume shrinks and tolerance 0 gives an empty band."),
            ("the tolerance test is strict",
             "if (d <= tol) {", "if (d < tol) {", 1, False,
             "DrawingAlgos.gd:754-764 compares abs() <= tol; a strict test drops the boundary code and makes tolerance 0 match nothing at all."),
            ("the channel distance is signed, not absolute",
             "const int d = v > tv ? v - tv : tv - v;",
             "const int d = v - tv;", 1, False,
             "the shader takes abs() on each channel; a signed difference accepts every darker code whatever the tolerance."),
            ("five-bit widening loses its rounding bias",
             "return (code * 255 + 15) / 31;", "return (code * 255) / 31;", 1, False,
             "the widening must be VxpColorGrade.cpp:20-25's, or the band disagrees with the gradient map on the same frame; the table arms read it as data."),
            ("six-bit widening loses its rounding bias",
             "return (code * 255 + 31) / 63;", "return (code * 255) / 63;", 1, False,
             "same law, six-bit side: code 11 becomes 44 instead of 45 and the step minima the suite measures move."),
            ("the green scan is solved as a five-bit field",
             "scan_range(&fx->lo_g, &fx->n_g, (target >> 5) & 63u, 63, tolerance, 1);",
             "scan_range(&fx->lo_g, &fx->n_g, (target >> 5) & 63u, 63, tolerance, 0);",
             1, False,
             "six_bit selects widen6 inside the scan; widening a 6-bit code through the 5-bit mapping is the off-by-one the goldens catch."),
            ("init accepts a tolerance past the slider",
             "if (fx == nullptr || tolerance < 0 || tolerance > 255) {",
             "if (fx == nullptr || tolerance < 0) {", 1, False,
             "256 would truncate to 0, i.e. exact match - the one setting that silently changes what a region recolours. The rejection table feeds 256, 1<<20 and INT_MAX."),
            ("a rejected init leaves the caller's bytes",
             "memset(fx, 0, sizeof(*fx));", "fx->spare = 0;", 1, False,
             "the zeroed struct is the encoding that matches nothing; leaving garbage behind makes ignoring the return value recolour by accident."),
            ("init still reports failure as success",
             "        if (fx != nullptr) {\n            memset(fx, 0, sizeof(*fx));\n        }\n        return 0;",
             "        if (fx != nullptr) {\n            memset(fx, 0, sizeof(*fx));\n        }\n        return 1;", 1, False,
             "the return value is the only signal a rejected band is not usable; the rejection arm asserts 0 for all six bad tolerances."),
            ("the rect writes the matched colour, not the replacement",
             "dline[col] = accepts(fx, color) ? fx->replacement : color;",
             "dline[col] = accepts(fx, color) ? fx->target : color;", 1, False,
             "the differential builds its own want[] from fx.replacement, and the replacement colour is chosen outside the band."),
            ("the rect drops the far clip",
             "*x1 = right > width ? width : (int)right;", "*x1 = (int)right;", 1, False,
             "an oversized window then walks off the plane into the sentinel guard band the suite wraps every fixture in."),
            ("an offscreen origin is used unclamped",
             "*x0 = x < 0 ? 0 : x;", "*x0 = x;", 1, False,
             "the negative-origin arms clip; unclamped they index before the row and the guard check reports the write."),
            ("a window that misses the plane still draws",
             "if (right <= 0 || bottom <= 0 || x >= width || y >= height) {",
             "if (x >= width || y >= height) {", 1, True,
             "proven equivalent rather than a gap: with the far clamp still in place a "
             "left/above miss sets x1 = right <= 0 and y0 = 0, so x0 < x1 fails and the "
             "call returns 0 without drawing - the clause is defensive and the "
             "offscreen arms pass through the same refusal. Deleting the far clamp "
             "instead is the separate case above, and that one the guard bands catch."),
            ("a narrow pitch is honoured anyway",
             "if (row_pixels < width) {", "if (0) {", 2, False,
             "both plane forms refuse a stride shorter than the width: each row's tail would alias onto the next row's head. Two arms, two planes."),
            ("the palette clamp cancels the walk instead of bounding it",
             "    if (n > VXPE_PALETTE_MAX) {\n        n = VXPE_PALETTE_MAX;\n    }",
             "    if (n > VXPE_PALETTE_MAX) {\n        n = 0;\n    }", 1, False,
             "the suite hands a count of 0xA0 to a table filled with the target and "
             "requires VXPE_PALETTE_MAX writes; bounding the walk and cancelling it are "
             "different answers, and only one of them recolours the art."),
            ("the palette clamp never fires",
             "    if (n > VXPE_PALETTE_MAX) {\n        n = VXPE_PALETTE_MAX;\n    }",
             "    if (n > 255) {\n        n = VXPE_PALETTE_MAX;\n    }", 1, False,
             "0xA0 is a legal count byte and an illegal index: the suite fills the tail "
             "it wrapped around the palette with the same colour as the table, so an "
             "unclamped walk counts entries the caller never handed over."),
            ("the palette walk runs the whole table",
             "int n = (int)pal->count;", "int n = VXPE_PALETTE_MAX;", 1, False,
             "entries past count are the caller's garbage; the suite fills them with a colour inside the band and requires the return count to stay at the in-count matches."),
            ("the palette rewrite paints the matched colour",
             "pal->color[i] = fx->replacement;", "pal->color[i] = fx->target;", 1, False,
             "a self-replace is the no-op the reference differential checks cell by cell."),
            ("the palette rewrite reports a write it did not make",
             "int written = 0;", "int written = 1;", 1, False,
             "the return value is the number of entries recoloured, which the editor's status line reads; the twin asserts it against its own accept count."),
            ("stale index bytes become palette entries",
             "if (idx == transparent || idx >= (uint8_t)count) {",
             "if (idx == transparent) {", 1, False,
             "a byte at or above count has no colour to compare; the index arm fills the plane with 200 over an eight-entry palette and requires those cells to stay."),
            ("holes are recoloured like any other index",
             "if (idx == transparent || idx >= (uint8_t)count) {",
             "if (idx >= (uint8_t)count) {", 1, False,
             "this is the ported alpha term: exact tolerance on black, whose entry is the transparent slot, repaints every hole in the plane."),
            ("the transparent destination is allowed",
             "if (dst_index >= (uint8_t)count || dst_index == transparent) {",
             "if (dst_index >= (uint8_t)count) {", 1, False,
             "aiming a recolour at the transparent slot turns it into an erase; the refused-destination loop names that arm."),
            ("the index remap writes the transparent slot",
             "line[col] = dst_index;", "line[col] = transparent;", 1, False,
             "the reference remap expects the named destination byte, and the fixture's destination is not zero."),
            ("a null struct is dereferenced by the predicate",
             "    if (fx == nullptr) {\n        return 0;\n    }",
             "    if (0) {\n        return 0;\n    }", 1, False,
             "the whole-65536 sweeps call match565 with the never-initialised struct; the null arm is a defined-input test, not a crash test."),
        ],
    },
    "E99": {
        "source": os.path.join("src", "graphics", "VxpReplace2D.cpp"),
        "test": os.path.join("tests", "vxpe_replace2d_c_api.c"),
        "extra": [os.path.join("src", "graphics", "VxpRender2D.cpp"),
                  os.path.join("src", "graphics", "VxpPalette2D.cpp"),
                  os.path.join("src", "graphics", "VxpBlend2D.cpp"),
                  os.path.join("src", "graphics", "VxpDitherPattern.cpp"),
                  os.path.join("src", "graphics", "VxpToneMap2D.cpp")],
        "cases": [
            ("twin: the origin is stored in the count's byte",
             "scan_range(&fx->lo_r, &fx->n_r, (target >> 11) & 31u, 31, tolerance, 0);",
             "scan_range(&fx->n_r, &fx->lo_r, (target >> 11) & 31u, 31, tolerance, 0);",
             1, False,
             "the twin fills all ten fields positionally and byte-compares its struct against the core's, so a field pair swapped in init reads back wrong."),
            ("twin: the tolerance byte is the spare",
             "fx->tolerance = (uint8_t)tolerance;", "fx->spare = (uint8_t)tolerance;",
             1, False,
             "the twin asserts fx.tolerance equals the slider value it asked for, in the three editor-default arms."),
            ("twin: the replacement is not remembered",
             "fx->replacement = replacement;", "fx->replacement = target;", 1, False,
             "the twin's RREPL is outside its own target band, so the copy-pass picture and the replacement-cell count both disagree."),
            ("twin: the blue field is scanned as six bits",
             "scan_range(&fx->lo_b, &fx->n_b, target & 31u, 31, tolerance, 0);",
             "scan_range(&fx->lo_b, &fx->n_b, target & 31u, 63, tolerance, 1);", 1, False,
             "blue is five bits; the twin solves the 5-bit band by closed form for every code 0..31 and every slider setting."),
            ("twin: the widening is the raw code scaled by eight",
             "return (code * 255 + 15) / 31;", "return code * 8;", 1, False,
             "the twin restates the same integer as 8c + (7c+15)/31 and reads the two against each other as tables, so a truncation that loses the carry shows up on code 3."),
            ("twin: the six-bit widening uses the five-bit divisor",
             "return (code * 255 + 31) / 63;", "return (code * 255 + 15) / 31;", 1, False,
             "the twin's w6 table is literal data; a 63-code field widened by 31 exceeds 255 and the band solve cannot match it."),
            ("twin: the source row is read at the plane width",
             "        const uint16_t* sline = src + (size_t)row * (size_t)row_pixels;",
             "        const uint16_t* sline = src + (size_t)row * (size_t)width;", 1, False,
             "the twin's planes are padded (RPITCH 13 over RW 11) and it grades every cell against its own slope, so rows after the first read different colours."),
            ("twin: the destination row is written at the plane width",
             "        uint16_t* dline = dst + (size_t)row * (size_t)row_pixels;",
             "        uint16_t* dline = dst + (size_t)row * (size_t)width;", 1, False,
             "the twin checks its guard band as well as the picture: writing at 11 while reading at 13 smears rows and paints sentinels."),
            ("twin: the index row is read at the plane width",
             "        uint8_t* line = plane + (size_t)row * (size_t)row_pixels;",
             "        uint8_t* line = plane + (size_t)row * (size_t)width;", 1, False,
             "the index fixture is IPITCH 12 over IW 9, and its reference remap is per-cell, so a width-strided walk disagrees from row one on."),
            ("twin: the column loop runs one past the clip",
             "for (int col = x0; col < x1; ++col) {",
             "for (int col = x0; col <= x1; ++col) {", 2, False,
             "both plane forms are graded cell by cell against a want[] that is exactly the clipped box, and the guard band is checked."),
            ("twin: the row loop runs one past the clip",
             "for (int row = y0; row < y1; ++row) {",
             "for (int row = y0; row <= y1; ++row) {", 2, False,
             "the last row's extra write lands in the sentinel band the twin wraps around every plane."),
            ("twin: the index test compares the byte, not its colour",
             "            if (accepts(fx, pal->color[idx])) {",
             "            if (accepts(fx, (uint16_t)idx)) {", 1, False,
             "the whole point of the indexed form is that the byte indexes a colour; the twin's palette has the target at entries 1 and 2 and a different colour at 3."),
            ("twin: the palette rewrite stops at the count clamp",
             "    if (n > VXPE_PALETTE_MAX) {\n        n = VXPE_PALETTE_MAX;\n    }",
             "    if (n > VXPE_PALETTE_MAX) {\n        n = 0;\n    }", 1, False,
             "the twin hands it a count of 0xA0 over a table filled with the target and "
             "requires exactly VXPE_PALETTE_MAX writes, all of them inside the table; a "
             "clamped-away walk returns 0, and the wrapped tail proves the same arm for a "
             "clamp deleted outright."),
            ("twin: the palette clamp never fires",
             "    if (n > VXPE_PALETTE_MAX) {\n        n = VXPE_PALETTE_MAX;\n    }",
             "    if (n > 255) {\n        n = VXPE_PALETTE_MAX;\n    }", 1, False,
             "the other half of the clamp law: a cancelled walk returns 0 and an "
             "unclamped one returns more than the table, and because the wrapped tail "
             "carries the target colour the overrun is counted as well as written."),
            ("twin: the match helper inverts its answer",
             "return accepts(fx, color) ? 1 : 0;", "return accepts(fx, color) ? 0 : 1;",
             1, False,
             "the zero-struct arm sweeps all 65536 colours and requires none of them to match."),
            ("twin: the empty-band answer is the whole field",
             "        *lo = 0;\n        *n = 0;\n        return;",
             "        *lo = 0;\n        *n = 32;\n        return;", 1, True,
             "unreachable by construction: tolerance 0..255 always leaves the target code inside its own band, so scan_range has no empty answer to give. The struct's zero encoding is still gated through the rejection arms, which do reach it."),
            ("twin: the final empty-window test is load-bearing",
             "return (*x0 < *x1 && *y0 < *y1) ? 1 : 0;", "return 1;", 1, True,
             "provably redundant: after x < width, y < height, x+w > 0 and y+h > 0 with w and h positive, max(0,x) < min(width,x+w) holds for both axes. Recorded as an equivalent mutant rather than a pass."),
        ],
    },
    "F": {
        "source": os.path.join("src", "graphics", "VxpAnim2D.cpp"),
        "test": os.path.join("tests", "vxpe_anim2d_regression.cpp"),
        "extra": [os.path.join("src", "graphics", "VxpRender2D.cpp"),
                  os.path.join("src", "graphics", "VxpPalette2D.cpp"),
                  os.path.join("src", "graphics", "VxpBlend2D.cpp"),
                  os.path.join("src", "graphics", "VxpDitherPattern.cpp"),
                  os.path.join("src", "graphics", "VxpToneMap2D.cpp")],
        "cases": [
            ("the far end of a region is not clamped",
             "    if (last > clip_last) {\n        last = clip_last;\n    }",
             "    if (first > clip_last) {\n        first = clip_last;\n    }", 1, False,
             "the gate resolves the tail tag (4..99 of an 8-frame sheet) to 4..7 and "
             "sums the table's usable widths to 16 frames; moving the clamp to the "
             "near end leaves `to` at 99, so both the width and every cursor "
             "comparison past frame 7 read outside the atlas."),
            ("a reversed region resolves instead of refusing",
             "    if (first > last) {\n        return 0;\n    }",
             "    if (first > last) {\n        first = last;\n    }", 1, False,
             "playing half of the wrong region is worse than not playing: the gate "
             "hands a reversed tag to tag_region and to reset_at and requires both to "
             "refuse and to leave the caller's from/to untouched."),
            ("the far end refuses instead of clamping",
             "        last = clip_last;", "        return 0;", 1, False,
             "AnimationTimeline.gd:884 clamps with mini(); the gate's tail tag has to "
             "resolve to a four-frame region, and refusing it makes the whole tag "
             "unplayable."),
            ("tag lookup case-folds",
             "while (other[k] != '\\0' && name[k] != '\\0' && other[k] == name[k]) {",
             "while (other[k] != '\\0' && name[k] != '\\0' &&\n               (other[k] | 32) == (name[k] | 32)) {",
             1, False,
             "the gate looks up Idle, wal, walks and a trailing space and requires -1 "
             "for each; a case-folded compare finds idle for the first and a fold that "
             "touches punctuation finds it for the others."),
            ("an unnamed tag is reachable by name",
             "        if (other == nullptr) {\n            continue;\n        }",
             "        if (other == nullptr) {\n            return static_cast<int>(i);\n        }",
             1, False,
             "the table's null-named row is index 4 and the gate asserts no name ever "
             "finds it - a caller that gets it back would play a region it never asked "
             "for by a name the descriptor does not have."),
            ("tag_at is bounded past the count instead of at it",
             "index >= clip->tag_count", "index > clip->tag_count", 1, False,
             "the gate asks for the row at tag_count and at 0xFFFF and requires NULL "
             "from both; the off-by-one hands back the row one past the table."),
            ("the search stops one row short",
             "for (uint16_t i = 0; i < clip->tag_count; ++i) {",
             "for (uint16_t i = 0; i + 1u < clip->tag_count; ++i) {", 1, False,
             "the last row of the table is the empty-name tag, which the gate finds by "
             "name and by index, and whose region it plays."),
            ("the per-frame duration table is ignored",
             "    uint32_t base = clip->durations_ms ? clip->durations_ms[index] : clip->frame_ms;",
             "    uint32_t base = clip->frame_ms;", 1, False,
             "the fixture is uneven (40,40,80,40,40,160,40,40) precisely so a flat read "
             "cannot pass: the duration table arms, the multi-frame crossings and the "
             "reference cursor all disagree."),
            ("the frame index clamp is inverted",
             "    const uint16_t index = frame < clip->frame_count ? frame : static_cast<uint16_t>(0);",
             "    const uint16_t index = frame < clip->frame_count ? static_cast<uint16_t>(0) : frame;",
             1, False,
             "a public helper cannot assume the caller's frame is in range: the gate "
             "asks for frame 8 and frame 999 of an 8-frame clip and requires frame 0's "
             "duration, and every in-range frame now answers 40."),
            ("a zero duration reads the frame rate instead of one tick",
             "    if (base == 0u) {\n        base = 1u;\n    }",
             "    if (base == 0u) {\n        base = 60u;\n    }", 1, False,
             "zero means unset, and the legacy helper has read it as one tick since it "
             "was written; the gate has an explicit zero-duration arm and a 0-duration "
             "clip in the reference sweep."),
            ("the one-tick floor is dropped",
             "    if (scaled == 0u) {\n        scaled = 1u;\n    }",
             "    if (scaled == 0u) {\n        scaled = 0u;\n    }", 1, False,
             "the header claims a floor of one millisecond so a fast clip can never "
             "reach a zero duration and stall the advance loop; the gate's 4 ms frame at "
             "scale 1 answers 1, and a zero answer would let the guard burn its "
             "iterations without moving the cursor while the reference kept time."),
            ("the duration saturation is dropped",
             "    if (scaled > 65535u) {\n        scaled = 65535u;\n    }",
             "    if (scaled > 65535u) {\n        scaled = 0u;\n    }", 1, False,
             "the gate's widest arm is a 65535 ms frame at a large scale, which has to "
             "saturate rather than wrap to nothing - a wrapped duration makes the "
             "cursor run away through the whole region in one tick."),
            ("the scale default is not unity",
             ": VXPE_ANIM_DURATION_UNIT_Q8;", ": 128u;", 1, False,
             "0 is the zero-initialised spelling of 1.0x, so every clip written before "
             "this module halves its own frame times under the mutant - the legacy "
             "duration table and the sprite-forge frame timings both break."),
            ("the floor of the scale is a round",
             "    uint32_t scaled = (base * mult) >> 8;",
             "    uint32_t scaled = ((base * mult) + 128u) >> 8;", 1, False,
             "the gate's reference duration is a uint64 divide by 256 and it sweeps "
             "every frame against every scale in a table, so a rounding-up core "
             "disagrees on the first setting whose low byte is 128 or more."),
            ("the region snap ignores a frame past the end",
             "    if (state->frame < from || state->frame > to) {",
             "    if (state->frame < from) {", 1, False,
             "the gate steps attack (6..7) then switches to idle (0..2) with 12 ms and "
             "requires frame 0; the mutant leaves the cursor at 7 and reports 12 ms "
             "against a frame nobody is on."),
            ("the snap reverses the cursor",
             "        state->frame = from;\n        state->direction = 1;\n        state->elapsed_ms = 0;\n    }",
             "        state->frame = from;\n        state->direction = -1;\n        state->elapsed_ms = 0;\n    }",
             1, False,
             "a new region plays forwards from its first frame; the gate reads "
             "state->direction after a switch, and a ping-pong region's next tick would "
             "bounce off its own origin."),
            ("a one-frame region burns time",
             "    if (from == to) {", "    if (from == to && state->frame != from) {",
             1, False,
             "AnimationTimeline.gd:891-896 refuses to play a single-frame animation; "
             "the mutant falls through, so the cursor keeps the elapsed time and the "
             "gate's hold-and-gain-nothing arm sees a clock that runs on a frame with "
             "nowhere to go."),
            ("the step guard is a constant",
             "    uint32_t guard = static_cast<uint32_t>(to - from + 1u) * 4u + 4u;",
             "    uint32_t guard = 4u;", 1, False,
             "one tick can cross the whole region: the gate feeds a 16 ms delta to a "
             "4 ms clip and counts four frames, and its reference cursor does the same "
             "over 2488 arms - a four-step guard stops mid-region and leaves the clock "
             "carrying time the reference spent."),
            ("the cycle does not wrap",
             "                                             : from;",
             "                                             : to;", 1, False,
             "the last frame of a cycling region has to return to the first; the gate's "
             "wrap counters (exactly one wrap for a ten-step walk) and its triangle-wave "
             "reference both stop at the end instead."),
            ("the far bounce does not reverse",
             "                    state->direction = -1;\n                    if (state->frame > from) {",
             "                    state->direction = 1;\n                    if (state->frame > from) {",
             1, False,
             "the reversal at the far end is what makes ping-pong a triangle: the "
             "mutant walks one step back and then forwards again, oscillating on the "
             "last two frames, which the 512-entry REF_SEQ visit table and the periodicity "
             "arms both reject."),
            ("the near bounce does not reverse",
             "                    state->direction = 1;\n                    if (state->frame < to) {",
             "                    state->direction = -1;\n                    if (state->frame < to) {",
             1, False,
             "ping-pong reverses at both ends; the mutant walks off the front of the "
             "region, which the invariant sweep counts as a cursor outside its region "
             "(the gate requires 0 of those)."),
            ("a stopped cursor restarts at the beginning",
             "            if (state->frame < to) {\n                ++state->frame;\n            } else {\n                state->finished = 1;\n                elapsed = 0;\n            }",
             "            if (state->frame < to) {\n                ++state->frame;\n            } else {\n                state->frame = from;\n            }",
             1, False,
             "ONCE means it stops: the gate's once arms read finished=1 on the last "
             "frame with a clean clock, its order table asserts a delta past the end "
             "leaves the cursor on the last frame, and the invariant sweep forbids any "
             "move once the flag is set."),
            ("an off-sheet cursor still gets a neighbour",
             "    if (current < 0 || current >= frame_count) {",
             "    if (current < 0) {", 1, False,
             "frame 9 of an 8-frame sheet has no neighbours even when an offset reaches "
             "back onto it: the gate asks for current 9 layer 2 and current -3 layer 3 "
             "and requires -1, and the C twin sweeps current -2..9 against a walk that "
             "falls off the sheet."),
            ("the ghost is the frame itself",
             "    const int index = future ? current + layer : current - layer;",
             "    const int index = future ? current + layer - 1 : current - layer + 1;",
             1, False,
             "layer 1 is the neighbour, not the current frame - the gate's drawn cell "
             "and the atlas's per-cell red field come out of the neighbour's rectangle."),
            ("the falloff does not fall off",
             "    return static_cast<uint8_t>(o->opacity / layer);",
             "    return static_cast<uint8_t>(o->opacity);", 1, False,
             "opacity/i is the whole law (OnionSkinning.gd:37); the gate's literal "
             "sequence 153,76,51,38,30,25,21,19 and the strict fade inequality on the "
             "drawn pixel both break."),
            ("a layer below one is off instead of full strength",
             "    if (layer < 1) {\n        return o->opacity;\n    }",
             "    if (layer < 1) {\n        return 0;\n    }", 1, False,
             "the header says a layer below 1 answers the descriptor's own opacity; the "
             "gate asserts 153 there and the twin asserts it at layer 0 and -6."),
            ("the tint ignores blue_red",
             "    if (o == nullptr || o->blue_red == 0u) {", "    if (o == nullptr) {",
             1, False,
             "blue-red off is the neutral tint that lets coloured art survive a ghost; "
             "the gate draws an untinted ghost and requires the source's green and blue "
             "to stay, and the twin parses the tint back into its three fields."),
            ("the past and future tints are swapped",
             "    return future != 0 ? VXPE_ONION_TINT_FUTURE565 : VXPE_ONION_TINT_PAST565;",
             "    return future != 0 ? VXPE_ONION_TINT_PAST565 : VXPE_ONION_TINT_FUTURE565;",
             1, False,
             "Canvas.gd:43-46 tints the past red and the future blue; the direction cue "
             "is the point, and both gates read the fields back from the word."),
            ("the descriptor's layer counts are not the capacity",
             "    if (layer < 1 || layer > (future != 0 ? o->future : o->past)) {",
             "    if (layer < 1) {", 1, False,
             "asking for layer 4 of a two-layer past would put light on the canvas "
             "nobody configured; the gate counts the ghosts drawn around every frame at "
             "two settings and the twin counts min(capacity, frames on that side) at "
             "both ends of the sheet."),
            ("a zero-opacity descriptor still draws",
             "        !anim_ready(clip) || o->opacity == 0u) {",
             "        !anim_ready(clip)) {", 1, False,
             "opacity 0 is the switch that turns onion skinning off; the gate's "
             "off-setting arm and the twin's refusal table both require a 0 return."),
            ("the ghost replaces instead of laying over",
             "    op.blend = VXPE_BLEND_ALPHA;", "    op.blend = VXPE_BLEND_COPY;",
             1, False,
             "an afterimage is a translucent layer on top of whatever is already on "
             "screen; the gate draws the ghost over a lit field and requires the "
             "underneath to survive, and the twin compares its own ALPHA-blended hand "
             "operation pixel for pixel."),
            ("the ghost's strength is the descriptor's opacity",
             "    op.alpha = vxpe_onion_alpha(layer, o);", "    op.alpha = o->opacity;",
             1, False,
             "the per-layer falloff has to reach the blit, not the raw setting: the "
             "gate's drawn pixel is strictly darker than the solid field and the twin's "
             "hand-built op is the layer-2 value 76, not 153."),
            ("the ghost shows the current frame's rectangle",
             "    op.src = clip->frames[index];", "    op.src = clip->frames[current];",
             1, False,
             "the whole point is the neighbour's cells; the gate's atlas puts a "
             "different red field in every cell, so a current-frame ghost is a visible "
             "wrong number, and the twin names the cell it expects."),
            ("a refusing reset reports success",
             "            state->frame = 0;\n            state->elapsed_ms = 0;\n            state->direction = 1;\n            state->finished = 0;\n            return 0;",
             "            state->frame = 0;\n            state->elapsed_ms = 0;\n            state->direction = 1;\n            state->finished = 0;\n            return 1;",
             1, False,
             "reset_at returns 0 exactly when the region does not resolve and falls "
             "back to the plain reset; a caller that trusts a 1 would assume it is "
             "standing on the tag's origin."),
            ("a named mode is not honoured",
             "    if (clip->mode != VXPE_ANIM_MODE_LEGACY) {\n        return clip->mode;\n    }",
             "    if (clip->mode != VXPE_ANIM_MODE_LEGACY) {\n"
             "        return clip->mode == VXPE_ANIM_MODE_PINGPONG\n"
             "             ? VXPE_ANIM_MODE_CYCLE : VXPE_ANIM_MODE_PINGPONG;\n    }",
             1, False,
             "cycle and ping-pong are the two shapes a caller picks on purpose - the "
             "gate's per-mode 512-entry visit tables and the dispatcher arms break the "
             "moment the named mode is rewritten."),
            ("a stopped clip loops",
             "    if (clip->loop == 0u) {\n        return VXPE_ANIM_MODE_ONCE;\n    }",
             "    if (clip->loop == 0u) {\n        return VXPE_ANIM_MODE_CYCLE;\n    }",
             1, False,
             "the legacy pair still has to mean what it meant: loop off stops, and the "
             "gate's legacy-equivalence arms run every (loop, ping_pong) combination "
             "against vxpe2d_anim_update."),
            ("the legacy ping-pong pair wraps instead",
             "    return clip->ping_pong != 0u ? VXPE_ANIM_MODE_PINGPONG\n                                 : VXPE_ANIM_MODE_CYCLE;",
             "    return clip->ping_pong != 0u ? VXPE_ANIM_MODE_CYCLE\n                                 : VXPE_ANIM_MODE_PINGPONG;",
             1, False,
             "likewise: ping_pong on reverses at the ends, and the legacy arms compare "
             "the two implementations cursor for cursor over a long delta sequence."),
            ("the far-layer fast path clamps the divisor",
             "    if (layer > 255) {", "    if (layer > 100000) {", 1, True,
             "provably neutral, and worth recording because it is the mutant the twin "
             "caught in the other direction: for any layer above 255 the divisor is "
             "already larger than the largest numerator the descriptor can hold "
             "(opacity <= 255 < layer), so the early return and the integer divide "
             "below it answer 0 identically. The branch is a documented fast path, not "
             "a law - which is exactly why the previous clamp-to-255 spelling of it was "
             "a bug (255/255 is 1, not 0) and why this arm is expected green."),
        ],
    },
    "F99": {
        "source": os.path.join("src", "graphics", "VxpAnim2D.cpp"),
        "test": os.path.join("tests", "vxpe_anim2d_c_api.c"),
        "extra": [os.path.join("src", "graphics", "VxpRender2D.cpp"),
                  os.path.join("src", "graphics", "VxpPalette2D.cpp"),
                  os.path.join("src", "graphics", "VxpBlend2D.cpp"),
                  os.path.join("src", "graphics", "VxpDitherPattern.cpp"),
                  os.path.join("src", "graphics", "VxpToneMap2D.cpp")],
        "cases": [
            ("twin: the duration scale rounds up",
             "    uint32_t scaled = (base * mult) >> 8;",
             "    uint32_t scaled = ((base * mult) + 128u) >> 8;", 1, False,
             "rx_scaled is the quotient split (base/256)*mult + ((base%256)*mult)/256, "
             "which is a floor by construction and has no rounding term; the twin "
             "sweeps it against the helper for every frame of the table at three "
             "scales and then drives the cursor with the numbers it computed."),
            ("twin: a zero duration is the frame rate",
             "    if (base == 0u) {\n        base = 1u;\n    }",
             "    if (base == 0u) {\n        base = 60u;\n    }", 1, False,
             "rx_base answers one tick for an unset duration and the twin's duration "
             "table arms compare all eight frames, including its own zero entry, "
             "against the helper."),
            ("twin: the near end clamps and the far end does not",
             "    if (last > clip_last) {\n        last = clip_last;\n    }",
             "    if (first > clip_last) {\n        first = clip_last;\n    }", 1, False,
             "arm 30 resolves every tag in the table against the twin's own clamped "
             "pair, so a region that runs to 99 fails before the cursor is ever "
             "stepped - and the total-width arm would then count 100 frames."),
            ("twin: a reversed region resolves",
             "    if (first > last) {\n        return 0;\n    }",
             "    if (first > last) {\n        first = last;\n    }", 1, False,
             "arm 31 requires the refusals to leave from and to untouched, which the "
             "twin checks with a sentinel pair it fills before the call."),
            ("twin: tag_at is bounded past the count",
             "index >= clip->tag_count", "index > clip->tag_count", 1, False,
             "the twin walks the table's own ends: the row at tag_count and the row at "
             "0xFFFF both have to answer NULL, and a widened or narrowed count is "
             "graded against the count, not the array."),
            ("twin: the search stops one row short",
             "for (uint16_t i = 0; i < clip->tag_count; ++i) {",
             "for (uint16_t i = 0; i + 1u < clip->tag_count; ++i) {", 1, False,
             "arm 20 finds every non-null name in the table by the name stored in the "
             "table, and the last row is the empty-name tag."),
            ("twin: tag lookup case-folds",
             "while (other[k] != '\\0' && name[k] != '\\0' && other[k] == name[k]) {",
             "while (other[k] != '\\0' && name[k] != '\\0' &&\n               (other[k] | 32) == (name[k] | 32)) {",
             1, False,
             "the twin asserts Idle, wal, walks, a trailing space and two names that do "
             "not exist all answer -1; a fold collides on the first of those."),
            ("twin: an unnamed tag is found",
             "        if (other == nullptr) {\n            continue;\n        }",
             "        if (other == nullptr) {\n            return static_cast<int>(i);\n    "
             "        }", 1, False,
             "index 4 is the null-named row, and the twin asserts that no name ever "
             "finds it: Idle, wal, walks, a trailing space, ghost and nothing all "
             "answer -1, and each of them reaches row 4 before any match, so the mutant "
             "returns 4 where the table says the name does not exist."),
            ("twin: the per-frame table is ignored",
             "    uint32_t base = clip->durations_ms ? clip->durations_ms[index] : clip->frame_ms;",
             "    uint32_t base = clip->frame_ms;", 1, False,
             "RDUR is 40,40,80,40,40,160,40,40 and the twin drives the cursor with "
             "deltas taken from its own split product, so a flat 40 desynchronises the "
             "walk at the third frame."),
            ("twin: the frame index clamp is inverted",
             "    const uint16_t index = frame < clip->frame_count ? frame : static_cast<uint16_t>(0);",
             "    const uint16_t index = frame < clip->frame_count ? static_cast<uint16_t>(0) : frame;",
             1, False,
             "rx_base reads frame 0 for an index past the sheet, and arm 41 compares "
             "the helper for frames 8 and 999 as well as every frame in range."),
            ("twin: the cycle does not wrap",
             "                                             : from;",
             "                                             : to;", 1, False,
             "rx_visit's k mod n is the closed form of a wrap and the twin walks each "
             "region for 2n+2 visits one exact duration at a time, so a cursor that "
             "sticks at the end disagrees on the first wrap."),
            ("twin: the far bounce does not reverse",
             "                    state->direction = -1;\n                    if (state->frame > from) {",
             "                    state->direction = 1;\n                    if (state->frame > from) {",
             1, False,
             "the twin never reads state->direction: its triangle wave n-1 -|n-1 - (k "
             "mod 2n-2)| is the whole reversal, and the period arm additionally demands "
             "that exactly 2n-2 advances return the state to its origin."),
            ("twin: the near bounce does not reverse",
             "                    state->direction = 1;\n                    if (state->frame < to) {",
             "                    state->direction = -1;\n                    if (state->frame < to) {",
             1, False,
             "the same from the other end - and the walk would leave the region, which "
             "every cursor arm checks against the resolved from/to pair."),
            ("twin: a stopped cursor restarts",
             "            if (state->frame < to) {\n                ++state->frame;\n            } else {\n                state->finished = 1;\n                elapsed = 0;\n            }",
             "            if (state->frame < to) {\n                ++state->frame;\n            } else {\n                state->frame = from;\n            }",
             1, False,
             "rx_visit clamps a terminal cursor at n-1 forever and the twin's `stops` "
             "arm requires finished=1 with a clean clock on the last frame, then checks "
             "the ticks after it are no-ops."),
            ("twin: the step guard is a constant",
             "    uint32_t guard = static_cast<uint32_t>(to - from + 1u) * 4u + 4u;",
             "    uint32_t guard = 4u;", 1, False,
             "arm 51 delivers a whole region's time as one delta - up to 2n+2 durations "
             "- and requires the same cursor the frame-by-frame walk reached."),
            ("twin: the region snap ignores a frame past the end",
             "    if (state->frame < from || state->frame > to) {",
             "    if (state->frame > to) {", 1, False,
             "arm 55 steps attack, switches to a region whose origin is behind the "
             "cursor and requires the snap; without the near test the cursor keeps its "
             "frame and its elapsed time instead."),
            ("twin: a one-frame region burns time",
             "    if (from == to) {", "    if (from == to && state->frame != from) {",
             1, False,
             "arm 54 is the editor's own refusal (AnimationTimeline.gd:891-896) and the "
             "empty-name tag's region is exactly one frame, so the cursor would keep "
             "accumulating and the remainder arm's equality with the whole-delta walk "
             "breaks too."),
            ("twin: an off-sheet cursor still gets a neighbour",
             "    if (current < 0 || current >= frame_count) {",
             "    if (current < 0) {", 1, False,
             "this is the arm that found the bug: rx_walk_frame steps one frame at a "
             "time and falls off the sheet, so it refuses a current outside 0..count-1, "
             "while the mutant resolves current 9 layer 2 back onto frame 7 - the twin "
             "sweeps current -2..9 at every layer to the capacity."),
            ("twin: the falloff rounds instead of truncating",
             "    return static_cast<uint8_t>(o->opacity / layer);",
             "    return static_cast<uint8_t>((o->opacity + layer / 2) / layer);",
             1, False,
             "the twin grades the same quotient two ways that neither divide: a count of "
             "subtractions, and the two-sided floor identity q*i <= opacity < (q+1)*i. A "
             "rounded quotient fails the identity's upper half at every layer whose "
             "remainder is at least i/2."),
            ("twin: the descriptor's counts are not the capacity",
             "    if (layer < 1 || layer > (future != 0 ? o->future : o->past)) {",
             "    if (layer < 1) {", 1, False,
             "arm 82 counts the ghosts that resolve around every frame of the sheet at "
             "the full capacity and at past=future=2, and expects min(2, frames on that "
             "side) - a cancelled bound counts to the sheet's end both times."),
            ("twin: the tint ignores blue_red",
             "    if (o == nullptr || o->blue_red == 0u) {", "    if (o == nullptr) {",
             1, False,
             "the twin parses each tint back into 5/6/5-bit fields and requires "
             "31/63/31 when the flag is off; the mutant answers 31/0/0 on the past side."),
            ("twin: the ghost's rectangle is the current frame",
             "    op.src = clip->frames[index];", "    op.src = clip->frames[current];",
             1, False,
             "arm 81 names the rectangle for layer 2 of frame 5 (cell 3) and the draw "
             "arm compares the painted field against a hand-built op for the same cell, "
             "so a current-frame ghost is the wrong number in a place the twin can see."),
            ("twin: a refusing reset reports success",
             "            state->frame = 0;\n            state->elapsed_ms = 0;\n            state->direction = 1;\n            state->finished = 0;\n            return 0;",
             "            state->frame = 0;\n            state->elapsed_ms = 0;\n            state->direction = 1;\n            state->finished = 0;\n            return 1;",
             1, False,
             "the twin asserts reset_at returns 1 for every region it resolves and 0 "
             "for one that does not, before it trusts the cursor it left behind."),
            ("twin: the legacy pair means the opposite",
             "    if (clip->loop == 0u) {\n        return VXPE_ANIM_MODE_ONCE;\n    }",
             "    if (clip->loop == 0u) {\n        return VXPE_ANIM_MODE_CYCLE;\n    }",
             1, False,
             "arm 60 runs the legacy (loop, ping_pong) combinations through both the "
             "step helper and vxpe2d_anim_update and requires them to agree; a stopped "
             "clip that starts wrapping disagrees immediately."),
            ("twin: the legacy ping-pong pair wraps",
             "    return clip->ping_pong != 0u ? VXPE_ANIM_MODE_PINGPONG\n                                 : VXPE_ANIM_MODE_CYCLE;",
             "    return clip->ping_pong != 0u ? VXPE_ANIM_MODE_CYCLE\n                                 : VXPE_ANIM_MODE_PINGPONG;",
             1, False,
             "the same arm, on the other half of the pair."),
            ("twin: the scale default halves the frames",
             ": VXPE_ANIM_DURATION_UNIT_Q8;", ": 128u;", 1, False,
             "rx_dur treats an unset scale as 256 and the twin's cursor walks use it, so "
             "a halved default moves every boundary the helper itself reports."),
            ("twin: the ghost replaces instead of laying over",
             "    op.blend = VXPE_BLEND_ALPHA;", "    op.blend = VXPE_BLEND_COPY;",
             1, False,
             "arm 81 asserts the blend field is ALPHA and arm 82 compares the painted "
             "pixels with its own ALPHA op - a COPY op writes a solid cell, which also "
             "breaks the strict fade inequality against the solid field."),
        ],
    },
    "F2": {
        "source": os.path.join("src", "graphics", "VxpRender2D.cpp"),
        "test": os.path.join("tests", "vxpe_anim2d_regression.cpp"),
        "extra": [os.path.join("src", "graphics", "VxpAnim2D.cpp"),
                  os.path.join("src", "graphics", "VxpPalette2D.cpp"),
                  os.path.join("src", "graphics", "VxpBlend2D.cpp"),
                  os.path.join("src", "graphics", "VxpDitherPattern.cpp"),
                  os.path.join("src", "graphics", "VxpToneMap2D.cpp")],
        "cases": [
            ("the hand-off needs both a mode and a scale",
             "    if (clip->mode != VXPE_ANIM_MODE_LEGACY || clip->duration_scale_q8 != 0u) {",
             "    if (clip->mode != VXPE_ANIM_MODE_LEGACY && clip->duration_scale_q8 != 0u) {",
             1, False,
             "naming a cursor mode is enough to leave the legacy path: the gate's "
             "dispatcher arms count ten moves and one wrap for a mode-only clip, which "
             "the legacy body reads as loop/ping_pong instead."),
            ("the hand-off never happens",
             "    if (clip->mode != VXPE_ANIM_MODE_LEGACY || clip->duration_scale_q8 != 0u) {",
             "    if (false) {", 1, False,
             "every clip then runs the old body, so a named mode, a duration scale and "
             "a region are all ignored - the dispatcher arms and the once-stop counts "
             "break, and the sampled-atlas clips that do use them would not."),
            ("the hand-off also runs the legacy body",
             "        vxpe_anim_step(state, clip, static_cast<const VxpeAnimTag*>(nullptr),\n                       delta_ms);\n        return;",
             "        vxpe_anim_step(state, clip, static_cast<const VxpeAnimTag*>(nullptr),\n                       delta_ms);",
             1, False,
             "double advance: the cursor moves once under the region law and again "
             "under the loop/ping_pong law in the same tick, which the gate's move and "
             "wrap counters and the reference cursor both see."),
            ("the hand-off passes the tag table",
             "        vxpe_anim_step(state, clip, static_cast<const VxpeAnimTag*>(nullptr),\n                       delta_ms);",
             "        vxpe_anim_step(state, clip, clip->tags, delta_ms);", 1, False,
             "an untagged update is the whole clip, not its first region; the dispatcher "
             "arms walk a clip that has tags and would stop inside tag zero."),
            ("a finished clip is stepped again",
             "    if (state == nullptr || clip == nullptr || clip->frames == nullptr ||\n        clip->frame_count == 0 || state->finished) {",
             "    if (state == nullptr || clip == nullptr || clip->frames == nullptr ||\n        clip->frame_count == 0) {",
             1, False,
             "the stop is meant to be permanent: the gate's order table keeps stepping a "
             "finished cursor and requires no move, and its invariant sweep forbids a "
             "leak past a stop."),
            ("the legacy step guard is a constant",
             "    uint32_t guard = static_cast<uint32_t>(clip->frame_count) * 4u + 4u;",
             "    uint32_t guard = 4u;", 1, False,
             "the legacy-equivalence arms feed every delta from 0 to 896 step 7 through "
             "vxpe2d_anim_update and against vxpe_anim_step: at 896 ms a 40 ms clip "
             "crosses twenty frames in one call, so a four-step guard stops mid-walk and "
             "reports a clock the step law has already spent."),
        ],
    },
}



def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        h.update(f.read())
    return h.hexdigest()


ANIM_TU = os.path.join("src", "graphics", "VxpAnim2D.cpp")
RENDER_TU = os.path.join("src", "graphics", "VxpRender2D.cpp")


def link_sources(spec, mpath):
    """Every translation unit a mutant has to link against.

    A spec's own "extra" list is its module's neighbours as of the day it was
    written, and the module table is the only place the dependency is recorded -
    except for the one VxpRender2D.cpp gained when vxpe2d_anim_update started
    handing a tagged clip to VxpAnim2D.cpp: the dispatcher calls vxpe_anim_step,
    so any test that links the render module needs the animation module too.
    Asking every spec to repeat that by hand would leave the next cross-module
    call to fail as a link error in a run whose mutants all "survived" instead.

    The names are compared case-folded against the two paths above rather than
    against typed literals, because a misspelled byte here does not fail loudly:
    it silently links the pristine module next to the mutated one and every mutant
    of that module reports a duplicate-symbol build failure.
    """
    sources = [mpath] + [os.path.join(CORE, p) for p in spec["extra"]]
    present = set()
    for path in [spec["source"]] + list(spec["extra"]) + sources:
        present.add(os.path.basename(path).lower())
    if os.path.basename(RENDER_TU).lower() in present:
        if os.path.basename(ANIM_TU).lower() not in present:
            sources.append(os.path.join(CORE, ANIM_TU))
    return sources


def build_mutant(spec, name, idx, test_path, mpath, exe, scratch, cxx, cc):
    """Compile the test against the mutated source.

    A .cpp test links straight through the C++ driver. A .c twin is compiled as
    C99 first and linked against C++ objects, which is what CMake's
    C_STANDARD 99 / LINKER_LANGUAGE CXX pair does - and the reason the twin needs
    its own path: the two languages disagree about what the header must expose.
    Returns (ok, detail).
    """
    if not test_path.endswith(".c"):
        cmd = [cxx, "-std=c++11", "-Iinclude", "-o", exe,
               os.path.abspath(test_path)] + link_sources(spec, mpath)
        r = subprocess.run(cmd, cwd=CORE, capture_output=True, text=True)
        return r.returncode == 0, (r.stdout + r.stderr)[:600]
    objs = []
    for pos, s in enumerate(link_sources(spec, mpath)):
        o = os.path.join(scratch, "%s_m%d_src%d.o" % (name, idx, pos))
        r = subprocess.run([cxx, "-std=c++11", "-Iinclude", "-c", "-o", o, s],
                           cwd=CORE, capture_output=True, text=True)
        if r.returncode != 0:
            return False, (r.stdout + r.stderr)[:600]
        objs.append(o)
    to = os.path.join(scratch, "%s_m%d_test.o" % (name, idx))
    r = subprocess.run([cc, "-std=c99", "-Iinclude", "-c", "-o", to,
                        os.path.abspath(test_path)], cwd=CORE,
                       capture_output=True, text=True)
    if r.returncode != 0:
        return False, (r.stdout + r.stderr)[:600]
    link = subprocess.run([cxx, "-o", exe, to] + objs, capture_output=True, text=True)
    return link.returncode == 0, (link.stdout + link.stderr)[:600]


def run_module(name, cxx, cc, scratch):
    spec = MUTATIONS[name]
    src_path = os.path.join(CORE, spec["source"])
    test_path = os.path.join(CORE, spec["test"])
    base = io.open(src_path, encoding="utf-8", newline="").read()
    results = []
    for idx, (label, needle, repl, sites, equivalent, why) in enumerate(spec["cases"]):
        entry = {"module": name, "label": label, "expected_sites": sites,
                 "expected_red": not equivalent, "why": why}
        occurrences = base.count(needle)
        if occurrences != sites:
            entry.update(status="pattern-miss", occurrences=occurrences)
            results.append(entry)
            print("PATTERN-MISS  %-52s (%d sites, expected %d)" % (label, occurrences, sites))
            continue
        mutated = base.replace(needle, repl)
        mpath = os.path.join(scratch, "%s_m%d.cpp" % (name, idx))
        io.open(mpath, "w", encoding="utf-8", newline="").write(mutated)
        exe = os.path.join(scratch, "%s_m%d.exe" % (name, idx))
        ok, detail = build_mutant(spec, name, idx, test_path, mpath, exe, scratch,
                                  cxx, cc)
        if not ok:
            entry.update(status="build-failed", stderr=detail)
            results.append(entry)
            print("BUILD-FAIL    %-52s" % label)
            continue
        run = subprocess.run([os.path.abspath(exe)], capture_output=True, text=True)
        first_fail = next((l for l in (run.stdout or "").splitlines() if l.startswith("FAIL")), "")
        red = run.returncode != 0
        entry.update(status=("caught" if red else "survived"),
                     occurrences=occurrences, first_failure=first_fail)
        results.append(entry)
        if red:
            print("CAUGHT        %-52s %s" % (label, first_fail[:80]))
        else:
            tag = "equivalent-expected" if equivalent else "SURVIVED-GAP"
            print("%-14s %-52s" % (tag, label))
    return results


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--module", default=",".join(sorted(MUTATIONS)))
    ap.add_argument("--cxx", default=GXX_DEFAULT)
    ap.add_argument("--cc", default=GCC_DEFAULT)
    args = ap.parse_args()

    if not os.path.exists(args.cxx):
        print("SKIP: host g++ not found at %s" % args.cxx)
        return 0
    if not os.path.isdir(CORE):
        print("SKIP: core tree not found")
        return 0

    if os.path.isdir(OUT_DIR):
        shutil.rmtree(OUT_DIR)
    os.makedirs(OUT_DIR)
    scratch = os.path.join(OUT_DIR, "_scratch")
    os.makedirs(scratch)

    all_results = []
    for name in [m.strip().upper() for m in args.module.split(",") if m.strip()]:
        if name not in MUTATIONS:
            print("SKIP: unknown module %s" % name)
            continue
        print("== module %s ==" % name)
        all_results += run_module(name, args.cxx, args.cc, scratch)

    shutil.rmtree(scratch, ignore_errors=True)

    gaps = [r for r in all_results if r["status"] == "survived" and r["expected_red"]]
    misses = [r for r in all_results if r["status"] in ("pattern-miss", "build-failed")]
    caught = [r for r in all_results if r["status"] == "caught"]
    equivalents = [r for r in all_results if r["status"] == "survived" and not r["expected_red"]]

    doc = {
        "method": ("one primitive per run mutated in the module source, the module's "
                   "regression test rebuilt against the mutant with the host g++ at "
                   "-std=c++11 -Iinclude, and the run required to exit non-zero"),
        "cxx": args.cxx,
        "measured_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "sources": {spec["source"]: sha256(os.path.join(CORE, spec["source"]))
                    for spec in MUTATIONS.values()},
        "tests": {spec["test"]: sha256(os.path.join(CORE, spec["test"]))
                  for spec in MUTATIONS.values()},
        "totals": {"mutations": len(all_results), "caught": len(caught),
                   "surviving_gaps": len(gaps), "pattern_misses": len(misses),
                   "build_failures": len(misses), "expected_equivalent": len(equivalents)},
        "results": all_results,
    }
    with io.open(os.path.join(OUT_DIR, "mutation.json"), "w", encoding="utf-8",
                 newline="\n") as f:
        json.dump(doc, f, indent=2, sort_keys=False)
        f.write("\n")

    print("")
    print("mutations %d  caught %d  surviving gaps %d  pattern misses %d  "
          "expected-equivalent %d" % (len(all_results), len(caught), len(gaps),
                                       len(misses), len(equivalents)))
    for r in gaps + misses:
        print("  ! %s: %s (%s)" % (r["module"], r["label"], r["status"]))
    print("artifact: reports/mutation-gate/mutation.json")
    return 1 if (gaps or misses) else 0


if __name__ == "__main__":
    sys.exit(main())
