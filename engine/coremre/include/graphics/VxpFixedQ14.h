/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpFixedQ14: the integer trigonometry and 3x3 matrix math a renderer needs on
 * a target with no FPU.
 *
 * Two scales are already the core's vocabulary. Angles are 16-bit turns, where
 * 65536 is one full circle and uint16_t arithmetic wraps for free, so a spinning
 * object needs no modulo. Ratios are Q14, where 16384 is 1.0 - the scale
 * VxpVfx2D.h:89 documents for its sin_q14/cos_q14 parameters and the scale
 * VxpSoft3D's camera and material matrices use internally.
 *
 * What the core did not have was a way to *produce* a Q14 sine. VxpVfx2D asks
 * the caller for one, and every caller answered by hand: SpinCube3D builds a
 * 256-entry table at startup (examples/SpinCube3D/src/main.c:51-93),
 * Soft3DShowcase builds a 1024-entry one (examples/Soft3DShowcase/src/mesh.cpp:9-38),
 * and the attached VXP Graphics Kit - vendored at third_party/vxp-graphics-kit -
 * carried a third copy as a header-only snippet, where `static int16_t
 * g_vxpq_sin[256]` is duplicated per translation unit and costs 512 bytes of
 * *writable* RAM in each. This module is that table once, in rodata, behind a C
 * API, so a sample links it instead of re-deriving it.
 *
 * Accuracy is measured rather than asserted. tools/generate_q14_table.py builds
 * the table and records reports/q14-fixed-point/summary.json: over all 65536
 * angles the interpolated lookup stays within 2.3/16384 (0.014%) of libm, and no
 * entry is further than 0.76/16384 from 16384*sin. The kit's three-term series
 * measures 48.74/16384 and, more visibly, returns 16384 for four consecutive
 * entries around the peak - the clamp absorbing the overshoot of a truncated
 * series, which reads on screen as a rotation that stops turning near 90
 * degrees. Five terms remove the plateau; that is the count
 * examples/Soft3DShowcase/src/mesh.cpp:23-25 already documents as necessary, and
 * the shipped table matches its algorithm entry for entry at 256 steps.
 *
 * Budget: 512 bytes rodata, no writable state, no init call, no heap, no float.
 * vxpe_q14_sin/cos are one table fetch, one multiply and one shift, so they are
 * cheap enough to call per object per frame. vxpe_q14_mat3_mul accumulates in
 * 64-bit intermediates so a scaled matrix cannot overflow the row sum; at the
 * samples' -Os flags GCC lowers those products to __aeabi_lmul, an integer-only
 * libgcc helper. That is one call per row per matrix, i.e. per object, never per
 * pixel, and the ARM gate asks for no __aeabi_f* symbol rather than no helper.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 1.0 in Q14, and the peak of the sine table. */
#define VXPE_Q14_ONE 16384

/* Integer degrees to a 16-bit angle: 90 -> 16384, 360 -> 0 (a full turn wraps).
 * Usable in a constant initializer, so a fixed axial tilt can be written as
 * VXPE_Q14_DEG(23); a fractional tilt such as Earth's 23.4 degrees has to be
 * written as the raw count (4260). */
#define VXPE_Q14_DEG(deg) ((uint16_t)(((int32_t)(deg) * 65536) / 360))

/* cos(a) is sin(a + a quarter turn). */
#define VXPE_Q14_QUARTER ((uint16_t)16384)

/*
 * The sine table itself: 256 Q14 entries covering one turn, index i being angle
 * i * 256. Exposed because a hot loop that already knows its index is better off
 * reading the array than paying for a call, and because a test can compare it
 * against an independently derived series. Read-only; never write to it.
 */
extern const int16_t vxpe_q14_sin_table[256];

/*
 * sin and cos of a 16-bit angle, in Q14, linearly interpolated between the two
 * bracketing table entries. The result always fits in int16_t (-16384..16384) so
 * it can be narrowed for VxpVfx2D's sin_q14/cos_q14 parameters; the wider return
 * type is what the multiply-and-shift idiom `(x * vxpe_q14_sin(a)) >> 14` wants.
 */
int32_t vxpe_q14_sin(uint16_t angle);
int32_t vxpe_q14_cos(uint16_t angle);

/*
 * floor(sqrt(value)), by the restoring digit-pair method: no divide, no float,
 * no 64-bit intermediate. The same computation VxpOutline2D, VxpScene25D,
 * VxpSoft3D and VxpSurface2D each keep a private copy of, published here for
 * call sites that need a length or a normalisation (a unit vector is
 * (x, y, z) * 16384 / isqrt(x*x + y*y + z*z)).
 */
uint32_t vxpe_q14_isqrt(uint32_t value);

/*
 * 3x3 Q14 matrices, row-major, out = a * b. `out` may alias `a` or `b`.
 * Products are accumulated in 64 bits because two Q14 factors reach 2^28 before
 * the shift back down; a NULL out is ignored.
 */
void vxpe_q14_mat3_mul(const int32_t* a, const int32_t* b, int32_t* out);

/*
 * Rotation about X, Y or Z by a 16-bit angle, written into m as a complete
 * matrix (all nine entries, so m needs no pre-initialisation). NULL is ignored.
 * Handedness matches the samples: rot_y(VXPE_Q14_DEG(90)) maps (1000, 0, 0) to
 * (0, 0, -1000).
 */
void vxpe_q14_rot_x(uint16_t angle, int32_t* m);
void vxpe_q14_rot_y(uint16_t angle, int32_t* m);
void vxpe_q14_rot_z(uint16_t angle, int32_t* m);

/*
 * out[0..2] = (m * (x, y, z)) >> 14. Either pointer may be NULL, in which case
 * nothing is written. The products are 32-bit, so the coordinates must stay
 * inside |v| <= 40960 for a rotation matrix (three terms of 16384 * 40960 still
 * fit in int32_t); world units beyond that belong in a matrix multiply, which
 * widens.
 */
void vxpe_q14_mat3_apply(const int32_t* m, int32_t x, int32_t y, int32_t z,
                         int32_t* out);

#ifdef __cplusplus
} /* extern "C" */
#endif
