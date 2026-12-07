# VXPEngine fixed-point graphics (Q14)

`graphics/VxpFixedQ14.h` is the integer trigonometry and 3x3 matrix module a
renderer needs on ARMv5TE: no FPU, no hardware divide, no heap, no writable
tables. It exists because the engine had no way to *produce* a Q14 sine - the
core asks callers for one (`VxpVfx2D` sin_q14/cos_q14) and every caller answered
by hand, three different ways:

- `examples/SpinCube3D/src/main.c` builds a 256-entry table at startup,
- `examples/Soft3DShowcase/src/mesh.cpp` builds a 1024-entry one,
- the attached VXP Graphics Kit (vendored at `third_party/vxp-graphics-kit`,
  `snippets/vxp_q14.h`) carries a third copy as a header-only `static int16_t`,
  which means 512 bytes of *writable* RAM in every translation unit that
  includes it.

This module is that table once, in `.rodata`, behind a C API, so a sample links
it instead of re-deriving it.

```c
#include "graphics/VxpFixedQ14.h"

vxpe_q14_sin(angle)              /* int32_t, -16384..16384 */
vxpe_q14_cos(angle)              /* = sin(angle + quarter turn) */
vxpe_q14_isqrt(value)            /* uint32_t floor(sqrt(value))  */
vxpe_q14_mat3_mul(a, b, out)     /* out = a * b, out may alias a or b */
vxpe_q14_rot_x/y/z(angle, m)     /* fill all nine entries            */
vxpe_q14_mat3_apply(m, x, y, z, out)   /* out = (m * (x,y,z)) >> 14  */
```

Two scales are already the core's vocabulary and the module adopts both without
conversion:

| quantity | scale | wrap |
| --- | --- | --- |
| angle | 16-bit turn: 65536 = one circle, `VXPE_Q14_QUARTER` = 90 degrees | `uint16_t` arithmetic wraps for free |
| ratio | Q14: `VXPE_Q14_ONE` = 16384 | multiply then `>> 14` |

`VXPE_Q14_DEG(deg)` is a constant expression, so a fixed axial tilt is
`static const uint16_t tilt = VXPE_Q14_DEG(23);` at file scope; a fractional tilt
such as Earth's 23.4 degrees is the raw count (`4260`).

## The table, and why five terms

`tools/generate_q14_table.py` derives 256 entries of `16384 * sin(i * 2*pi/256)`
from a five-term integer Taylor series over `[0, pi/4]`, applies the octant
symmetry, and writes `engine/coremre/src/graphics/Q14SinTable.inc`
(512 bytes). Interpolating between neighbouring entries is what the runtime does,
so both the entries and the interpolated curve are measured against libm in
`reports/q14-fixed-point/summary.json`:

| series | max entry error | max interpolated error | peak plateau | worst angle |
| --- | --- | --- | --- | --- |
| shipped five-term | 0.76 / 16384 | 2.3 / 16384 (0.014%) | 1 entry | 65.46 deg |
| kit three-term | 47.89 / 16384 | 48.74 / 16384 (0.2975%) | 4 entries | 264.38 deg |

The plateau is the part that reads on screen: a clamped three-term series returns
16384 for four consecutive entries around the peak, so an object rotating through
90 degrees stops turning for a visible beat. Five terms remove it. The shipped
table also matches `examples/Soft3DShowcase/src/mesh.cpp` entry for entry at 256
steps, which is the precedent the header cites.

Interpolation floors (`>> 8` on a signed delta) on purpose. Truncating toward
zero steps back one Q14 unit as the delta changes sign, and the curve stops being
monotonic around the peak; flooring on both sides keeps it monotone, which is one
of the properties `vxpe_q14_regression.cpp` checks on every angle.

## isqrt and the matrices

`vxpe_q14_isqrt` is the restoring digit-pair method: no divide, no float, no
64-bit intermediate. It is the same computation `VxpOutline2D`, `VxpScene25D`,
`VxpSoft3D` and `VxpSurface2D` each keep a private copy of; a unit vector is
`(x, y, z) * 16384 / isqrt(x*x + y*y + z*z)`, which is how every sample
normalises a light or a normal.

The rotation constructors write all nine entries, so a matrix needs no
pre-initialisation, and they share one handedness: `rot_y(90 deg)` maps
`(1000, 0, 0)` to `(0, 0, -1000)`, matching `VxpSoft3D` and the samples.

`vxpe_q14_mat3_mul` accumulates each row in 64 bits. Two Q14 factors reach 2^28
per product and three are summed, which fits int32_t for a pure rotation but
overflows as soon as the matrix carries a scale. At the samples' `-Os` flags GCC
lowers those products to `__aeabi_lmul` - an integer libgcc helper, not a float
one, one call per row per matrix. That is per object per frame, never per pixel,
so it is not on the hot path the graphics benchmark measures.

