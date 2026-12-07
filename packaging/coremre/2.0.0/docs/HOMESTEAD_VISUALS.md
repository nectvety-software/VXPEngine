# VXPEngine homestead visuals (VxpHomestead2D)

`graphics/VxpHomestead2D.h` is a C99, allocation-free helper layer for the three
life-sim scenes that game code keeps re-implementing: a pond with a float and a
rod, a crop bed that grows on one clock, and a cooking station with flame,
steam and doneness. It is distilled from the visual requirements of three
MengTo game-development skills (fishing, cooking, farming):

| reference requirement | API in this module |
| --- | --- |
| water samples a wave per column, float rides the same wave | `vxpe2d_water_wave_y`, `vxpe2d_water_band`, `vxpe2d_water_float_y` |
| float casts an expanding ring | `vxpe2d_water_ring` |
| rod line is taut on a bite, sags while waiting | `vxpe2d_water_rod_line` |
| crop growth, countdown and harvest all agree | `vxpe2d_grow_progress`, `vxpe2d_grow_stage` |
| one watering visibly shortens the remaining time | `VxpeGrowClock` (5/4 on the post-watering span only) |
| bed cells are not one flat colour | `vxpe2d_grow_tint` (seed-stable jitter) |
| watering sheen, ripe highlight | `vxpe2d_grow_wet_flash`, `vxpe2d_grow_ripe_pulse` |
| flame layers flicker, steam rises | `vxpe2d_heat_flame`, `vxpe2d_heat_steam` |
| browning and batch progress | `vxpe2d_heat_brown`, `vxpe2d_heat_progress_arc` |

Everything draws straight into an RGB565 framebuffer. The module owns no game
state: the caller passes time, planting elapsed, batch progress and colours.
Both hot loops are integer only (two Q14 sine terms for water, Q14 sine for
sway) and do not allocate.

## Water contract

`vxpe2d_water_wave_y(x, t, wavelength, amplitude)` returns a value in
`[-amplitude, amplitude]`; it is deterministic for equal inputs and clamps a
non-positive amplitude to 0. It sums two Q14 sines, one stepping at
`time_ms * 32` and one at `-time_ms * 21`, so the surface never repeats exactly
on a short timer. `vxpe2d_water_float_y(base, x, ...)` is exactly
`base + wave_y`, which is what makes the float sit on the drawn surface.

`vxpe2d_water_band` writes the shallow/mid/deep thirds of `depth_px` (top third
shallow) and puts a glint every 13 columns with a time offset. Glints blend on
the crest; the three band colours are written directly, so a scene can hash
them without a blend dependency.

`vxpe2d_water_ring` draws an ellipse ring with `dx^2*ry^2 + dy^2*rx^2` in
64-bit, radii capped at 160, and leaves the interior untouched. `sag_px = 0`
on the rod line is the bite pose; positive values add a parabolic sag over 16
segments drawn with the surface line primitive.

## Growth clock

`VxpeGrowClock` is the single source of truth for mesh, countdown and harvest:

```text
cycle      base duration; 0 is treated as 1 ms
watered=1  elapsed = watered_at + (elapsed - watered_at) * 5 / 4
progress   min(255, elapsed * 255 / cycle)
```

The 5/4 applies only after `watered_at`, so progress is continuous at the
watering moment. The canonical example used by the host test and the sample:

```text
cycle 55000 ms, watered at 15000 ms
47000 ms -> elapsed 15000 + 32000*5/4 = 55000 -> progress 255
46999 ms -> 54998                       -> progress 254
dry 47000 ms                             -> progress 217
```

`vxpe2d_grow_stage(p, stages)` maps to `(p * stages) >> 8`, with 255 pinned to
the last stage. `vxpe2d_grow_tint(p, seed)` returns a multiplier
`(196 + p*59/255 + jitter[seed & 7])` with the channels `(level+10, level,
level-14)`; the jitter is `{-6,-3,0,2,5,-1,3,-4}`, so neighbouring cells differ
but every frame for one seed is reproducible. Combine it with
`vxpe2d_tint565()` on the crop sprite. The wet flash is a checkerboard at
`alpha = (1500 - age) * 180 / 1500` and stops at 1500 ms; the ripe pulse is an
inset border that only runs at `progress >= 240`.

## Heat contract

`vxpe2d_heat_flame` draws rows from `base_y` upward; row width tapers linearly
with height, plus a Q14 flicker and per-row sway. The three layers blend at
`intensity/2`, `3*intensity/4` and `intensity`; intensity 0 draws nothing.
`vxpe2d_heat_steam` lifts three discs with a sine sway and fades them linearly
with height. `vxpe2d_heat_brown` is an integer RGB565 lerp (0 = raw,
255 = cooked), and `vxpe2d_heat_progress_arc` draws clockwise from 12 o'clock
with `(progress * 128) / 255` steps.

