import io, sys
S = io.open('engine/coremre/src/graphics/VxpToneMap2D.cpp', encoding='utf-8', newline='').read().replace('\r\n','\n')
N = [
 ("keys rem", "        const int rem = pos %% steps;"),
 ("keys a/b read", "        const uint16_t a = keys[segment];"),
 ("keys guard past", "        const uint16_t b = keys[segment + 1 < key_count ? segment + 1\n                                                        : key_count - 1];"),
 ("init reject memset", "        memset(fx, 0, sizeof(*fx));\n        return 0;"),
 ("pal init guard", "    if (src == nullptr || dst == nullptr || ramp_cfg == nullptr ||\n        src->count == 0u || dst->count == 0u || ramp_count <= 0) {\n        return 0;\n    }"),
 ("pal ramp build", "    if (vxpe_pal_ramp(fx->ramp, n, base565, ramp_cfg) <= 0) {\n        return 0;\n    }"),
 ("pal dn clamp", "    int dn = dst->count > VXPE_PALETTE_MAX ? VXPE_PALETTE_MAX : dst->count;"),
 ("pal echo", "    fx->src_count = (uint8_t)sn;\n    fx->ramp_count = (uint8_t)n;\n    fx->dst_count = (uint8_t)dn;"),
 ("pal transparent cond", "    if (transparent >= 0 && transparent < VXPE_PALETTE_MAX) {"),
 ("pal rect guard", "    if (src == nullptr || dst == nullptr || fx == nullptr || width <= 0 ||\n        height <= 0) {\n        return 0;\n    }"),
 ("gradient rect guard", "    if (fb == nullptr || map == nullptr || map->ramp == nullptr ||\n        map->count == 0u) {\n        return;\n    }"),
 ("pal luma read", "        const uint8_t luma = vxpe_luma709_565(src->color[i]);\n        const uint16_t want ="),
]
bad=0
for label,n in N:
    n = n.replace('%%','%')
    c=S.count(n)
    if c!=1: bad+=1
    print("%-24s %d%s"%(label,c,"  <== NOT UNIQUE" if c!=1 else ""))
print("bad",bad)