The ARM gate (`reports/harness_arm_core_gate.py`) compiles this module with the
device flags and asserts that no soft-float symbol appears in the object's
undefined list, rather than asserting "no helper at all" - the earlier wording of
the header claimed the latter and was wrong. The detector is checked against a
control: a probe compiled with `a * b + 1.0f` is flagged as `__aeabi_fadd` /
`__aeabi_fmul`, while the integer `__aeabi_lmul` and `__aeabi_idiv` are not
matched. The same gate pins `.rodata` to the 512-byte sine table and `.data` /
`.bss` to zero; the measured `-Os` object is 480 bytes of code and 512 bytes of
rodata (`reports/arm-core-gate/arm-core.json`).

`vxpe_q14_mat3_apply` stays 32-bit on purpose: three terms of `16384 * |v|` must
fit, which bounds coordinates to `|v| <= 40960` for a rotation matrix. World
units beyond that belong in a matrix multiply, which widens.

## A whole per-pixel pass on integer math

`examples/FixedPointLab` is the proof of use: a 120x160 raster (2x upscaled)
where every pixel the depth buffer attributes to the globe is re-shaded with
integer Lambert + Blinn-Phong. The recipe is the kit's
`ai/skills/vxp-pixel-lighting/SKILL.md`, expressed entirely through this module.

At startup, once:

```c
/* Globe radius in pixels, from the same isqrt the engine uses for lengths. */
rim    = vxpe_q14_isqrt(cz*cz - R*R);
rs     = (focal * R + rim / 2) / rim;
inv    = 65536 / rs;                       /* 1/rs in Q16, one divide */
/* |nz| for every squared pixel distance, Q8: 256 at the centre, 0 at the rim. */
tab[d2] = vxpe_q14_isqrt(((rs*rs - d2) << 16) / (rs*rs));
```

Per frame, once:

```c
/* Light from azimuth/elevation, then the Blinn-Phong half vector for V=(0,0,-1). */
l = (cos(el)*sin(az), sin(el), -cos(el)*cos(az));   /* then normalise with isqrt */
h = normalise(l + (0, 0, -16384));                   /* one isqrt + three divides */
```

Per pixel, no division and no 64-bit:

```c
nz = -(tab[d2] << 6);                      /* Q8 -> Q14, always <= 0 (front face) */
nx = (dx * inv) >> 2;                      /* (dx/rs) in Q14                    */
ny = (-dy * inv) >> 2;
vxpe_q14_mat3_apply(transpose(M), nx, ny, nz, object_normal);

ndl = (nx*Lx + ny*Ly + nz*Lz) >> 14;
shade = AMBIENT + ((DIFFUSE * ndl) >> 14); /* 30 + 225*ndl */
rgb   = albedo * (shade + 1) >> 8;

ndh = (nx*Hx + ny*Hy + nz*Hz) >> 14;       /* threshold 14746 = 0.90 */
t8  = (ndh - 14746) * 273 >> 10;           /* [0.90, 1.0] -> 0..255 */
t4  = ((t8*t8 >> 8) * (t8*t8 >> 8)) >> 8;  /* t^4 without a multiply chain */
```

The depth buffer is the mask (`0xFFFF` means sky), so the pass never shades the
background and needs no second coverage test. The normal is rebuilt per pixel
from one table lookup instead of being rasterised per vertex, which is what keeps
the whole thing inside a 50 ms tick.

Measured on the emulator (`reports/fixed_point_lab/`, goldens in
`examples/FixedPointLab/tests/frame_hashes.json`):

| figure | value | artifact |
| --- | --- | --- |
| `.vxp` size | 66,579 bytes | `frame_hashes.json -> vxp_bytes` |
| shaded pixels | 6,625 of a 93x93 disc (26,500 after 2x) | `ntab_build` geometry |
| pixels the pass rewrites | 25,572 | `card.png` vs `card-off-4.png` |
| live FPS | 15-16 | `fixed_point_lab_live.png` headers |
| |nz| table | 2,117 x uint16 = 4,234 bytes | `ntab_build` |
| sine table | 256 x int16 = 512 bytes | `Q14SinTable.inc` |
| orthonormality error, card pose | 11 / 16384 | `card.png` `ORT` readout |
| selfcheck mask | `CHK 0000` | `card.png` / live headers |

## Verification ladder

1. `ctest -R vxpe_q14` - the C++ regression re-derives the five-term table
   independently, measures the shipped table and the rejected three-term variant
   against libm (so a regression to three terms fails the accuracy bound), and
   grades the matrices at cardinal angles, identity, orthonormality,
   length-preservation, aliasing and NULL.
2. The C99 gate (`vxpe_q14_c_api`) compiles the header as C with a file-scope
   `VXPE_Q14_DEG` initialiser and a stack `int32_t[9]`, which is how the default
   C game template uses it.
3. `arm-none-eabi-nm -u` on the sample's `main.c.obj` - the libgcc entries are
   `__aeabi_idiv/idivmod/uidiv/uidivmod` and the two Thumb switch helpers; there
   is no `__aeabi_f*`.
4. `reports/harness_fixed_point_lab.py` - ARM build, boot in VXPEmu, and the
   frame-hash gate: the static card plus four identity substitutions, with
   `card-tap4 == card-off-4` proving one pen tap toggles exactly one stage.
   A mutation (`AMBIENT` 30 -> 34) was run and failed exactly the five frames
   that contain the shading pass; see `examples/FixedPointLab/README.md`.
