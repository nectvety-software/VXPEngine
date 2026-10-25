import io, sys
S = io.open('engine/coremre/src/graphics/VxpToneMap2D.cpp', encoding='utf-8', newline='').read().replace('\r\n', '\n')
NEEDLES = [
 ("luma rounding half", "    return (uint8_t)((55 * r + 183 * g + 18 * b + 128) >> 8);"),
 ("luma weights swapped", "55 * r + 183 * g + 18 * b + 128"),
 ("map index clamp", "    if (index > (int)count - 1) {\n        index = (int)count - 1;\n    }"),
 ("map index zero count", "    if (count == 0u) {\n        return 0u;\n    }"),
 ("map index divide", "    int index = (int)luma * (int)count / 255;"),
 ("window right clip", "    *x1 = right > fb_w ? fb_w : (int)right;"),
 ("window bottom clip", "    *y1 = bottom > fb_h ? fb_h : (int)bottom;"),
 ("window empty", "    if (w <= 0 || h <= 0 || fb_w <= 0 || fb_h <= 0) {\n        return 0;\n    }"),
 ("window miss", "    if (right <= 0 || bottom <= 0 || x >= fb_w || y >= fb_h) {\n        return 0;\n    }"),
 ("window half-open", "    return (*x0 < *x1 && *y0 < *y1) ? 1 : 0;"),
 ("ramp from keys guard", "    if (n > 255 || key_count > 255) {\n        return 0;\n    }"),
 ("ramp keys single", "    if (n == 1 || key_count == 1) {"),
 ("ramp keys segment", "        const int segment = pos / steps;"),
 ("ramp keys narrow", "        out[i] = vxpe2d_rgb565((uint8_t)r, (uint8_t)g, (uint8_t)bl);"),
 ("pal identity", "        fx->index_of[i] = (uint8_t)i;"),
 ("pal snap", "        fx->index_of[i] = vxpe_pal_index(dst, want);"),
 ("pal ramp clamp", "    int n = ramp_count > VXPE_PALETTE_MAX ? VXPE_PALETTE_MAX : ramp_count;"),
 ("pal band sample", "            fx->ramp[vxpe_gradient_map_index(luma, (uint8_t)n)];"),
 ("pal transparent pin", "        fx->index_of[transparent] = (uint8_t)transparent;"),
 ("pal src clamp", "    int sn = src->count > VXPE_PALETTE_MAX ? VXPE_PALETTE_MAX : src->count;"),
 ("pal accessor", "    return fx == nullptr ? index : fx->index_of[index];"),
 ("pal rect alias", "    if (row_bytes < width) {"),
 ("pal rect read", "            dline[col] = fx->index_of[sline[col]];"),
 ("pal rect stride", "    const int row_bytes = stride > 0 ? stride : width;"),
 ("posterise offset sign", "    num += plus ? offset : -offset;"),
 ("posterise level clamp", "    if (level < 0) {\n        level = 0;\n    } else if (level > colors) {\n        level = colors;\n    }"),
 ("posterise narrowing", "    const int byte = (level * 510 + colors) / (2 * colors);"),
 ("posterise red lut minus", "        fx->r[0][i] = (uint8_t)posterize_code(code, colors, dither_q8, 0, 3);"),
 ("posterise green shift", "        fx->g[0][i] = (uint8_t)posterize_code(code, colors, dither_q8, 0, 2);"),
 ("posterise init guard", "    if (colors < 1 || colors > 255 || dither_q8 < 0 || dither_q8 > 256) {"),
 ("posterise parity", "    const int p = parity & 1;"),
 ("posterise phase", "            line[col] = vxpe_posterize_color(fx, line[col], col + row);"),
 ("gradient rect sample", "            line[col] = map->ramp[vxpe_gradient_map_index(\n                vxpe_luma709_565(line[col]), map->count)];"),
 ("palette remap write", "        out->color[i] = map->ramp[vxpe_gradient_map_index(luma, map->count)];"),
 ("palette remap count", "    out->count = (uint8_t)n;"),
]
bad = 0
for label, n in NEEDLES:
    c = S.count(n)
    mark = "" if c == 1 else "  <== NOT UNIQUE"
    if c != 1: bad += 1
    print("%-26s %d%s" % (label, c, mark))
print("non-unique:", bad)
sys.exit(1 if bad else 0)
