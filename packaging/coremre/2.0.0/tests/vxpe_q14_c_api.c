/*
 * C99 gate for VxpFixedQ14.
 *
 * Compiled as C, not C++: a game written against the default C template includes
 * graphics/VxpFixedQ14.h directly, keeps a `static const uint16_t tilt =
 * VXPE_Q14_DEG(23);` at file scope and fills an int32_t[9] on the stack. A header
 * that only parses as C++, or a macro that is not a constant expression, has to
 * fail here rather than in someone's release build.
 *
 * The table is re-derived below by a second, independent transcription of the
 * five-term series (the first is tools/generate_q14_table.py, which writes
 * src/graphics/Q14SinTable.inc; the C++ regression has a third). Three copies
 * agreeing is what makes a typo in any one of them somebody's problem.
 *
 * Return codes are distinct so a failure names itself in the ctest log.
 */
#include "graphics/VxpFixedQ14.h"

#include <stdlib.h>
#include <string.h>

#define ENTRIES 256

static uint16_t c_tilt = VXPE_Q14_DEG(23);
static const uint16_t c_const_tilt = VXPE_Q14_DEG(23);

/* The generator's arithmetic, restated in C. */
static void build_five_term(int16_t* table) {
    int32_t octant[65];
    int k;
    for (k = 0; k <= 64; ++k) {
        int32_t x = (k * 102944) >> 6;
        int32_t x2 = (int32_t)(((int64_t)x * x) >> 16);
        int32_t x3 = (int32_t)(((int64_t)x2 * x) >> 16);
        int32_t x5 = (int32_t)(((int64_t)x2 * x3) >> 16);
        int32_t x7 = (int32_t)(((int64_t)x2 * x5) >> 16);
        int32_t x9 = (int32_t)(((int64_t)x2 * x7) >> 16);
        int32_t s = x - x3 / 6 + x5 / 120 - x7 / 5040 + x9 / 362880;
        octant[k] = s < 0 ? 0 : (s > 65536 ? 65536 : s);
    }
    for (k = 0; k < 64; ++k) {
        int32_t rising = (octant[k] * 16384 + 32768) >> 16;
        int32_t falling = (octant[64 - k] * 16384 + 32768) >> 16;
        table[k] = (int16_t)rising;
        table[64 + k] = (int16_t)falling;
        table[128 + k] = (int16_t)-rising;
        table[192 + k] = (int16_t)-falling;
    }
    table[0] = 0;
    table[64] = 16384;
    table[128] = 0;
    table[192] = -16384;
}

int main(void) {
    int16_t derived[ENTRIES];
    int32_t m[9];
    int32_t n[9];
    int32_t out[3];
    int32_t i;

    /* The exported symbol is a real array a C caller can index and measure. */
    if (sizeof(vxpe_q14_sin_table) != ENTRIES * sizeof(int16_t)) return 1;
    build_five_term(derived);
    if (memcmp(derived, vxpe_q14_sin_table, sizeof(derived)) != 0) return 2;

    /* Cardinal points, and the peak of the table is the Q14 unit. */
    if (vxpe_q14_sin(0) != 0) return 3;
    if (vxpe_q14_sin(VXPE_Q14_QUARTER) != VXPE_Q14_ONE) return 4;
    if (vxpe_q14_sin(32768) != 0) return 5;
    if (vxpe_q14_sin(49152) != -VXPE_Q14_ONE) return 6;
    if (vxpe_q14_cos(0) != VXPE_Q14_ONE) return 7;
    if (vxpe_q14_cos(VXPE_Q14_QUARTER) != 0) return 8;
    if (vxpe_q14_cos(32768) != -VXPE_Q14_ONE) return 9;
    /* Narrowing to int16_t is what VxpVfx2D's sin_q14/cos_q14 parameters want,
     * and it has to be loss-free at every angle. */
    for (i = 0; i < 65536; i += 13) {
        int32_t s = vxpe_q14_sin((uint16_t)i);
        int32_t c = vxpe_q14_cos((uint16_t)i);
        if (s < -VXPE_Q14_ONE || s > VXPE_Q14_ONE) return 10;
        if (c < -VXPE_Q14_ONE || c > VXPE_Q14_ONE) return 11;
        if ((int16_t)s != s || (int16_t)c != c) return 12;
    }

    /* The macros, both as values and as constant expressions at file scope. */
    if (VXPE_Q14_ONE != 16384) return 13;
    if (VXPE_Q14_DEG(90) != 16384) return 14;
    if (VXPE_Q14_DEG(45) != 8192) return 15;
    if (VXPE_Q14_DEG(180) != 32768) return 16;
    if (VXPE_Q14_DEG(270) != 49152) return 17;
    if (VXPE_Q14_DEG(360) != 0) return 18;
    if (VXPE_Q14_DEG(-90) != 49152) return 19;
    if (c_tilt != 4187 || c_const_tilt != 4187) return 20;

    if (vxpe_q14_isqrt(0) != 0) return 21;
    if (vxpe_q14_isqrt(3) != 1) return 22;
    if (vxpe_q14_isqrt(65536) != 256) return 23;
    if (vxpe_q14_isqrt(0xFFFFFFFFu) != 65535) return 24;

    /* A rotation written from C, applied from C, exact at 90 degrees. */
    vxpe_q14_rot_y(VXPE_Q14_DEG(90), m);
    if (m[0] != 0 || m[2] != VXPE_Q14_ONE || m[6] != -VXPE_Q14_ONE || m[8] != 0) {
        return 25;
    }
    vxpe_q14_mat3_apply(m, 1000, 0, 0, out);
    if (out[0] != 0 || out[1] != 0 || out[2] != -1000) return 26;

    /* Identity at zero, and composition of two rotations about one axis. */
    vxpe_q14_rot_z(0, n);
    for (i = 0; i < 9; ++i) {
        int32_t want = (i % 4 == 0) ? VXPE_Q14_ONE : 0;
        if (n[i] != want) return 27;
    }
    vxpe_q14_rot_x(VXPE_Q14_DEG(30), m);
    vxpe_q14_rot_x(VXPE_Q14_DEG(60), n);
    vxpe_q14_mat3_mul(m, n, m); /* out may alias the left input */
    vxpe_q14_mat3_apply(m, 0, 500, 0, out);
    /* rot_x(90) sends +Y to +Z, so a 30+60 composition has to land there too. */
    if (abs((int)out[1]) > 2 || abs((int)out[2] - 500) > 2) return 28;

    /* NULL is inert: a caller that passes an uninitialized pointer must not take
     * the machine down, and a valid pointer must still be written afterwards. */
    vxpe_q14_rot_y(VXPE_Q14_DEG(10), NULL);
    vxpe_q14_mat3_mul(NULL, n, m);
    vxpe_q14_mat3_mul(m, NULL, n);
    vxpe_q14_mat3_mul(m, n, NULL);
    vxpe_q14_mat3_apply(NULL, 1, 2, 3, out);
    out[0] = out[1] = out[2] = 0;
    vxpe_q14_mat3_apply(m, 1, 2, 3, NULL);
    if (out[0] != 0 || out[1] != 0 || out[2] != 0) return 29;
    vxpe_q14_rot_z(VXPE_Q14_DEG(90), m);
    vxpe_q14_mat3_apply(m, 300, 0, 0, out);
    if (out[0] != 0 || out[1] != 300 || out[2] != 0) return 30;

    return 0;
}
