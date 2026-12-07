# Pixelorama's editor effects in the RGB565 core

Six modules (`A`-`F`) carry the techniques an artist uses in the Pixelorama
editor onto a 240x320 RGB565 framebuffer that has no GPU, no float, no heap and
no variable divide: `VxpBlend2D` (21 layer blend modes), `VxpDitherPattern` (an
open-ended ordered-dither library), `VxpToneMap2D` (gradient map and posterise),
`VxpOutline2D` (outline and drop shadow over both sprite forms), `VxpReplace2D`
(a tolerance recolour with three costs to choose between) and `VxpAnim2D`
(animation tags, cursor modes, a duration scale and onion skinning).

They sit next to the three modules in
[PIXEL_JOINT_TECHNIQUE.md](PIXEL_JOINT_TECHNIQUE.md), which answer a different
question: that pair is about *staying* on a palette while drawing, this one is
about the effects an editor applies after the drawing exists.

```c
#include "graphics/VxpBlend2D.h"       /* vxpe_blend565, vxpe2d_blend_rect* */
#include "graphics/VxpDitherPattern.h" /* VxpeDitherPattern, vxpe2d_fill_rect_dithered */
#include "graphics/VxpToneMap2D.h"     /* vxpe2d_gradient_map_rect, vxpe_posterize_rect */
#include "graphics/VxpOutline2D.h"     /* vxpe2d_blit_outline565/_pal, vxpe2d_blit_shadow* */
#include "graphics/VxpReplace2D.h"     /* vxpe_replace_color_init, vxpe2d_replace_color_rect */
#include "graphics/VxpAnim2D.h"        /* VxpeAnimTag, vxpe_anim_step, vxpe_onion_blit */
```

## What the upstream evidence pins

`reports/harness_pixelorama_survey.py` reads a pinned clone of
`https://github.com/Orama-Interactive/Pixelorama.git` at commit
`4d1c3289b2b25ec42b6cfa82564026c840ff40d7` (MIT) and records, per fact, the file
path, line count and sha256 of the file it came from
(`reports/pixelorama-survey/survey.json`, 57 facts, 27 evidence files, measured
2026-10-22T14:26:25Z). The facts that shaped these modules:

| Upstream | Value | Port consequence |
|---|---|---|
| `BlendLayers.gdshader` switch cases | 22 (enum lists 24) | 21 integer modes; ERASE, INTERSECTION and MATCH_COLORS need a per-pixel destination alpha an opaque target does not carry |
| `bayer{2,4,8,16}.png` + `user://dither_matrices` | 4 shipped, library open-ended | byte-threshold tables, `rank * (256 / N^2)`, plus an authored-matrix entry point |
| `GradientMap.gdshaderinc:13-14` | Rec.709 luma, sampler `filter_nearest, repeat_disable` | index is a shift and a clamp, never an interpolation |
| `Posterize.gdshaderinc:17-27` | 2x2 checkerboard, round at `+d` and `-d`, `hint_range(0.0, 0.5)` | an ordered offset that never exceeds half a level |
| `OutlineInline.gdshaderinc:19-24` | three half-extents: `width-abs(i)`, `floor(sqrt((width+0.5)^2 - i*i))`, `width` | three kernels, one coverage predicate |
| `DropShadow.gdshaderinc:14-17` | reads source *alpha only*, erases where the body is | a shadow is a shifted silhouette, not a blurred copy |
| `DrawingAlgos.gd:754-764` + `ColorSelect.gdshader:10-17` | `abs()` per channel against one tolerance, written twice | a `uint8_t` tolerance, because the slider itself is `value / 255.0 * 255` |
| `OnionSkinning.gd:28-38` | `color.a = opacity / i`, past red / future blue | `VXPE_ONION_OPACITY_DEFAULT 153` (0.6), integer falloff |

Every claim below is either a law the core can be attacked with (an inequality,
an exact geometric count, an equality between the two storage forms) or a number
from one artifact: the timings come from the 16-frame run in
`reports/graphics-benchmark/pixelorama_run_log.txt`, the panel counts from
`reports/graphics-benchmark/pixelorama_sheet_log.txt`, both dated 2026-10-27.

