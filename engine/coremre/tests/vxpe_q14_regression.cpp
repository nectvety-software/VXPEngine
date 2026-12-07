/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * Regression gate for VxpFixedQ14 - the integer trigonometry and 3x3 matrix math
 * a renderer needs on a target with no FPU.
 *
 * Three things are guarded here, in the order they were settled:
 *
 *   1. The shipped table is the table the generator writes. tools/generate_q14_table.py
 *      derives 256 Q14 entries from a five-term integer Taylor series and stores
 *      them in src/graphics/Q14SinTable.inc; build_table() below restates that
 *      same arithmetic without libm and compares bit for bit, so a hand-edited
 *      .inc, a truncated series or a changed rounding shows up as a disagreement
 *      between two independent transcriptions rather than as a picture that looks
 *      slightly wrong.
 *   2. The accuracy figures the header quotes are measured here against libm, and
 *      the bound is *tight enough to fail on the variant that was rejected*. The
 *      attached VXP Graphics Kit (third_party/vxp-graphics-kit/snippets/vxp_q14.h)
 *      and examples/SpinCube3D/src/main.c:57-92 both build the same three-term
 *      table; reports/q14-fixed-point/summary.json records it at 48.74/16384 with
 *      four equal entries at the peak. test_accuracy() rebuilds that table and
 *      asserts it breaches the shipped bound, so the gate cannot be passed by a
 *      regression to three terms.
 *   3. The matrices behave like rotations: exact at the cardinal angles, identity
 *      at zero, orthonormal and length-preserving within a measured tolerance,
 *      usable with `out` aliasing an input, and inert on NULL.
 */
#include "graphics/VxpFixedQ14.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    if (ok) {
        return;
    }
    ++g_failures;
    std::printf("FAIL: %s\n", what);
    std::fflush(stdout);
}

constexpr int kEntries = 256;
/* Measured by tools/generate_q14_table.py -> reports/q14-fixed-point/summary.json:
 * 2.3/16384 interpolated, 0.76/16384 per entry. The bounds carry a little
 * headroom for a compiler that folds the interpolation differently, and are far
 * below the 48.74 the three-term series measures. */
constexpr double kMaxInterpolatedError = 4.0;
constexpr double kMaxEntryError = 1.5;

/* tools/generate_q14_table.py's series, restated. terms == 3 reproduces the kit
 * snippet and examples/SpinCube3D; terms == 5 reproduces the shipped table and
 * examples/Soft3DShowcase/src/mesh.cpp:12-38. */
void build_table(int terms, int16_t* table) {
    int32_t octant[65];
    for (int k = 0; k <= 64; ++k) {
        const int32_t x = (k * 102944) >> 6; /* (pi/2) in Q16, split into 64 */
        const int32_t x2 = static_cast<int32_t>((static_cast<int64_t>(x) * x) >> 16);
        const int32_t x3 = static_cast<int32_t>((static_cast<int64_t>(x2) * x) >> 16);
        const int32_t x5 = static_cast<int32_t>((static_cast<int64_t>(x2) * x3) >> 16);
        int32_t s = x - x3 / 6 + x5 / 120;
        if (terms >= 5) {
            const int32_t x7 = static_cast<int32_t>((static_cast<int64_t>(x2) * x5) >> 16);
            const int32_t x9 = static_cast<int32_t>((static_cast<int64_t>(x2) * x7) >> 16);
            s = s - x7 / 5040 + x9 / 362880;
        }
        octant[k] = s < 0 ? 0 : (s > 65536 ? 65536 : s);
    }
    for (int k = 0; k < 64; ++k) {
        const int32_t rising = (octant[k] * 16384 + 32768) >> 16;
        const int32_t falling = (octant[64 - k] * 16384 + 32768) >> 16;
        table[k] = static_cast<int16_t>(rising);
        table[64 + k] = static_cast<int16_t>(falling);
        table[128 + k] = static_cast<int16_t>(-rising);
        table[192 + k] = static_cast<int16_t>(-falling);
    }
    table[0] = 0;
    table[64] = 16384;
    table[128] = 0;
    table[192] = -16384;
}

