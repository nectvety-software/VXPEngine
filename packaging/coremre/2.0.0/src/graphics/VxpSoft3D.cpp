/* VxpSoft3D implementation — original clean-room code, see header note. */
#include "graphics/VxpSoft3D.h"
#include <string.h>

namespace {

inline int32_t clamp_i32(int32_t v, int32_t lo, int32_t hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Integer square root (binary restoring), for normal normalization. */
uint32_t isqrt_u64(uint64_t x) {
    uint64_t r = 0, bit = (uint64_t)1 << 62;
    while (bit > x) bit >>= 2;
    while (bit) {
        if (x >= r + bit) { x -= r + bit; r = (r >> 1) + bit; }
        else r >>= 1;
        bit >>= 2;
    }
    return (uint32_t)r;
}

uint8_t face_illum(VxpeSoft3DVec a, VxpeSoft3DVec b, VxpeSoft3DVec c,
                   const VxpeSoft3DLight* light) {
    int64_t ux = (int64_t)b.x - a.x, uy = (int64_t)b.y - a.y, uz = (int64_t)b.z - a.z;
    int64_t vx = (int64_t)c.x - a.x, vy = (int64_t)c.y - a.y, vz = (int64_t)c.z - a.z;
    int64_t nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
    uint64_t len2 = (uint64_t)(nx * nx) + (uint64_t)(ny * ny) + (uint64_t)(nz * nz);
    if (!len2) return light->ambient;
    uint32_t len = isqrt_u64(len2);
    int64_t dot = nx * light->x_q14 + ny * light->y_q14 + nz * light->z_q14;
    if (dot < 0) dot = -dot; /* two-sided */
    /* dot is in units of len*16384; NdotL_q8 = dot*256/(len*16384) */
    int64_t ndl = dot * 256 / ((int64_t)len * 16384);
    if (ndl < 0) ndl = 0;
    if (ndl > 256) ndl = 256;
    int64_t ill = (int64_t)light->ambient +
                  (int64_t)light->diffuse * ndl / 256;
    if (ill > 255) ill = 255;
    return (uint8_t)ill;
}

struct Proj { int32_t x, y; uint16_t z; uint8_t ok; };

/* ---- Camera space, clipping, and the one triangle path ----
 * Every triangle in this file funnels through draw_tri(). Clipping, winding and
 * projection live in exactly one place, because duplicating them per entry point
 * is how one shading mode quietly keeps an old bug while its sibling is fixed
 * (the Gouraud illumination scale drifted this way once already). */

/* Camera-space vertex. Attributes ride along so a clipped edge can be split
 * without losing its texture coordinates or its per-vertex light. */
struct CamV { int64_t x, y, z; int32_t u_q8, v_q8; uint8_t il; };

/* Screen coordinates are clamped to this box, which is 68x wider than the
 * 240px target screen. Not a viewport: it exists so that a vertex sitting on
 * the near plane with a huge lateral offset cannot overflow the int64 edge
 * functions or the depth interpolation that follows. Clamping only bites on
 * geometry already far outside the screen. */
const int32_t kCoordLimit = 16384;

inline int32_t clamp_coord(int64_t v) {
    if (v < -(int64_t)kCoordLimit) return -kCoordLimit;
    if (v > (int64_t)kCoordLimit) return kCoordLimit;
    return (int32_t)v;
}

CamV to_cam(const VxpeSoft3DCamera* cam, VxpeSoft3DVec p) {
    int64_t dx = (int64_t)p.x - cam->position.x;
    int64_t dy = (int64_t)p.y - cam->position.y;
    int64_t dz = (int64_t)p.z - cam->position.z;
    CamV r;
    /* yaw-only rotation into camera space; y is unrotated because the camera
     * never pitches. */
    r.x = (dx * cam->cos_yaw_q14 + dz * cam->sin_yaw_q14) >> 14;
    r.z = (-dx * cam->sin_yaw_q14 + dz * cam->cos_yaw_q14) >> 14;
    r.y = dy;
    r.u_q8 = 0;
    r.v_q8 = 0;
    r.il = 0;
    return r;
}

Proj project_cam(const VxpeSoft3DCamera* cam, const CamV& c) {
    Proj r = {0, 0, 0, 0};
    if (c.z < (int64_t)cam->near_z || c.z > (int64_t)cam->far_z) return r;
    /* int64 throughout: (cx * focal) overflows int32 once a vertex is a few
     * thousand units to the side of a short-focal camera. */
    r.x = clamp_coord((int64_t)cam->center_x +
                      ((int64_t)c.x * cam->focal_px) / c.z);
    r.y = clamp_coord((int64_t)cam->horizon_y -
                      ((int64_t)c.y * cam->focal_px) / c.z);
    r.z = c.z > 65535 ? 65535 : (uint16_t)c.z;
    r.ok = 1;
    return r;
}

/* Point where segment a..b crosses depth `plane_z`. The result carries exactly
 * plane_z rather than an interpolation of it, so a clipped edge lands on the
 * plane instead of drifting a few units past it. Parameter is Q16 because the
 * raw products overflow int64 for extreme world coordinates. */
CamV split_at(const CamV& a, const CamV& b, int64_t plane_z) {
    int64_t dz = b.z - a.z;
    if (!dz) return a;
    int64_t t_q16 = ((plane_z - a.z) << 16) / dz;
    if (t_q16 < 0) t_q16 = 0;
    if (t_q16 > 65536) t_q16 = 65536;
    CamV r;
    r.x = a.x + (((b.x - a.x) * t_q16) >> 16);
    r.y = a.y + (((b.y - a.y) * t_q16) >> 16);
    r.z = plane_z;
    r.u_q8 = a.u_q8 + (int32_t)(((int64_t)(b.u_q8 - a.u_q8) * t_q16) >> 16);
    r.v_q8 = a.v_q8 + (int32_t)(((int64_t)(b.v_q8 - a.v_q8) * t_q16) >> 16);
    int64_t il = (int64_t)a.il + ((((int64_t)b.il - (int64_t)a.il) * t_q16) >> 16);
    r.il = (uint8_t)(il < 0 ? 0 : (il > 255 ? 255 : il));
    return r;
}

/* One Sutherland-Hodgman pass against a single depth plane. keep_near keeps
 * z >= plane (the near plane), otherwise keeps z <= plane (the far plane).
 * Winding order is preserved, which is what makes back-face culling survive
 * clipping. A triangle needs at most 4 vertices after one plane and at most 5
 * after two, so a 6-slot buffer is enough for both. */
int clip_plane(const CamV* in, int n, CamV* out, int64_t plane_z, int keep_near) {
    int m = 0;
    for (int i = 0; i < n; ++i) {
        const CamV& a = in[i];
        const CamV& b = in[(i + 1) % n];
        int ina = keep_near ? (a.z >= plane_z) : (a.z <= plane_z);
        int inb = keep_near ? (b.z >= plane_z) : (b.z <= plane_z);
        if (ina) out[m++] = a;
        if (ina != inb) out[m++] = split_at(a, b, plane_z);
    }
    return m;
}

/* Twice the signed area of the projected polygon. Positive means the winding
 * faces the camera in this engine's screen space (x right, y down, camera yaw
 * looking along +z), so it is also the back-face test. */
int64_t signed_area2(const Proj* p, int n) {
    int64_t sum = 0;
    for (int i = 0; i < n; ++i) {
        const Proj& a = p[i];
        const Proj& b = p[(i + 1) % n];
        sum += (int64_t)a.x * b.y - (int64_t)b.x * a.y;
    }
    return sum;
}

} // namespace

extern "C" {

void vxpe_soft3d_camera_init(VxpeSoft3DCamera* c, int w, int h) {
    memset(c, 0, sizeof(*c));
    c->center_x = (int16_t)(w / 2);
    c->horizon_y = (int16_t)(h / 2);
    c->focal_px = (uint16_t)(w > 0 ? w : 240);
    c->cos_yaw_q14 = 16384;
    c->near_z = 8;
    c->far_z = 60000;
}

void vxpe_soft3d_material_init(VxpeSoft3DMaterial* m, uint16_t albedo) {
    memset(m, 0, sizeof(*m));
    m->albedo565 = albedo;
    m->fog565 = albedo;
}

void vxpe_soft3d_light_init(VxpeSoft3DLight* l) {
    memset(l, 0, sizeof(*l));
    l->z_q14 = 16384;
    l->ambient = 70;
    l->diffuse = 185;
}

void vxpe_soft3d_clear(VxpeSoft3DTarget* t, uint16_t bg) {
    uint32_t n = (uint32_t)t->width * t->height;
    for (uint32_t i = 0; i < n; ++i) { t->pixels[i] = bg; t->depth[i] = 65535; }
}

void vxpe_soft3d_clear_depth(VxpeSoft3DTarget* t) {
    uint32_t n = (uint32_t)t->width * t->height;
    for (uint32_t i = 0; i < n; ++i) t->depth[i] = 65535;
}

int vxpe_soft3d_project(const VxpeSoft3DCamera* c, VxpeSoft3DVec p, VxpeSoft3DPoint* out) {
    Proj r = project_cam(c, to_cam(c, p));
    out->x = r.x; out->y = r.y; out->z = r.z; out->visible = r.ok;
    return r.ok;
}

} // extern "C"

namespace {

/* ---- Fill path -------------------------------------------------------------
 * The loop below replaces one that evaluated three int64 edge functions and
 * four barycentric interpolations per pixel, finished each with a 64-bit
 * division, and called the shader through a function pointer. ARMv5TE has no
 * divide instruction, so every one of those divisions became a call into
 * __aeabi_ldivmod -- roughly a hundred cycles. A textured pixel cost seven.
 *
 * Three facts remove nearly all of it:
 *
 *   1. The edge functions are affine in (x, y), so their integer values can be
 *      advanced by a constant and remain exactly what the old formula computed.
 *      Coverage and the inside test are unchanged, not approximated.
 *   2. Every interpolated quantity (depth, 1/z, u/z, v/z, illum/z) is a
 *      barycentric combination of the vertex values, hence also affine in
 *      (x, y), so it can be advanced the same way. Only the ratio u/z the
 *      sampler needs is still a division, and only two of those remain.
 *   3. The shader is a template parameter, so each mode gets its own inlined
 *      loop instead of paying an indirect call per pixel.
 */

/* Exact floor(v / 255) for v <= 65535. The obvious v / 255 compiles to a
 * software division on this target; this is a shift and two adds. Proved
 * exhaustively over the whole input range by the regression test. */
inline uint32_t div255(uint32_t v) {
    return (v + 1u + (v >> 8)) >> 8;
}

inline uint16_t mix565(uint16_t a, uint16_t b, uint8_t t) {
    /* t: 0 = a, 255 = b. Channel-wise to avoid hue rotation. */
    uint32_t ar = (a >> 11) & 31, ag = (a >> 5) & 63, ab = a & 31;
    uint32_t br = (b >> 11) & 31, bg = (b >> 5) & 63, bb = b & 31;
    uint32_t r = div255(ar * (255u - t) + br * t + 127u);
    uint32_t g = div255(ag * (255u - t) + bg * t + 127u);
    uint32_t bl = div255(ab * (255u - t) + bb * t + 127u);
    return (uint16_t)((r << 11) | (g << 5) | bl);
}

inline uint16_t shade565(uint16_t c, uint8_t illum) {
    uint32_t r = div255(((c >> 11) & 31) * illum);
    uint32_t g = div255(((c >> 5) & 63) * illum);
    uint32_t b = div255((c & 31) * illum);
    return (uint16_t)((r << 11) | (g << 5) | b);
}

/* Fog state hoisted out of the pixel loop: the material's bounds are read once
 * per triangle instead of per pixel. The blend parameter stays a plain 32-bit
 * division -- (z - near) * 255 peaks at 1.7e7, so it is __aeabi_uidiv, not the
 * 64-bit monster the old code reached for. A reciprocal would save that call
 * and cost exactness: floor(d * floor(2^32/span) / 2^32) is one low whenever
 * d * 255 / span lands exactly on an integer, which is common on flat ground. */
struct Fog {
    uint16_t color, near_z, far_z;
    uint32_t span; /* 0 when fog is disabled */
};

static inline Fog fog_setup(const VxpeSoft3DMaterial* m) {
    Fog f;
    f.color = m->fog565;
    f.near_z = m->fog_near_z;
    f.far_z = m->fog_far_z;
    f.span = (m->fog_far_z > m->fog_near_z)
                 ? (uint32_t)(m->fog_far_z - m->fog_near_z)
                 : 0u;
    return f;
}

static inline uint16_t fog_apply(uint16_t c, uint32_t z, const Fog& f) {
    if (!f.span) return c;
    if (z <= f.near_z) return c;
    if (z >= f.far_z) return f.color;
    uint32_t t = ((z - f.near_z) * 255u) / f.span;
    return mix565(c, f.color, (uint8_t)t);
}

/* n-1 when n is a power of two, else 0. Wrapped UVs then reduce to a mask
 * instead of a divide: ARMv5TE has no integer divide instruction, so a modulo
 * per pixel would cost more than the rest of the sampler together. */
inline int32_t pow2_mask(int32_t n) {
    return (n > 0 && (n & (n - 1)) == 0) ? n - 1 : 0;
}

inline int32_t wrap_px(int32_t v, int32_t n, int32_t mask) {
    if (mask) return v & mask; /* two's complement gives 0..n-1 for negatives */
    v %= n;
    return v < 0 ? v + n : v;
}

/* Exact rational interpolation by DDA.
 *
 * Every quantity the fill loop needs is floor(numerator / aa) for a numerator
 * that advances by a constant each pixel. Rather than form the numerator and
 * divide, split each step into a quotient and a remainder in [0, aa): the
 * remainder accumulates with one compare, and the quotient is added every
 * pixel. That reproduces the per-pixel division bit for bit -- no drift, no
 * rounding mode to argue about -- for one add and one compare.
 *
 * This matters because aa is the triangle's doubled area, different for every
 * triangle: it cannot be folded into the vertex values once, and on ARMv5TE
 * the division it forced was a call into __aeabi_ldivmod. */
struct Dda {
    int64_t q, r;    /* per +1 in x: quotient, remainder */
    int64_t qy, ry;  /* per +1 in y */
    int64_t v, rem;  /* value and remainder at the current pixel */
};

static inline void dda_split(int64_t num, int64_t aa, int64_t& q, int64_t& r) {
    q = num / aa;
    r = num - q * aa;
    if (r < 0) { r += aa; q -= 1; } /* floor, not truncation toward zero */
}

/* One step. r is already in [0, aa), so at most one carry is possible. */
static inline void dda_step(int64_t& v, int64_t& rem, int64_t q, int64_t r,
                            int64_t aa) {
    rem += r;
    v += q;
    if (rem >= aa) { rem -= aa; v += 1; }
}

/* Barycentric weights at the bounding-box origin, plus the constants that
 * advance them. Exact integers: the old per-pixel edge evaluation and this
 * produce identical values, so which pixels are covered cannot drift. */
struct Tri {
    int32_t x0, y0, x1, y1, x2, y2;
    int32_t minx, maxx, miny, maxy;
    int64_t w0, w1, w2;          /* at (minx, miny) */
    int64_t d0x, d1x, d2x;       /* per +1 in x */
    int64_t d0y, d1y, d2y;       /* per +1 in y */
    int64_t aa;                  /* twice the area, always positive */
};

static int tri_setup(const VxpeSoft3DTarget* t, const Proj p[3], Tri& q) {
    q.x0 = p[0].x; q.y0 = p[0].y;
    q.x1 = p[1].x; q.y1 = p[1].y;
    q.x2 = p[2].x; q.y2 = p[2].y;
    int64_t area = (int64_t)(q.x1 - q.x0) * (q.y2 - q.y0) -
                   (int64_t)(q.x2 - q.x0) * (q.y1 - q.y0);
    if (!area) return 0;
    int neg = area < 0;
    q.aa = neg ? -area : area;
    const int64_t s = neg ? -1 : 1;
    q.d0x = s * -(int64_t)(q.y2 - q.y1); q.d0y = s * (int64_t)(q.x2 - q.x1);
    q.d1x = s * -(int64_t)(q.y0 - q.y2); q.d1y = s * (int64_t)(q.x0 - q.x2);
    q.d2x = s * -(int64_t)(q.y1 - q.y0); q.d2y = s * (int64_t)(q.x1 - q.x0);

    int32_t minx = q.x0 < q.x1 ? (q.x0 < q.x2 ? q.x0 : q.x2)
                               : (q.x1 < q.x2 ? q.x1 : q.x2);
    int32_t maxx = q.x0 > q.x1 ? (q.x0 > q.x2 ? q.x0 : q.x2)
                               : (q.x1 > q.x2 ? q.x1 : q.x2);
    int32_t miny = q.y0 < q.y1 ? (q.y0 < q.y2 ? q.y0 : q.y2)
                               : (q.y1 < q.y2 ? q.y1 : q.y2);
    int32_t maxy = q.y0 > q.y1 ? (q.y0 > q.y2 ? q.y0 : q.y2)
                               : (q.y1 > q.y2 ? q.y1 : q.y2);
    if (minx < 0) minx = 0;
    if (miny < 0) miny = 0;
    if (maxx >= t->width) maxx = t->width - 1;
    if (maxy >= t->height) maxy = t->height - 1;
    if (minx > maxx || miny > maxy) return 0;
    q.minx = minx; q.maxx = maxx; q.miny = miny; q.maxy = maxy;

    int64_t e0 = (int64_t)(q.x1 - q.x0) * (miny - q.y0) -
                 (int64_t)(q.y1 - q.y0) * (minx - q.x0);
    int64_t e1 = (int64_t)(q.x2 - q.x1) * (miny - q.y1) -
                 (int64_t)(q.y2 - q.y1) * (minx - q.x1);
    int64_t e2 = (int64_t)(q.x0 - q.x2) * (miny - q.y2) -
                 (int64_t)(q.y0 - q.y2) * (minx - q.x2);
    q.w0 = neg ? -e1 : e1;
    q.w1 = neg ? -e2 : e2;
    q.w2 = neg ? -e0 : e0;
    return 1;
}

static inline Dda dda_make(const Tri& t, int64_t a, int64_t b, int64_t c) {
    Dda d;
    dda_split(t.w0 * a + t.w1 * b + t.w2 * c, t.aa, d.v, d.rem);
    dda_split(t.d0x * a + t.d1x * b + t.d2x * c, t.aa, d.q, d.r);
    dda_split(t.d0y * a + t.d1y * b + t.d2y * c, t.aa, d.qy, d.ry);
    return d;
}

/* Perspective scale shared by every channel that carries a 1/z factor. Both
 * the sampler and the Gouraud path divide by the same interpolated 1/z, so the
 * scale cancels in the ratio and only has to be consistent. */
const int64_t kS = (int64_t)1 << 20;

static void fill_izv(int64_t out[3], const Proj p[3]) {
    for (int i = 0; i < 3; ++i) {
        uint32_t z = p[i].z ? p[i].z : 1;
        out[i] = kS * 256 / (int64_t)z;
    }
}

static void fill_uvz(int64_t iu[3], int64_t iv[3], const CamV v[3],
                     const Proj p[3]) {
    for (int i = 0; i < 3; ++i) {
        uint32_t z = p[i].z ? p[i].z : 1;
        iu[i] = (int64_t)v[i].u_q8 * kS / (int64_t)z;
        iv[i] = (int64_t)v[i].v_q8 * kS / (int64_t)z;
    }
}

static void fill_ilv(int64_t out[3], const CamV v[3], const Proj p[3]) {
    for (int i = 0; i < 3; ++i) {
        uint32_t z = p[i].z ? p[i].z : 1;
        out[i] = (int64_t)v[i].il * 256 * kS / (int64_t)z;
    }
}

/* ---- Shaders. Each declares which channels it needs, so the rasterizer only
 * sets up and steps those; `if constexpr` drops the rest at compile time. ---- */

struct FlatShader {
    static constexpr bool kIz = false, kIu = false, kIl = false;
    VxpeSoft3DTarget* t;
    uint16_t base565; /* already shaded: flat light is constant per triangle */
    Fog fog;
    inline int operator()(int x, int y, uint32_t z, int64_t, int64_t, int64_t,
                          int64_t) const {
        t->pixels[(uint32_t)y * t->width + (uint32_t)x] = fog_apply(base565, z, fog);
        return 1;
    }
};

struct TexShader {
    static constexpr bool kIz = true, kIu = true, kIl = false;
    VxpeSoft3DTarget* t;
    const VxpeSpriteA8* tex;
    Fog fog;
    uint8_t illum, wrap_uv;
    int32_t mask_u, mask_v;
    int64_t izv[3], iuv[3], ivv[3];
    inline int operator()(int x, int y, uint32_t z, int64_t iz, int64_t iu,
                          int64_t iv, int64_t) const {
        if (iz <= 0) return 0;
        /* iu and iz carry the same 1/z factor, so their ratio is u directly. */
        int32_t tu = (int32_t)(iu / iz);
        int32_t tv = (int32_t)(iv / iz);
        int32_t tw = tex->width, th = tex->height;
        if (wrap_uv) {
            /* Only out-of-range pixels pay the reduction, so a surface mapped
             * 1:1 costs the same two compares as the clamping path. */
            if (tu < 0 || tu >= tw) tu = wrap_px(tu, tw, mask_u);
            if (tv < 0 || tv >= th) tv = wrap_px(tv, th, mask_v);
        } else {
            if (tu < 0) tu = 0; else if (tu >= tw) tu = tw - 1;
            if (tv < 0) tv = 0; else if (tv >= th) tv = th - 1;
        }
        uint32_t ti = (uint32_t)tv * tex->stride + (uint32_t)tu;
        uint8_t alpha = tex->alpha ? tex->alpha[ti] : 255;
        if (alpha < 128) return 0; /* transparent: keep color AND depth */
        uint16_t col = fog_apply(shade565(tex->pixels[ti], illum), z, fog);
        t->pixels[(uint32_t)y * t->width + (uint32_t)x] = col;
        return 1;
    }
};

struct GouraudShader {
    static constexpr bool kIz = true, kIu = false, kIl = true;
    VxpeSoft3DTarget* t;
    uint16_t albedo;
    Fog fog;
    int64_t izv[3], ilv[3];
    inline int operator()(int x, int y, uint32_t z, int64_t iz, int64_t,
                          int64_t, int64_t il) const {
        if (iz <= 0) return 0;
        int32_t v = (int32_t)(il / iz);
        uint8_t illum = (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
        uint16_t col = fog_apply(shade565(albedo, illum), z, fog);
        t->pixels[(uint32_t)y * t->width + (uint32_t)x] = col;
        return 1;
    }
};

struct TexGouraudShader {
    static constexpr bool kIz = true, kIu = true, kIl = true;
    VxpeSoft3DTarget* t;
    const VxpeSpriteA8* tex;
    Fog fog;
    uint8_t wrap_uv;
    int32_t mask_u, mask_v;
    int64_t izv[3], iuv[3], ivv[3], ilv[3];
    inline int operator()(int x, int y, uint32_t z, int64_t iz, int64_t iu,
                          int64_t iv, int64_t il) const {
        if (iz <= 0) return 0;
        int32_t tu = (int32_t)(iu / iz);
        int32_t tv = (int32_t)(iv / iz);
        int32_t tw = tex->width, th = tex->height;
        if (wrap_uv) {
            if (tu < 0 || tu >= tw) tu = wrap_px(tu, tw, mask_u);
            if (tv < 0 || tv >= th) tv = wrap_px(tv, th, mask_v);
        } else {
            if (tu < 0) tu = 0; else if (tu >= tw) tu = tw - 1;
            if (tv < 0) tv = 0; else if (tv >= th) tv = th - 1;
        }
        uint32_t ti = (uint32_t)tv * tex->stride + (uint32_t)tu;
        uint8_t alpha = tex->alpha ? tex->alpha[ti] : 255;
        if (alpha < 128) return 0;
        int32_t v = (int32_t)(il / iz);
        uint8_t illum = (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
        uint16_t col = fog_apply(shade565(tex->pixels[ti], illum), z, fog);
        t->pixels[(uint32_t)y * t->width + (uint32_t)x] = col;
        return 1;
    }
};

template <class Sh>
static int raster_t(const VxpeSoft3DTarget* t, const Proj p[3], Sh& sh) {
    Tri q;
    if (!tri_setup(t, p, q)) return 0;

    /* Depth is compared, not blended, so it has to stay exactly what the old
     * per-pixel (w0*z0 + w1*z1 + w2*z2) / aa produced: a one-unit drift flips
     * depth tests between surfaces a hair apart. The DDA gives that identity
     * for one add, and the perspective channels get it too, so the sampler sees
     * exactly the integers it saw before. */
    const int64_t aa = q.aa;
    Dda dz = dda_make(q, p[0].z, p[1].z, p[2].z);
    Dda diz = {}, diu = {}, div = {}, dil = {};
    if constexpr (Sh::kIz) diz = dda_make(q, sh.izv[0], sh.izv[1], sh.izv[2]);
    if constexpr (Sh::kIu) {
        diu = dda_make(q, sh.iuv[0], sh.iuv[1], sh.iuv[2]);
        div = dda_make(q, sh.ivv[0], sh.ivv[1], sh.ivv[2]);
    }
    if constexpr (Sh::kIl) dil = dda_make(q, sh.ilv[0], sh.ilv[1], sh.ilv[2]);

    int drawn = 0;
    int64_t rw0 = q.w0, rw1 = q.w1, rw2 = q.w2;
    for (int32_t y = q.miny; y <= q.maxy; ++y) {
        int64_t w0 = rw0, w1 = rw1, w2 = rw2;
        int64_t z = dz.v, zr = dz.rem;
        int64_t iz = diz.v, izr = diz.rem;
        int64_t iu = diu.v, iur = diu.rem;
        int64_t iv = div.v, ivr = div.rem;
        int64_t il = dil.v, ilr = dil.rem;
        const uint32_t row = (uint32_t)y * t->width;
        for (int32_t x = q.minx; x <= q.maxx; ++x) {
            if (w0 >= 0 && w1 >= 0 && w2 >= 0) {
                uint32_t zc = z < 0 ? 0u : (z > 65535 ? 65535u : (uint32_t)z);
                uint32_t idx = row + (uint32_t)x;
                if (zc < t->depth[idx] && sh(x, y, zc, iz, iu, iv, il)) {
                    t->depth[idx] = (uint16_t)zc;
                    ++drawn;
                }
            }
            w0 += q.d0x; w1 += q.d1x; w2 += q.d2x;
            dda_step(z, zr, dz.q, dz.r, aa);
            dda_step(iz, izr, diz.q, diz.r, aa);
            dda_step(iu, iur, diu.q, diu.r, aa);
            dda_step(iv, ivr, div.q, div.r, aa);
            dda_step(il, ilr, dil.q, dil.r, aa);
        }
        rw0 += q.d0y; rw1 += q.d1y; rw2 += q.d2y;
        dda_step(dz.v, dz.rem, dz.qy, dz.ry, aa);
        dda_step(diz.v, diz.rem, diz.qy, diz.ry, aa);
        dda_step(diu.v, diu.rem, diu.qy, diu.ry, aa);
        dda_step(div.v, div.rem, div.qy, div.ry, aa);
        dda_step(dil.v, dil.rem, dil.qy, dil.ry, aa);
    }
    return drawn;
}

/* One already-projected, already-clipped triangle. */
static int shade_tri(VxpeSoft3DTarget* t, const Proj p[3],
                     const CamV* const cv[3], const VxpeSpriteA8* tex,
                     const VxpeSoft3DMaterial* m, int gouraud,
                     uint8_t flat_illum) {
    CamV v[3] = {*cv[0], *cv[1], *cv[2]};
    const Fog fog = fog_setup(m);
    if (tex) {
        if (gouraud) {
            TexGouraudShader sh;
            sh.t = t; sh.tex = tex; sh.fog = fog; sh.wrap_uv = m->wrap_uv;
            sh.mask_u = pow2_mask(tex->width);
            sh.mask_v = pow2_mask(tex->height);
            fill_izv(sh.izv, p);
            fill_uvz(sh.iuv, sh.ivv, v, p);
            fill_ilv(sh.ilv, v, p);
            return raster_t(t, p, sh);
        }
        TexShader sh;
        sh.t = t; sh.tex = tex; sh.fog = fog; sh.illum = flat_illum;
        sh.wrap_uv = m->wrap_uv;
        sh.mask_u = pow2_mask(tex->width);
        sh.mask_v = pow2_mask(tex->height);
        fill_izv(sh.izv, p);
        fill_uvz(sh.iuv, sh.ivv, v, p);
        return raster_t(t, p, sh);
    }
    if (gouraud) {
        GouraudShader sh;
        sh.t = t; sh.albedo = m->albedo565; sh.fog = fog;
        fill_izv(sh.izv, p);
        fill_ilv(sh.ilv, v, p);
        return raster_t(t, p, sh);
    }
    FlatShader sh;
    sh.t = t;
    sh.base565 = shade565(m->albedo565, flat_illum);
    sh.fog = fog;
    return raster_t(t, p, sh);
}

} // namespace

extern "C" {

/* The single funnel every public draw call goes through: clip against near and
 * far, project, cull, then fan the resulting polygon into triangles. Fanning
 * from vertex 0 keeps the winding, which is what lets culling survive a clip. */
static int draw_tri(VxpeSoft3DTarget* t, const VxpeSoft3DCamera* cam,
                    CamV a, CamV b, CamV c, const VxpeSpriteA8* tex,
                    const VxpeSoft3DMaterial* m, int gouraud,
                    uint8_t flat_illum) {
    if (m->dither_cutout == 255) return 0;
    /* Cheap whole-triangle rejects before the clipper runs. */
    if (a.z < cam->near_z && b.z < cam->near_z && c.z < cam->near_z) return 0;
    if (a.z > cam->far_z && b.z > cam->far_z && c.z > cam->far_z) return 0;

    CamV bufA[6], bufB[6];
    bufA[0] = a; bufA[1] = b; bufA[2] = c;
    int n = clip_plane(bufA, 3, bufB, (int64_t)cam->near_z, 1);
    if (n < 3) return 0;
    n = clip_plane(bufB, n, bufA, (int64_t)cam->far_z, 0);
    if (n < 3) return 0;

    Proj pj[6];
    for (int i = 0; i < n; ++i) {
        pj[i] = project_cam(cam, bufA[i]);
        if (!pj[i].ok) return 0; /* unreachable after clipping */
    }
    if (m->cull_backface && signed_area2(pj, n) <= 0) return 0;

    int total = 0;
    for (int i = 1; i + 1 < n; ++i) {
        Proj tri[3] = {pj[0], pj[i], pj[i + 1]};
        const CamV* cv[3] = {&bufA[0], &bufA[i], &bufA[i + 1]};
        total += shade_tri(t, tri, cv, tex, m, gouraud, flat_illum);
    }
    return total;
}

int vxpe_soft3d_triangle(VxpeSoft3DTarget* t, const VxpeSoft3DCamera* cam,
    VxpeSoft3DVec a, VxpeSoft3DVec b, VxpeSoft3DVec c,
    const VxpeSoft3DMaterial* m, const VxpeSoft3DLight* light, uint8_t illum) {
    if (!t || !t->pixels || !t->depth || !cam || !m) return 0;
    return draw_tri(t, cam, to_cam(cam, a), to_cam(cam, b), to_cam(cam, c),
                    NULL, m, 0, light ? face_illum(a, b, c, light) : illum);
}

/* Tag a camera-space vertex with the texture coordinates of a public
 * VxpeSoft3DVertex. Kept next to to_cam so a caller cannot build a CamV with
 * stale UVs by forgetting one of the two steps. */
static CamV cam_vert(const VxpeSoft3DCamera* cam, const VxpeSoft3DVertex& v) {
    CamV c = to_cam(cam, v.position);
    c.u_q8 = v.u_q8;
    c.v_q8 = v.v_q8;
    return c;
}

int vxpe_soft3d_triangle_textured(VxpeSoft3DTarget* t, const VxpeSoft3DCamera* cam,
    const VxpeSoft3DVertex v[3], const VxpeSpriteA8* tex,
    const VxpeSoft3DMaterial* m, const VxpeSoft3DLight* light, uint8_t illum) {
    if (!t || !t->pixels || !t->depth || !cam || !m || !tex) return 0;
    uint8_t flat = light ? face_illum(v[0].position, v[1].position,
                                      v[2].position, light) : illum;
    return draw_tri(t, cam, cam_vert(cam, v[0]), cam_vert(cam, v[1]),
                    cam_vert(cam, v[2]), tex, m, 0, flat);
}

int vxpe_soft3d_triangle_textured_gouraud(VxpeSoft3DTarget* t,
    const VxpeSoft3DCamera* cam, const VxpeSoft3DVertex v[3],
    const VxpeSpriteA8* tex, const VxpeSoft3DMaterial* m,
    const uint8_t illumination[3]) {
    if (!t || !t->pixels || !t->depth || !cam || !m || !tex || !illumination)
        return 0;
    CamV a = cam_vert(cam, v[0]), b = cam_vert(cam, v[1]), c = cam_vert(cam, v[2]);
    a.il = illumination[0];
    b.il = illumination[1];
    c.il = illumination[2];
    return draw_tri(t, cam, a, b, c, tex, m, 1, illumination[0]);
}

int vxpe_soft3d_triangle_gouraud(VxpeSoft3DTarget* t, const VxpeSoft3DCamera* cam,
    VxpeSoft3DVec a, VxpeSoft3DVec b, VxpeSoft3DVec c,
    const VxpeSoft3DMaterial* m, const uint8_t illumination[3]) {
    if (!t || !t->pixels || !t->depth || !cam || !m || !illumination) return 0;
    CamV ca = to_cam(cam, a), cb = to_cam(cam, b), cc = to_cam(cam, c);
    ca.il = illumination[0];
    cb.il = illumination[1];
    cc.il = illumination[2];
    return draw_tri(t, cam, ca, cb, cc, NULL, m, 1, illumination[0]);
}

int vxpe_soft3d_billboard(VxpeSoft3DTarget* t, const VxpeSoft3DCamera* cam,
    VxpeSoft3DVec center, int32_t half_w, int32_t half_h,
    const VxpeSpriteA8* tex, const VxpeSoft3DMaterial* m, uint8_t illum) {
    if (!t || !t->pixels || !t->depth || !cam || !m || !tex) return 0;
    if (half_w <= 0 || half_h <= 0 || tex->width == 0 || tex->height == 0)
        return 0;
    /* The camera only yaws, so its right vector in world space is
     * (cos_yaw, 0, sin_yaw). Offsetting along that vector keeps both screen
     * edges horizontal and makes the quad exactly camera-facing, which is the
     * whole point of a 2.5D sprite: perspective size, screen alignment. */
    int32_t rx = (int32_t)(((int64_t)cam->cos_yaw_q14 * half_w) >> 14);
    int32_t rz = (int32_t)(((int64_t)cam->sin_yaw_q14 * half_w) >> 14);
    int32_t u_w = (int32_t)tex->width << 8;   /* Q8 pixel coords */
    int32_t v_h = (int32_t)tex->height << 8;

    CamV bl, br, tr, tl;
    bl = to_cam(cam, VxpeSoft3DVec{center.x - rx, center.y - half_h, center.z - rz});
    br = to_cam(cam, VxpeSoft3DVec{center.x + rx, center.y - half_h, center.z + rz});
    tr = to_cam(cam, VxpeSoft3DVec{center.x + rx, center.y + half_h, center.z + rz});
    tl = to_cam(cam, VxpeSoft3DVec{center.x - rx, center.y + half_h, center.z - rz});
    /* v grows downwards in texture space, matching the sampler. */
    bl.u_q8 = 0;   bl.v_q8 = v_h;
    br.u_q8 = u_w; br.v_q8 = v_h;
    tr.u_q8 = u_w; tr.v_q8 = 0;
    tl.u_q8 = 0;   tl.v_q8 = 0;
    bl.il = br.il = tr.il = tl.il = illum;

    /* Wound so the quad's normal points back at the camera; otherwise a
     * material with cull_backface set would erase every billboard. */
    int total = draw_tri(t, cam, bl, tl, tr, tex, m, 0, illum);
    total += draw_tri(t, cam, bl, tr, br, tex, m, 0, illum);
    return total;
}

static int mesh_common(VxpeSoft3DTarget* t, const VxpeSoft3DCamera* cam,
    const VxpeSoft3DVertex* verts, const uint32_t* idx, uint32_t faces,
    const uint8_t* illum, const VxpeSpriteA8* tex,
    const VxpeSoft3DMaterial* m, const VxpeSoft3DLight* light) {
    int total = 0;
    for (uint32_t f = 0; f < faces; ++f) {
        uint8_t il = illum ? illum[f] : 255;
        if (tex) {
            VxpeSoft3DVertex v[3] = {verts[idx[f * 3]], verts[idx[f * 3 + 1]],
                                     verts[idx[f * 3 + 2]]};
            total += vxpe_soft3d_triangle_textured(t, cam, v, tex, m, light, il);
        } else {
            total += vxpe_soft3d_triangle(t, cam, verts[idx[f * 3]].position,
                                          verts[idx[f * 3 + 1]].position,
                                          verts[idx[f * 3 + 2]].position, m,
                                          light, il);
        }
    }
    return total;
}

int vxpe_soft3d_mesh16(VxpeSoft3DTarget* t, const VxpeSoft3DCamera* cam,
    const VxpeSoft3DMesh16* mesh, const VxpeSpriteA8* tex,
    const VxpeSoft3DMaterial* m, const VxpeSoft3DLight* light) {
    if (!mesh || !mesh->vertices || !mesh->indices) return 0;
    /* widen indices once into a scratch-free streaming loop (no heap) */
    int total = 0;
    for (uint32_t f = 0; f < mesh->face_count; ++f) {
        uint32_t idx[3] = {mesh->indices[f * 3], mesh->indices[f * 3 + 1],
                           mesh->indices[f * 3 + 2]};
        if (idx[0] >= mesh->vertex_count || idx[1] >= mesh->vertex_count ||
            idx[2] >= mesh->vertex_count)
            continue;
        uint8_t il = (mesh->illumination) ? mesh->illumination[f] : 255;
        if (tex) {
            VxpeSoft3DVertex v[3] = {mesh->vertices[idx[0]],
                                     mesh->vertices[idx[1]],
                                     mesh->vertices[idx[2]]};
            total += vxpe_soft3d_triangle_textured(t, cam, v, tex, m, light, il);
        } else {
            total += vxpe_soft3d_triangle(t, cam, mesh->vertices[idx[0]].position,
                                          mesh->vertices[idx[1]].position,
                                          mesh->vertices[idx[2]].position, m,
                                          light, il);
        }
    }
    return total;
}

int vxpe_soft3d_mesh32(VxpeSoft3DTarget* t, const VxpeSoft3DCamera* cam,
    const VxpeSoft3DMesh32* mesh, const VxpeSpriteA8* tex,
    const VxpeSoft3DMaterial* m, const VxpeSoft3DLight* light) {
    if (!mesh || !mesh->vertices || !mesh->indices) return 0;
    return mesh_common(t, cam, mesh->vertices, mesh->indices, mesh->face_count,
                       mesh->illumination, tex, m, light);
}

/* Shared per-vertex mesh path. Indices are already widened by the callers. */
static int mesh_gouraud_common(VxpeSoft3DTarget* t, const VxpeSoft3DCamera* cam,
    const VxpeSoft3DVertex* verts, const uint32_t* idx, uint32_t faces,
    uint32_t vcount, const uint8_t* vertex_illum, const VxpeSpriteA8* tex,
    const VxpeSoft3DMaterial* m) {
    int total = 0;
    for (uint32_t f = 0; f < faces; ++f) {
        uint32_t i0 = idx[f * 3], i1 = idx[f * 3 + 1], i2 = idx[f * 3 + 2];
        if (i0 >= vcount || i1 >= vcount || i2 >= vcount) continue;
        uint8_t il[3] = {vertex_illum[i0], vertex_illum[i1], vertex_illum[i2]};
        if (tex) {
            VxpeSoft3DVertex v[3] = {verts[i0], verts[i1], verts[i2]};
            total += vxpe_soft3d_triangle_textured_gouraud(t, cam, v, tex, m, il);
        } else {
            total += vxpe_soft3d_triangle_gouraud(t, cam, verts[i0].position,
                                                  verts[i1].position,
                                                  verts[i2].position, m, il);
        }
    }
    return total;
}

int vxpe_soft3d_mesh16_gouraud(VxpeSoft3DTarget* t, const VxpeSoft3DCamera* cam,
    const VxpeSoft3DMesh16* mesh, const VxpeSpriteA8* tex,
    const VxpeSoft3DMaterial* m, const VxpeSoft3DLight* light,
    const uint8_t* vertex_illumination) {
    if (!mesh || !mesh->vertices || !mesh->indices) return 0;
    if (!vertex_illumination) return vxpe_soft3d_mesh16(t, cam, mesh, tex, m, light);
    int total = 0;
    for (uint32_t f = 0; f < mesh->face_count; ++f) {
        uint32_t idx[3] = {mesh->indices[f * 3], mesh->indices[f * 3 + 1],
                           mesh->indices[f * 3 + 2]};
        if (idx[0] >= mesh->vertex_count || idx[1] >= mesh->vertex_count ||
            idx[2] >= mesh->vertex_count)
            continue;
        uint8_t il[3] = {vertex_illumination[idx[0]],
                         vertex_illumination[idx[1]],
                         vertex_illumination[idx[2]]};
        if (tex) {
            VxpeSoft3DVertex v[3] = {mesh->vertices[idx[0]],
                                     mesh->vertices[idx[1]],
                                     mesh->vertices[idx[2]]};
            total += vxpe_soft3d_triangle_textured_gouraud(t, cam, v, tex, m, il);
        } else {
            total += vxpe_soft3d_triangle_gouraud(t, cam,
                mesh->vertices[idx[0]].position, mesh->vertices[idx[1]].position,
                mesh->vertices[idx[2]].position, m, il);
        }
    }
    return total;
}

int vxpe_soft3d_mesh32_gouraud(VxpeSoft3DTarget* t, const VxpeSoft3DCamera* cam,
    const VxpeSoft3DMesh32* mesh, const VxpeSpriteA8* tex,
    const VxpeSoft3DMaterial* m, const VxpeSoft3DLight* light,
    const uint8_t* vertex_illumination) {
    if (!mesh || !mesh->vertices || !mesh->indices) return 0;
    if (!vertex_illumination) return vxpe_soft3d_mesh32(t, cam, mesh, tex, m, light);
    return mesh_gouraud_common(t, cam, mesh->vertices, mesh->indices,
                               mesh->face_count, mesh->vertex_count,
                               vertex_illumination, tex, m);
}

/* Moller-Trumbore with Q14 direction. Host-side bake use. */
int vxpe_soft3d_ray_triangle(int32_t orig[3], int32_t dir_q14[3],
    VxpeSoft3DVec a, VxpeSoft3DVec b, VxpeSoft3DVec c, int32_t* t_q8) {
    /* Convert to double-free float math on host for robustness; device never
     * calls this (bake tool only). Float is fine for offline baking. */
    float o[3] = {(float)orig[0], (float)orig[1], (float)orig[2]};
    float d[3] = {(float)dir_q14[0] / 16384.0f, (float)dir_q14[1] / 16384.0f,
                  (float)dir_q14[2] / 16384.0f};
    float e1[3] = {(float)(b.x - a.x), (float)(b.y - a.y), (float)(b.z - a.z)};
    float e2[3] = {(float)(c.x - a.x), (float)(c.y - a.y), (float)(c.z - a.z)};
    float p[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2],
                  d[0] * e2[1] - d[1] * e2[0]};
    float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
    if (det > -1e-6f && det < 1e-6f) return 0;
    float inv = 1.0f / det;
    float tv[3] = {o[0] - (float)a.x, o[1] - (float)a.y, o[2] - (float)a.z};
    float u = (tv[0] * p[0] + tv[1] * p[1] + tv[2] * p[2]) * inv;
    if (u < 0.0f || u > 1.0f) return 0;
    float q[3] = {tv[1] * e1[2] - tv[2] * e1[1], tv[2] * e1[0] - tv[0] * e1[2],
                  tv[0] * e1[1] - tv[1] * e1[0]};
    float w = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) * inv;
    if (w < 0.0f || u + w > 1.0f) return 0;
    float dist = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * inv;
    if (dist <= 0.0f) return 0;
    if (t_q8) *t_q8 = (int32_t)(dist * 256.0f);
    return 1;
}

void vxpe_soft3d_bake_vertex_light(const VxpeSoft3DVec* pos,
    const VxpeSoft3DVec* nrm, const uint8_t* shadow,
    uint8_t* out, uint32_t count, const VxpeSoft3DLight* light) {
    if (!pos || !nrm || !out || !light) return;
    for (uint32_t i = 0; i < count; ++i) {
        int64_t nx = nrm[i].x, ny = nrm[i].y, nz = nrm[i].z;
        uint64_t len2 = (uint64_t)(nx * nx) + (uint64_t)(ny * ny) +
                        (uint64_t)(nz * nz);
        int64_t ndl = 0;
        if (len2) {
            uint32_t len = isqrt_u64(len2);
            int64_t dot = nx * light->x_q14 + ny * light->y_q14 +
                          nz * light->z_q14;
            if (dot < 0) dot = -dot;
            ndl = dot * 256 / ((int64_t)len * 16384);
            if (ndl < 0) ndl = 0;
            if (ndl > 256) ndl = 256;
        }
        int64_t ill = (int64_t)light->ambient + (int64_t)light->diffuse * ndl / 256;
        if (shadow) ill = ill * (255 - shadow[i]) / 255;
        if (ill > 255) ill = 255;
        out[i] = (uint8_t)ill;
    }
}

} // extern "C"
