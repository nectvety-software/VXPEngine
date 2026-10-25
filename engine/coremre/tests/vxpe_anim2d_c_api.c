/*
 * C99 gate for VxpAnim2D.
 *
 * Compiled as C99, not C++: the default C game template includes
 * graphics/VxpAnim2D.h, declares a VxpeAnimClip with tags and a mode on the stack,
 * and drives it from a tick handler. rx_struct_surface() builds one clip
 * positionally - in declaration order, the way a generated .h atlas table does -
 * and another field by field, then compares them member for member and the new
 * fields' offsets against the old ones', so a header that stops parsing as C, a
 * field inserted in the middle of VxpeAnimClip, or an appended field that moves
 * loop or ping_pong fails here rather than in someone's release build.
 *
 * The expectations are a second transcription, written as different arithmetic and
 * a different route to the same cursor from the C++ regression on purpose:
 *
 *   - the duration scale is a split product, (base/256)*mult + ((base%256)*mult)/256,
 *     which is the core's (base*mult) >> 8 exactly - 255 multiples of the high byte
 *     plus the low byte's own quotient - and is derived without ever forming the
 *     wide product the core forms, let alone shifting it;
 *   - the visit order is a triangle wave, n-1 - |n-1 - (k mod 2n-2)|, where the core
 *     carries a direction byte and flips it at the ends. Nothing here reads
 *     state->direction, so a reversal that only looks right while the direction is
 *     what the code just set disagrees with a closed form;
 *   - the cursor is reached by feeding exactly one frame's duration per call, frame
 *     by frame, and the deltas themselves come from the split product above. A core
 *     whose duration and whose advance disagree by one tick cannot both agree with
 *     this: the delta it is handed is not the one it computes. A second route then
 *     delivers the same total time as one delta and has to land on the same cursor;
 *   - the onion falloff is a count of subtractions AND the two-sided identity of the
 *     floor - q = opacity/i if and only if q*i <= opacity < (q+1)*i - checked for
 *     every layer, neither of which is a divide;
 *   - the onion offset is walked one frame at a time from the current frame, falling
 *     off the sheet when a step leaves it, instead of computed as current +- layer;
 *   - the tints are RGB565 words parsed back into their three fields: red past is
 *     31/0/0, blue future 0/0/31, neutral 31/63/31.
 *
 * Failure codes stay under 256 and identify the LAW, not the arm: a git-bash `$?`
 * masks the exit status to eight bits. The sweeping loops write their setting into
 * g_ctx and rx_finish() prints "FAIL code=NN ctx=MM" on stdout, which
 * reports/harness_mutation_gate.py reads. The map:
 *
 *   10..13  the struct surface (10 the offsets and the positional build, 11 a
 *           zeroed clip is the legacy clip, 12 the tag's own shape, 13 every entry
 *           point's null refusals)
 *   20..21  tag lookup by exact bytes, and the table's indexing
 *   30..32  region resolution (30 the clamped far end, 31 the refusals, 32 the
 *           table's total width)
 *   40..42  the duration law (40 table, flat time, one-tick floor and range, 41 the
 *           split-product scale over every frame, 42 hand literals and saturation)
 *   50..53  the cursor (50 the visit order one duration at a time, 51 the same time
 *           as one delta, 52 the remainder left on the clock, 53 the period of a
 *           wrapping cursor and its minimality)
 *   54      the one-frame and off-region rules
 *   55      switching regions snaps instead of rewinding
 *   60..61  legacy equivalence, and the dispatcher honouring mode and scale
 *   70..72  the onion law (70 the walked offset, 71 the subtractive falloff and its
 *           floor identity, 72 the tints as parsed channels)
 *   80..82  the onion blit (80 the refusals, 81 the operation's fields, 82 the real
 *           draw against a hand-built one, plus the layer counts at both ends)
 */
#include "graphics/VxpAnim2D.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_ctx;

static int rx_finish(int code) {
    if (code != 0) {
        /* stdout, because reports/harness_mutation_gate.py reads the first FAIL line
         * out of the run's stdout and records it in mutation.json; the code names the
         * law and this line names the arm that broke. */
        printf("FAIL code=%d ctx=%d\n", code, g_ctx);
        fflush(stdout);
    }
    return code;
}

/* ------------------------------------------------------------------- fixtures */

#define RFRAMES 8

/* Uneven on purpose - two short, a long, two short, a very long, two short. A law
 * that only holds when every frame lasts the same time breaks within three frames
 * of the wrap. */
static const uint16_t RDUR[RFRAMES] = {40, 40, 80, 40, 40, 160, 40, 40};

static VxpeRectI rrects[RFRAMES];

/* idle 0..2, walk 3..5, attack 6..7, tail whose `to` runs off the sheet, a tag with
 * no name, and the empty name - which is a name. */
static VxpeAnimTag rtags[] = {
    {"idle", 0, 2},
    {"walk", 3, 5},
    {"attack", 6, 7},
    {"tail", 4, 99},
    {NULL, 1, 3},
    {"", 0, 0}
};
#define RTAGS ((int)(sizeof(rtags) / sizeof(rtags[0])))

static VxpeAnimClip rx_clip(uint8_t mode, uint16_t scale, uint8_t loop,
                            uint8_t ping_pong) {
    VxpeAnimClip c;
    memset(&c, 0, sizeof c);
    c.frames = rrects;
    c.durations_ms = RDUR;
    c.frame_count = RFRAMES;
    c.frame_ms = 40;
    c.loop = loop;
    c.ping_pong = ping_pong;
    c.tags = rtags;
    c.tag_count = (uint16_t)RTAGS;
    c.duration_scale_q8 = scale;
    c.mode = mode;
    return c;
}

/* The same eight frames at one flat 10 ms, for the arms where the shape matters and
 * the arithmetic should be trivial to state. */
static VxpeAnimClip rx_flat(uint8_t mode, uint16_t scale) {
    VxpeAnimClip c = rx_clip(mode, scale, 0, 0);
    c.durations_ms = NULL;
    c.frame_ms = 10;
    return c;
}

/* ------------------------------------------------- the second arithmetic */

static int rx_iabs(int v) { return v < 0 ? -v : v; }

/* The core's base time for one frame, read the way the header says: the table when
 * there is one, frame_ms otherwise, an index past the sheet reading frame zero, and
 * a zero time reading one tick. */
static int rx_base(const VxpeAnimClip* c, int frame) {
    int base;
    int idx = (frame >= 0 && frame < (int)c->frame_count) ? frame : 0;
    base = c->durations_ms ? (int)c->durations_ms[idx] : (int)c->frame_ms;
    return base > 0 ? base : 1;
}

/* (base * mult) / 256 as two products and one small divide. The high byte of base
 * contributes whole multiples of the multiplier; the low byte contributes its own
 * quotient. Equal to the core's shift of the wide product, formed without it. */
static int rx_scaled(int base, int mult) {
    int q = (base / 256) * mult + ((base % 256) * mult) / 256;
    if (q <= 0) q = 1;
    if (q > 65535) q = 65535;
    return q;
}

static int rx_dur(const VxpeAnimClip* c, int frame) {
    const int mult = c->duration_scale_q8 ? (int)c->duration_scale_q8
                                         : VXPE_ANIM_DURATION_UNIT_Q8;
    return rx_scaled(rx_base(c, frame), mult);
}

/* The frame the k-th advance lands on, as a triangle wave rather than a carried
 * direction. Returns the offset from the region's first frame. */
static int rx_visit(int mode, int n, int k) {
    if (n <= 1) return 0;
    if (mode == VXPE_ANIM_MODE_PINGPONG) {
        const int p = k % (2 * n - 2);
        return (n - 1) - rx_iabs((n - 1) - p);
    }
    if (mode == VXPE_ANIM_MODE_CYCLE) {
        return k % n;
    }
    /* ONCE, and every mode id past the named four: forwards to the end and clamp. */
    return k < n ? k : n - 1;
}

static int rx_is_terminal(int mode) {
    return mode != VXPE_ANIM_MODE_CYCLE && mode != VXPE_ANIM_MODE_PINGPONG;
}

/* The period of the visit sequence: 2n-2 for a reversal, n for a wrap, and the
 * clamped terminal cursor has none, which is why rx_visit is not tested as periodic
 * for it. */
static int rx_period(int mode, int n) {
    if (n <= 1) return 1;
    return mode == VXPE_ANIM_MODE_PINGPONG ? 2 * n - 2 : n;
}

/* ----------------------------------------------------------- onion: the walk */

