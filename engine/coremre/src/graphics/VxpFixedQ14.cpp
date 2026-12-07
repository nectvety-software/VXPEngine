#include "graphics/VxpFixedQ14.h"

#include "Q14SinTable.inc"

const int16_t vxpe_q14_sin_table[256] = VXPE_Q14_SIN_TABLE_VALUES;

int32_t vxpe_q14_sin(uint16_t angle) {
    const int index = angle >> 8;
    const int32_t frac = angle & 255;
    const int32_t s0 = vxpe_q14_sin_table[index];
    const int32_t s1 = vxpe_q14_sin_table[(index + 1) & 255];
    /* A shift and not a divide, because ARMv5TE has no hardware divide and this
     * runs per object per frame. >> floors on a negative delta, and flooring
     * consistently on both sides of the peak is what keeps the interpolated
     * curve monotonic; truncating toward zero would step back one unit as the
     * delta changes sign. */
    return s0 + (((s1 - s0) * frac) >> 8);
}

int32_t vxpe_q14_cos(uint16_t angle) {
    return vxpe_q14_sin((uint16_t)(angle + VXPE_Q14_QUARTER));
}

uint32_t vxpe_q14_isqrt(uint32_t value) {
    uint32_t bit = 1u << 30;
    uint32_t result = 0;
    while (bit > value) {
        bit >>= 2;
    }
    while (bit != 0) {
        if (value >= result + bit) {
            value -= result + bit;
            result = (result >> 1) + bit;
        } else {
            result >>= 1;
        }
        bit >>= 2;
    }
    return result;
}

void vxpe_q14_mat3_mul(const int32_t* a, const int32_t* b, int32_t* out) {
    if (a == nullptr || b == nullptr || out == nullptr) {
        return;
    }
    /* Accumulate in 64 bits: two Q14 factors reach 2^28 per product and three of
     * them are summed, which overflows int32_t as soon as a matrix carries a
     * scale as well as a rotation. At -Os GCC lowers the widened products to
     * __aeabi_lmul - an integer helper, not a float one, one call per row of one
     * matrix. This runs once per object per frame, not per pixel, so the call is
     * not on the hot path reports/q14-fixed-point measures.
     *
     * Results land in a local first so `out` may alias `a` or `b`: a sample that
     * post-multiplies its own matrix in place would otherwise read entries the
     * first row already overwrote. Nine int32_t on the stack is cheaper than a
     * second call site convention. */
    int32_t product[9];
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            const int64_t sum = static_cast<int64_t>(a[i * 3 + 0]) * b[0 * 3 + j] +
                                static_cast<int64_t>(a[i * 3 + 1]) * b[1 * 3 + j] +
                                static_cast<int64_t>(a[i * 3 + 2]) * b[2 * 3 + j];
            product[i * 3 + j] = static_cast<int32_t>(sum >> 14);
        }
    }
    for (int i = 0; i < 9; ++i) {
        out[i] = product[i];
    }
}

void vxpe_q14_rot_x(uint16_t angle, int32_t* m) {
    if (m == nullptr) {
        return;
    }
    const int32_t c = vxpe_q14_cos(angle);
    const int32_t s = vxpe_q14_sin(angle);
    m[0] = VXPE_Q14_ONE; m[1] = 0; m[2] = 0;
    m[3] = 0;            m[4] = c; m[5] = -s;
    m[6] = 0;            m[7] = s; m[8] = c;
}

void vxpe_q14_rot_y(uint16_t angle, int32_t* m) {
    if (m == nullptr) {
        return;
    }
    const int32_t c = vxpe_q14_cos(angle);
    const int32_t s = vxpe_q14_sin(angle);
    m[0] = c;  m[1] = 0;             m[2] = s;
    m[3] = 0;  m[4] = VXPE_Q14_ONE;  m[5] = 0;
    m[6] = -s; m[7] = 0;             m[8] = c;
}

void vxpe_q14_rot_z(uint16_t angle, int32_t* m) {
    if (m == nullptr) {
        return;
    }
    const int32_t c = vxpe_q14_cos(angle);
    const int32_t s = vxpe_q14_sin(angle);
    m[0] = c;  m[1] = -s; m[2] = 0;
    m[3] = s;  m[4] = c;  m[5] = 0;
    m[6] = 0;  m[7] = 0;  m[8] = VXPE_Q14_ONE;
}

void vxpe_q14_mat3_apply(const int32_t* m, int32_t x, int32_t y, int32_t z,
                         int32_t* out) {
    if (m == nullptr || out == nullptr) {
        return;
    }
    out[0] = (m[0] * x + m[1] * y + m[2] * z) >> 14;
    out[1] = (m[3] * x + m[4] * y + m[5] * z) >> 14;
    out[2] = (m[6] * x + m[7] * y + m[8] * z) >> 14;
}
