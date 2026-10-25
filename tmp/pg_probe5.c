#include "graphics/VxpToneMap2D.h"
#include "graphics/VxpPalette2D.h"
#include "graphics/VxpRender2D.h"
#include <stdio.h>

static int w5(int c) { return (c * 255 + 15) / 31; }
static int w6(int c) { return (c * 255 + 31) / 63; }
static void chan(uint16_t code, int* r, int* g, int* b) {
    *r = w5((code >> 11) & 31u);
    *g = w6((code >> 5) & 63u);
    *b = w5(code & 31u);
}
static int luma_milli(int r, int g, int b) {
    return (2126 * r + 7152 * g + 722 * b + 5000) / 10000;
}
static int holds(int idx, int luma, int count) {
    return idx * 255 <= luma * count && (idx + 1) * 255 > luma * count;
}
static int band_of(int luma, int count) {
    int k, want = count - 1;
    for (k = 0; k < count; ++k) {
        if (holds(k, luma, count)) want = k;
    }
    return want;
}

static const uint16_t grey[32] = {
    0x0000, 0x0841, 0x1082, 0x18C3, 0x2104, 0x2945, 0x3186, 0x39C7,
    0x4208, 0x4A49, 0x528A, 0x5ACB, 0x630C, 0x6B4D, 0x738E, 0x7BCF,
    0x8430, 0x8C71, 0x94B2, 0x9CF3, 0xA534, 0xAD75, 0xB5B6, 0xBDF7,
    0xC638, 0xCE79, 0xD6BA, 0xDEFB, 0xE73C, 0xEF7D, 0xF7BE, 0xFFFF};

int main(void) {
    VxpeRamp2D cfg;
    uint16_t ramp[32];
    int j, k, report = 0, grey_diff = 0;
    const int steps[4] = {1, 4, 12, 32};
    vxpe_pal_ramp_default(&cfg);
    for (k = 0; k < 4; ++k) {
        const int n = steps[k];
        vxpe_pal_ramp(ramp, n, 0xC6F5, &cfg);
        for (j = 0; j < 32; ++j) {
            int r, g, b, ex, po;
            chan(grey[j], &r, &g, &b);
            ex = luma_milli(r, g, b);
            po = vxpe_luma709_565(grey[j]);
            if (ex != po) {
                ++grey_diff;
                if (report < 20) {
                    printf("n=%d grey[%d] exact=%d port=%d band_exact=%d band_port=%d\n",
                           n, j, ex, po, band_of(ex, n),
                           vxpe_gradient_map_index((uint8_t)po, (uint8_t)n));
                    ++report;
                }
            }
        }
    }
    printf("grey entries whose exact luma != port luma: %d of %d probes\n",
           grey_diff, 4 * 32);
    {
        int diff = 0, cc;
        for (cc = 0; cc < 65536; ++cc) {
            int r, g, b;
            chan((uint16_t)cc, &r, &g, &b);
            diff += luma_milli(r, g, b) != vxpe_luma709_565((uint16_t)cc);
        }
        printf("codes where exact luma != port luma: %d of 65536\n", diff);
    }
    return 0;
}