/* The neighbour `layer` steps away, found by walking one frame at a time and
 * falling off the sheet when a step leaves it - not by computing current +- layer
 * and testing the result. */
static int rx_walk_frame(int current, int layer, int future, int frame_count) {
    int at = current;
    int i;
    if (frame_count <= 0 || layer < 1) return -1;
    if (at < 0 || at >= frame_count) return -1;
    for (i = 0; i < layer; ++i) {
        at += future ? 1 : -1;
        if (at < 0 || at >= frame_count) return -1;
    }
    return at;
}

/* opacity/i as a count of subtractions: how many whole layers fit in the opacity. */
static int rx_subtractive_alpha(int layer, int opacity) {
    int q = 0;
    int rem;
    if (layer < 1) return opacity;
    rem = opacity;
    while (rem >= layer) {
        rem -= layer;
        ++q;
    }
    return q;
}

/* ------------------------------------------------------------------ the arms */

static int rx_struct_surface(void) {
    /* Positional build, in declaration order, which is what a generated atlas table
     * writes; then the same clip field by field. Both are compiled here as C. */
    VxpeAnimClip by_pos = {
        rrects, RDUR, RFRAMES, 40, 1, 0, rtags, RTAGS, 512,
        VXPE_ANIM_MODE_PINGPONG, 0
    };
    VxpeAnimClip by_field;
    VxpeOnionSkin skin = {2, 3, 153, 1};
    VxpeAnimState state;
    VxpeAnimTag tag = {"walk", 3, 5};
    int same;

    memset(&by_field, 0, sizeof by_field);
    by_field.frames = rrects;
    by_field.durations_ms = RDUR;
    by_field.frame_count = RFRAMES;
    by_field.frame_ms = 40;
    by_field.loop = 1;
    by_field.ping_pong = 0;
    by_field.tags = rtags;
    by_field.tag_count = RTAGS;
    by_field.duration_scale_q8 = 512;
    by_field.mode = VXPE_ANIM_MODE_PINGPONG;
    by_field.spare = 0;

    g_ctx = 1;
    if (by_pos.frames != by_field.frames) return 10;
    if (by_pos.durations_ms != by_field.durations_ms) return 10;
    if (by_pos.frame_count != RFRAMES) return 10;
    if (by_pos.frame_ms != 40) return 10;
    g_ctx = 2;
    if (by_pos.loop != 1 || by_pos.ping_pong != 0) return 10;
    if (by_pos.tags != rtags) return 10;
    if (by_pos.tag_count != RTAGS) return 10;
    g_ctx = 3;
    if (by_pos.duration_scale_q8 != 512) return 10;
    if (by_pos.mode != VXPE_ANIM_MODE_PINGPONG) return 10;
    if (by_pos.spare != 0) return 10;

    /* The order the new fields were appended in: every legacy field before every
     * new one, and the new ones in the order the header lists them. Comparing
     * offsets rather than absolutes keeps this true on both a 32-bit ARM and a
     * 64-bit host build, where the padding before a pointer differs. */
    g_ctx = 4;
    same = offsetof(VxpeAnimClip, frames) < offsetof(VxpeAnimClip, durations_ms)
        && offsetof(VxpeAnimClip, durations_ms) < offsetof(VxpeAnimClip, frame_count)
        && offsetof(VxpeAnimClip, frame_count) < offsetof(VxpeAnimClip, frame_ms)
        && offsetof(VxpeAnimClip, frame_ms) < offsetof(VxpeAnimClip, loop)
        && offsetof(VxpeAnimClip, loop) < offsetof(VxpeAnimClip, ping_pong)
        && offsetof(VxpeAnimClip, ping_pong) < offsetof(VxpeAnimClip, tags)
        && offsetof(VxpeAnimClip, tags) < offsetof(VxpeAnimClip, tag_count)
        && offsetof(VxpeAnimClip, tag_count) < offsetof(VxpeAnimClip, duration_scale_q8)
        && offsetof(VxpeAnimClip, duration_scale_q8) < offsetof(VxpeAnimClip, mode)
        && offsetof(VxpeAnimClip, mode) < offsetof(VxpeAnimClip, spare);
    if (!same) return 10;

    /* The state gained no field, so a caller's zeroed state is still playable, and
     * the descriptor is four bytes because it is four counters. */
    g_ctx = 5;
    if (sizeof(VxpeOnionSkin) != 4) return 10;
    if (skin.past != 2 || skin.future != 3 || skin.opacity != 153 || skin.blue_red != 1) {
        return 10;
    }
    memset(&state, 0, sizeof state);
    if (state.frame != 0 || state.elapsed_ms != 0 || state.finished != 0) return 10;
    if (state.direction != 0) return 10;
    if (sizeof(VxpeAnimState) != 6) return 10;

    /* A zeroed clip is the clip that existed before this module: no tags, unit
     * scale, legacy cursor. That is what keeps every sample's frame hashes where
     * they are. */
    g_ctx = 6;
    {
        VxpeAnimClip untouched;
        memset(&untouched, 0, sizeof untouched);
        if (untouched.tags != NULL) return 11;
        if (untouched.tag_count != 0) return 11;
        if (untouched.duration_scale_q8 != 0) return 11;
        if (untouched.mode != VXPE_ANIM_MODE_LEGACY) return 11;
    }
    /* A tag is a name and an inclusive, zero-based pair of frame indices; the
     * editor's 1-based 1..4 is {0, 3} here. */
    g_ctx = 7;
    if (tag.from != 3 || tag.to != 5) return 12;
    if (tag.name[0] != 'w' || tag.name[4] != '\0') return 12;
    {
        VxpeAnimTag blank;
        memset(&blank, 0, sizeof blank);
        if (blank.from != 0 || blank.to != 0) return 12;
        if (blank.name != NULL) return 12;
    }
    if (VXPE_ANIM_MODE_COUNT != 4) return 12;
    if (VXPE_ANIM_DURATION_UNIT_Q8 != 256) return 12;
    if (VXPE_ONION_MAX != 8) return 12;

    /* Null refusals at every entry point: public functions, so none of them may
     * read a null, and none of them may report success either. */
    g_ctx = 8;
    {
        VxpeAnimClip c = rx_clip(VXPE_ANIM_MODE_CYCLE, 0, 1, 0);
        VxpeAnimState st;
        VxpeOnionSkin o;
        VxpeBlit565 op;
        uint16_t from = 0, to = 0;
        memset(&st, 0, sizeof st);
        memset(&o, 0, sizeof o);
        o.past = 1; o.future = 1; o.opacity = 153;
        if (vxpe_anim_tag_find(NULL, "idle") != -1) return 13;
        if (vxpe_anim_tag_find(&c, NULL) != -1) return 13;
        if (vxpe_anim_tag_at(NULL, 0) != NULL) return 13;
        if (vxpe_anim_tag_region(NULL, &rtags[0], &from, &to) != 0) return 13;
        if (vxpe_anim_tag_region(&c, NULL, &from, &to) != 0) return 13;
        if (vxpe_anim_tag_region(&c, &rtags[0], NULL, &to) != 0) return 13;
        if (vxpe_anim_tag_region(&c, &rtags[0], &from, NULL) != 0) return 13;
        if (vxpe_anim_frame_duration_ms(NULL, 0) != 1) return 13;
        vxpe_anim_step(NULL, &c, &rtags[0], 40);
        vxpe_anim_step(&st, NULL, &rtags[0], 40);
        if (vxpe_anim_reset_at(NULL, &c, &rtags[0]) != 0) return 13;
        if (vxpe_anim_reset_at(&st, NULL, &rtags[0]) != 0) return 13;
        if (vxpe_onion_alpha(1, NULL) != 0) return 13;
        if (vxpe_onion_tint565(0, NULL) != VXPE_ONION_TINT_NEUTRAL565) return 13;
        if (vxpe_onion_blit(NULL, &o, 4, 1, 0, 0, 0, 0, 0, &op) != 0) return 13;
        if (vxpe_onion_blit(&c, NULL, 4, 1, 0, 0, 0, 0, 0, &op) != 0) return 13;
        if (vxpe_onion_blit(&c, &o, 4, 1, 0, 0, 0, 0, 0, NULL) != 0) return 13;
    }
    return 0;
}

