# Fixed Point Lab — a whole lighting pass out of integer Q14

A 240×320 MRE sample whose only job is to prove the core's fixed-point module
([`VxpFixedQ14.h`](../../engine/coremre/include/graphics/VxpFixedQ14.h)) can
carry a real graphics workload on ARMv5TE — a CPU with no FPU, no hardware
divide and no heap. Everything that would be a `float` or a `sqrt()` on a
desktop is a Q14 multiply, a 16-bit angle and one integer square root here.

App ID `9821913` (`project.vxp.json`). Gate:
[`reports/harness_fixed_point_lab.py`](../../reports/harness_fixed_point_lab.py).
Captures: [`reports/fixed_point_lab/`](../../reports/fixed_point_lab).
Guide: [`docs/FIXED_POINT_GRAPHICS.md`](../../docs/FIXED_POINT_GRAPHICS.md).

## The one idea the sample is built around

The globe is drawn twice, and the second pass is what the module is for:

```text
geometry   362 vertices, plus/minus 16 latitude rings x 24 meridians, built once
           with vxpe_q14_sin/cos; every frame the model matrix is composed with
           vxpe_q14_rot_y/x/z + vxpe_q14_mat3_mul and all 362 vertices go through
           vxpe_q14_mat3_apply.  VxpSoft3D rasterises the mesh unlit into a
           120x160 RGB565 + depth pair, then a 2x blit puts it on the panel.

shading    for every pixel inside the globe's 46-pixel disc the depth buffer is
           the mask, the surface normal is rebuilt from a 1D table of |nz| that
           vxpe_q14_isqrt filled at startup, that normal is rotated into object
           space through the model matrix's transpose, and the result becomes a
           latitude-band albedo lit by integer Lambert plus a Blinn-Phong
           highlight.  Nothing in the pixel loop divides, and nothing allocates.
```

At 120×160 the pass touches at most a 93×93 box — 6,625 pixels, 26,500 after the
2× upscale. The same pass on the native 240×320 buffer would be 76,800 pixels
and does not fit a 50 ms tick; that budget decision is the same one
[`Soft3DShowcase`](../Soft3DShowcase) makes.

## Where each Q14 entry point is load-bearing

| call | used for | absent when |
| --- | --- | --- |
| `vxpe_q14_sin/cos` | mesh build, camera-relative light direction, half vector, the strip's unit circle and sine graph | stage 1 (identity rotation) removes the trig from the model matrix |
| `vxpe_q14_rot_y/x/z`, `vxpe_q14_mat3_mul` | model matrix: yaw about Y, pitch about X, a fixed -12° roll about Z | stage 1 |
| `vxpe_q14_mat3_apply` | 362 vertex transforms, the strip's three basis spokes, and every shaded pixel's object-space normal | stage 4 (no per-pixel pass) |
| `vxpe_q14_isqrt` | globe radius, the 2,117-entry |nz| table, half-vector normalisation, the strip's `ISQ` readout | stage 4 |
| Lambert + Blinn-Phong | per-pixel shade, specular streak, atmosphere rim | stages 2 and 3 |

The strip under the globe is the second proof, and it is read rather than
hashed: a unit circle from 256 `vxpe_q14_sin/cos` samples, the same sine as a
graph, the model matrix applied to the three unit axes (three equal-length,
mutually perpendicular spokes mean the matrix is orthonormal), and the numbers
the on-device selfcheck compares against closed-form answers:

```text
SIN30 8191   COS60 8192   ISQ 1000        (card frame readout)
ORT 11       CHK 0000 OK  XYZ=R/G/B       (max orthonormality error, 11/16384)
```

`CHK 0000` is the seven-bit selfcheck mask (sine, cosine, cardinal table entries,
isqrt, matrix composition, table monotonicity, text width). It runs at startup,
before the first frame; a corrupted table fails the picture's readout instead of
silently changing it.

## Measured on the emulator

