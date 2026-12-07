# Pixel art in the RGB565 core

Three modules turn the engine's direct-colour blitter into something that
respects how pixel art is actually made: `VxpPalette2D` (indexed sprites,
palette lock, hue-drifting ramps), the `dither` flag on the RGB565 blit, overlay
and gradient paths, and `VxpSubpix2D` (whole-pixel presentation of Q8.8 motion).

They exist because RGB565 direct blitting has no opinion about colour. One
additive light pass over a finished sprite invents colours the artist never
picked, and a floor-only draw site makes a slow walk stutter. Both are fixable
in a few hundred bytes of integer code, and both are measurable against the work
the technique is meant to reproduce.

```c
#include "graphics/VxpRender2D.h"   /* vxpe2d_blit, vxpe2d_overlay_rect_dithered */
#include "graphics/VxpPalette2D.h"  /* VxpeSpritePal, vxpe_pal_lock_rect_dither */
#include "graphics/VxpSubpix2D.h"   /* vxpe_spx_screen_q8, VxpeSpxWalker */
```

## What the gallery asks for

`reports/harness_pixeljoint_survey.py` walks the front page of
`https://pixeljoint.com/`, downloads the ten newest full-size pieces, and
measures their PNG bytes. The run behind this document is
`reports/pixeljoint-survey/survey.json`, dated 2026-10-22:

| Measurement | Value |
|---|---|
| palette size, median over ten pieces | 20 colours |
| smallest / largest palette in the sample | 10 / 25 colours |
| pieces at or under 32 colours | 10 of 10 |
| share of pixels held by the ten most frequent colours | 92.79% mean |
| chromatic saturation, darkest vs lightest end | 0.482 vs 0.647 |
| hue travelled inside one colour cluster | 42.15° mean, 88.36° widest |

Three consequences, each of which became a module:

* **32 entries is not a compromise, it is the ceiling the work respects**
  (`VXPE_PALETTE_MAX 32`), and it is also exactly a 5-bit index plane. One byte
  per pixel is therefore enough to carry the whole sprite.
* **Ten colours carry 93% of the picture**, so a runtime that can repaint those
  ten colours can re-skin, tint and flash an entire character without touching
  its pixels.
* **A ramp is not a value ramp.** Hue moves about 42° from shadow to light and
  saturation rises, so a generated palette has to drift in hue and lift in
  saturation, or it reads as grey shading next to the reference work.

The artwork itself is never committed; only the measurements and each piece's
page URL and file digest go into the JSON.

## One screen phase

Every dithered path in the core thresholds against the same cluster-ordered
matrices, `vxpe_bayer4[16]` and `vxpe_bayer8[64]`, normalised to 0..15 and
0..63. They are defined once in `VxpRender2D.cpp`, and `VxpPalette2D.h`
re-exports the same pair so an indexed layer keeps one screen phase with the
RGB565 layers around it. The rule is `alpha > vxpe_bayer4[(dy & 3) * 4 + (dx & 3)] * 17`,
with `alpha >= 255` owning every cell so an opaque blit costs no comparison.

Two different matrices on the same frame read as noise, which is why the
gradient, the overlay fade, both blitters and the palette dither share one
definition rather than each carrying a private table.

## Indexed sprites

`VxpeSpritePal` is one palette index per pixel plus the same optional 1-bit
MSB-first mask `VxpeSprite565` uses, and `vxpe_pal_blit` draws it through a
`VxpePalette2D`. The measured footprint of a two-frame 32x24 character is
1536 B as an RGB565 plane against 768 B indexed plus a 96 B shared mask and
three 2-byte palette entries — half the pixel RAM, and the mask is paid once per
frame pair rather than once per colour.

`VxpeBlitPal` deliberately has no destination size: the indexed path is 1:1.
Scaling a pixel-art sprite is a resample, and the core would rather the artist
draw the size they need than pay for a filter that softens it. The measured cost
of the generic rescale path is 0.0713 ms for a 16x24 sprite stretched to 48x72,
against 0.0036 ms for the indexed 1:1 blit of the same art — twenty times the
work for a softer silhouette.

Re-skinning is one palette write. `vxpe_pal_shift565` rotates a colour through
integer HSL space (`hue_q10` adds, 1024 is a full turn; `sat_q8` and `val_q8`
scale, 256 is unchanged), and `vxpe_pal_remap` builds a second palette from the
first. The contact sheet's P4 panel draws one 236-cell index plane three times
and reports `frost repainted 3776` of 3776 drawn pixels with 21 of 21 palette
entries changed — the sprite is the same bytes under every skin.