static int rx_tag_lookup(void) {
    const VxpeAnimClip c = rx_clip(VXPE_ANIM_MODE_CYCLE, 0, 0, 0);
    char copy[8];
    int i;

    /* Exact bytes, and the only null-named tag in the table is index 4, so index 4
     * can never be found by name. */
    g_ctx = 0;
    if (vxpe_anim_tag_find(&c, "idle") != 0) return 20;
    if (vxpe_anim_tag_find(&c, "walk") != 1) return 20;
    if (vxpe_anim_tag_find(&c, "attack") != 2) return 20;
    if (vxpe_anim_tag_find(&c, "tail") != 3) return 20;
    if (vxpe_anim_tag_find(&c, "") != 5) return 20;
    g_ctx = 1;
    if (vxpe_anim_tag_find(&c, "Idle") != -1) return 20;
    if (vxpe_anim_tag_find(&c, "wal") != -1) return 20;
    if (vxpe_anim_tag_find(&c, "walks") != -1) return 20;
    if (vxpe_anim_tag_find(&c, "walk ") != -1) return 20;
    if (vxpe_anim_tag_find(&c, "ghost") != -1) return 20;
    if (vxpe_anim_tag_find(&c, "nothing") != -1) return 20;
    memcpy(copy, "walk", 5);
    g_ctx = 2;
    if (vxpe_anim_tag_find(&c, copy) != 1) return 20;

    /* Indexing, and the table's own ends. */
    g_ctx = 3;
    if (vxpe_anim_tag_at(&c, 0) != &rtags[0]) return 21;
    if (vxpe_anim_tag_at(&c, (uint16_t)(RTAGS - 1)) != &rtags[RTAGS - 1]) return 21;
    if (vxpe_anim_tag_at(&c, (uint16_t)RTAGS) != NULL) return 21;
    if (vxpe_anim_tag_at(&c, 0xFFFFu) != NULL) return 21;
    {
        VxpeAnimClip bare = c;
        bare.tags = NULL;
        g_ctx = 4;
        if (vxpe_anim_tag_at(&bare, 0) != NULL) return 21;
        if (vxpe_anim_tag_find(&bare, "idle") != -1) return 21;
    }
    /* The bound is the count the descriptor claims, not the length of the array the
     * caller happens to have allocated - the core cannot know the second, and the
     * header documents the first. So a widened count resolves a row past the real
     * table (the address only, never read: one past an array is a valid pointer),
     * and a narrowed one refuses rows that exist and skips them in a search. A
     * caller that lies about its own tag_count gets what it asked for. */
    {
        VxpeAnimClip wide = c;
        VxpeAnimClip narrow = c;
        wide.tag_count = 0xFFFFu;
        narrow.tag_count = 2;
        g_ctx = 5;
        if (vxpe_anim_tag_at(&wide, (uint16_t)(RTAGS - 1)) != &rtags[RTAGS - 1]) {
            return 21;
        }
        if (vxpe_anim_tag_at(&wide, (uint16_t)RTAGS) != rtags + RTAGS) return 21;
        if (vxpe_anim_tag_at(&wide, 0xFFFFu) != NULL) return 21;
        g_ctx = 6;
        if (vxpe_anim_tag_at(&narrow, 1) != &rtags[1]) return 21;
        if (vxpe_anim_tag_at(&narrow, 2) != NULL) return 21;
        if (vxpe_anim_tag_find(&narrow, "attack") != -1) return 21;
        if (vxpe_anim_tag_find(&narrow, "walk") != 1) return 21;
    }
    /* Every name in the table finds its own row, which is the same law as the four
     * literals above but covers all six at once. */
    g_ctx = 7;
    for (i = 0; i < RTAGS; ++i) {
        if (rtags[i].name == NULL) {
            continue;
        }
        g_ctx = i;
        if (vxpe_anim_tag_find(&c, rtags[i].name) != i) return 21;
    }
    return 0;
}

static int rx_region(void) {
    const VxpeAnimClip c = rx_clip(VXPE_ANIM_MODE_CYCLE, 0, 0, 0);
    uint16_t from, to;
    int width = 0, i;

    /* The far end clamps to the last frame and the near end does not move, so a tag
     * written for a taller sheet still plays the frames this one has. */
    g_ctx = 0;
    from = to = 0xFFFFu;
    if (vxpe_anim_tag_region(&c, &rtags[3], &from, &to) != 1) return 30;
    if (from != 4 || to != (uint16_t)(RFRAMES - 1)) return 30;
    g_ctx = 1;
    from = to = 0xFFFFu;
    if (vxpe_anim_tag_region(&c, &rtags[0], &from, &to) != 1) return 30;
    if (from != 0 || to != 2) return 30;
    g_ctx = 2;
    from = to = 0xFFFFu;
    if (vxpe_anim_tag_region(&c, &rtags[4], &from, &to) != 1) return 30;
    if (from != 1 || to != 3) return 30;
    /* A tag that names exactly the last frame resolves to it, and one that names the
     * whole sheet resolves to the whole sheet. */
    g_ctx = 3;
    {
        const VxpeAnimTag last = {"last", (uint16_t)(RFRAMES - 1), 0xFFFFu};
        from = to = 0xFFFFu;
        if (vxpe_anim_tag_region(&c, &last, &from, &to) != 1) return 30;
        if (from != (uint16_t)(RFRAMES - 1) || to != (uint16_t)(RFRAMES - 1)) return 30;
    }
    /* Refusals write nothing into the caller's outputs. */
    g_ctx = 4;
    {
        const VxpeAnimTag beyond = {"beyond", (uint16_t)RFRAMES, (uint16_t)(RFRAMES + 2)};
        const VxpeAnimTag reversed = {"reversed", 5, 2};
        from = to = 0xA5A5u;
        if (vxpe_anim_tag_region(&c, &beyond, &from, &to) != 0) return 31;
        if (from != 0xA5A5u || to != 0xA5A5u) return 31;
        if (vxpe_anim_tag_region(&c, &reversed, &from, &to) != 0) return 31;
        if (from != 0xA5A5u || to != 0xA5A5u) return 31;
    }
    {
        VxpeAnimClip empty = c;
        empty.frame_count = 0;
        g_ctx = 5;
        from = to = 0xA5A5u;
        if (vxpe_anim_tag_region(&empty, &rtags[0], &from, &to) != 0) return 31;
        if (from != 0xA5A5u || to != 0xA5A5u) return 31;
        /* reset_at on a refused tag is a plain reset and reports the refusal. */
        {
            const VxpeAnimTag beyond = {"beyond", (uint16_t)RFRAMES, 0xFFFFu};
            VxpeAnimState st;
            st.frame = 5;
            st.elapsed_ms = 33;
            st.direction = -1;
            st.finished = 1;
            g_ctx = 6;
            if (vxpe_anim_reset_at(&st, &c, &beyond) != 0) return 31;
            if (st.frame != 0 || st.elapsed_ms != 0) return 31;
            if (st.direction != 1 || st.finished != 0) return 31;
            /* ... and on a resolved one it lands on the region's origin. */
            if (vxpe_anim_reset_at(&st, &c, &rtags[1]) != 1) return 31;
            if (st.frame != 3) return 31;
            if (vxpe_anim_reset_at(&st, &c, NULL) != 1) return 31;
            if (st.frame != 0) return 31;
        }
    }
    /* get_size() at AnimationTag.gd:71-72 is to-from+1 after the clamp, summed over
     * the table: 3 + 3 + 2 + 4 + 3 + 1. The name gates lookup, never resolution, so
     * the null-named tag counts. */
    g_ctx = 7;
    for (i = 0; i < RTAGS; ++i) {
        uint16_t a = 0, b = 0;
        if (vxpe_anim_tag_region(&c, &rtags[i], &a, &b)) {
            width += (int)(b - a + 1);
        }
    }
    if (width != 16) return 32;
    /* Each region individually, as literals, so the sum cannot agree by accident. */
    g_ctx = 8;
    {
        const int want[RTAGS] = {3, 3, 2, 4, 3, 1};
        for (i = 0; i < RTAGS; ++i) {
            uint16_t a = 0, b = 0;
            g_ctx = i;
            if (!vxpe_anim_tag_region(&c, &rtags[i], &a, &b)) return 32;
            if ((int)(b - a + 1) != want[i]) return 32;
        }
    }
    return 0;
}