## A - 21 layer modes, one reciprocal table each

`vxpe_blend565(backdrop, blend, mode)` is the mode formula alone;
`vxpe_blend_cover565(..., coverage)` adds the shader's final
`mix(prev.rgb, result.rgb, cur.a)`. The four rectangle entry points take either
storage form (RGB565 plane, or index plane through a palette) with or without an
explicit dither matrix, and an unknown mode id behaves like the editor's switch
default, which is NORMAL - the benchmark confirms it by pricing id 99 against
copy and reporting `unknown id 99 vs copy differs on 0 px`.

The cost is where the mode lands, per pixel over a 64x64 layer at full coverage.
The benchmark prices fifteen of the twenty-one modes (the six unpriced - add,
darken, lighten, color burn, color dodge, linear burn - are covered by
`vxpe_blend2d_regression.cpp` but not timed in this run):

| Mode | ns/px | Mode | ns/px | Mode | ns/px |
|---|---|---|---|---|---|
| copy | 9.0 | screen | 48.6 | saturation | 76.9 |
| alpha | 9.3 | hard_light | 50.7 | color | 81.3 |
| subtract | 27.6 | multiply | 50.8 | luminosity | 87.6 |
| difference | 27.8 | overlay | 52.5 | | |
| divide | 34.0 | soft_light | 60.3 | | |
| exclusion | 40.0 | hue | 63.7 | | |

That is a 9.7x spread on the same rectangle (9.0 for copy against 87.6 for
luminosity), and it is the reason the module is one entry point with a mode byte
rather than a "composite a layer" helper with one fixed formula: whatever the
game picks, it picks the cost too. The single-pair helpers land in the same
order - `vxpe_blend565` multiply 48.2 ns/call, soft_light 55.6, luminosity 76.3 -
and adding the coverage step costs 12.6 ns on multiply and 14.4 on luminosity (at
coverage 136: multiply 60.8, luminosity 90.7).

The dither flag changes the arithmetic cost more than the coverage does - multiply
at coverage 136 is 64.2 ns/px against 34.4 dithered, luminosity 100.7 against 53.5 -
because a dithered cell either takes the mode result or is skipped, while a
blended cell pays the composite.

Three census claims hold that up, all on the same 64x64 rectangle
(`pixelorama A census`): the blended 565 layer changed 4096 of 4096 px and
*mixed* 4096 of them; the indexed layer through a palette disagrees with the 565
layer on 0 px while costing 66.2 ns/px against 63.9; and the dithered layer owns
2048 cells - the whole-window rule names 2048, an independent phase walk names
2048, and 4096 of 4096 pixels match the prediction, with 2048 px left at exactly
the backdrop and 0 px that happen to equal the blended pass by accident.

What looking at panel P1 adds is the *set*, not the speed: 21 cells over one
ramp-on-ramp pair hash to 20 distinct pictures with one documented repeat
(`ALPHA` at coverage 255 is exactly `COPY`, which is what source-over at full
opacity must be), 0 cells left the ramp untouched, and 0 pixels broke the
per-channel inequality their shader formula guarantees.

## B - a dither library that is not just Bayer

`VxpeDitherPattern` is a plain value struct over rodata: size, mask, level shift
and a pointer to byte thresholds. The four shipped matrices are the upstream
assets re-expressed as thresholds (the survey verified the `rank * (256 / N^2)`
law cell by cell), and `vxpe_dither_pattern_init` accepts any authored
power-of-two table, which is what `user://dither_matrices` means for an engine.

Two laws, both from the shaders, and both attacked in panel P3:

* tiling is a mask, not a divide - the cell comes from *screen* coordinates, so a
  dithered layer stays in phase with every other dithered path in the frame;
* ownership is `coverage >= threshold`, not `>`, because the editor's comparison
  is `modified_uv < threshold ? 0.0 : 1.0`. The two differ on 1/256 of the input
  range at every cell, which reads as a shifted dither edge.