double exact_sin(int angle) {
    return std::sin(angle * 2.0 * 3.14159265358979323846 / 65536.0) * 16384.0;
}

/* The core's own lookup applied to a candidate table, so the shipped path and a
 * rejected variant are measured the same way. */
int32_t table_sin(const int16_t* table, uint16_t angle) {
    const int index = angle >> 8;
    const int32_t frac = angle & 255;
    const int32_t s0 = table[index];
    const int32_t s1 = table[(index + 1) & 255];
    return s0 + (((s1 - s0) * frac) >> 8);
}

double max_interpolated_error(const int16_t* table) {
    double worst = 0.0;
    for (int angle = 0; angle < 65536; ++angle) {
        const double error = std::fabs(table_sin(table, static_cast<uint16_t>(angle))
                                       - exact_sin(angle));
        if (error > worst) {
            worst = error;
        }
    }
    return worst;
}

double max_entry_error(const int16_t* table) {
    double worst = 0.0;
    for (int i = 0; i < kEntries; ++i) {
        const double error = std::fabs(table[i] - exact_sin(i * 256));
        if (error > worst) {
            worst = error;
        }
    }
    return worst;
}

/* Consecutive entries sitting at the peak: the rotation stops advancing while the
 * angle keeps moving, which is the visible defect of a truncated series. */
int plateau_at_peak(const int16_t* table) {
    int run = 1;
    for (int i = 64; i > 0; --i) {
        if (table[i] != table[i - 1]) {
            break;
        }
        ++run;
    }
    return run;
}

void test_table_is_the_generated_one() {
    int16_t derived[kEntries];
    build_table(5, derived);
    check(std::memcmp(derived, vxpe_q14_sin_table, sizeof(derived)) == 0,
          "the shipped table is bit-for-bit the five-term series the generator writes");
    check(vxpe_q14_sin_table[0] == 0 && vxpe_q14_sin_table[64] == 16384 &&
              vxpe_q14_sin_table[128] == 0 && vxpe_q14_sin_table[192] == -16384,
          "the four cardinal entries are exact, not merely close");
}

void test_accuracy() {
    int16_t three_term[kEntries];
    build_table(3, three_term);

    const double shipped_interp = max_interpolated_error(vxpe_q14_sin_table);
    const double shipped_entry = max_entry_error(vxpe_q14_sin_table);
    const double rejected_interp = max_interpolated_error(three_term);
    std::printf("q14 sin: interpolated max error %.2f/16384, entry max error "
                "%.2f/16384 (three-term variant %.2f/16384)\n",
                shipped_interp, shipped_entry, rejected_interp);

    check(shipped_interp <= kMaxInterpolatedError,
          "the interpolated lookup stays inside the measured bound over all 65536 angles");
    check(shipped_entry <= kMaxEntryError,
          "no single table entry is further than the measured bound from 16384*sin");
    /* The sensitivity half of the gate: the rejected series has to breach the
     * bound, or the bound above would be decoration. */
    check(rejected_interp > kMaxInterpolatedError,
          "the three-term series the kit ships breaches that bound (so the bound bites)");
    check(plateau_at_peak(three_term) >= 2,
          "and it plateaus at the peak, which is what stalls a rotation near 90 degrees");
    check(plateau_at_peak(vxpe_q14_sin_table) == 1,
          "the shipped table has no plateau: every entry up to the peak is distinct");

    /* The lookup agrees with the table wherever the angle lands on an entry, so
     * the interpolation is what the error budget describes and nothing else. */
    for (int i = 0; i < kEntries; ++i) {
        if (vxpe_q14_sin(static_cast<uint16_t>(i * 256)) != vxpe_q14_sin_table[i]) {
            check(false, "an angle on a table entry returns that entry unchanged");
            break;
        }
    }
}