static int rx_duration(void) {
    const VxpeAnimClip table_clip = rx_clip(VXPE_ANIM_MODE_CYCLE, 0, 1, 0);
    VxpeAnimClip flat = rx_clip(VXPE_ANIM_MODE_CYCLE, 0, 1, 0);
    int i;

    /* No scale: the table, verbatim, in both directions of the frame index. */
    g_ctx = 0;
    for (i = 0; i < RFRAMES; ++i) {
        if (vxpe_anim_frame_duration_ms(&table_clip, (uint16_t)i) != RDUR[i]) return 40;
        g_ctx = i;
    }
    /* An index the clip does not have reads frame zero instead of the memory past
     * the caller's array. */
    g_ctx = 1;
    if (vxpe_anim_frame_duration_ms(&table_clip, RFRAMES) != RDUR[0]) return 40;
    if (vxpe_anim_frame_duration_ms(&table_clip, 0xFFFFu) != RDUR[0]) return 40;

    /* frame_ms when there is no table, and a frame_ms of zero still one tick. */
    flat.durations_ms = NULL;
    flat.frame_ms = 33;
    g_ctx = 2;
    for (i = 0; i < RFRAMES; ++i) {
        if (vxpe_anim_frame_duration_ms(&flat, (uint16_t)i) != 33) return 40;
        g_ctx = i;
    }
    flat.frame_ms = 0;
    g_ctx = 3;
    if (vxpe_anim_frame_duration_ms(&flat, 3) != 1) return 40;

    /* A zero table entry is one tick, never zero: the advance loop would otherwise
     * spend the whole guard on one frame and stall. */
    {
        static const uint16_t with_zero[RFRAMES] = {0, 1, 40, 80, 0, 160, 65535, 20};
        VxpeAnimClip z = table_clip;
        z.durations_ms = with_zero;
        g_ctx = 4;
        if (vxpe_anim_frame_duration_ms(&z, 0) != 1) return 40;
        if (vxpe_anim_frame_duration_ms(&z, 4) != 1) return 40;
        if (vxpe_anim_frame_duration_ms(&z, 1) != 1) return 40;
        if (vxpe_anim_frame_duration_ms(&z, 6) != 65535) return 40;
        {
            VxpeAnimClip noframes = z;
            noframes.frame_count = 0;
            g_ctx = 5;
            if (vxpe_anim_frame_duration_ms(&noframes, 0) != 1) return 40;
        }
    }

    /* The scale law over every frame of the table, against the split product. */
    {
        static const uint16_t scales[] = {0, 1, 4, 64, 128, 255, 256, 257, 512,
                                          1024, 4096, 32768};
        int s, f;
        for (s = 0; s < (int)(sizeof(scales) / sizeof(scales[0])); ++s) {
            VxpeAnimClip c = table_clip;
            c.duration_scale_q8 = scales[s];
            for (f = 0; f < RFRAMES; ++f) {
                const int want = rx_scaled(RDUR[f],
                    c.duration_scale_q8 ? (int)c.duration_scale_q8 : 256);
                g_ctx = scales[s] * 16 + f;
                if (vxpe_anim_frame_duration_ms(&c, (uint16_t)f) != want) return 41;
            }
        }
    }

    /* Five hand literals, stated as numbers rather than computed, so a mutated shift
     * cannot be covered by a mutated expectation. */
    g_ctx = 0;
    {
        VxpeAnimClip c = table_clip;
        c.duration_scale_q8 = 512;
        if (vxpe_anim_frame_duration_ms(&c, 5) != 320) return 42;   /* 160 x 2 */
        c.duration_scale_q8 = 128;
        if (vxpe_anim_frame_duration_ms(&c, 0) != 20) return 42;    /* 40 / 2 */
        c.duration_scale_q8 = 1;
        if (vxpe_anim_frame_duration_ms(&c, 5) != 1) return 42;     /* floors to a tick */
        c.duration_scale_q8 = 4;
        if (vxpe_anim_frame_duration_ms(&c, 0) != 1) return 42;     /* 160/256 -> 0 -> 1 */
        if (vxpe_anim_frame_duration_ms(&c, 5) != 2) return 42;     /* 640/256 -> 2 */
        c.duration_scale_q8 = 255;
        if (vxpe_anim_frame_duration_ms(&c, 0) != 39) return 42;    /* 10200/256 -> 39 */
    }
    /* Saturation: the widest entry at the widest scale is 65535*65535/256, far past a
     * uint16, and must land on 65535 rather than wrap to something small. */
    g_ctx = 1;
    {
        static const uint16_t widest[RFRAMES] = {40, 40, 80, 40, 40, 160, 65535, 40};
        VxpeAnimClip c = table_clip;
        c.durations_ms = widest;
        c.duration_scale_q8 = 65535;
        if (vxpe_anim_frame_duration_ms(&c, 6) != 65535) return 42;
        if (vxpe_anim_frame_duration_ms(&c, 0) != 10239) return 42;  /* 40*65535/256 */
        if (vxpe_anim_frame_duration_ms(&c, 5) != 40959) return 42;  /* 160*65535/256 */
    }
    return 0;
}

/*
 * The cursor, reached one exact duration at a time.
 *
 * Each tick hands the core the time the split-product law says the frame it is on
 * lasts. The core's own duration call is never used to derive a delta here, so if
 * the shift lost a bit the delta would not match what the core consumes and the
 * cursor would land off the expected frame. The expectation for that next frame
 * comes from the triangle wave, which reads neither the direction byte nor the
 * switch.
 */
static int rx_cursor_order(void) {
    static const int modes[] = {VXPE_ANIM_MODE_ONCE, VXPE_ANIM_MODE_CYCLE,
                                VXPE_ANIM_MODE_PINGPONG, 9};
    static const uint16_t scales[] = {0, 256, 128};
    int mi, si, ti;
    int arms = 0;

    for (mi = 0; mi < 4; ++mi) {
        for (si = 0; si < (int)(sizeof(scales) / sizeof(scales[0])); ++si) {
            for (ti = 0; ti < RTAGS; ++ti) {
                VxpeAnimClip c = rx_clip((uint8_t)modes[mi], scales[si], 1, 0);
                uint16_t from = 0, to = 0;
                VxpeAnimState st;
                int n, k, steps;
                g_ctx = modes[mi] * 100 + ti;
                if (!vxpe_anim_tag_region(&c, &rtags[ti], &from, &to)) return 50;
                n = (int)(to - from + 1);
                if (vxpe_anim_reset_at(&st, &c, &rtags[ti]) != 1) return 50;
                if ((int)st.frame != (int)from) return 50;
                /* One extra visit past the end for a terminal cursor, so the stop
                 * itself is on the clock; two extra periods for a wrapping one is
                 * too many for the step guard, so one round plus a bit. */
                steps = rx_is_terminal(modes[mi]) ? n + 1 : 2 * n + 2;
                for (k = 0; k < steps; ++k) {
                    const int at = (int)from + rx_visit(modes[mi], n, k);
                    const int delta = rx_dur(&c, at);
                    const int next_off = rx_visit(modes[mi], n, k + 1);
                    /* A one-frame region never reaches its stop: the core holds it
                     * and gives it no time at all, which is arm 54's law restated
                     * here as "the terminal walk over it never finishes". */
                    const int stops = rx_is_terminal(modes[mi]) && n > 1
                                   && rx_visit(modes[mi], n, k) == next_off;
                    if ((int)st.frame != at) return 50;
                    if (st.finished && !rx_is_terminal(modes[mi])) return 50;
                    if (st.finished) {
                        /* Past the stop nothing moves, so the remaining ticks have
                         * to be verified as no-ops rather than skipped. */
                        vxpe_anim_step(&st, &c, &rtags[ti], (uint16_t)delta);
                        if ((int)st.frame != (int)from + n - 1) return 50;
                        if (st.elapsed_ms != 0) return 50;
                        ++arms;
                        continue;
                    }
                    vxpe_anim_step(&st, &c, &rtags[ti], (uint16_t)delta);
                    ++arms;
                    if (stops) {
                        if (st.frame != (uint16_t)at || st.elapsed_ms != 0
                            || st.finished != 1) return 50;
                    } else {
                        if (st.frame != (uint16_t)((int)from + next_off)) return 50;
                        if (st.elapsed_ms != 0) return 50;
                        if (st.finished != 0) return 50;
                    }
                }
                /* The whole walk stayed inside its region. */
                if (st.frame < from || st.frame > to) return 50;
            }
        }
    }
    g_ctx = arms;
    /* 396, from the table: the six regions have widths 3, 3, 2, 4, 3 and 1, a
     * terminal cursor walks n+1 visits and a wrapping one 2n+2, that is 22 + 22 per
     * scale for the two terminal modes and 44 + 44 for the two wrapping ones, and
     * three scales. Stating the exact number is the point - a region that stopped
     * being walked, or a walk that ran short, changes the count before it changes
     * any of the comparisons above. */
    if (arms != 396) return 50;
    return 0;
}