A non-power-of-two table (3x3) is refused rather than approximated, and a refused
pattern degrades to the built-in 4x4 instead of to "no dither", so the layer
stays in phase: `P3 3x3 authored table: init 0, ok() 0, drawn with a refused
pattern painted 1750 cells, the built-in 4x4 names 1750 of 2160`.

Cost, full-screen 240x320 fill at coverage 136: 2.0 ns/px for bayer2 and for an
authored 16x16, 2.1 for bayer4 and bayer8, 2.2 for bayer16, against 1.4 for the
plain fill - and all five cost the same at the helper level (`cell()` 8.51-8.61 ns,
`owned()` 10.13-10.15 ns for every matrix). The lattice is worth at most 0.8 ns/px
over an undithered fill, so the choice is never "can I afford to dither", it is
"which matrix". Panel P2 and P3 confirm
each matrix paints exactly the cells its own thresholds name (bayer2 2700 of
3600, bayer4 2025, bayer8 1856, bayer16 1816; the authored stripes 5000 of 10000
as whole columns on parities 0 and 2 and nothing on 1 and 3).

## C - gradient map and posterise

`vxpe2d_gradient_map_rect` reads Rec.709 luma and picks a ramp step by shift and
clamp; `vxpe_pal_gradient_map_palette` does the same job to a palette instead of
a rectangle, which is the difference between O(pixels) and O(24).
`vxpe_posterize_rect` rounds each channel twice, at `+dither` and `-dither`, and
mixes by the screen parity - the upstream 2x2 checkerboard.

Three measured consequences of the upstream maths:

1. posterising to `n` levels yields `n+1` values, not `n`, because the shader
   rounds `v*n` and divides by `n` so `v = 1.0` lands on `n/n`. Panel P4 counts
   15 distinct channel codes for a 4-level posterise over three channels (4+1
   each) and 123 for `colors 255`, where the LUT is the identity and 0 of 3256
   pixels change.
2. The double rounding aliases bands above `colors` 29 on red and blue, so
   `colors` is not monotone in visible band count. That is documented in the
   header rather than hidden behind a clamp.
3. A point-sampled ramp uses fewer colours than it has: over a 240-wide luma
   sweep the 8-step ramp resolves 6 colours, and on the sheet's photo fixture a
   4-step duotone uses all four (640/729/830/1057 pixels per step) with 0 pixels
   off the ramp and 22 pixels within one luma code of a bin edge, which is the
   entire slack between a float luma and the widened integer one.

Costs: gradient map 14.8 ns/px, posterise 7.2 ns/px undithered and 7.3 at full
dither, indexed plane map 2.2 ns/byte, `vxpe_luma709_565` 10.51 ns/call, and
building an 8-colour ramp from 4 keys 0.3 us (a load-time cost, not a per-frame
one). The palette form
is the one to reach for on a sprite: 16 of 16 entries rewritten, 290 plane cells
repainted of 290 covered, and the plane bytes provably untouched.

## D - outline and drop shadow, over both sprite forms

Both effects read a sprite's *shape*, so both use the same coverage predicate
their own blit uses - a ring can never disagree with the body it surrounds. Four
laws come out of reading `OutlineInline.gdshaderinc` as a membership test:

* the kernel fires when `neighbour_empty == inside`, so with `inside` false a
  neighbour counts when it is opaque and with `inside` true when it is empty;
* a second test, `(alpha > 0) == inside`, has to hold too, which is why an inside
  ring eats into the shape instead of drawing over it;
* the half-extent is per row, and the three brushes are strictly ordered
  (`width - abs(i)` < `floor(sqrt((width+0.5)^2 - i*i))` < `width`), so their
  rings must be too: panel P5 counts 506 < 606 < 672;
* `keep_border_only` drops the body and keeps exactly the same ring (672 ring,
  0 body pixels), and width 0 with `keep_border_only` is invisible - 0 pixels
  changed, because the two tests contradict each other at every pixel.

