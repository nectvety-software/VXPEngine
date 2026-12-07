/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * VxpPosterize2D implementation. See the header for the pipeline contract.
 * Every stage is integer-only; the only state is the caller's scratch.
 */
#include "graphics/VxpPosterize2D.h"

#include <string.h>

namespace {

inline void unpack565(uint16_t c, int* r, int* g, int* b) {
    const int r5 = (c >> 11) & 31;
    const int g6 = (c >> 5) & 63;
    const int b5 = c & 31;
    *r = (r5 << 3) | (r5 >> 2);
    *g = (g6 << 2) | (g6 >> 4);
    *b = (b5 << 3) | (b5 >> 2);
}

inline uint16_t pack565(int r, int g, int b) {
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    return static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

/* Rec.601 luma in 0..255 - the smooth stage only needs an ordering, not the
 * palette metric, and one shift keeps the inner loop cheap. */
inline int luma565(uint16_t c) {
    const int r = ((c >> 11) & 31) * 255 / 31;
    const int g = ((c >> 5) & 63) * 255 / 63;
    const int b = (c & 31) * 255 / 31;
    return (77 * r + 150 * g + 29 * b) >> 8;
}

/* One median-cut box: a contiguous range of scratch->sample. */
struct PoBox {
    int lo;
    int hi;      /* exclusive */
    int count;
    uint32_t sum_r, sum_g, sum_b;
};

}  // namespace

void vxpe_po_opts_default(VxpePosterizeOpts* opts) {
    if (!opts) return;
    opts->smooth_radius = 3;
    opts->smooth_range = 32;
    opts->sat_q8 = 294;        /* +15% - foliage/sky need the push before quantize */
    opts->contrast_q8 = 287;   /* +12% around mid-luma */
    opts->dither_strength_q8 = 96;
    opts->palette_max = 24;
    opts->extract_palette = 1;
    opts->grade = 1;
}

void vxpe_po_grade(uint16_t* fb, int w, int h, const VxpePosterizeOpts* opts) {
    if (!fb || !opts || !opts->grade) return;
    const uint16_t sat = opts->sat_q8 ? opts->sat_q8 : 256;
    const uint16_t con = opts->contrast_q8 ? opts->contrast_q8 : 256;
    for (int i = 0; i < w * h; ++i) {
        VxpeHls hls;
        vxpe_pal_hls(fb[i], &hls);
        int s = (hls.s * sat) >> 8;
        if (s > 255) s = 255;
        int l = 128 + (((hls.l - 128) * con) >> 8);
        if (l < 0) l = 0; else if (l > 255) l = 255;
        VxpeHls out;
        out.h_q10 = hls.h_q10;
        out.s = static_cast<uint8_t>(s);
        out.l = static_cast<uint8_t>(l);
        fb[i] = vxpe_pal_from_hls(&out);
    }
}

void vxpe_po_smooth(const uint16_t* src, uint16_t* dst, int w, int h,
                    int radius, uint8_t range) {
    if (!src || !dst || w <= 0 || h <= 0) return;
    if (radius <= 0) {
        if (src != dst) memcpy(dst, src, sizeof(uint16_t) * w * h);
        return;
    }
    if (radius > 3) radius = 3;
    for (int y = 0; y < h; ++y) {
        const int y0 = y - radius < 0 ? 0 : y - radius;
        const int y1 = y + radius >= h ? h - 1 : y + radius;
        for (int x = 0; x < w; ++x) {
            const uint16_t centre = src[y * w + x];
            const int lc = luma565(centre);
            int x0 = x - radius < 0 ? 0 : x - radius;
            int x1 = x + radius >= w ? w - 1 : x + radius;
            uint32_t ar = 0, ag = 0, ab = 0, aw = 0;
            for (int wy = y0; wy <= y1; ++wy) {
                for (int wx = x0; wx <= x1; ++wx) {
                    const uint16_t c = src[wy * w + wx];
                    const int dl = lc - luma565(c);
                    /* Linear falloff inside the range, hard cut outside: flat
                     * texture averages out, a real boundary contributes ~0. */
                    const int dist = dl < 0 ? -dl : dl;
                    if (dist >= range) continue;
                    const uint32_t weight =
                        static_cast<uint32_t>(range - dist) + 1u;
                    int r, g, b;
                    unpack565(c, &r, &g, &b);
                    ar += static_cast<uint32_t>(r) * weight;
                    ag += static_cast<uint32_t>(g) * weight;
                    ab += static_cast<uint32_t>(b) * weight;
                    aw += weight;
                }
            }
            if (aw == 0u) {
                dst[y * w + x] = centre;
                continue;
            }
            dst[y * w + x] = pack565(static_cast<int>(ar / aw),
                                     static_cast<int>(ag / aw),
                                     static_cast<int>(ab / aw));
        }
    }
}

int vxpe_po_extract_palette(VxpePalette2D* out, const uint16_t* fb, int w, int h,
                            int palette_max, VxpePosterScratch* scratch) {
    if (!out || !fb || !scratch || w <= 0 || h <= 0 || palette_max <= 0) return 0;
    if (palette_max > VXPE_PALETTE_MAX) palette_max = VXPE_PALETTE_MAX;
    vxpe_pal_reset(out);

    /* Grid sample; the permutation used by the median cut happens in place. */
    int step = 1;
    while ((w / step) * (h / step) > VXPE_PO_SAMPLES_MAX) ++step;
    int n = 0;
    for (int y = 0; y < h; y += step) {
        for (int x = 0; x < w; x += step) {
            if (n >= VXPE_PO_SAMPLES_MAX) break;
            scratch->sample[n++] = fb[y * w + x];
        }
        if (n >= VXPE_PO_SAMPLES_MAX) break;
    }
    scratch->count = static_cast<uint16_t>(n);
    if (n == 0) return 0;

    PoBox boxes[VXPE_PALETTE_MAX];
    boxes[0].lo = 0;
    boxes[0].hi = n;
    boxes[0].count = n;
    boxes[0].sum_r = boxes[0].sum_g = boxes[0].sum_b = 0;
    int box_count = 1;

    while (box_count < palette_max) {
        /* Split the box with the widest luma-weighted span (the same 2/4/1
         * channel weights as the nearest-colour metric). */
        int pick = -1;
        uint32_t pick_score = 0;
        for (int i = 0; i < box_count; ++i) {
            PoBox* bx = &boxes[i];
            if (bx->count < 2) continue;
            int min_r = 255, max_r = 0, min_g = 255, max_g = 0, min_b = 255, max_b = 0;
            for (int j = bx->lo; j < bx->hi; ++j) {
                int r, g, b;
                unpack565(scratch->sample[j], &r, &g, &b);
                if (r < min_r) min_r = r;
                if (r > max_r) max_r = r;
                if (g < min_g) min_g = g;
                if (g > max_g) max_g = g;
                if (b < min_b) min_b = b;
                if (b > max_b) max_b = b;
            }
            const uint32_t sr = 2u * static_cast<uint32_t>(max_r - min_r);
            const uint32_t sg = 4u * static_cast<uint32_t>(max_g - min_g);
            const uint32_t sb = static_cast<uint32_t>(max_b - min_b);
            uint32_t span = sr > sg ? sr : sg;
            if (sb > span) span = sb;
            const uint32_t score = span * static_cast<uint32_t>(bx->count);
            if (score > pick_score) {
                pick_score = score;
                pick = i;
                bx->sum_r = sr; bx->sum_g = sg; bx->sum_b = sb;  /* spans, reused below */
            }
        }
        if (pick < 0 || pick_score == 0) break;

        PoBox* bx = &boxes[pick];
        /* Recompute the winning channel's min/max to find the split level. */
        int min_r = 255, max_r = 0, min_g = 255, max_g = 0, min_b = 255, max_b = 0;
        for (int j = bx->lo; j < bx->hi; ++j) {
            int r, g, b;
            unpack565(scratch->sample[j], &r, &g, &b);
            if (r < min_r) min_r = r;
            if (r > max_r) max_r = r;
            if (g < min_g) min_g = g;
            if (g > max_g) max_g = g;
            if (b < min_b) min_b = b;
            if (b > max_b) max_b = b;
        }
        const uint32_t sr = 2u * static_cast<uint32_t>(max_r - min_r);
        const uint32_t sg = 4u * static_cast<uint32_t>(max_g - min_g);
        const uint32_t sb = static_cast<uint32_t>(max_b - min_b);
        int channel;   /* 0=r 1=g 2=b in 8-bit space */
        if (sr >= sg && sr >= sb) channel = 0;
        else if (sg >= sb) channel = 1;
        else channel = 2;
        const int shift = (channel == 1) ? 2 : 3;
        const int bins = (channel == 1) ? 64 : 32;
        uint16_t hist[64];
        memset(hist, 0, sizeof(uint16_t) * bins);
        for (int j = bx->lo; j < bx->hi; ++j) {
            int r, g, b;
            unpack565(scratch->sample[j], &r, &g, &b);
            const int v = (channel == 0) ? r : (channel == 1) ? g : b;
            ++hist[v >> shift];
        }
        int acc = 0, split_bin = 0, split_value = 0;
        const int half = bx->count / 2;
        for (; split_bin < bins; ++split_bin) {
            acc += hist[split_bin];
            if (acc >= half && hist[split_bin] > 0) break;
        }
        /* Split strictly above the bin floor so both sides are non-empty. */
        split_value = (split_bin + 1) << shift;
        if (split_value <= ((channel == 0) ? min_r : (channel == 1) ? min_g : min_b)) {
            split_value = ((channel == 0) ? max_r : (channel == 1) ? max_g : max_b);
        }
        int mid = bx->lo;
        for (int j = bx->lo; j < bx->hi; ++j) {
            int r, g, b;
            unpack565(scratch->sample[j], &r, &g, &b);
            const int v = (channel == 0) ? r : (channel == 1) ? g : b;
            if (v < split_value) {
                const uint16_t tmp = scratch->sample[j];
                scratch->sample[j] = scratch->sample[mid];
                scratch->sample[mid] = tmp;
                ++mid;
            }
        }
        if (mid == bx->lo || mid == bx->hi) break;  /* degenerate; keep the box */
        boxes[box_count].lo = mid;
        boxes[box_count].hi = bx->hi;
        boxes[box_count].count = bx->hi - mid;
        bx->hi = mid;
        bx->count = mid - bx->lo;
        ++box_count;
    }

    for (int i = 0; i < box_count; ++i) {
        if (boxes[i].count <= 0) continue;
        uint32_t ar = 0, ag = 0, ab = 0;
        for (int j = boxes[i].lo; j < boxes[i].hi; ++j) {
            int r, g, b;
            unpack565(scratch->sample[j], &r, &g, &b);
            ar += static_cast<uint32_t>(r);
            ag += static_cast<uint32_t>(g);
            ab += static_cast<uint32_t>(b);
        }
        const int cnt = boxes[i].count;
        const uint16_t color = pack565(static_cast<int>(ar / cnt),
                                       static_cast<int>(ag / cnt),
                                       static_cast<int>(ab / cnt));
        int dup = 0;
        for (int k = 0; k < out->count; ++k) {
            if (out->color[k] == color) { dup = 1; break; }
        }
        if (!dup) vxpe_pal_add(out, color);
    }
    return out->count;
}

uint16_t vxpe_po_snap_dither(const VxpePalette2D* palette, VxpePalCache* cache,
                             uint16_t color565, int x, int y,
                             uint8_t strength_q8) {
    if (!palette || palette->count == 0) return color565;
    uint16_t probe = color565;
    if (strength_q8) {
        const int bayer = vxpe_bayer8[((y & 7) << 3) | (x & 7)];  /* 0..15 */
        int delta = ((bayer * 2 - 15) * static_cast<int>(strength_q8)) >> 9;
        int r, g, b;
        unpack565(color565, &r, &g, &b);
        probe = pack565(r + delta, g + delta * 2, b + delta);
    }
    const uint8_t index = vxpe_pal_index_cached(palette, cache, probe);
    if (index >= palette->count) return palette->color[0];
    return palette->color[index];
}

void vxpe_po_lock_frame(const VxpePalette2D* palette, VxpePalCache* cache,
                        uint16_t* fb, int w, int h, uint8_t strength_q8) {
    if (!fb || !palette || palette->count == 0) return;
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            fb[y * w + x] = vxpe_po_snap_dither(palette, cache, fb[y * w + x],
                                                x, y, strength_q8);
        }
    }
}

void vxpe_po_frame(uint16_t* fb, uint16_t* temp, int w, int h,
                   const VxpePosterizeOpts* opts,
                   VxpePalette2D* palette_out, VxpePalCache* cache) {
    if (!fb || !opts || w <= 0 || h <= 0) return;
    VxpePosterizeOpts local;
    memcpy(&local, opts, sizeof(local));
    vxpe_po_grade(fb, w, h, &local);
    if (local.smooth_radius > 0 && temp) {
        vxpe_po_smooth(fb, temp, w, h, local.smooth_radius, local.smooth_range);
        memcpy(fb, temp, sizeof(uint16_t) * w * h);
    }
    if (local.extract_palette && palette_out) {
        VxpePosterScratch scratch;
        vxpe_po_extract_palette(palette_out, fb, w, h, local.palette_max, &scratch);
        if (cache) vxpe_pal_cache_reset(cache);
    }
    vxpe_po_lock_frame(palette_out, cache, fb, w, h, local.dither_strength_q8);
}
