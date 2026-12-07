/* Kiểm chứng vxp_q14.h so với libm. Dùng: gcc -std=c99 -O2 -I../snippets test_q14.c -lm && ./a.out */
#include "vxp_q14.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
int main(void) {
    double maxe = 0; int bad = 0;
    vxpq_init();
    for (uint32_t a = 0; a < 65536; a += 7) {
        double want = sin(a * 2.0 * 3.14159265358979323846 / 65536.0) * 16384.0;
        double e = fabs(vxpq_sin((uint16_t)a) - want); if (e > maxe) maxe = e;
    }
    printf("sin Q14 sai so max = %.1f / 16384 (= %.3f%%)\n", maxe, maxe / 163.84);
    if (maxe > 60) bad++;
    for (uint32_t v = 0; v < 2000000; v += 97) {
        uint32_t r = vxpq_isqrt(v); if (r * r > v || (r + 1) * (r + 1) <= v) { bad++; break; }
    }
    printf("isqrt: %s\n", bad ? "SAI" : "dung");
    int32_t a[9], b[9], m[9], o[3];
    vxpq_rot_y(VXPQ_DEG(90), a); vxpq_rot_x(VXPQ_DEG(0), b); vxpq_mat3_mul(a, b, m);
    vxpq_mat3_apply(m, 1000, 0, 0, o);          /* xoay Y 90°: (1000,0,0) -> (0,0,-1000) */
    printf("rot_y(90) (1000,0,0) -> (%d,%d,%d)\n", (int)o[0], (int)o[1], (int)o[2]);
    if (abs((int)o[0]) > 20 || abs((int)o[1]) > 20 || abs((int)o[2] + 1000) > 20) bad++;
    puts(bad ? "FAIL" : "PASS");
    return bad;
}