/* The same total time delivered as one delta has to land on the same cursor as the
 * frame-by-frame walk - which is only true because the advance consumes one
 * duration per loop instead of dividing the elapsed time. The guard is the region's
 * width times four plus four, so the totals stay inside it: 2n+2 durations for a
 * wrapping cursor, n for a terminal one. */
static int rx_cursor_according(void) {
    static const int modes[] = {VXPE_ANIM_MODE_ONCE, VXPE_ANIM_MODE_CYCLE,
                                VXPE_ANIM_MODE_PINGPONG, 9};
    int mi, ti;
    int compared = 0;

    for (mi = 0; mi < 4; ++mi) {
        for (ti = 0; ti < RTAGS; ++ti) {
            VxpeAnimClip c = rx_clip((uint8_t)modes[mi], 0, 1, 0);
            uint16_t from = 0, to = 0;
            VxpeAnimState walked, single;
            int n, k, total, steps;
            g_ctx = modes[mi] * 10 + ti;
            if (!vxpe_anim_tag_region(&c, &rtags[ti], &from, &to)) return 51;
            n = (int)(to - from + 1);
            steps = rx_is_terminal(modes[mi]) ? n : 2 * n + 2;
            if (n == 1) {
                /* A one-frame region gains no time at all; that is arm 54's law. */
                continue;
            }
            total = 0;
            vxpe_anim_reset_at(&walked, &c, &rtags[ti]);
            for (k = 0; k < steps; ++k) {
                const int at = (int)from + rx_visit(modes[mi], n, k);
                const int dur = rx_dur(&c, at);
                if (walked.finished) break;
                total += dur;
                vxpe_anim_step(&walked, &c, &rtags[ti], (uint16_t)dur);
            }
            vxpe_anim_reset_at(&single, &c, &rtags[ti]);
            vxpe_anim_step(&single, &c, &rtags[ti], (uint16_t)total);
            ++compared;
            if (single.frame != walked.frame) return 51;
            if (single.elapsed_ms != walked.elapsed_ms) return 51;
            if (single.finished != walked.finished) return 51;
        }
    }
    g_ctx = compared;
    if (compared < 18) return 51;
    return 0;
}

/* The remainder. Two states are walked side by side from the region's origin. At
 * every frame boundary one of them is handed the frame's duration in two pieces -
 * r, then dur - r - and the other is handed the whole of it. The split one has to
 * hold its frame with exactly r left on the clock, which is what says the
 * accumulator is neither rounded up nor dropped; and after both pieces the two
 * states have to agree field for field, which pins the boundary to one millisecond
 * from either side. */
static int rx_cursor_remainder(void) {
    static const int modes[] = {VXPE_ANIM_MODE_ONCE, VXPE_ANIM_MODE_CYCLE,
                                VXPE_ANIM_MODE_PINGPONG, 9};
    static const uint16_t rs[] = {1, 3, 7, 19};
    int mi, ti, ri;
    int compared = 0;

    for (mi = 0; mi < 4; ++mi) {
        for (ti = 0; ti < RTAGS; ++ti) {
            VxpeAnimClip c = rx_clip((uint8_t)modes[mi], 0, 1, 0);
            uint16_t from = 0, to = 0;
            int n;
            g_ctx = mi * 10 + ti;
            if (!vxpe_anim_tag_region(&c, &rtags[ti], &from, &to)) return 52;
            n = (int)(to - from + 1);
            if (n < 2) continue;
            for (ri = 0; ri < (int)(sizeof(rs) / sizeof(rs[0])); ++ri) {
                VxpeAnimState split, whole;
                int k;
                vxpe_anim_reset_at(&split, &c, &rtags[ti]);
                vxpe_anim_reset_at(&whole, &c, &rtags[ti]);
                for (k = 0; k < n; ++k) {
                    const int at = (int)from + rx_visit(modes[mi], n, k);
                    const int dur = rx_dur(&c, at);
                    const int r = (int)rs[ri] < dur ? (int)rs[ri] : dur - 1;
                    const uint8_t was_finished = whole.finished;
                    if (whole.finished) break;
                    if ((int)split.frame != at || (int)whole.frame != at) return 52;
                    /* Every duration in this fixture is at least 40 ms and the
                     * largest r is 19, so r is always a real interior remainder -
                     * never 0 (which would be the whole-delta arm) and never dur. */
                    vxpe_anim_step(&split, &c, &rtags[ti], (uint16_t)r);
                    g_ctx = r;
                    if ((int)split.frame != at) return 52;
                    if (split.elapsed_ms != (uint16_t)r) return 52;
                    if (split.finished != was_finished) return 52;
                    vxpe_anim_step(&split, &c, &rtags[ti], (uint16_t)(dur - r));
                    vxpe_anim_step(&whole, &c, &rtags[ti], (uint16_t)dur);
                    ++compared;
                    g_ctx = at;
                    if (split.frame != whole.frame) return 52;
                    if (split.elapsed_ms != whole.elapsed_ms) return 52;
                    if (split.direction != whole.direction) return 52;
                    if (split.finished != whole.finished) return 52;
                }
                /* Neither route ever stepped outside the region it was given. */
                if (split.frame < from || split.frame > to) return 52;
                if (whole.frame < from || whole.frame > to) return 52;
            }
        }
    }
    g_ctx = compared;
    if (compared < 100) return 52;
    return 0;
}

/* One period of the cursor, in advances: n for a wrap, 2n-2 for a reversal, and no
 * period at all for a cursor that stops. The claim is about the core's own state,
 * not about rx_visit: run the region for exactly one period and the cursor is back
 * at its origin with a clean clock, and running it for another period lands on the
 * identical state - frame, elapsed, direction, finished compared field for field.
 * Then no shorter run may reach the origin, which is the minimality that makes the
 * bounce real: a reversal that flips one frame late is still periodic, just with a
 * different period, and an off-by-one bounce shows up here as a mismatch between
 * the two periods rather than as a wrong frame in the walk. */
static int rx_cursor_period(void) {
    static const int modes[] = {VXPE_ANIM_MODE_CYCLE, VXPE_ANIM_MODE_PINGPONG};
    int mi, ti;
    int compared = 0;

    for (mi = 0; mi < 2; ++mi) {
        for (ti = 0; ti < RTAGS; ++ti) {
            VxpeAnimClip c = rx_clip((uint8_t)modes[mi], 0, 1, 0);
            uint16_t from = 0, to = 0;
            VxpeAnimState one, two;
            int n, p, k;
            g_ctx = modes[mi] * 10 + ti;
            if (!vxpe_anim_tag_region(&c, &rtags[ti], &from, &to)) return 53;
            n = (int)(to - from + 1);
            if (n < 2) continue;   /* a one-frame region is arm 54's law */
            p = rx_period(modes[mi], n);
            vxpe_anim_reset_at(&one, &c, &rtags[ti]);
            for (k = 0; k < p; ++k) {
                vxpe_anim_step(&one, &c, &rtags[ti], rx_dur(&c, one.frame));
                if (one.frame < from || one.frame > to) return 53;
            }
            if ((int)one.frame != (int)from) return 53;
            if (one.elapsed_ms != 0 || one.finished != 0) return 53;
            two = one;
            for (k = 0; k < p; ++k) {
                vxpe_anim_step(&two, &c, &rtags[ti], rx_dur(&c, two.frame));
            }
            ++compared;
            g_ctx = p;
            if (two.frame != one.frame || two.elapsed_ms != one.elapsed_ms ||
                two.direction != one.direction || two.finished != one.finished) {
                return 53;
            }
            /* Minimality, against the core and against the closed form at once: no
             * run shorter than a whole period gets back to the origin, either by
             * the cursor's own frame or by the triangle wave's arithmetic. */
            for (k = 1; k < p; ++k) {
                VxpeAnimState q;
                int i;
                vxpe_anim_reset_at(&q, &c, &rtags[ti]);
                for (i = 0; i < k; ++i) {
                    vxpe_anim_step(&q, &c, &rtags[ti], rx_dur(&c, q.frame));
                }
                g_ctx = k;
                if (q.frame == one.frame) return 53;
                if (rx_visit(modes[mi], n, k) == 0) return 53;
            }
        }
    }
    g_ctx = compared;
    if (compared != 10) return 53;
    return 0;
}

/* The two end rules: a one-frame region holds and gains no time (the editor
 * refuses to play one at all, AnimationTimeline.gd:891-896), and a cursor outside
 * the region it is handed snaps to its origin instead of running back through the
 * frames in between. */