void test_symmetry_and_range() {
    int32_t min_value = 1 << 30;
    int32_t max_value = -(1 << 30);
    int32_t worst_half_turn = 0;
    int32_t worst_odd = 0;
    for (int angle = 0; angle < 65536; angle += 37) {
        const uint16_t a = static_cast<uint16_t>(angle);
        const int32_t s = vxpe_q14_sin(a);
        const int32_t c = vxpe_q14_cos(a);
        if (s < min_value) min_value = s;
        if (s > max_value) max_value = s;
        if (c < min_value) min_value = c;
        if (c > max_value) max_value = c;
        check(c == vxpe_q14_sin(static_cast<uint16_t>(a + VXPE_Q14_QUARTER)),
              "cos(a) is sin(a + a quarter turn)");
        /* Both laws hold to within one unit and not exactly, and that is the
         * interpolation rather than the table: table[i + 128] is -table[i] by
         * construction, but `(delta * frac) >> 8` floors, so the mirrored angle
         * can land one unit the other side of the same step. A renderer sees
         * 1/16384 of a unit; a test that demanded exactness would be demanding a
         * divide. */
        const int32_t half_turn = vxpe_q14_sin(static_cast<uint16_t>(a + 32768)) + s;
        const int32_t odd = vxpe_q14_sin(static_cast<uint16_t>(0 - a)) + s;
        if (std::abs(half_turn) > worst_half_turn) worst_half_turn = std::abs(half_turn);
        if (std::abs(odd) > worst_odd) worst_odd = std::abs(odd);
        if (g_failures != 0) {
            break; /* one broken law is enough; the loop would print 1700 more */
        }
    }
    check(worst_half_turn <= 1, "sin(a + half a turn) is -sin(a) to within one Q14 unit");
    check(worst_odd <= 1, "sin(-a) is -sin(a) to within one Q14 unit, across the wrap");
    check(min_value >= -VXPE_Q14_ONE && max_value <= VXPE_Q14_ONE,
          "every value fits the Q14 unit range, so it narrows to int16_t safely");
    check(vxpe_q14_sin(0) == 0 && vxpe_q14_sin(VXPE_Q14_QUARTER) == VXPE_Q14_ONE &&
              vxpe_q14_sin(32768) == 0 && vxpe_q14_sin(49152) == -VXPE_Q14_ONE,
          "sin is exact at 0, 90, 180 and 270 degrees");
    check(vxpe_q14_cos(0) == VXPE_Q14_ONE && vxpe_q14_cos(VXPE_Q14_QUARTER) == 0 &&
              vxpe_q14_cos(32768) == -VXPE_Q14_ONE && vxpe_q14_cos(49152) == 0,
          "cos is exact at 0, 90, 180 and 270 degrees");

    /* Monotone in each quadrant, rising 0->90 and 270->360, falling 90->180 and
     * 180->270. Strictness cannot be asked for: within about 0.4 degrees of a
     * peak the exact sine is inside one Q14 unit of the extremum, so the correctly
     * rounded answer is flat there too. What the gate does ask is that the flat
     * spot is no longer than that resolution limit allows - 163 angles share the
     * rounded peak value - which is exactly the property the rejected three-term
     * table loses for a different reason: its series overshoots, the clamp bites,
     * and four *table* entries come out identical. */
    bool monotone = true;
    for (int angle = 0; angle + 1 < 65536; ++angle) {
        const int32_t now = vxpe_q14_sin(static_cast<uint16_t>(angle));
        const int32_t next = vxpe_q14_sin(static_cast<uint16_t>(angle + 1));
        const bool rising = angle < 16384 || angle >= 49152;
        if (rising ? (next < now) : (next > now)) {
            monotone = false;
            std::printf("FAIL detail: monotonicity breaks at angle %d (%d -> %d)\n",
                        angle, static_cast<int>(now), static_cast<int>(next));
            break;
        }
    }
    check(monotone, "sin is monotone within every quadrant");

    int longest_run = 1;
    int run = 1;
    for (int angle = 1; angle < 65536; ++angle) {
        if (vxpe_q14_sin(static_cast<uint16_t>(angle))
            == vxpe_q14_sin(static_cast<uint16_t>(angle - 1))) {
            ++run;
        } else {
            if (run > longest_run) longest_run = run;
            run = 1;
        }
    }
    std::printf("q14 sin: longest run of equal outputs %d angles (%.2f deg), "
                "resolution limit at the peak is 163\n",
                longest_run, longest_run * 360.0 / 65536.0);
    check(longest_run <= 163,
          "no flat spot is longer than Q14 resolution at the peak allows");
}