On a hole-free 24x24 block the counts are exact rather than art-dependent: a
square kernel at width 4 inflates it to `side + 2*width` (448 ring cells, rule
names 448) and an inside ring eats a band of exactly `width`, leaving
`(side - 2*width)^2` cells their own colour (320 eaten, 256 left, 0 third
colours, 0 cells written outside the sprite rectangle).

The shadow is alpha-only and erased under the body, so it is a shifted
silhouette: panel P6 predicts the painted count from the silhouette rule for all
four offsets and matches (284, 284, 347, 284; 1199 of 1199 across the panel),
with 0 body pixels moved by the shadow blit.

Cost is where the choice lives. On a 24x24 masked body: plain blit 6125.0 ns,
outline at width 1 18062.5 (26.72 ns/px over the grown 26x26 window), at width 2
37562.5 (47.91 ns/px over 28x28), at width 4 126562.5 (123.60 ns/px over 32x32) -
an outline is quadratic in `width`, and the diamond is the cheapest brush at the
same width (126562.5 vs 168375.0 circle vs 173312.5 square). A drop shadow is the
cheap one: 8750.0 ns, about 1.43x a plain blit, because it samples one neighbour
instead of a kernel. Indexed forms cost the same as their 565 twins (outline_pal
128750.0, shadow_pal 9375.0 - the shadow reading 330 of 576 body cells) and draw pixel
identical pictures - P5 and P6 both report `0 pixels differ` between the storage
forms, which is the equality that keeps a re-skin from changing an effect.

## E - one acceptance law, three prices

`vxpe_replace_color_init` turns the editor's per-channel `abs()` test into a code
band per channel (`n_r x n_g x n_b`), so the rectangle pass scans ranges instead
of comparing three differences per pixel. `vxpe_replace_color_match565` is the
same law for a single pair. Three entry points, three costs, and the choice is
about what you are willing to touch:

| Form | Work | Measured |
|---|---|---|
| `vxpe2d_replace_color_rect` | every pixel in a clipped rectangle | 4.8 ns/px at tolerance 0 *and* at tolerance 24, full screen |
| `vxpe_pal_replace_color` | every palette entry, plane untouched | 104.25 ns/call over 24 entries |
| `vxpe_pal_replace_index_rect` | every byte, palette untouched | 5.274 ns/byte over 76800 bytes |

The single-pair law costs 5.65 ns/call at tolerance 0 and 6.16 at tolerance 24.
The palette form is the one that scales: 104.25 ns buys the whole sprite however
many pixels carry the tone, against 4.8 ns for *each* pixel a rectangle pass
looks at. panel P7 shows the pair of claims
that make it safe rather than merely fast: a palette-only recolour repaints
exactly the pixels whose tone sits in the band (44 repainted, band names 44), and
the byte form moves exactly the accepted cells (44 bytes moved, 0 transparent
indices broken, 0 unexpected values). The transparent index is the port's
stand-in for the shader's fourth `abs(a1 - a2)` term, which an RGB565 plane
cannot carry.

Idempotence is the gate that catches a band computed from the *output*: running
the same recolour twice moved 0 pixels at all four tolerances, and the sheet's
tolerance ladder is exact against the box law (64, 128, 576, 3072 of 3072 pixels
accepted at tolerance 0, 8, 24, 100).

## F - tags, cursor modes, duration scale, onion skin

`VxpAnimClip` gained a named-region list, a `mode` (LEGACY / ONCE / CYCLE /
PINGPONG), a Q8.8 `duration_scale_q8` and an onion descriptor. LEGACY is 0 on
purpose: a zero-initialised clip keeps the `loop`/`ping_pong` behaviour its
callers already rely on, so the benchmark can report `legacy vs dispatched agree
on 129 of 129 deltas`.

The laws, and the evidence for each:

* a tag is an inclusive frame region and lookup is an exact byte compare, so
  `walk` at 0, `Walk` at -1, `idle` at -1 - two spellings are two names;
* a region past the sheet clamps instead of playing off it (`4..40` on a 6-frame
  clip resolves to `[4,5]`), and switching tags lands on the new region's first
  frame (frame 4);
