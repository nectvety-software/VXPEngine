# Pocket Gear — VXPEngine console-presentation sample

A 240×320 MRE sample that transfers the **picture path** of
[ESPboy_GameGear](https://github.com/ESPboy-edu/ESPboy_GameGear), the Game Gear
emulator for the ESPboy ESP8266 handheld. Not its CPU: there is no Z80, no VDP
and no SN76489 here. What moves over is the way that console gets a 160×144
frame onto its 128×128 panel — an index plane, two presentation modes, one
blend mask, a sprite-priority byte and a side-key latch — wrapped in a small
platformer whose only job is to have something worth presenting. The panel here
is 160×128 instead: the host is a 240×320 QVGA screen, not a 128×128 handheld,
and at the plane's full width the crop mode stops cutting sideways, so the two
modes differ on one axis and the difference is easier to see.

App ID `7490181` (`project.vxp.json`). Reference snapshot and its digests:
[`reports/reference/ESPboy_GameGear/SOURCE.md`](../../reports/reference/ESPboy_GameGear/SOURCE.md).
Survey artifact: [`reports/espboy-gg-survey/survey.json`](../../reports/espboy-gg-survey/survey.json).
Guide: [`docs/POCKETGEAR_PRESENTATION.md`](../../docs/POCKETGEAR_PRESENTATION.md).

## The one idea the sample is built around

The game never draws to the screen. It draws into

```c
static uint8_t g_frame[FW * FH];   /* 160 x 144, one palette index per pixel */
```

— 23,040 bytes where an RGB565 framebuffer of the same window would be 46,080,
and the only path to the panel is `lcd_present()`, which resamples or crops that
plane the way the reference does — on whichever axis actually drops source lines
here. The HUD is drawn *inside* the index plane, so it goes through the resampler
too; that is deliberate, because a HUD pasted over the top would hide the
difference between the two modes, which is the whole subject.

Everything the shell needs — the bezel, the D-pad, the PSG bars, the mode chip —
is RGB565 around the window, so one frame holds both colour models at once and
the indexed path is exercised against a real background rather than a black one.

## The two modes, in the reference's numbers

| mode | what it does | upstream |
| --- | --- | --- |
| Fullscreen Scaled | 128 rows picked out of 144 through a precomputed LUT, with the single 50/50 tap on that axis; the X LUT is still built and still indexes every pixel, but at 160 columns its values are the identity | `render.c:251-283` |
| Pixel-Perfect Crop | 1:1, no resampling: every column kept, 16 rows cut in total, anchored by `ESPBOY_Y_OFFSET` ∈ {0, 8, 16} | `render.c:20-28`, `:286-305` |

The survey measured what each upstream mode keeps and drops
(`survey.json → modes`): the scaled mode keeps 128/160 columns and 128/144 rows,
dropping 32 named columns and 16 named rows, and only the X axis carries the
blend partner — `horizontal_only_aa: true`. The crop keeps buffer columns
64..191, i.e. 16 visible columns per side and 16 rows in total, split 0/16, 8/8
or 16/0 by the anchor. This sample keeps every column in **both** modes, so the
cheap-AA tap moves to the one axis that still resamples and the crop's cut is
purely vertical; the three anchors stay exactly as load-bearing as upstream's.

**One correction the sample makes, on purpose.** Upstream's LUT is
`48 + (i*160)/128` and `24 + (i*144)/128` because it indexes the VDP's
256×192 `internal_buffer`, whose visible window starts at column 48, row 24. A
160×144 *visible-window* plane has no such offset, so here the same resampler is
`(i*FW)/LCD_W` and `(i*FH)/LCD_H`, and the crop's `&internal_buffer[64]` becomes
`(FW - LCD_W) / 2` columns into the frame — `CROP_X 0` at this panel width, and
the reason the crop is now a pure row cut. Copying upstream's constants verbatim
would sample 48 columns of garbage.

**And the tap follows the resampling, not the axis upstream used.** With an
identity column table a right-neighbour tap at `sx = 159` reads
`g_frame[j*160 + 160]` — the next row's column 0, and at the deepest picked row
(`g_sy[127] = 142`) index 23,040 of a 23,040-byte plane, i.e. one byte past the
end. Here the partner is `nxt = row + FW`, so the blend runs down the axis that
actually drops lines and the deepest row it touches is 143 of 144.

**The chip and the PSG strip inset to the panel, not to the bezel.** At `LCD_W 160`
the bezel spans 32..208, which is exactly where the `LFT` (21..39) and `RGT`
(209..227) labels live on the same row band, so a chip inheriting
`BEZEL_X/BEZEL_W` drew its border through both. `CHIP_X = LCD_X + 2` (42) and
`CHIP_W = LCD_W - 4` (156) — shared by `PSG_X`/`PSG_W` so the two readouts under
the screen sit on one column — fix it. No counter reported this; a zoomed capture
did, and it is kept as
[`reports/pocketgear/shell_sideband_zoom.png`](../../reports/pocketgear/shell_sideband_zoom.png),
with `shell_topband_zoom.png` and `shell_legend_zoom.png` for the other two bands
and `panel_2x_zoom.png` for the resampled console itself.

## `BLEND_50`, and why the mask is not upstream's

Upstream blends two adjacent columns with `(a&b) + (((a^b) & 0xDEF6) >> 1)`.
That is the per-channel floor mean only if the mask drops every channel's least
significant bit — `0xF7DE`. `0xDEF6` is `byteswap(0xF7DE)` minus one more bit,
and it works upstream because the ESPboy panel is driven byte-swapped over SPI.
This framebuffer is native RGB565.

`survey.json → blend` measured 5,115 real colour pairs four ways (run log:
`reports/espboy-gg-survey/survey_run.log`):

| pixels | mask | max error R/G/B | mean R/G/B |
| --- | --- | --- | --- |
| native | `0xF7DE` | 0 / 0 / 0 | 0.0 / 0.0 / 0.0 |
| native | `0xDEF6` | 2 / **36** / 20 | 0.2186 / 3.8583 / 4.7914 |
| swapped | `0xDEF6` | 0 / 4 / 0 | 0.0 / 0.897 / 0.0 |
| swapped | `0xF7DE` | 18 / 36 / 20 | 9.6684 / 3.8583 / 4.7767 |

So the sample uses `0xF7DE` and says why at the macro
(`src/main.c:127-131`). On a native buffer the upstream mask drifts up to 36 of
64 green steps — visible as a colour cast on every blended edge.

## The rest of the transfer list

- **`merge_lut` analogue** (`render.c:70`, `:120-139`). A background byte is a
  5-bit tile index plus `PG_MERGE_SPRITE` (0x20). Palette index 0 *is* the hole,
  exactly as colour 0 is on the VDP, so a sprite blit needs one zero test and no
  mask plane: 12 sprites cost 1,984 bytes of index data and zero bytes of mask.
- **The GG palette** (`render.c:446-462`): 4 bits per channel expanded
  `(n<<4)|n`. The generator asserts the claim rather than trusting it — all 16
  levels survive 4→8→RGB565 truncation on every channel (16/16/16, printed on
  every run), which is why the reference can round-trip its CRAM.
- **LFT+RGT latch** (`ESPboy_GameGear.ino:114-144`): both side keys held latches
  the mode, released 2+ frames debounces it, and **LFT alone does nothing** — the
  dead path is the point, it is how upstream keeps the Game Gear's PAUSE (an NMI)
  from resetting the core while still giving the side keys a use.
- **A PSG panel that is a visualiser, not audio.** Four bars react to the game's
  own event blips (jump, pickup, hurt, door). No waveform, no register writes.

What stays out, and why, is recorded in `survey.json → transfer_to_vxpengine`:
cycle-accurate Z80, VDP scanline timing, sigma-delta audio, the non-blocking
SPI chunk pump and the heap/IRAM architecture are not things a QVGA MRE sample
can prove.

## Asset model: one generator, index planes only

`tools/generate_pocketgear_assets.py` writes `src/assets_gen.h`
(37,889 bytes, 556 lines) and four contact sheets plus a scene preview into
`tmp/`. Current output, printed by the generator itself:

```text
palette 32 entries = 64 B of RGB565; nibble levels kept per channel R/G/B = 16/16/16
tiles 12 x 8x8 = 768 B
strip FAR   32x24 =   768 B (tiles in x, opaque)
strip MID   32x20 =   640 B (tiles in x, opaque)
strip NEAR  32x16 =   512 B (tiles in x, opaque)
sprites 12 = 1984 B index planes, no mask (index 0 is the hole)
HUD digits 12 x 5x7 = 420 B (1-bit: the HUD inks the colour)
total const 5156 B
```

```bat
PYTHONUTF8=1 .venv\Scripts\python.exe tools\generate_pocketgear_assets.py
```

It aborts instead of emitting a header when the palette is not exactly 32
entries, an RGB565 code repeats, a sprite uses index 0, an art row is the wrong
width, or a character is outside `PALETTE`.

One art decision is worth repeating, because it was found by looking and not by a
counter: `tile_sky` is a **flat** colour. It repeats over the ~84 rows the three
parallax strips leave open, so any mark inside it lands on an 8-pixel lattice and
the whole air reads as a dot grid. An earlier version carried four highlight
pixels; rendered, they turned the background into diagonal gridlock. The
gradient and the stars live in `band_far` instead, which is a 32×24 strip drawn
once per scroll and never tiled, so it can hold contrast without repeating it.

## The game

A 64×18-tile side-scroller (512×144 px) inside the 160×144 window: seven ground
runs whose tops vary (12..14) so the camera climbs, three metal ledges at rows
9-10, two spike beds, one water run, two crates, a ladder at column 30 rows
12-14, and a door at column 62 that ends the run. Six slimes and up to twelve
pickups live in fixed static pools; the hero moves in Q8.8 (`RUN_Q8 512`,
`JUMP_Q8 -700`, `GRAV_Q8 48`) and is presented at whole pixels, so a slow walk
does not stutter. Falling out of the world costs a life, and a hit costs
`IFRAMES 60` frames of blinking.

Zero heap for the whole game: the console frame, the level, the tile solidity
table, the pools and the two LUTs are all `static`.

## Input

| key | action |
| --- | --- |
| arrows, 2/4/6/8 | run |
| 5, OK, 8 | ACT (jump) |
| 3 | ESC |
| 1 / 9 | LFT / RGT — only together they toggle the display mode |
| 0 | cycle the crop anchor 0 → 8 → 16 |
| 7 | freeze the console on the static card |
| CLEAR | quit |

The D-pad, ACT, ESC, the mode chip and the PSG panel are drawn on the shell and
tap-mapped. Pen input never reaches the game as coordinates: `pen_code()` maps a
tap to one of the synthetic codes `PEN_LEFT`..`PEN_ANCHOR` (200..207) and the game
sees only a key, so there is one input door and the fixture stays reproducible. A
tap inside the 160×128 window maps to nothing — the console is a display, not a
control. Tapping the mode chip is the single-pointer equivalent of LFT+RGT;
tapping the PSG panel cycles the anchor.

## Build & run

```bat
scripts\build_arm.bat        :: -> build-arm\main\pocket_gear.vxp (395,343 bytes)
scripts\run_vxpemu.bat       :: build, then open in VXPEmu
```

The same project also builds from the **signed core package** instead of the work
tree, which is how a project outside the engine gets its core:

```powershell
powershell -File "D:\MRE\VXPQeaf Emu\tools\build_core_app.ps1" `
  -Project <this dir> -BuildDir <scratch> `
  -Require include/graphics/VxpPalette2D.h,include/action2d/VxpTilemap2D.h
```

That route is measured in `docs/QEAF_INTEGRATION.md`: 391,911 B `.vxp` (3,432 B
smaller than the work-tree build, because the package is a snapshot), reproducible
by sha-256, and its frozen card frame is identical to `reports/pocketgear/card.png`
in 0 of 76,800 pixels when booted on VXPQeaf's native ARM core.

## Package & sign

```bat
scripts\build_arm_signed.bat   :: build, then sign both ways
```

It writes two files into `build-arm-signed\main\`, and they are not
interchangeable (`docs/VXP_PACKAGING_SIGNING.md` has the container layout and the
measurements behind every number here):

| file | key | size | `vxpsign will-run` |
| --- | --- | --- | --- |
| `pocket_gear-signed.vxp` | the RSA-512 key VXPEngine generated for App ID 7490181 / VXPstore | 395,333 B (−10) | retail **REFUSES** — dev phones and VXPEmu only |
| `pocket_gear-retail.vxp` | the engine's cert100 retail key | 395,343 B (unchanged) | **RETAIL WILL OPEN** on every S30+ handset |

Both report `S30+: PASS` from `vxpsign info`, because `info` only reads certid and
non-zero bytes; `will-run` performs the RSA decrypt the firmware performs and is
the verdict that matters. The retail build differs from the unsigned package in
exactly 64 bytes — one tag byte at 394,961 (`0x01` → `0x64`, cert id 1 → 100) and
all 64 signature bytes — which is why the size is identical. The dev build
is *not* byte-neutral: that signer also rewrites the IMSI tag to `*`, costing
10 bytes.

No private key is stored in this project. The engine keeps per-app keys under
`%LOCALAPPDATA%\VXPEngine\signing\apps\` and the retail key stays in the keystore
next to `vxpsign.exe`, reached only as a bare filename with the keystore as the
working directory. Point elsewhere with `VXPE_KEYSTORE` / `VXPE_RETAIL_KEY`.

## Verification

`reports/harness_pocket_gear.py` is the gate, and it is registered in
`run_windows.bat test` (so `run_windows.bat test` builds ARM, boots the `.vxp` in
VXPEmu's headless core, drives the keys and compares hashes).
`reports/harness_pocket_gear_signed.py` — also registered — re-runs the same tour
against the retail-signed file and additionally gates the container and both
verdicts; it SKIPs cleanly on a machine with no keystore.

```bat
PYTHONUTF8=1 .venv\Scripts\python.exe reports\harness_pocket_gear.py
PYTHONUTF8=1 .venv\Scripts\python.exe reports\harness_pocket_gear.py --update   :: after an intentional change
```

It asserts, in this order:

1. the ARM build exits 0 and writes a non-empty `.vxp`;
2. the core loads it with no `loadError`, `state != Error` and `frames > 0` — the
   archived run this page quotes produced `state=Stopped frames=61 fps=5`
   over `seconds=12.021`, kept verbatim in
   `reports/pocketgear/vxptest_report.txt`;
3. `live-a != live-b`, so the game really simulates;
4. `card == card-again`, entered 500 ms of live play apart, so the fixture is
   frozen rather than merely paused;
5. `card`, `crop-y8`, `crop-y16`, `crop-y0` are pairwise distinct **and** none of
   them equals a live frame, so both presentation paths and all three anchors
   reach the framebuffer;
6. every one of those five labels matches
   `examples/PocketGearDemo/tests/frame_hashes.json`.

The card pins mode, anchor, player position/velocity, camera, score, lives,
timer, the PSG blip levels **and the animation phase** (`g_anim`), and the shell
stops decaying its bars while the card is up. Without the last two, the frame
still depended on `g_tick` and no hash survived a second run.

The `live-*` labels are deliberately *not* goldens: the sim advances per tick and
VXPTest's tick count at a fixed wall-clock offset varies between runs
(49..64 frames observed over 12 s), so they only have to differ from each other.

The hash gate was proved to bite by mutating one number at a time, rebuilding and
re-running the whole tour, then restoring and re-running (all four against the
goldens above, measured 2026-10-23; the restore step reported all 5 frames back to
their golden). Re-create with
`PYTHONUTF8=1 .venv\Scripts\python.exe reports\mutate_pocketgear_geometry.py` — a
manual tool: it rewrites `src/main.c`, builds, compares, then restores and rebuilds
the pristine source, so it is deliberately **not** registered in
`run_windows.bat test`.

| mutation | frames that moved |
| --- | --- |
| `CROP_X (FW-LCD_W)/2 → +1` | `crop-y0, crop-y8, crop-y16`; `card` untouched — the crop offset is live and only the crop reads it |
| `LCD_W 160 → 156` | all five: the panel width reaches the shell layout, not just the blit |
| Y pick table `(i*FH)/LCD_H → +1` | `card, card-again`; the three crops untouched |
| scaled AA `BLEND_50(a,b) → a` | `card, card-again`; the three crops untouched |

Each path is therefore covered by a hash that only it can break — including the
tap, which after the resize sits on the row axis instead of the column axis.

Frames and a labelled contact sheet are kept for the eye:
`reports/pocketgear/{live-a,live-b,card,crop-y8,crop-y16,crop-y0}.png` plus
`pocketgear_presentations.png`. The sheet is what found the level bug — the row
loop read `for (row = FH/PG_TILE; row < LVL_H; ++row)`, i.e. `18..18`, so not one
tile of the level was ever drawn, and every semantic assert still passed.

**Limitation, kept honest:** the LFT+RGT latch needs two keys held at once, and
the headless script's `key` verb presses one code for 180 ms, so the gate drives
`ACT_MODE` (the tap equivalent) and the combo is verified by hand in VXPEmu only.

## Engine paths exercised

28 distinct core functions are called from `src/main.c` (44,573 bytes,
1,154 lines), counted by grepping the file for `vxpe_*`/`vxpe2d_*` identifiers:
the indexed palette path (`vxpe_pal_from565`, `vxpe_pal_cache_reset`,
`vxpe_pal_blit`, `vxpe_pal_lock_rect_dither`), the surface primitives the shell is
built from (`vxpe2d_surface_init/fill_round_rect/round_rect/fill_rect/hline/
fill_circle/circle`, `vxpe2d_fill_rect`, `vxpe2d_gradient_vertical`,
`vxpe2d_rgb565`), the pixel font (`vxpe_font_style_default/measure/draw`), the
input map (`vxpe_input_init/bind/press/release/update/held/pressed/axis/consume`)
and the progress cache (`vxpe_cache_init/save`).

The sample uses no `action2d` physics or tilemap module: the console frame *is*
the renderer here, and re-implementing the resample on top of `VxpTilemap2D`
would hide the thing under a fast path.