void test_macros() {
    check(VXPE_Q14_ONE == 16384, "Q14 unity is 16384");
    check(VXPE_Q14_QUARTER == 16384, "a quarter turn is 16384 angle units");
    check(VXPE_Q14_DEG(0) == 0 && VXPE_Q14_DEG(45) == 8192 &&
              VXPE_Q14_DEG(90) == 16384 && VXPE_Q14_DEG(180) == 32768 &&
              VXPE_Q14_DEG(270) == 49152,
          "whole degrees land on their exact 16-bit angles");
    check(VXPE_Q14_DEG(360) == 0, "360 degrees wraps to zero instead of overflowing");
    check(VXPE_Q14_DEG(-90) == 49152, "a negative degree wraps the same way the runtime does");
    check(VXPE_Q14_DEG(23) == 4187, "23 degrees truncates to 4187 (23.4 would be 4260)");
    /* The macro has to stay a constant expression, or a static axial tilt in a
     * sample would stop compiling. */
    static const uint16_t kTilt = VXPE_Q14_DEG(23);
    check(kTilt == 4187, "VXPE_Q14_DEG is usable in a static initializer");
}

void test_isqrt() {
    check(vxpe_q14_isqrt(0) == 0, "isqrt(0) is 0");
    check(vxpe_q14_isqrt(1) == 1 && vxpe_q14_isqrt(2) == 1 && vxpe_q14_isqrt(3) == 1,
          "isqrt floors below the next square");
    check(vxpe_q14_isqrt(4) == 2 && vxpe_q14_isqrt(65535) == 255 &&
              vxpe_q14_isqrt(65536) == 256,
          "isqrt is exact on squares");
    check(vxpe_q14_isqrt(0xFFFFFFFFu) == 65535, "isqrt of the 32-bit maximum is 65535");

    /* floor-exact over a sweep that hits every square and both of its neighbours
     * up to 1024^2, then a coarse stride across the rest of the range - the same
     * check the kit's tests/test_q14.c runs, widened to the boundary cases. The
     * comparison widens to 64 bits because (65535 + 1)^2 is exactly one past the
     * 32-bit maximum. */
    bool floor_exact = true;
    for (uint32_t root = 0; root < 1024 && floor_exact; ++root) {
        const uint32_t square = root * root;
        const uint32_t probes[3] = {square - 1, square, square + 1};
        for (int i = (root == 0 ? 1 : 0); i < 3; ++i) {
            const uint64_t r = vxpe_q14_isqrt(probes[i]);
            if (r * r > probes[i] || (r + 1) * (r + 1) <= probes[i]) {
                floor_exact = false;
            }
        }
    }
    check(floor_exact, "isqrt is the floor of the square root at every square boundary");
    for (uint64_t value = 0; value <= 0xFFFFFFFFu; value += 4093) {
        const uint32_t v = static_cast<uint32_t>(value);
        const uint64_t r = vxpe_q14_isqrt(v);
        if (r * r > v || (r + 1) * (r + 1) <= v) {
            floor_exact = false;
            std::printf("FAIL detail: isqrt(%u) = %u\n", v, static_cast<unsigned>(r));
            break;
        }
    }
    check(floor_exact, "isqrt is the floor of the square root across the whole 32-bit range");
}