* ONCE stops on the last frame and says so, CYCLE returns home every four steps
  (period 360 ms at 40 ms frames), PINGPONG never reports finished;
* one big delta crosses the same frames as the same time in ticks: a single
  560 ms step equals fourteen 40 ms ones, on all three modes;
* `duration_scale_q8` is a multiplier per frame (40 ms becomes 80 ms at 512), and
  a ghost's alpha is `opacity / i` truncating - 153 over 8 layers matches the
  law on all 8;
* a ghost draws its whole frame, scaled: 852 pixels over 213 covered cells at
  `ANIM_SCALE^2`, with 0 ghosts painting the wrong cell count.

Cost: a cursor step is 19-30 ns (once 19.13 including its reset, cycle 22.99,
ping-pong 23.62, cycle inside a tag 29.94, and 4.14 when the doubled duration
means the tick does not cross a boundary). The per-frame update grew with the
feature it gained: `vxpe2d_anim_update` on a LEGACY clip is 14.74 ns/call, the
same call on a clip that carries tags and a mode is 27.19, and a duration lookup
is 7.74. Onion skinning is the expensive one,
and it is a blit cost, not a cursor cost: one 16x24 frame is 3375.0 ns alone and
29875.0 ns with six ghosts (3 past + 3 future), i.e. about 4416.7 ns per
afterimage - 8.9x the frame, for a sprite that is 16x24, plus 31.2 ns to fill the
two-by-three onion op array itself. The module exists so that number is a choice:
onion skinning is an editor and debug feature,
and `vxpe_onion_blit` fills in a `VxpeBlit565` the caller can batch, cap
(`VXPE_ONION_MAX`) or tint off (`blue_red = 0`).

## What it looks like

`engine/coremre/tests/vxpe_pixelorama_sheet.cpp` draws eight 320x240 panels and
asserts its own invariants; `reports/harness_pixelorama_sheet.py` builds it,
checks that every panel actually put pixels down, writes
`reports/graphics-benchmark/pixelorama_sheet.png` (73,402 B, sha256
`1e3b08247b24407f1d05092febed75dc8d9da565cb3d29b9fa4ec637cd8b1a72`, 7,842 distinct
colours) and records the panel census in `pixelorama_sheet_log.txt`.

![Pixelorama module contact sheet: 21 blend modes, blend vs dither, dither library, gradient map and posterise, outline, drop shadow, tolerance recolour, onion skin](../reports/graphics-benchmark/pixelorama_sheet.png)

Two things only looking gives you, and both changed a decision:

* The dithered arms of P2 are *quieter* than the blended arms at the same
  coverage, and that is the whole argument for `op.dither` on a pixel-art layer:
  the blended arm invented 9,719 colours off the backdrop/source pair while the
  dithered arm invented 0 and owned exactly the cells its matrix named (2062 of
  3300 at coverage 160).
* A width-4 outline on a thin, holey sprite eats the sprite. P5's inside cell is
  the one that makes that visible, which is why the exact inside law is measured
  on a solid block instead: on the figure a `width` band is most of the art.

The sheet also enforces its own layout law - a caption must fit inside its 320-pixel
panel and a label must fit the gap above the window it names, both measured with
`vxpe_font_measure`/`vxpe_font_height` plus two rows of shadow slack. That is not
cosmetic: with the labels placed by eye, two storage-form panels disagreed by 18
and 23 pixels and the only difference was text - those were pre-fix runs, so the
figures live in this paragraph rather than in `pixelorama_sheet_log.txt`, whose
storage-form lines now all read `0 pixels differ`. A layout that breaks now fails
the run instead of quietly printing over a neighbour, which is the part the log can
prove.

## Gates

* `engine/coremre/tests/vxpe_blend2d_regression.cpp`, `vxpe_dither_pattern_*`,
  `vxpe_tonemap2d_*`, `vxpe_outline2d_*`, `vxpe_replace2d_*`, `vxpe_anim2d_*`
  and `vxpe_posterize2d_*` cover the arithmetic per module, plus the C99 include
  gates: fourteen new CTest targets (#5-#16 and #52-#53 of
  `engine/coremre/build-vxpgdx-tests`), 53/53 passing in 4.72 s with the fourteen
  new ones at 0.72 s. The sheet probe
  is deliberately outside CTest because it writes an image.