## Sample: examples/HomesteadFX

240x320, App ID 9821914, C99 `src/main.c` (526 lines). The screen has three
sections:

* pond (y 54..118): water band 224x64, float at x=150, two expanding rings,
  rod line from (10,30), sag 10 px and a 0 px bite every six seconds;
* beds (y 154..222): six 68x34 cells on one 20 s clock watered at 5 s, stages
  1..4, per-seed tint, 1.5 s sheen and a ripe pulse after 20 s;
* fire (y 250..320): pot, flame 26 px high, three steam wisps, browning on
  three food strips and a doneness arc.

LIVE advances every 50 ms tick and prints tick/growth/doneness/FPS only in the
30 px header. CARD freezes time at 1200 ms, growth at 6000 ms and doneness at
150, with no tick or FPS, so whole frames are hashable. Keys 1..3 replace one
family with its flat identity (1 flat pond, 2 flat bed, 3 no fire/steam/arc);
0 clears them. A tap on the pond equals key 1, which is the pen proof.

## Verification

Host gate (no emulator):

```text
cd engine/coremre/build-hosttests
ctest -R vxpe_homestead --output-on-failure
100% tests passed out of 2
vxpe_homestead_runtime and vxpe_homestead_c_api pass in 0.07 s
```

`vxpe_homestead_regression.cpp` pins the wave bound and determinism, the float
identity, the 47000/46999 ms example, stage mapping, tint determinism and
brightening, flash cutoff, pulse threshold, flame bounds/intensity/time change,
steam above its source, brown endpoints and arc growth. `vxpe_homestead_c_api.c`
is the C99 compile and ABI gate.

ARM and emulator gate:

```text
.venv/Scripts/python.exe reports/harness_homestead_fx.py
OK build: examples/HomesteadFX/build-arm/main/homestead_fx.vxp (55279 bytes)
OK boot: state=Stopped frames=109
OK semantics: live animating, 4 distinct card scenes, card deterministic,
              pen = one water toggle
OK frame hashes match goldens (7 frames)
PASS_ALL
```

Goldens live in `examples/HomesteadFX/tests/frame_hashes.json`; captures and
contact sheets live in `reports/homestead_fx/`. The fixture is seven frames:
`card`, `card-off-1..3`, `card-tap1`, `card-tap-back`, `card-again`.
`card == card-again` and `card-tap-back == card` prove the card reads no
frame-dependent value; `card-tap1 == card-off-1` proves one pen tap is one
water toggle. The three off-frames are also required to differ from the card
in the text-free scene strip (y 30..320), so a family cannot pass on a header
label alone.

Mutation proof: changing the first water phase term from `time_ms * 32u` to
`time_ms * 33u` in `VxpHomestead2D.cpp` rebuilt the same 55279-byte binary
and the gate failed:

```text
FAIL card: golden=caa102c8a0669759d928abb0bd0e35d7d3654dcd17ae48ad31ded0598d96f943
           actual=cfd625e734086cda8cc028d134d600ef0bcd9e6fa7af148f9555f4f5c86c14a9
FAIL card-off-2, card-off-3, card-tap-back, card-again
```

`card-off-1` stayed green because its pond is the flat identity and does not
sample the wave; that is the expected boundary of the test. The source was
restored and the gate returned to `PASS_ALL`. The byte count is not the
proof here (it stayed 55279); the failing hashes are. The failure log
is kept in `reports/homestead_fx/mutation_wave.txt`.

## Integration notes

* Add `src/graphics/VxpHomestead2D.cpp` to `COREMRE_SOURCES` (already done);
  the header is C99 with `extern "C"`.
* Call the module after the terrain/soil pass and before UI: it writes opaque
  pixels for bands but blends glints, flashes, rings, flame and steam.
* Keep one `VxpeGrowClock` per planted plot; do not advance mesh, countdown and
  button from separate timers.
* Pass wall-clock milliseconds to water/heat so two machines with the same
  inputs render the same frame; the module never reads a clock.
* A CARD fixture must not receive `vm_get_tick_count()` or FPS text. Put all
  dynamic text in a strip outside the hashed region.

Known limits: `vxpe2d_water_ring` caps radii at 160 and the rod line is fixed
at 16 segments; the flame is a stack of hlines, not a particle system. For
large particles or sparse sparks continue to use `VxpParticlePool`.