void test_matrices() {
    int32_t identity[9];
    int32_t m[9];
    int32_t n[9];
    int32_t out[3];

    vxpe_q14_rot_x(0, identity);
    for (int i = 0; i < 9; ++i) {
        const int32_t want = (i % 4 == 0) ? VXPE_Q14_ONE : 0;
        if (identity[i] != want) {
            check(false, "rot_x(0) is the identity matrix");
            break;
        }
    }
    vxpe_q14_rot_y(0, m);
    check(std::memcmp(m, identity, sizeof(m)) == 0, "rot_y(0) is the identity matrix");
    vxpe_q14_rot_z(0, m);
    check(std::memcmp(m, identity, sizeof(m)) == 0, "rot_z(0) is the identity matrix");

    /* The kit's own acceptance case, tightened: with cos(90) exactly zero in the
     * table the answer is exact, so the +/-20 it allowed is not needed. */
    vxpe_q14_rot_y(VXPE_Q14_DEG(90), m);
    vxpe_q14_mat3_apply(m, 1000, 0, 0, out);
    std::printf("q14 rot_y(90) maps (1000,0,0) to (%d,%d,%d)\n",
                static_cast<int>(out[0]), static_cast<int>(out[1]),
                static_cast<int>(out[2]));
    check(out[0] == 0 && out[1] == 0 && out[2] == -1000,
          "rot_y(90) sends +X to -Z exactly, in the handedness the samples use");

    vxpe_q14_rot_x(VXPE_Q14_DEG(90), m);
    vxpe_q14_mat3_apply(m, 0, 1000, 0, out);
    check(out[0] == 0 && out[1] == 0 && out[2] == 1000,
          "rot_x(90) sends +Y to +Z");
    vxpe_q14_rot_z(VXPE_Q14_DEG(90), m);
    vxpe_q14_mat3_apply(m, 1000, 0, 0, out);
    check(out[0] == 0 && out[1] == 1000 && out[2] == 0,
          "rot_z(90) sends +X to +Y");

    /* Orthonormality and length preservation, at the angles a game actually uses
     * rather than only the exact ones. Tolerance is measured, not guessed: the
     * print below is what the numbers in docs/FIXED_POINT_GRAPHICS.md cite. */
    int32_t worst_orthogonal = 0;
    int32_t worst_length = 0;
    const uint16_t angles[6] = {VXPE_Q14_DEG(1), VXPE_Q14_DEG(23), VXPE_Q14_DEG(45),
                                VXPE_Q14_DEG(137), VXPE_Q14_DEG(240),
                                VXPE_Q14_DEG(359)};
    const int32_t probes[4][3] = {{1000, 0, 0}, {0, 640, 0}, {0, 0, 640},
                                  {300, -450, 700}};
    for (int axis = 0; axis < 3; ++axis) {
        for (int a = 0; a < 6; ++a) {
            if (axis == 0) vxpe_q14_rot_x(angles[a], m);
            else if (axis == 1) vxpe_q14_rot_y(angles[a], m);
            else vxpe_q14_rot_z(angles[a], m);

            /* m * m^T, written into n. */
            int32_t transposed[9];
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) {
                    transposed[i * 3 + j] = m[j * 3 + i];
                }
            }
            vxpe_q14_mat3_mul(m, transposed, n);
            for (int i = 0; i < 3; ++i) {
                for (int j = 0; j < 3; ++j) {
                    const int32_t want = (i == j) ? VXPE_Q14_ONE : 0;
                    const int32_t delta = n[i * 3 + j] - want;
                    const int32_t magnitude = delta < 0 ? -delta : delta;
                    if (magnitude > worst_orthogonal) {
                        worst_orthogonal = magnitude;
                    }
                }
            }

            for (int p = 0; p < 4; ++p) {
                vxpe_q14_mat3_apply(m, probes[p][0], probes[p][1], probes[p][2], out);
                const uint32_t before = static_cast<uint32_t>(
                    probes[p][0] * probes[p][0] + probes[p][1] * probes[p][1] +
                    probes[p][2] * probes[p][2]);
                const uint32_t after = static_cast<uint32_t>(
                    out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
                const int32_t delta = static_cast<int32_t>(vxpe_q14_isqrt(after))
                                      - static_cast<int32_t>(vxpe_q14_isqrt(before));
                const int32_t magnitude = delta < 0 ? -delta : delta;
                if (magnitude > worst_length) {
                    worst_length = magnitude;
                }
            }
        }
    }
    std::printf("q14 matrices: worst |m*m^T - I| %d/16384, worst length drift %d unit\n",
                static_cast<int>(worst_orthogonal), static_cast<int>(worst_length));
    check(worst_orthogonal <= 12,
          "every rotation stays orthonormal within the measured tolerance");
    check(worst_length <= 2,
          "and preserves vector length within one or two world units");

    /* Composition: two rotations about the same axis add, which is the property a
     * per-frame spin relies on. */
    int32_t composed[9];
    int32_t single[9];
    int32_t left[3];
    int32_t right[3];
    vxpe_q14_rot_z(VXPE_Q14_DEG(40), m);
    vxpe_q14_rot_z(VXPE_Q14_DEG(50), n);
    vxpe_q14_mat3_mul(m, n, composed);
    vxpe_q14_rot_z(VXPE_Q14_DEG(90), single);
    vxpe_q14_mat3_apply(composed, 700, -200, 50, left);
    vxpe_q14_mat3_apply(single, 700, -200, 50, right);
    check(std::abs(left[0] - right[0]) <= 2 && std::abs(left[1] - right[1]) <= 2 &&
              std::abs(left[2] - right[2]) <= 2,
          "rot_z(40) * rot_z(50) is rot_z(90) on a real vector");

    /* `out` may alias an input, because a sample that keeps one matrix per object
     * wants to post-multiply in place. */
    int32_t aliased[9];
    int32_t reference[9];
    vxpe_q14_rot_y(VXPE_Q14_DEG(30), aliased);
    vxpe_q14_rot_y(VXPE_Q14_DEG(30), reference);
    vxpe_q14_rot_x(VXPE_Q14_DEG(15), n);
    vxpe_q14_mat3_mul(aliased, n, aliased);
    vxpe_q14_mat3_mul(reference, n, m);
    check(std::memcmp(aliased, m, sizeof(m)) == 0,
          "mat3_mul accepts an out pointer that aliases its left input");

    /* NULL is inert rather than fatal: a sample that passes an uninitialized
     * pointer must not take the machine down. */
    vxpe_q14_mat3_mul(nullptr, n, m);
    vxpe_q14_mat3_mul(m, nullptr, n);
    vxpe_q14_mat3_mul(m, n, nullptr);
    vxpe_q14_mat3_apply(nullptr, 1, 2, 3, out);
    int32_t untouched[3] = {7, 8, 9};
    vxpe_q14_mat3_apply(m, 1, 2, 3, nullptr);
    vxpe_q14_mat3_apply(m, 1, 2, 3, untouched);
    vxpe_q14_rot_x(VXPE_Q14_DEG(10), nullptr);
    vxpe_q14_rot_y(VXPE_Q14_DEG(10), nullptr);
    vxpe_q14_rot_z(VXPE_Q14_DEG(10), nullptr);
    check(untouched[0] != 7 || untouched[1] != 8 || untouched[2] != 9,
          "a valid out pointer is still written after the NULL calls");
}