static int rx_region_rules(void) {
    VxpeAnimClip c = rx_clip(VXPE_ANIM_MODE_CYCLE, 0, 1, 0);
    VxpeAnimState st;
    int i;

    /* rtags[5] is the empty name at 0..0. */
    g_ctx = 0;
    if (vxpe_anim_reset_at(&st, &c, &rtags[5]) != 1) return 54;
    for (i = 0; i < 6; ++i) {
        vxpe_anim_step(&st, &c, &rtags[5], (uint16_t)(1 << i));
        if (st.frame != 0) return 54;
        if (st.elapsed_ms != 0) return 54;
        if (st.finished != 0) return 54;
        g_ctx = i;
    }
    /* A one-frame region in the middle of the sheet, through a hand-made tag. */
    g_ctx = 1;
    {
        const VxpeAnimTag mid = {"mid", 4, 4};
        if (vxpe_anim_reset_at(&st, &c, &mid) != 1) return 54;
        if (st.frame != 4) return 54;
        vxpe_anim_step(&st, &c, &mid, 5000u);
        if (st.frame != 4 || st.elapsed_ms != 0 || st.finished != 0) return 54;
    }
    /* Snapping: park part-way into attack's last frame, then hand the cursor an
     * idle tick. The carried time must be dropped and only the new tick counted -
     * 12 ms into a 40 ms frame stays on frame zero, where keeping the 30 ms would
     * have spent it. */
    g_ctx = 2;
    {
        const VxpeAnimTag* attack = &rtags[2];
        const VxpeAnimTag* idle = &rtags[0];
        if (vxpe_anim_reset_at(&st, &c, attack) != 1) return 55;
        vxpe_anim_step(&st, &c, attack, 40);
        if (st.frame != 7 || st.elapsed_ms != 0) return 55;
        vxpe_anim_step(&st, &c, attack, 30);
        if (st.frame != 7 || st.elapsed_ms != 30) return 55;
        vxpe_anim_step(&st, &c, idle, 12);
        if (st.frame != 0) return 55;
        if (st.elapsed_ms != 12) return 55;
        if (st.direction != 1) return 55;
        /* Entering from below snaps up to the origin, tick included. */
        vxpe_anim_reset_at(&st, &c, NULL);
        vxpe_anim_step(&st, &c, NULL, 5);
        if (st.frame != 0 || st.elapsed_ms != 5) return 55;
        vxpe_anim_step(&st, &c, &rtags[1], 1);
        if (st.frame != 3 || st.elapsed_ms != 1) return 55;
        /* A cursor already inside the new region keeps its place and its time. */
        {
            const uint16_t keep_frame = st.frame;
            const uint16_t keep_elapsed = st.elapsed_ms;
            vxpe_anim_step(&st, &c, &rtags[4], 0);   /* ghost 1..3 holds frame 3 */
            if (st.frame != keep_frame) return 55;
            if (st.elapsed_ms != keep_elapsed) return 55;
        }
    }
    /* An unknown mode is the conservative one: forwards, stop at the end. */
    g_ctx = 3;
    {
        VxpeAnimClip f = rx_flat(9, 0);
        VxpeAnimState s;
        int seen[RFRAMES + 2];
        int k;
        vxpe_anim_reset_at(&s, &f, NULL);
        seen[0] = s.frame;
        for (k = 1; k <= RFRAMES; ++k) {
            vxpe_anim_step(&s, &f, NULL, 10);
            seen[k] = s.frame;
        }
        for (k = 0; k < RFRAMES; ++k) {
            if (seen[k] != k) return 54;
            g_ctx = k;
        }
        if (seen[RFRAMES] != RFRAMES - 1) return 54;
        if (s.finished != 1) return 54;
    }
    return 0;
}

/* The legacy pair still means the same three things, and a clip that names a mode
 * or a scale is routed into this module by vxpe2d_anim_update. */
static int rx_legacy(void) {
    /* [loop][ping_pong] -> the mode the legacy body's branches implement. */
    static const uint8_t MODE_MAP[2][2] = {
        {VXPE_ANIM_MODE_ONCE, VXPE_ANIM_MODE_ONCE},
        {VXPE_ANIM_MODE_CYCLE, VXPE_ANIM_MODE_PINGPONG}
    };
    int loop, pp, d;

    for (loop = 0; loop < 2; ++loop) {
        for (pp = 0; pp < 2; ++pp) {
            VxpeAnimClip legacy = rx_clip(VXPE_ANIM_MODE_LEGACY, 0, (uint8_t)loop,
                                          (uint8_t)pp);
            VxpeAnimClip named = rx_clip(MODE_MAP[loop][pp], 0, (uint8_t)loop,
                                        (uint8_t)pp);
            /* Up to 1000 ms, which is past a full traversal of the sheet (440 ms) and
             * past a ping-pong round trip (about 800): the three cursor shapes only
             * disagree once the cursor reaches an end, so a sweep that stops in the
             * middle of the clip compares three identical walks. */
            for (d = 0; d <= 1000; d += 13) {
                VxpeAnimState via_update, via_step, via_named;
                vxpe2d_anim_reset(&via_update);
                memset(&via_step, 0, sizeof via_step);
                via_step.direction = 1;
                vxpe2d_anim_reset(&via_named);
                vxpe2d_anim_update(&via_update, &legacy, (uint16_t)d);
                vxpe_anim_step(&via_step, &legacy, NULL, (uint16_t)d);
                vxpe2d_anim_update(&via_named, &named, (uint16_t)d);
                g_ctx = d;
                if (via_update.frame != via_step.frame) return 60;
                if (via_update.elapsed_ms != via_step.elapsed_ms) return 60;
                if (via_update.finished != via_step.finished) return 60;
                if (via_update.direction != via_step.direction) return 60;
                /* The same law named directly agrees with the body that has always
                 * run it. */
                if (via_named.frame != via_update.frame) return 60;
                if (via_named.elapsed_ms != via_update.elapsed_ms) return 60;
                if (via_named.finished != via_update.finished) return 60;
            }
        }
    }
    /* The empty clip and a finished state are refused on both doors. */
    g_ctx = 1;
    {
        VxpeAnimClip empty = rx_clip(VXPE_ANIM_MODE_CYCLE, 0, 1, 0);
        VxpeAnimState st;
        empty.frame_count = 0;
        vxpe2d_anim_reset(&st);
        vxpe2d_anim_update(&st, &empty, 500);
        if (st.frame != 0 || st.elapsed_ms != 0) return 60;
        vxpe_anim_step(&st, &empty, NULL, 500);
        if (st.frame != 0 || st.elapsed_ms != 0) return 60;
        st.frame = 2;
        st.finished = 1;
        vxpe2d_anim_update(&st, &empty, 500);
        if (st.frame != 2) return 60;
    }

    /* The dispatcher: loop and ping_pong both on, which the legacy body would play
     * as a reversal, and the clip names ONCE, so it has to stop. */
    g_ctx = 2;
    {
        VxpeAnimClip c = rx_clip(VXPE_ANIM_MODE_ONCE, 0, 1, 1);
        VxpeAnimState st;
        int i;
        vxpe2d_anim_reset(&st);
        for (i = 0; i < 30; ++i) {
            vxpe2d_anim_update(&st, &c, 200);
        }
        if (st.finished != 1) return 61;
        if (st.frame != (uint16_t)(RFRAMES - 1)) return 61;
    }
    /* A scale with no mode goes through the same door and changes the cadence
     * without changing the shape: 100 ms of a 10 ms clip is ten frames, of a
     * doubled one five. Counting the moves rather than reading the index is the
     * point - the fast cursor comes round the end of the sheet inside 100 ms, so
     * its index alone says nothing. */
    g_ctx = 3;
    {
        VxpeAnimClip plain = rx_flat(VXPE_ANIM_MODE_LEGACY, 0);
        VxpeAnimClip scaled = rx_flat(VXPE_ANIM_MODE_LEGACY, 512);
        VxpeAnimState a, b;
        int moves_a = 0, moves_b = 0, wraps_a = 0, i;
        plain.loop = 1;
        scaled.loop = 1;
        vxpe2d_anim_reset(&a);
        vxpe2d_anim_reset(&b);
        for (i = 0; i < 5; ++i) {
            const int fa = a.frame, fb = b.frame;
            vxpe2d_anim_update(&a, &plain, 20);
            vxpe2d_anim_update(&b, &scaled, 20);
            moves_a += (int)a.frame - fa + (a.frame < fa ? RFRAMES : 0);
            moves_b += (int)b.frame - fb + (b.frame < fb ? RFRAMES : 0);
            wraps_a += a.frame < fa;
            g_ctx = i;
        }
        if (moves_a != 10 || moves_b != 5) return 61;
        if (wraps_a != 1) return 61;
        if (a.elapsed_ms != 0 || b.elapsed_ms != 0) return 61;
        if (b.frame != 5) return 61;
    }
    return 0;
}