## Keeping the palette

`vxpe_pal_lock_rect` snaps a clipped framebuffer rectangle onto a palette with
the same luma-weighted metric the editor's quantiser uses (`2*dR^2 + 4*dG^2 +
dB^2`). `vxpe_pal_lock_rect_dither` instead alternates a pixel that falls
between two entries across those two entries on the 4x4 phase, which buys a
gradient back after posterising without leaving the palette.

Both go through a `VxpePalCache`, a direct-mapped 256-slot nearest /
second-nearest table. The cache is the difference between a post-pass and a
frame-killer: over a 240x320 off-palette field, one pass costs 26.294 ms with no
cache (342.4 ns/px), 0.526 ms with the cache reset each pass (6.8 ns/px), and
3.011 ms for the dithered lock under the same discipline (39.2 ns/px). On art
that is already locked, a warm cache costs 0.546 ms plain and 0.531 ms dithered,
so the dither itself is close to free once the art is on palette.

The rule for a game: build the palette at load, lock the layers once, and keep
one `VxpePalCache` alive per palette rather than per frame.

## Dithered RGB565

`VxpeBlit565.dither`, `vxpe2d_overlay_rect_dithered` and
`vxpe2d_gradient_vertical_dithered` replace fractional coverage with the Bayer
threshold, so a pixel is either the source colour or untouched — never a mix.
The benchmark counts the pixels that are neither the background nor a source
palette entry and calls them invented:

| Path, 16x24 masked sprite | invented colours |
|---|---|
| opaque copy | 0 |
| alpha-136 blend | 190 |
| alpha-136 Bayer dither | 0 |

Time is not the cost of the trade. Over a steady 384-pixel blit, the alpha-136
blend measured 0.0081 ms against 0.0044 ms for the dithered version (blend
1.83x the dithered cost); an ADD flash at alpha 128 measured 0.0058 ms blended
against 0.0062 ms dithered, i.e. no difference at this size — the two orders
flip between runs, so at 384 pixels the reason to dither is the invented-colour
count, not the clock. The dithered path wins on work it does not perform:
unowned cells are not written at all. At full screen that shows up as time too —
a 240x320 dusk fade at alpha 136 cost 0.900 ms and repainted all 76,800 pixels
for the blend, against 0.282 ms and zero invented colours for the dither (3.19x).

A gradient is the opposite case. Dithering a full-screen 240x320 sky band cost
0.120 ms plain against 0.192 ms dithered (+60.2%), because there every pixel is
owned either way and the dither only adds a threshold. It is still the version
to ship when banding shows: the sheet's P3 panel counts 46 colour changes down a
column for the plain band against 82 for the dithered one.

## Sub-pixel motion

The physics already runs in Q8.8 and rounds deliberately for collision.
Presentation had the wrong rounding: every action2d draw site did `x_q8 >> 8`,
which floors. The sheet measures that over 96 ticks at 85/256 px per tick —
floored presentation moved 31 times with a worst lag of 255/256 px and was never
ahead; rounded presentation moved 32 times with a worst error of 117/256 px,
split 64 ticks ahead and 32 behind. Same distance, one extra step, and the error
is centred instead of one-sided.

`vxpe_spx_round_q8`, `vxpe_spx_floor_q8` and `vxpe_spx_screen_q8` are
header-inline because every sample tree compiles its own list of core sources.
`vxpe_spx_screen_q8` is the one a camera needs: it subtracts the view origin
before rounding, once. Rounding the two operands separately lets world and
camera each carry their own half-pixel bias, and there is no reason for the two
to cancel. `vxpe_cam_to_screen_x_q8`/`_y_q8` add the shake to the origin first
for the same reason — a shaking camera must not quantise its own jitter.

`VxpeSpxWalker` is for the cases with no physics body: a scroll, a parallax
band, a slow conveyor. It keeps an exact `pos_q8`, hands out whole pixels per
`vxpe_spx_walk_tick`, and `vxpe_spx_walk_settle` drops the fraction on contact
so a character standing on a ledge does not hold 0.6 px of air that the next
frame's rounding can pull down into a bob. A tick costs 4.6 ns; the camera
mapping costs 5.8 ns per sprite call against 3.9 ns for the integer floor it
replaces.

## What it looks like

`engine/coremre/tests/vxpe_pixelart_sheet.cpp` draws six paired panels and
asserts its own invariants; `reports/harness_pixelart_sheet.py` builds it, checks
that every panel actually put pixels down, writes
`reports/graphics-benchmark/pixelart_sheet.png` (sha256
`a9e3ced0fc49c1aa132a5d3c07af5cb52d0fa8fc3180c340f68752f4380031a6`) and records
the panel census in `pixelart_sheet_log.txt`.

![Pixel-art contact sheet: alpha pair, dusk fade, gradient band, re-skin, palette lock, subpixel cadence](../reports/graphics-benchmark/pixelart_sheet.png)

Two findings only looking gives you:

* A full-screen dithered fade at mid alpha is **loud** and reads brighter than
  the same-alpha uniform blend — simultaneous contrast from the untouched cells.
  Use the dithered overlay for region tints and for fades that walk the coverage
  ladder over time; use the blend for a single flat wash over the whole screen.
* The plain palette lock flattens a lit region into bands, while the dithered
  lock keeps a stippled gradient across the same rectangle. If the source had
  light on it, lock with the dither.

## Gates

* `engine/coremre/tests/vxpe_palette2d_regression.cpp`,
  `vxpe_dither2d_regression.cpp` and `vxpe_subpix2d_regression.cpp` cover the
  arithmetic, plus the C99 include gates; the tree that ships this page has 53
  ctest targets and all 53 pass (39 of them pre-date the Pixelorama modules).
* The sheet probe exits non-zero when a panel stops drawing. Red gate K proved
  it: forcing `clip_x/clip_y` back to 0 in the probe's blit helper made the
  dithered half of P1 empty, and the probe reported
  `P1 bayer sprite: 0 of 38400 pixels changed` and failed six checks instead of
  passing a vacuous `invented == 0`.
* `tools/pack_core.py` now refuses to pack a core whose public `Vxp*.h` headers
  have a `.cpp` that is missing from `COREMRE_SOURCES`, which is how
  `VxpSubpix2D.cpp` was shipping as an unlinked API.
* ARM: `examples/VampireVeilDemo/scripts/build_arm.bat` compiles
  `VxpPalette2D.cpp` and `VxpSubpix2D.cpp` for ARMv5TE and packs
  `vampire_veil.vxp` (485,739 bytes, 2026-10-22).
* `python tools/pack_core.py` then `python tools/verify_core.py` ship the two new
  headers and both `.cpp` files in `packaging/coremre/2.0.0` (327 files at that
  release, signature
  OK). `pack_core.py` also refuses to pack when a shipped `docs/*.md` links to a
  file the package does not carry — it caught a missing
  `RUNTIME_VERIFICATION.md` on its first run, so it is a working gate, not decor.
  (The v4.17 re-stage that added the Pixelorama modules took the package to 361
  files; see [QEAF_INTEGRATION.md](QEAF_INTEGRATION.md). That page also explains
  why no shipped doc quotes this package's manifest digest any more:
  `manifest.json` holds the sha-256 of every file in the package, the docs are
  among them, so the number a shipped page cites is invalidated by the next edit
  to any shipped page. `reports/qeaf/integration.json` carries the live value.)
* The `*.ppm`/`*.pgm`/`*.pbm binary` rules in `.gitattributes` exist because these
  panels contain no `0x00` byte, so git's auto-detection files them as text and
  `core.autocrlf` injects a CR before every `0x0A` *pixel* byte: in a scratch repo
  with autocrlf=true a 213-byte PPM came back from commit+checkout at 387 bytes,
  while the same file under the binary rule round-tripped byte-exact.

Re-run everything:

```
python reports/harness_pixeljoint_survey.py --count 10
python reports/harness_pixelart_sheet.py --benchmark --frames 16
cd engine/coremre/build-vxpgdx-tests && cmake --build . && ctest
```

Host timings compare code paths on one machine; they are not device FPS claims.
Every millisecond and nanosecond figure above comes from the 16-frame run written
to `reports/graphics-benchmark/pixelart_run_log.txt` on 2026-10-22, and absolute
timings move run to run with CPU scheduling — in that pair of runs the 384-pixel
ADD flash swapped which path was faster. Compare rows only within one run, and
trust the exact counts (invented colours, footprints, the fixture checksum) for
cross-run comparison.
