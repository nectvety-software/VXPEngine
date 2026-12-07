---
name: vxpengine-agent
description: Develop, inspect, optimize, build and test VXPEngine/VXPGDX MRE games and core. Use for VXA8/VXAT, VXTM v3/TiledMap, Scene2D UI, ScrollPane/List, particle pool, physics/collision, 2.5D/3D raster (VxpScene25D/VxpSoft3D/VxpToon3D), ARM optimization, sample projects, packaging, and VXPEmu runtime verification including pen/touch input and frame-hash goldens.
---

# VXPEngine Agent

Work from `D:\MRE\VXPEngine`.

Read `PROMPT.md` for the full operating contract and `SKILLS.md` for task recipes.

## Default route

For new games, prefer:

`AssetManager → TextureAtlas → TiledMap/TiledMapRenderer → OrthographicCamera → SpriteBatch → Scene2D → ParticlePool`

Use PixelRoot32 physics only when tile flags or particle collision are insufficient.

## Required rules

1. Target QVGA MRE: 240×320 or 320×240.
2. Use VXPEmu for runtime verification.
3. Keep hot paths fixed-capacity and allocation-free where practical.
4. Preserve VXTM v1/v2 compatibility when changing VXTM v3.
5. Run host regression and ARM build for public core changes.
6. Use `examples/MiniFarmDemo` as the primary new-core integration reference; `examples/HarborDash25D` for 2.5D, `examples/SpinCube3D` for 3D and `examples/PocketGearDemo` for an index-plane console frame presented into a smaller panel.
7. Do not reset unrelated working-tree changes.
8. Do not bypass core signature verification.
9. Do not commit/push unless requested.
10. Never call a runtime/UI test PASS if input or screenshot targeted the wrong window.
11. VXPEmu must forward MRE pen codes (`VM_PEN_EVENT_TAP/MOVE/RELEASE`), never Qt mouse action numbers; verify touch by observing a single state change plus a drag delta.
12. Keep a static fixture per sample and guard it with frame hashes in `run_windows.bat test`; prove the hash fails when a primitive changes before trusting it.

## Key references

- `PROMPT.md` — full system prompt
- `SKILLS.md` — implementation recipes
- `docs/VXPGDX.md` — public documentation
- `engine/coremre/tests/` — regression suite
- `docs/RUNTIME_VERIFICATION.md` — VXPTest script mode, pen contract, frame-hash gate
- `engine/coremre/include/platforms/VxpPower.h`, `docs/POWER_SCREEN.md` - shared keep-screen-on wrapper (VxpPower): pref+foreground+idle decide `want_keep`, apply only on change, restore `turn_on_mode` at INACTIVE/QUIT, real-time idle compensation (Skill 48)
- `engine/coremre/include/graphics/VxpHomestead2D.h`, `docs/HOMESTEAD_VISUALS.md`, `examples/HomesteadFX/`, `reports/harness_homestead_fx.py` - life-sim layer: pond wave/float/ripple/rod line, one-watering growth clock with stage/tint/sheen, flame/steam/browning/arc; one CARD fixture with per-family identity frames and a 32u->33u mutation proof (Skill 49)
- `reports/harness_surface2d_lab.py` — ARM build + VXPEmu boot + frame hashes
- `examples/MiniFarmDemo/` — integration sample
- `examples/HarborDash25D/`, `examples/SpinCube3D/` — 2.5D/3D samples
- `engine/coremre/include/graphics/VxpSoft3D.h` — soft 3D raster (Skill 34)
- `engine/coremre/include/graphics/VxpPalette2D.h`, `VxpSubpix2D.h` — pixel-art palette/index/dither + sub-pixel Q8.8 (Skill 39)
- `docs/PIXEL_JOINT_TECHNIQUE.md`, `reports/harness_pixelart_sheet.py` — measured pixel-art guide + contact-sheet gate
- `docs/POCKETGEAR_PRESENTATION.md`, `examples/PocketGearDemo/`, `reports/harness_pocket_gear.py`, `reports/mutate_pocketgear_geometry.py` — index-plane console frame, scaled-LUT vs pixel-perfect crop, byte-order blend mask, and the manual one-number mutation proof that the frame goldens still bite (Skill 41)
- `docs/QEAF_INTEGRATION.md`, `reports/harness_qeaf_core.py`, `tools/verify_qeaf_capture.py` — signed coremre package as the app-side core in a second ARM host (VXPQeaf): digest-not-version package selection, `-DCOREMRE_PACKAGE_DIR` cross-build, framebuffer-vs-golden proof (Skill 42)
- `docs/VXP_PACKAGING_SIGNING.md`, `reports/harness_pocket_gear_signed.py`, `examples/PocketGearDemo/scripts/build_arm_signed.bat` — package + sign a `.vxp`: 86-byte trailer, per-app SHA-1 key vs retail cert100 MD5 key, `will-run` (not `info`) as the only verdict, byte-neutral-signing and frame-hash neutrality proofs (Skill 43)
- `engine/coremre/include/graphics/VxpBlend2D.h`, `VxpDitherPattern.h`, `VxpToneMap2D.h`, `VxpPosterize2D.h`, `VxpOutline2D.h`, `VxpReplace2D.h`, `VxpAnim2D.h` — Pixelorama's editor effects as integer RGB565: 21 layer modes, an open-ended dither library, gradient map/posterise, outline + drop shadow over both sprite forms, tolerance recolour, animation tags + onion skin. Port recipe (Skill 44)
- `docs/PIXELORAMA_TECHNIQUE.md`, `reports/harness_pixelorama_survey.py`, `reports/harness_pixelorama_sheet.py`, `reports/harness_arm_core_gate.py` — pinned upstream evidence (57 facts), the eight-panel law sheet (15.46 s ctest, 53/53), and the ARMv5TE build/rodata gate