/* The onion laws, derived by walking and by subtracting. */
static int rx_onion(void) {
    int current, layer, future;

    /* Every frame of an eight-frame sheet, every layer to the capacity, both sides:
     * the helper's index has to equal the one the walk lands on. */
    for (current = -2; current < RFRAMES + 2; ++current) {
        for (layer = -1; layer <= VXPE_ONION_MAX; ++layer) {
            for (future = 0; future < 2; ++future) {
                const int want = rx_walk_frame(current, layer, future, RFRAMES);
                const int got = vxpe_onion_frame(current, layer, future, RFRAMES);
                g_ctx = (current + 2) * 64 + layer * 2 + future;
                if (got != want) return 70;
                if (want >= 0 && want != (current + (future ? layer : -layer))) {
                    return 70;
                }
            }
        }
    }
    /* A sheet with no frames, and one with one. */
    g_ctx = 1;
    if (vxpe_onion_frame(0, 1, 0, 0) != -1) return 70;
    if (vxpe_onion_frame(0, 1, 1, 0) != -1) return 70;
    if (vxpe_onion_frame(0, 1, 1, -3) != -1) return 70;
    if (vxpe_onion_frame(0, 1, 0, 1) != -1) return 70;
    if (vxpe_onion_frame(0, 1, 1, 1) != -1) return 70;

    /* The falloff: opacity/i as a count of subtractions, and as the two-sided floor
     * identity, for every layer a byte can name at four opacities. */
    {
        static const int opacities[] = {1, 40, 153, 255};
        int oi, i;
        VxpeOnionSkin o;
        memset(&o, 0, sizeof o);
        o.past = VXPE_ONION_MAX;
        o.future = VXPE_ONION_MAX;
        o.blue_red = 1;
        for (oi = 0; oi < 4; ++oi) {
            o.opacity = (uint8_t)opacities[oi];
            for (i = 1; i <= 260; ++i) {
                const int got = vxpe_onion_alpha(i, &o);
                const int op = opacities[oi];
                g_ctx = op * 512 + i;
                if (got != rx_subtractive_alpha(i, op)) return 71;
                if (got * i > op) return 71;
                if ((got + 1) * i <= op) return 71;
                if (got > op) return 71;
            }
        }
        /* Below one the descriptor's own strength answers, and a null draws
         * nothing. */
        o.opacity = 153;
        g_ctx = 1;
        if (vxpe_onion_alpha(0, &o) != 153) return 71;
        if (vxpe_onion_alpha(-6, &o) != 153) return 71;
        if (vxpe_onion_alpha(1, NULL) != 0) return 71;
        if (vxpe_onion_alpha(300, &o) != 0) return 71;
        /* The default is the editor's 0.6 as 8-bit coverage, and the first eight
         * layers of it are the numbers the C++ gate lists. */
        if (VXPE_ONION_OPACITY_DEFAULT != 153) return 71;
        {
            static const uint8_t want[8] = {153, 76, 51, 38, 30, 25, 21, 19};
            o.opacity = VXPE_ONION_OPACITY_DEFAULT;
            for (i = 0; i < 8; ++i) {
                g_ctx = i;
                if (vxpe_onion_alpha(i + 1, &o) != want[i]) return 71;
            }
        }
    }

    /* The tints, parsed back into their fields rather than masked: red past is
     * 31/0/0, blue future 0/0/31, neutral 31/63/31. */
    {
        VxpeOnionSkin o;
        int f;
        memset(&o, 0, sizeof o);
        o.blue_red = 1;
        for (f = 0; f < 2; ++f) {
            const uint16_t got = vxpe_onion_tint565(f, &o);
            const int r = (got >> 11) & 31;
            const int g = (got >> 5) & 63;
            const int b = got & 31;
            g_ctx = f;
            if (f == 0 && (r != 31 || g != 0 || b != 0)) return 72;
            if (f == 1 && (r != 0 || g != 0 || b != 31)) return 72;
        }
        o.blue_red = 0;
        g_ctx = 2;
        for (f = 0; f < 2; ++f) {
            const uint16_t got = vxpe_onion_tint565(f, &o);
            if (((got >> 11) & 31) != 31) return 72;
            if (((got >> 5) & 63) != 63) return 72;
            if ((got & 31) != 31) return 72;
        }
        if (vxpe_onion_tint565(0, NULL) != 0xFFFFu) return 72;
        /* A future flag of two still reads as the future side: the law is which end
         * the ghost came from, not how the caller spelled it. */
        o.blue_red = 1;
        g_ctx = 3;
        if (vxpe_onion_tint565(2, &o) != VXPE_ONION_TINT_FUTURE565) return 72;
    }
    return 0;
}

/* ------------------------------------------------------------------ the draw */

#define RFB 24
#define RATLAS_W (RFRAMES * 8)
#define RATLAS_H 8
static uint16_t ratlas[RATLAS_H][RATLAS_W];
static uint16_t rfb_a[RFB * RFB];
static uint16_t rfb_b[RFB * RFB];

static VxpeSprite565 rx_sprite(void) {
    VxpeSprite565 s;
    memset(&s, 0, sizeof s);
    s.pixels = &ratlas[0][0];
    s.width = RATLAS_W;
    s.height = RATLAS_H;
    s.stride = RATLAS_W;
    s.opaque = 1;
    return s;
}