| figure | value | artifact |
| --- | --- | --- |
| `.vxp` size | 66,579 bytes | `tests/frame_hashes.json → vxp_bytes` |
| MRE RAM request | 800 KB | `project.vxp.json` |
| app FPS, live mode | 15–16 | [`fixed_point_lab_live.png`](../../reports/fixed_point_lab/fixed_point_lab_live.png) headers (`fps 15/16`) |
| boot | 97 frames over 34.0 s, no load error | [`vxptest_report.txt`](../../reports/fixed_point_lab/vxptest_report.txt) |
| shaded low-res pixels | 6,625 (93×93 disc, `g_rs = 46`) | geometry of `ntab_build` + `shade_globe` |
| pixels the pass rewrites | 25,572 | `card.png` vs `card-off-4.png` (byte diff) |
| |nz| table | 2,117 × uint16 = 4,234 bytes | `ntab_build` |
| sine LUT | 256 × int16 = 512 bytes | `VxpFixedQ14.cpp` |

The globals that need remembering: `g_low[120*160]` + `g_depth[120*160]` (76,800
bytes), the mesh (362 vertices, 720 faces, 2,160 indices), and the 8,192-byte
`NTAB_MAX` buffer the 4,234-byte table lives in.

## Modes, keys and pen

`LIVE` (default) auto-spins the globe and orbits the light; the header prints
yaw, pitch, tick and FPS. `CARD` (OK or left softkey) pins the canonical pose
(yaw 40°, pitch 18°, roll -12°) and light (azimuth -45°, elevation 16°) and
prints no tick and no FPS — that is the frame the gate hashes.

| input | LIVE | CARD |
| --- | --- | --- |
| OK / left softkey | go to CARD | go to LIVE |
| LEFT / RIGHT (or 4 / 6) | yaw −6° / +6° | nothing |
| UP / DOWN (or 2 / 8) | pitch ±6°, clamped to ±60° | nothing |
| `*` | auto-spin on/off | nothing |
| `0` | light orbit on/off | clear all stages |
| 1 / 2 / 3 / 4 | nothing | toggle stage 1 / 2 / 3 / 4 |
| tap on the globe | auto-spin on/off | stage 4 off (per-pixel pass) |
| tap anywhere else | flip mode | flip mode |
| CLEAR / BACK | exit app | exit app |

## The fixture and what the gate proves

`CARD` is a static fixture: the five frames `card`, `card-off-1` … `card-off-4`
are goldens in [`tests/frame_hashes.json`](tests/frame_hashes.json), and
`card-tap4` / `card-tap-back` / `card-again` re-derive three of them through
input. The harness boots the ARM build in VXPEmu and asserts:

- the text-free scene strip (y 30..236) of two LIVE frames differs, so the globe
  and the light animate rather than only the printed tick;
- `card == card-again`, so leaving and re-entering the card restores pixels;
- the card and the four identity substitutions are five pairwise distinct
  frames, and each substitution differs from the card by a measured area:
  17,916 scene pixels for identity rotation, 24,680 for flat light, 396 for the
  specular streak, 25,572 for the pass switched off;
- `card-tap4 == card-off-4` and a second tap restores `card` (one pen event =
  one stage, no doubling);
- every labelled frame matches its golden.

Sensitivity was proven by mutation, not assumed: changing `AMBIENT` from 30 to
34 rebuilt the sample and the gate failed exactly `card`, `card-off-1`,
`card-off-3`, `card-tap-back` and `card-again` — the frames that contain the
shading pass — while `card-off-2` (flat light) and `card-off-4` (pass off) were
unaffected, as they must be. The constant was then restored and the gate went
green again.

```bat
scripts\build_arm.bat
scripts\run_vxpemu.bat

:: from the repository root
.venv\Scripts\python.exe reports\harness_fixed_point_lab.py
.venv\Scripts\python.exe reports\harness_fixed_point_lab.py --update   :: re-golden
.venv\Scripts\python.exe reports\harness_fixed_point_lab.py --shots    :: PNGs + contact sheets
```

The harness runs under `run_windows.bat test`.
