# Homestead FX - pond, crop bed and campfire from one core module

A 240x320 MRE sample for [`VxpHomestead2D.h`](../../engine/coremre/include/graphics/VxpHomestead2D.h),
the core's life-sim visual layer. It draws the three scenes that fishing,
cooking and farming games keep re-implementing, with integer-only helpers and
no heap use:

```text
pond   vxpe2d_water_band() undulates a two-sine surface with shallow/mid/deep
       bands and crest glints; the float rides the same wave, two ripple
       ellipses expand from it, and the rod line sags 10 px until a bite every
       six seconds straightens it.

beds   one VxpeGrowClock drives six cells. One watering at 5 s multiplies only
       the remaining work by 5/4, so mesh, countdown and harvest agree; stage
       shoots, per-seed tint, a 1.5 s wet sheen and a ripe pulse make the state
       readable without text.

fire   layered flame rows with Q14 sway, three rising steam wisps, browning on
       three food strips and a clockwise doneness arc.
```

App ID `9821914` (`project.vxp.json`). Core module and formulas:
[`docs/HOMESTEAD_VISUALS.md`](../../docs/HOMESTEAD_VISUALS.md). Gate:
[`reports/harness_homestead_fx.py`](../../reports/harness_homestead_fx.py).
Captures: [`reports/homestead_fx/`](../../reports/homestead_fx).
Goldens: [`tests/frame_hashes.json`](tests/frame_hashes.json).

## Build and run

```text
scripts\build_arm.bat        output: build-arm\main\homestead_fx.vxp
scripts\run_vxpemu.bat       build, then open the VXP in VXPEmu
```

The ARM build needs the engine's w64devkit, ARM GCC and MRE SDK paths, the same
as the other in-tree samples; the script defaults match this machine and can be
overridden with `VXPE_W64DEVKIT`, `VXPE_ARM_TOOLCHAIN`, `MRE_SDK`,
`VXPE_SDK_TOOLS` and `VXPE_PYTHON`.

## Controls

| input | action |
| --- | --- |
| OK / left softkey | toggle LIVE / CARD |
| 1, 2, 3 | toggle one family off: 1 flat pond, 2 flat bed, 3 no fire/steam/arc |
| 0 | clear all family toggles |
| pen tap on the pond | same as key 1 in CARD |
| pen tap elsewhere | toggle LIVE / CARD |
| CLEAR / BACK | quit |

LIVE advances every 50 ms tick and prints tick, growth, doneness and FPS only
in the 30 px header. CARD freezes time at 1200 ms, growth at 6000 ms and
doneness at 150, with no dynamic text, so whole frames can be hashed.

## Frame-hash gate

```text
python reports/harness_homestead_fx.py            # build + boot + goldens
python reports/harness_homestead_fx.py --update   # rewrite goldens + shots
```

The gate proves the live scene strip (y 30..320) moves, the card is identical
on re-entry, the three family-off frames differ from the card and from each
other in the scene strip, and one pen tap on the pond equals key 1. A mutation
of the water phase (`time_ms * 32u` -> `33u`) was used to prove the goldens
still fail on a primitive change; the log is
`reports/homestead_fx/mutation_wave.txt`.