static int rx_onion_blit(void) {
    const VxpeAnimClip clip = rx_clip(VXPE_ANIM_MODE_CYCLE, 0, 1, 0);
    VxpeOnionSkin o;
    VxpeBlit565 op;
    int layer, current;

    memset(&o, 0, sizeof o);
    o.past = 3;
    o.future = 3;
    o.opacity = VXPE_ONION_OPACITY_DEFAULT;
    o.blue_red = 1;

    /* Refusals first: every one of these would draw a ghost nobody configured. */
    g_ctx = 0;
    if (vxpe_onion_blit(&clip, &o, 4, 1, 0, 0, 0, 0, 0, &op) != 1) return 80;
    g_ctx = 1;
    if (vxpe_onion_blit(&clip, &o, 0, 1, 0, 0, 0, 0, 0, &op) != 0) return 80;
    if (vxpe_onion_blit(&clip, &o, RFRAMES - 1, 1, 1, 0, 0, 0, 0, &op) != 0) return 80;
    g_ctx = 2;
    if (vxpe_onion_blit(&clip, &o, 4, 4, 0, 0, 0, 0, 0, &op) != 0) return 80;
    if (vxpe_onion_blit(&clip, &o, 4, 4, 1, 0, 0, 0, 0, &op) != 0) return 80;
    g_ctx = 3;
    if (vxpe_onion_blit(&clip, &o, 4, 0, 0, 0, 0, 0, 0, &op) != 0) return 80;
    if (vxpe_onion_blit(&clip, &o, 4, -1, 0, 0, 0, 0, 0, &op) != 0) return 80;
    g_ctx = 4;
    o.opacity = 0;
    if (vxpe_onion_blit(&clip, &o, 4, 1, 0, 0, 0, 0, 0, &op) != 0) return 80;
    o.opacity = VXPE_ONION_OPACITY_DEFAULT;
    {
        VxpeAnimClip empty = clip;
        empty.frame_count = 0;
        g_ctx = 5;
        if (vxpe_onion_blit(&empty, &o, 4, 1, 0, 0, 0, 0, 0, &op) != 0) return 80;
        empty.frame_count = RFRAMES;
        empty.frames = NULL;
        if (vxpe_onion_blit(&empty, &o, 4, 1, 0, 0, 0, 0, 0, &op) != 0) return 80;
    }
    /* A refusal writes nothing, so an op left at a known shape keeps it. */
    g_ctx = 6;
    {
        VxpeBlit565 sentinel;
        memset(&sentinel, 0x5A, sizeof sentinel);
        if (vxpe_onion_blit(&clip, &o, 0, 1, 0, 0, 0, 0, 0, &sentinel) != 0) return 80;
        {
            const uint8_t* bytes = (const uint8_t*)&sentinel;
            size_t i;
            for (i = 0; i < sizeof sentinel; ++i) {
                if (bytes[i] != 0x5Au) { g_ctx = (int)i; return 80; }
            }
        }
    }

    /* The operation's fields, from numbers derived here. */
    g_ctx = 7;
    if (vxpe_onion_blit(&clip, &o, 5, 2, 0, 40, 11, 8, 8, &op) != 1) return 81;
    if (op.src.x != rrects[3].x || op.src.y != rrects[3].y) return 81;
    if (op.src.w != rrects[3].w || op.src.h != rrects[3].h) return 81;
    if (op.dst_x != 40 || op.dst_y != 11) return 81;
    if (op.dst_w != 8 || op.dst_h != 8) return 81;
    if (op.alpha != 76) return 81;
    if (op.tint565 != 0xF800u) return 81;
    if (op.blend != VXPE_BLEND_ALPHA) return 81;
    if (op.flip_x != 0 || op.flip_y != 0 || op.flip_d != 0) return 81;
    if (op.clip_w != 0 || op.clip_h != 0) return 81;
    if (op.dither != 0) return 81;
    g_ctx = 8;
    if (vxpe_onion_blit(&clip, &o, 2, 3, 1, 0, 0, 0, 0, &op) != 1) return 81;
    if (op.src.x != rrects[5].x) return 81;
    if (op.tint565 != 0x001Fu) return 81;
    if (op.alpha != 51) return 81;
    /* A zero destination size is the blitter's "use the source size", passed
     * through rather than re-decided here. */
    g_ctx = 9;
    if (vxpe_onion_blit(&clip, &o, 3, 1, 0, 7, 9, 0, 0, &op) != 1) return 81;
    if (op.dst_w != 0 || op.dst_h != 0) return 81;
    if (op.src.w != 8 || op.dst_x != 7 || op.dst_y != 9) return 81;
    /* blue-red off keeps the source's own colours at the first layer's full
     * strength. */
    g_ctx = 10;
    o.blue_red = 0;
    if (vxpe_onion_blit(&clip, &o, 2, 1, 1, 0, 0, 0, 0, &op) != 1) return 81;
    if (op.tint565 != 0xFFFFu) return 81;
    if (op.alpha != 153) return 81;
    o.blue_red = 1;

    /* The layer counts. With both sides at the capacity, a frame in the middle shows
     * everything on each side and the ends show less, so the drawn counts come out of
     * the walk rather than out of a subtraction. */
    g_ctx = 11;
    /* At the full capacity, so the only thing that stops a layer is the end of the
     * sheet: every frame has exactly `current` neighbours behind it and
     * RFRAMES-1-current ahead. */
    o.past = VXPE_ONION_MAX;
    o.future = VXPE_ONION_MAX;
    for (current = 0; current < RFRAMES; ++current) {
        int past_drawn = 0, future_drawn = 0;
        for (layer = 1; layer <= VXPE_ONION_MAX; ++layer) {
            past_drawn += vxpe_onion_blit(&clip, &o, current, layer, 0, 0, 0, 0, 0,
                                          &op) == 1;
            future_drawn += vxpe_onion_blit(&clip, &o, current, layer, 1, 0, 0, 0, 0,
                                            &op) == 1;
        }
        g_ctx = current;
        if (past_drawn != current) return 82;
        if (future_drawn != RFRAMES - 1 - current) return 82;
    }
    /* The same at a two-layer setting: min(2, frames on that side). */
    g_ctx = 12;
    o.past = 2;
    o.future = 2;
    for (current = 0; current < RFRAMES; ++current) {
        int drawn = 0;
        for (layer = 1; layer <= 4; ++layer) {
            drawn += vxpe_onion_blit(&clip, &o, current, layer, 0, 0, 0, 0, 0, &op) == 1;
        }
        g_ctx = current;
        if (drawn != (current < 2 ? current : 2)) return 82;
    }
    o.past = 3;
    o.future = 3;

    /* Now draw it, and compare the pixels with a hand-built operation for the same
     * cell at the same strength. */
    memset(rfb_a, 0, sizeof rfb_a);
    memset(rfb_b, 0, sizeof rfb_b);
    g_ctx = 13;
    if (vxpe_onion_blit(&clip, &o, 5, 2, 0, 0, 0, 8, 8, &op) != 1) return 82;
    {
        const VxpeSprite565 sprite = rx_sprite();
        VxpeBlit565 hand;
        int painted = 0, differs = 0, outside = 0;
        int x, y;
        memset(&hand, 0, sizeof hand);
        hand.src = rrects[3];
        hand.dst_w = 8;
        hand.dst_h = 8;
        hand.alpha = 76;
        hand.tint565 = 0xF800u;
        hand.blend = VXPE_BLEND_ALPHA;
        vxpe2d_blit(&rfb_a[0], RFB, RFB, &sprite, &op);
        vxpe2d_blit(&rfb_b[0], RFB, RFB, &sprite, &hand);
        for (y = 0; y < RFB; ++y) {
            for (x = 0; x < RFB; ++x) {
                const uint16_t a = rfb_a[y * RFB + x];
                if (x < 8 && y < 8) {
                    painted += a != 0;
                    differs += a != rfb_b[y * RFB + x];
                } else {
                    outside += a != 0;
                }
            }
        }
        g_ctx = 14;
        if (painted != 64) return 82;
        if (differs != 0) return 82;
        if (outside != 0) return 82;
        /* Which cell. The atlas fills cell i with (i+1) in the red field, so an
         * opaque draw of cell 3 says 4 and the ghost is that same value faded: a
         * wrong rectangle is a different number, not an invisible one. */
        {
            uint16_t probe[RFB * RFB];
            VxpeBlit565 solid, wrong;
            int ghost_field, solid_field, wrong_field;
            memset(probe, 0, sizeof probe);
            memset(&solid, 0, sizeof solid);
            solid.src = rrects[3];
            solid.dst_w = 8;
            solid.dst_h = 8;
            solid.alpha = 255;
            solid.tint565 = 0xF800u;
            solid.blend = VXPE_BLEND_ALPHA;
            vxpe2d_blit(&probe[0], RFB, RFB, &sprite, &solid);
            solid_field = (probe[0] >> 11) & 31;
            memset(&wrong, 0, sizeof wrong);
            wrong.src = rrects[5];
            wrong.dst_w = 8;
            wrong.dst_h = 8;
            wrong.alpha = 76;
            wrong.tint565 = 0xF800u;
            wrong.blend = VXPE_BLEND_ALPHA;
            memset(probe, 0, sizeof probe);
            vxpe2d_blit(&probe[0], RFB, RFB, &sprite, &wrong);
            wrong_field = (probe[0] >> 11) & 31;
            ghost_field = (rfb_a[0] >> 11) & 31;
            g_ctx = 15;
            if (solid_field != 4) return 82;
            if (ghost_field <= 0 || ghost_field >= solid_field) return 82;
            if ((rfb_a[0] & 0x07E0u) != 0 || (rfb_a[0] & 0x001Fu) != 0) return 82;
            if (rfb_a[0] == probe[0]) return 82;
            if (wrong_field <= ghost_field) return 82;
        }
    }
    return 0;
}

/* --------------------------------------------------------------- the harness */

int main(void) {
    int i;
    int x;
    int code;
    for (i = 0; i < RFRAMES; ++i) {
        rrects[i].x = (int16_t)(i * 8);
        rrects[i].y = 0;
        rrects[i].w = 8;
        rrects[i].h = 8;
    }
    for (x = 0; x < RATLAS_W; ++x) {
        const uint16_t cell = (uint16_t)(((x / 8) + 1) << 11);
        for (i = 0; i < RATLAS_H; ++i) {
            ratlas[i][x] = cell;
        }
    }
    code = rx_struct_surface();
    if (code) return rx_finish(code);
    code = rx_tag_lookup();
    if (code) return rx_finish(code);
    code = rx_region();
    if (code) return rx_finish(code);
    code = rx_duration();
    if (code) return rx_finish(code);
    code = rx_cursor_order();
    if (code) return rx_finish(code);
    code = rx_cursor_according();
    if (code) return rx_finish(code);
    code = rx_cursor_remainder();
    if (code) return rx_finish(code);
    code = rx_cursor_period();
    if (code) return rx_finish(code);
    code = rx_region_rules();
    if (code) return rx_finish(code);
    code = rx_legacy();
    if (code) return rx_finish(code);
    code = rx_onion();
    if (code) return rx_finish(code);
    code = rx_onion_blit();
    if (code) return rx_finish(code);
    printf("PASS_ALL vxpe_anim2d_c_api\n");
    return 0;
}