/* Evidence for migrating the samples that hand-roll this table: at every index
 * where the core and SpinCube3D's three-term table disagree, the core has to be
 * the closer of the two. If that ever stops holding, the migration argument in
 * docs/FIXED_POINT_GRAPHICS.md stops holding with it. */
void test_against_the_sample_table() {
    int16_t sample[kEntries];
    build_table(3, sample);
    int differing = 0;
    int32_t worst_gap = 0;
    bool core_never_worse = true;
    for (int i = 0; i < kEntries; ++i) {
        const double exact = exact_sin(i * 256);
        const double core_error = std::fabs(vxpe_q14_sin_table[i] - exact);
        const double sample_error = std::fabs(sample[i] - exact);
        if (sample[i] != vxpe_q14_sin_table[i]) {
            ++differing;
            const int32_t gap = std::abs(static_cast<int>(sample[i])
                                         - static_cast<int>(vxpe_q14_sin_table[i]));
            if (gap > worst_gap) {
                worst_gap = gap;
            }
        }
        if (core_error > sample_error) {
            core_never_worse = false;
        }
    }
    std::printf("q14 vs SpinCube3D's table: %d of %d entries differ, largest gap "
                "%d/16384, core closer or equal at every index\n",
                differing, kEntries, static_cast<int>(worst_gap));
    check(differing > 0, "the core table is not the sample's three-term table");
    check(core_never_worse, "and it is never further from libm than the sample's is");
}

} /* namespace */

int main() {
    test_table_is_the_generated_one();
    test_accuracy();
    test_symmetry_and_range();
    test_macros();
    test_isqrt();
    test_matrices();
    test_against_the_sample_table();
    if (g_failures == 0) {
        std::printf("PASS_ALL vxpe_q14_regression\n");
        return 0;
    }
    std::printf("FAILURES %d\n", g_failures);
    return 1;
}
