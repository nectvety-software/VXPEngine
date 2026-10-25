# Console presentation: fitting a fixed frame into a smaller panel

`examples/PocketGearDemo` transfers the picture path of
[ESPboy_GameGear](https://github.com/ESPboy-edu/ESPboy_GameGear) — a Game Gear
emulator for a 128×128 handheld — onto a 240×320 MRE screen, where the panel it
presents into is 160×128: as wide as the plane, 16 rows shorter than it. This
page is the reusable part: how to render a game into an **index plane** and
present it in two modes the player can switch between at runtime, and which
numbers in that path are load-bearing.

The reference's own numbers are quoted from the snapshot in
`reports/reference/ESPboy_GameGear/` (digests and per-file reading list in
`SOURCE.md`); the measurements are in `reports/espboy-gg-survey/survey.json`,
regenerable with `reports/harness_espboy_gg_survey.py`.

## 1. Render into a plane, present once

The frame is a byte array, not a framebuffer:

```c
#define FW 160
#define FH 144
static uint8_t g_frame[FW * FH];        /* one palette index per pixel */
static uint16_t g_pal[32];              /* RGB565, rebuilt only when the palette changes */
```

160×144 costs 23,040 bytes as an index plane and 46,080 as RGB565. On a device
with a few hundred KB for the whole app, halving the largest buffer is the point
of the exercise; the second benefit is that a blit becomes a byte store, so
sprites, tiles and the HUD all share one writer.

The whole frame reaches the screen through one function. Nothing else may write
inside the panel rect, or the two modes stop being comparable.

```c
static void lcd_present(uint16_t* fb)
{
    if (g_mode == MODE_SCALED) {
        for (j = 0; j < LCD_H; ++j) {
            const uint8_t* row = g_frame + (size_t)g_sy[j] * FW;
            const uint8_t* nxt = row + FW;
            uint16_t* dst = fb + (LCD_Y + j) * SW + LCD_X;
            for (i = 0; i < LCD_W; ++i) {
                uint16_t a = g_pal[row[g_sx[i]]];
                uint16_t b = g_pal[nxt[g_sx[i]]];
                dst[i] = (a == b) ? a : BLEND_50(a, b);
            }
        }
    } else {
        const int y0 = ANCHORS[g_anchor];
        for (j = 0; j < LCD_H; ++j) {
            const uint8_t* row = g_frame + (size_t)(y0 + j) * FW;
            uint16_t* dst = fb + (LCD_Y + j) * SW + LCD_X;
            for (i = 0; i < LCD_W; ++i)
                dst[i] = g_pal[row[CROP_X + i]];
        }
    }
}
```

Upstream blends a pixel with its **right neighbour** because its X axis is the one
being subsampled (160 → 128). Widen the panel to the plane's own 160 columns and
X becomes a copy, so the tap goes where the resampling actually happens — the row
axis, above. The rule is not "blend sideways": it is *blend along the axis that
drops source lines*, and keep the pick table on the other axis anyway so the two
modes stay one function apart rather than two.

The axis choice also decides whether the last pixel reads off the plane. With an
identity column table, a right-neighbour tap at `sx = FW - 1` evaluates
`g_frame[j*FW + FW]` — the next row's column 0, and at the deepest picked row
(`j = g_sy[127] = 142`) index `23040` of a 23,040-byte array: one byte past the
end. `nxt = row + FW` never leaves the plane: the largest row it reaches is
`g_sy[LCD_H-1] + 1 = 143` of `FH = 144`.

Draw the HUD **inside** the plane. A HUD composited over the panel afterwards
never meets the resampler, and then the mode switch appears to do nothing to the
part of the picture the player is actually reading.

## 2. Which mode when

| | Fullscreen Scaled | Pixel-Perfect Crop |
| --- | --- | --- |
| geometry | 160×144 → 160×128 through a LUT on the row axis; the column LUT is applied but its values are the identity | 1:1, every column kept, 16 rows cut in total |
| pixels lost | 16 of 144 rows, blended into their neighbour rather than dropped | up to 16 rows, cut off the top or bottom edge by the anchor |
| sharpness | soft: 1-px strokes blend into their neighbour | exact: every source pixel keeps its size |
| content risk | none — the whole frame always fits | anything outside the kept window is **gone** |
| cost per pixel | 2 palette lookups + 1 blend | 1 lookup |
| use it when | the frame must be read whole (HUD, menus, maps) | the art is hand-placed and the bleed matters |

Upstream's version of this table has a second column of losses: its panel is
128 wide, so it also spends 32 of 160 columns in both modes. A wider panel does
not make the crop cheaper, it makes it *only* vertical — which is the property
the anchors depend on.

Crop is the mode pixel artists ask for and the one that bites: it is a window, so
a timer drawn in row 0 of a 144-row frame disappears at `ESPBOY_Y_OFFSET = 16`.
PocketGearDemo keeps three anchors (0 / 8 / 16) precisely so that risk is visible
rather than theoretical — the gate hashes all three and the close-up shows the
same console losing its HUD row by row.

If the frame has a fixed safe area, define it in *frame* coordinates and check
the crop against it, instead of trusting that the crop happens to keep what
matters.

## 3. The offset trap

Upstream's LUT is not `(i*160)/128`. It is:

```c
scale_x_lut[i] = 48 + (i * 160) / 128;   /* render.c:251-283 */
gg_line        = 24 + (i * 144) / 128;
```

because it indexes the VDP's 256×192 `internal_buffer`, whose visible window
starts at column 48, row 24. The crop's `&internal_buffer[64]` is the same
correction: 64 buffer columns, which is 16 columns into the visible window.

So when you port the technique to a plane that already holds only the visible
window, the constants move:

| quantity | on a 256×192 buffer | on a 160×144 visible plane, 160×128 panel |
| --- | --- | --- |
| X LUT | `48 + (i*160)/128` | `(i*FW)/LCD_W` — the identity here, kept as a table so one loop serves both modes |
| Y LUT | `24 + (i*144)/128` | `(i*FH)/LCD_H` |
| crop X | `64` | `(FW-LCD_W)/2`, i.e. `0` at this panel width |

Copy the first column into the second situation and you sample 48 columns of
whatever the border holds. This is the single most likely way to break a port of
this pattern.

## 4. The blend mask is byte-order dependent

`(a&b) + (((a^b) & m) >> 1)` is the per-channel floor mean of two RGB565 pixels
**only** when `m` drops every channel's least significant bit: `0xF7DE`.
Upstream uses `0xDEF6`, which is `byteswap(0xF7DE)` minus one more bit, and gets
away with it because the ESPboy pushes pixels to its SPI panel byte-swapped.

`reports/harness_espboy_gg_survey.py` measured 5,115 real colour pairs four ways
(`survey.json → blend`, run log `survey_run.log`):

| pixels | mask | max error R/G/B | mean R/G/B |
| --- | --- | --- | --- |
| native | `0xF7DE` | 0 / 0 / 0 | 0.0 / 0.0 / 0.0 |
| native | `0xDEF6` | 2 / **36** / 20 | 0.2186 / 3.8583 / 4.7914 |
| swapped | `0xDEF6` | 0 / 4 / 0 | 0.0 / 0.897 / 0.0 |
| swapped | `0xF7DE` | 18 / 36 / 20 | 9.6684 / 3.8583 / 4.7767 |

The rule generalises: an integer half-blend on RGB565 needs `0xF7DE`, and if the
destination is byteswapped the mask must be byteswapped with it. Nobody writes
this down in the reference, and the wrong mask does not crash — it tints.

Skip the blend when both taps agree (`a == b ? a : blend(a,b)`): most of a
pixel-art frame is flat runs, and the test costs nothing next to the lookup.

## 5. Sprite priority without a mask plane

The reference's `merge_lut` folds a flag into the background byte: the low 5 bits
are the tile index, bit 5 (`PG_MERGE_SPRITE`, 0x20) says "a sprite already wrote
here". Colour 0 is a hole, and the first sprite to touch a pixel keeps it.

That buys the two properties an MRE sample wants:

- a sprite blit is one test (`if (src != 0) dst = src;`) — no mask array, so 12
  sprites cost 1,984 bytes of index data and **zero** bytes of mask;
- priority is per pixel and per draw order, decided by the game, not by a layer
  stack.

The equivalent on the RGB565 side is `VxpeSpritePal`'s `transparent` index plus
`vxpe_pal_blit`; the sample uses both paths (the console through its own merge
writer, the boot splash through `vxpe_pal_blit`) so neither is a dead end.

## 6. A mode switch that cannot fire the game's own Pause

The reference maps its side keys to LFT/RGT and uses *both together* to switch
display modes, because either key alone means something to the emulated system
(Start, or an NMI-backed Pause). The pattern, from
`ESPboy_GameGear.ino:114-144`:

1. on a side-key press, latch "both are now down" only if the other is already
   down;
2. act on the transition, not the level — a held pair must toggle once;
3. on release, keep a 2-frame counter so contact bounce cannot produce a second
   edge;
4. leave the single-key path **deliberately dead**: no fallback binding, so a
   mis-timed press does nothing instead of pausing the game.

PocketGearDemo reproduces all four, including the dead path, and additionally
binds `ACT_MODE` to a tap on the drawn mode chip — a single-pointer equivalent
the headless harness can drive.

## 7. Gate it with a frozen card

Two presentation paths and three anchors are four genuinely different outputs of
one frame, which makes them a good frame-hash target — but only if the frame
stops moving. The card in `examples/PocketGearDemo` pins mode, anchor, player
position and velocity, camera, score, lives, timer, the PSG blip levels **and the
animation phase**, and the shell stops decaying its bars while the card is up.
The last two are easy to miss: animation keyed off the tick, or a one-pixel-per
frame decay anywhere on screen, and the hash drifts on every run.

`reports/harness_pocket_gear.py` then asserts more than equality:

- `live-a != live-b` — the game really simulates;
- `card == card-again` across 500 ms of live play — frozen, not paused;
- the four presentations pairwise distinct, and none equal to a live frame —
  both paths and all three anchors reach the framebuffer.

And the goldens were proved to bite by mutating one number each way, rebuilding
and re-running the tour — `reports/mutate_pocketgear_geometry.py`, run manually,
measured 2026-10-23, five labels each time, and the restore step came back clean:

| mutation | what failed |
| --- | --- |
| crop X `(FW-LCD_W)/2 → +1` | `crop-y0`, `crop-y8`, `crop-y16` only |
| Y pick table `+1` row | `card`, `card-again` only |
| scaled tap → copy the picked row, no blend | `card`, `card-again` only |
| `LCD_W 160 → 156` | all five: the panel width reaches the shell layout too |

If you add a presentation path, add the label that only it can break. A golden
set that every path shares proves nothing about the path you just wrote.

## 8. Look at it

The semantic asserts all passed on a build where the level was invisible: the row
loop read `for (row = FH / PG_TILE; row < LVL_H; ++row)`, which on a 144-row
window and 8-px tiles is `18..18` — zero iterations. Only the contact sheet in
`reports/pocketgear/` showed an empty stage. Same for the sky tile: four
highlight pixels in an 8×8 tile that repeats over 84 rows of air turned the
background into a dot grid, and no counter of any kind noticed.

Render, crop to the panel, upscale with `NEAREST`, and look. Then decide what the
tile should hold.

The third bug of the same kind arrived with the wider panel and, like the other
two, every counter stayed green while it was on screen: at `LCD_W 160` the bezel
spans 32..208, so a mode chip sized from `BEZEL_X/BEZEL_W` drew its border through
the `LFT` and `RGT` labels at 21..39 and 209..227. The frame hashes matched,
because the chip is outside the panel rect and no golden label looks there. The
fix is `CHIP_X = LCD_X + 2`, `CHIP_W = LCD_W - 4`, shared with the PSG strip; the
evidence is `reports/pocketgear/shell_sideband_zoom.png`, kept next to
`shell_topband_zoom.png`, `shell_legend_zoom.png` and `panel_2x_zoom.png`.

The general rule: **hash the picture you present, and photograph the shell around
it.** A golden set covers exactly what the presenter writes, which is never the
whole screen.

## Related

- `examples/PocketGearDemo/README.md` — the sample itself, with its build and gate numbers.
- `docs/PIXEL_JOINT_TECHNIQUE.md` — the palette/dither/Q8.8 core modules this sample builds on.
- `docs/RUNTIME_VERIFICATION.md` — VXPTest script syntax, the pen contract, the frame-hash gate.
- `docs/CORE_ACTION2D.md` — the action-game core modules this sample deliberately does *not* use.
