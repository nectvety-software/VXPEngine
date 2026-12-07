/* vxp_q14.h — toán số nguyên cho đồ họa MRE/S30+ (ARM9 không FPU). Header-only, C99, không heap.
 * Rút từ EarthYMGRE/src/main.c (đã chạy ASan/UBSan, đã biên dịch ARMv5TE).
 *
 * Quy ước:  Q14 = số nguyên có 14 bit phần thập phân (1.0 = 16384).
 *           Góc 16 bit: 65536 = một vòng 360° (uint16_t tự quay vòng khi cộng/trừ).
 * Dùng:     #include "vxp_q14.h"; vxpq_init();  (gọi 1 lần lúc start)
 */
#ifndef VXP_Q14_H
#define VXP_Q14_H
#include <stdint.h>

#define VXPQ_ONE 16384                      /* 1.0 ở Q14 */
#define VXPQ_DEG(d) ((uint16_t)((d) * 65536L / 360))   /* hằng số: độ -> góc 16 bit */

static int16_t g_vxpq_sin[256];             /* 1/4 độ chính xác ~1.4°, nội suy tuyến tính bên dưới */
static int     g_vxpq_ready = 0;

/* Dựng LUT sin 256 mục bằng Taylor (chỉ số nguyên), đối xứng 4 góc phần tư. */
static inline void vxpq_init(void) {
    int k; int32_t oct[65];
    if (g_vxpq_ready) return;
    for (k = 0; k <= 64; ++k) {
        int32_t x  = (k * 102944) >> 6;                       /* k*(pi/2)/64 ở Q16 */
        int32_t x2 = (int32_t)(((int64_t)x * x) >> 16);
        int32_t x3 = (int32_t)(((int64_t)x2 * x) >> 16);
        int32_t x5 = (int32_t)(((int64_t)x2 * x3) >> 16);
        int32_t s  = x - x3 / 6 + x5 / 120;
        oct[k] = s < 0 ? 0 : (s > 65536 ? 65536 : s);
    }
    for (k = 0; k < 64; ++k) {
        int32_t a = (oct[k] * 16384 + 32768) >> 16, b = (oct[64 - k] * 16384 + 32768) >> 16;
        g_vxpq_sin[k] = (int16_t)a;      g_vxpq_sin[64 + k]  = (int16_t)b;
        g_vxpq_sin[128 + k] = (int16_t)-a; g_vxpq_sin[192 + k] = (int16_t)-b;
    }
    g_vxpq_sin[64] = 16384; g_vxpq_sin[192] = -16384; g_vxpq_sin[0] = 0; g_vxpq_sin[128] = 0;
    g_vxpq_ready = 1;
}

/* sin/cos Q14 của góc 16 bit, nội suy tuyến tính giữa hai mục LUT. */
static inline int32_t vxpq_sin(uint16_t a) {
    int i = a >> 8, f = a & 255;
    int32_t s0 = g_vxpq_sin[i], s1 = g_vxpq_sin[(i + 1) & 255];
    return s0 + (((s1 - s0) * f) >> 8);
}
static inline int32_t vxpq_cos(uint16_t a) { return vxpq_sin((uint16_t)(a + 16384)); }

/* Căn bậc hai nguyên (floor). Không chia, không float. */
static inline uint32_t vxpq_isqrt(uint32_t v) {
    uint32_t r = 0, bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= r + bit) { v -= r + bit; r = (r >> 1) + bit; } else r >>= 1;
        bit >>= 2;
    }
    return r;
}

/* Ma trận 3x3 Q14, hàng-trước:  o = a * b. */
static inline void vxpq_mat3_mul(const int32_t* a, const int32_t* b, int32_t* o) {
    int i, j;
    for (i = 0; i < 3; ++i) for (j = 0; j < 3; ++j)
        o[i*3+j] = (int32_t)(((int64_t)a[i*3]*b[j] + (int64_t)a[i*3+1]*b[3+j] + (int64_t)a[i*3+2]*b[6+j]) >> 14);
}
static inline void vxpq_rot_y(uint16_t a, int32_t* m) { int32_t c = vxpq_cos(a), s = vxpq_sin(a);
    int32_t t[9] = { c,0,s,  0,16384,0,  -s,0,c }; for (int i=0;i<9;i++) m[i]=t[i]; }
static inline void vxpq_rot_z(uint16_t a, int32_t* m) { int32_t c = vxpq_cos(a), s = vxpq_sin(a);
    int32_t t[9] = { c,-s,0,  s,c,0,  0,0,16384 }; for (int i=0;i<9;i++) m[i]=t[i]; }
static inline void vxpq_rot_x(uint16_t a, int32_t* m) { int32_t c = vxpq_cos(a), s = vxpq_sin(a);
    int32_t t[9] = { 16384,0,0,  0,c,-s,  0,s,c }; for (int i=0;i<9;i++) m[i]=t[i]; }

/* Biến đổi điểm nguyên: out = (m * p) >> 14. */
static inline void vxpq_mat3_apply(const int32_t* m, int32_t x, int32_t y, int32_t z, int32_t* o) {
    o[0] = (m[0]*x + m[1]*y + m[2]*z) >> 14;
    o[1] = (m[3]*x + m[4]*y + m[5]*z) >> 14;
    o[2] = (m[6]*x + m[7]*y + m[8]*z) >> 14;
}
#endif
