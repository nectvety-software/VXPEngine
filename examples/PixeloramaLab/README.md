# Pixelorama Lab — six Pixelorama modules on one 240×320 screen

A 240×320 MRE sample that drives every module ported from Pixelorama (A–F) on
devices the core still compiles for: ARMv5TE, no FPU, no heap, a 50 ms tick.
All six arms are on screen at once, each at its canonical option, so one
framebuffer shows blend modes, a dither library, a tone map, an outline ring, a
tolerance recolour and an animation tag with onion skin.

App ID `9821907` (`project.vxp.json`, 800 KB RAM). Gate:
[`reports/harness_pixelorama_lab.py`](../../reports/harness_pixelorama_lab.py).
Captures: [`reports/pixelorama_lab/`](../../reports/pixelorama_lab).
Module guide: [`docs/PIXELORAMA_TECHNIQUE.md`](../../docs/PIXELORAMA_TECHNIQUE.md).

## Two modes

`LIVE` (default) runs one arm at the selected option in the top-left panel,
sweeps the whole option space in the top-right panel, and prints that module's
law plus the selfcheck mask in the readout below. The frame carries the tick and
arm F prints the animation cursor, so live frames are semantic only.

`CARD` (OK / left softkey) draws all six arms at their canonical option, prints
no tick, pins the animation cursor to frame 5 — a static fixture. Digits `1`..`6`
replace one module with its identity (a COPY/255 blit, a plain fill, a raw
strip, the body without ring or shadow, plane and palette copied through, one
frozen frame). Those substitutions are what make the fixture a per-primitive
sensitivity proof instead of a screenshot.

The card's layout: six panels of 116×96 at x = 2 / 122 and y = 16 / 114 / 212,
each with a 112×82 interior for the stage.

## Panels

| panel | module | core entry points | canonical | identity (`card-off-N`) | sweep panel |
| --- | --- | --- | --- | --- | --- |
| A | blend modes | `vxpe2d_blend_rect` | SCREEN, coverage 176, dither 1 | COPY, coverage 255 | 21 modes over a real backdrop |
| B | dither library | `vxpe2d_fill_rect_dithered` | authored line8 | plain `vxpe2d_fill_rect` | Bayer 2/4/8/16 + line8 at coverage 153 / 77 |
| C | tone map | `vxpe2d_gradient_map_rect`, `vxpe_posterize_rect` | duo map, no posterise | strip blitted raw | 3 maps × with/without posterise, plus the 24-step ladder |
| D | outline + shadow | `vxpe2d_blit_outline565`, `_pal`, `_shadow565` | width 2, CIRCLE | body only | 6 presets, both storage forms |
| E | tolerance recolour | `vxpe2d_replace_color_rect`, `vxpe_pal_replace_color` | tool tolerance, 565 form | plane and palette copied through | 2 targets × 3 tolerances × 2 forms |
| F | tags + onion | `vxpe_anim_step`, `vxpe_onion_blit` | walk tag, CYCLE | one frozen frame, no ghost | 3 tags × 3 modes, cursor and ghosts |

Panel C's ladder is drawn twice: once straight from the 24 authored colours,
once through the map (and posteriser). A gradient map is a function of luma
alone, so the ladder is both its argument and the proof that the fold keeps the
ordering.

Panel E is the only place the two storage forms sit next to each other: the top
row recolours an RGB565 plane pixel by pixel, the bottom row recolours a
palette's entries with one call and blits the indexed sprite through it. Both
rows start from the same picture; `CHK_STORAGE` (`0x0004` in the selfcheck word)
separately proves the index plane expands to exactly that RGB565 strip, which is
what makes the two rows comparable at all.

## Measured on the emulator

| figure | value | artifact |
| --- | --- | --- |
| `.vxp` size | 121,619 bytes | `tests/frame_hashes.json → vxp_bytes` |
| MRE RAM request | 800 KB | `project.vxp.json` |
| boot | 65 frames over 34.083 s, no load error (63–67 across runs) | `tests/frame_hashes.json → boot` |
| goldens | 11 frames, 7 distinct card frames | `tests/frame_hashes.json` |
| generated assets | 12 frames of 24×24, a 96×32 strip, a 64×48 disc layer | `src/assets_lab.h` (210,225 bytes) |
| pixels changed by each substitution | A 1,472 · B 4,224 · C 4,022 · D 1,194 · E 3,254 · F 1,175 | `reports/pixelorama_lab/card.png` vs `card-off-N.png` |

The changed-area column is measured over the whole 240×320 frame, so it also
contains the panel's own chip and caption; it is not a claim about the primitive
in isolation, only that each substitution reaches a different mass of pixels.

## The fixture and what the gate proves

`CARD` is hashed: `card`, `card-off-1` … `card-off-6`, plus
`card-tapA`, `card-tap-back` and `card-again`, which re-derive three of them
through input. The harness boots the ARM build in VXPEmu and asserts:

- the six live frames are pairwise different, so the key tour really reaches six
  arms and each arm draws its own picture;
- `card == card-again`, so leaving the card and re-entering it restores pixels;
- the card and the six substitutions are seven pairwise distinct frames, and
  every substitution differs from the card, so no module is dead code;
- `card-tapA == card-off-1` and a second tap restores `card` (one pen event = one
  toggle, no doubling);
- every labelled frame matches its golden.

Sensitivity was proven by mutation, not assumed. `BLEND_COVERAGE` 176 → 128
rebuilt the sample and the gate failed 9 of the 11 fixture frames — every frame
that contains arm A, leaving `card-off-1` green because that frame *is* arm A's
identity. The constant was restored and the gate went green again.

The same experiment also measured the gate's resolution: 176 → 172 passes. A
4/255 coverage change crosses neither the 4×4 Bayer ladder (ownership steps of
17/255) nor RGB565 rounding, so it is invisible to a pixel hash — as it is to
the eye. The fixture catches a change to a primitive, not an epsilon to a
parameter that never leaves the quantiser.

```bat
scripts\build_arm.bat
scripts\run_vxpemu.bat

:: from the repository root
.venv\Scripts\python.exe reports\harness_pixelorama_lab.py
.venv\Scripts\python.exe reports\harness_pixelorama_lab.py --update   :: re-golden
.venv\Scripts\python.exe reports\harness_pixelorama_lab.py --shots    :: PNGs + contact sheets
```

The harness runs under `run_windows.bat test`.

## Controls

| input | LIVE | CARD |
| --- | --- | --- |
| OK / left softkey | go to CARD | go to LIVE |
| LEFT / RIGHT | previous / next arm | nothing |
| UP / DOWN | next / previous option | nothing |
| 1..6 | jump to arm 1..6 | toggle that arm's identity |
| 0 | reset the focused arm to its canonical option | clear all identities |
| tap in panel 0 (left) | next arm | toggle that panel's identity |
| tap elsewhere in card | — | back to LIVE |
| tap below the top row in live | flip mode | — |
| CLEAR / BACK | exit app | exit app |

The pen path is the MRE pen contract: `handle_penevt` reacts to
`VM_PEN_EVENT_TAP` with native 240×320 coordinates, and the harness taps
(60, 60) inside panel A, not buffer coordinates.