* The harness fails the run rather than the review: the probe exits non-zero on
  any broken invariant, the panel census has to show pixels in all eight panels,
  and every timing line in the benchmark log has to be non-zero - the module F
  cursor arm shipped `0.0` for all five arms until its calls were batched over
  `PX_CALLS`, which is a clock that failed to resolve, not work that was free.
  The eight panels measured 18,352 to 43,370 non-background pixels each, so a
  panel that stopped drawing cannot pass.
* Fixture checksum for the six surfaces: `F4491E068E52B28E`
  (`pixelorama fixture checksum` line), so a re-run that changes a number in the
  census can be told apart from a re-run that changed the art.
* Device side, `reports/harness_arm_core_gate.py` compiles the seven Pixelorama
  sources plus the four pixel-art ones with the sample toolchain's own
  `-mthumb -march=armv5te -fno-exceptions -fno-rtti` flags: 11/11 built, 0
  warnings, `.data` and `.bss` empty in every object. Five of them measured
  `.rodata` = 0, so their budget in the gate is 0 - a future LUT in outline,
  posterise, replace, tonemap or anim has to be a documented decision, not a
  refactor. `reports/arm-core-gate/arm-core.json` carries the per-source sizes
  (text: blend 2024, outline 2186, posterise 2316, tonemap 1838, dither 574,
  replace 934, anim 938 bytes).
* `python tools/pack_core.py` + `py tools/verify_core.py`: the package is 361
  files, signature and per-file integrity OK in both the repo and the installed
  copy, and it ships 16 `docs/*.md` including this page,
  `docs/PIXEL_JOINT_TECHNIQUE.md` and `docs/QEAF_INTEGRATION.md`. No digest is
  quoted here on purpose - `manifest.json` holds the sha-256 of every file in the
  package and these docs are among them, so a shipped page citing its own
  package's digest would be stale the moment any shipped page is edited;
  `reports/qeaf/integration.json` records the live value on every gate run. The
  packer also learned to refuse a package containing build output - a stray CMake
  tree inside `engine/coremre/tests/` had inflated the previous installed package
  to 1,371 files while still verifying cleanly - and the doc-link rule is what
  forced the 361st entry: `docs/PIXEL_JOINT_TECHNIQUE.md`, which ships, started
  linking `docs/QEAF_INTEGRATION.md`, so that page had to ship too.
* A device binary really links this core: `examples/VampireVeilDemo/scripts/build_arm.bat`
  packs `vampire_veil.vxp` at 488,999 B (485,739 B at the pixel-art release), and
  the mechanism is visible - `VxpRender2D.cpp:644` calls `vxpe_anim_step`, so any
  game that animates at all now carries `VxpAnim2D.cpp`.
* A second host builds the same package: `py reports/harness_qeaf_core.py --build`
  cross-builds PocketGearDemo with `-DCOREMRE_PACKAGE_DIR` at 395,343 B, in 8.9-11.1 s
  over the clean runs recorded on 2026-10-27; the package manifest moved several
  times during this release (docs only) and the `.vxp` digest never
  did, which is the gate re-baselining on input change and reproducing on input
  identity (`docs/QEAF_INTEGRATION.md`).

Re-run everything:

```
python reports/harness_pixelorama_survey.py
python reports/harness_pixelorama_sheet.py --benchmark --frames 16
cd engine/coremre/build-vxpgdx-tests && cmake --build . && ctest
python reports/harness_arm_core_gate.py
python tools/pack_core.py && py tools/verify_core.py
```

Host timings compare code paths on one machine; they are not device FPS claims,
and absolute nanoseconds move run to run with CPU scheduling. Compare rows only
within one run, and trust the exact counts - invented colours, ring sizes,
band populations, the fixture checksum - for cross-run comparison.
