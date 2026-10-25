/*
 * Copyright (c) 2026 PixelRoot32
 * Licensed under the MIT License
 *
 * Regression gate for VxpAnim2D - animation tags, cursor modes, a per-frame
 * duration multiplier and onion skinning, ported from Pixelorama's timeline.
 *
 * Evidence: reports/pixelorama-survey/survey.json (upstream commit 4d1c3289) for
 * src/Classes/AnimationTag.gd:42-45 (name, color, from, to), :71-78 (get_size is
 * to-from+1 and has_frame is an inclusive range test), src/UI/Timeline/
 * AnimationTimeline.gd:13 (enum LoopType {NO, CYCLE, PINGPONG}), :840-866 (the
 * timeout handler's three loop branches), :877-884 (calculate_start_end: a tag
 * restricts the region and its far end clamps with mini()), :891-896 (a region
 * whose ends coincide refuses to play), src/Classes/Frame.gd:7,16-17 (duration is
 * a per-frame multiplier), and src/UI/Canvas/OnionSkinning.gd:3,6,28-38 (PAST and
 * FUTURE, opacity 0.6 default, the neighbour at current -+ i, the in-bounds test
 * against clampi(), and color.a = opacity / i) with src/UI/Canvas/Canvas.gd:43-46
 * and src/Autoload/Global.gd:468,477 for red-past and blue-future.
 *
 * The cursor expectations come from a reference that sums forward over an
 * explicitly enumerated visit sequence, where the core subtracts one duration at a
 * time from an accumulator. The two agree only if the core's wrap, its two reversals
 * and its "the frame's own duration is spent before it moves" ordering are all right,
 * and a mutated branch disagrees with a sum rather than reproducing itself.
 *
 * Sections: the struct surface and what an untouched clip means, tag lookup and
 * indexing, region resolution and its refusals, the duration law including the scale
 * multiplier's floor and saturation, every cursor mode against the reference, the
 * single-frame and out-of-region rules, region switching, the unknown-mode reading,
 * legacy equivalence through vxpe2d_anim_update, the dispatch that routes a clip with
 * named mode or a duration scale into this module, the onion frame law, its opacity/i falloff,
 * its tints, and the blit operation it hands back - drawn into a framebuffer and
 * compared against a hand-built one.
 */
#include "graphics/VxpAnim2D.h"
#include "graphics/VxpRender2D.h"

#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>

namespace {

int g_failures = 0;

void fail(const char* fmt, ...) {
    ++g_failures;
    std::printf("FAIL: ");
    va_list ap;
    va_start(ap, fmt);
    std::vprintf(fmt, ap);
    va_end(ap);
    std::printf("\n");
    std::fflush(stdout);
}

void check(bool ok, const char* what) {
    if (!ok) {
        fail("%s", what);
    }
}

int g_checkpoint = 0;

void checkpoint(const char* what) {
    if (g_failures != g_checkpoint) {
        fail("%s (%d failure(s) above)", what, g_failures - g_checkpoint);
    }
    g_checkpoint = g_failures;
}

constexpr uint16_t pack565(int r, int g, int b) {
    return (uint16_t)(((r & 31) << 11) | ((g & 63) << 5) | (b & 31));
}

/* ------------------------------------------------------------------- fixtures */

constexpr int FRAMES = 8;

/* One rectangle per frame, laid out in an 8-column atlas row: frame i lives at
 * x == i * 8, so a ghost that read the wrong rectangle is visible as the wrong
 * colour rather than as nothing. */
VxpeRectI g_rects[FRAMES];

/* Deliberately uneven: two short, a long, two short, a very long, two short. A
 * cursor law that only works when every frame lasts the same time shows up as a
 * disagreement with the reference within three frames. */
const uint16_t kDurations[FRAMES] = {40, 40, 80, 40, 40, 160, 40, 40};

const char* const kTagNames[] = {"idle", "walk", "attack", "tail", "ghost", ""};

/* idle 0..2, walk 3..5, attack 6..7, tail names a `to` past the last frame so its
 * region clamps to 4..7, ghost has a null name, and the empty name is a name. */
VxpeAnimTag g_tags[] = {
    {"idle", 0, 2},
    {"walk", 3, 5},
    {"attack", 6, 7},
    {"tail", 4, 99},
    {nullptr, 1, 3},
    {"", 0, 0},
};
constexpr int TAGS = (int)(sizeof(g_tags) / sizeof(g_tags[0]));

VxpeAnimClip make_clip(uint8_t mode, uint16_t duration_scale_q8, uint8_t loop,
                       uint8_t ping_pong) {
    VxpeAnimClip c;
    std::memset(&c, 0, sizeof(c));
    c.frames = g_rects;
    c.durations_ms = kDurations;
    c.frame_count = FRAMES;
    c.frame_ms = 40;
    c.loop = loop;
    c.ping_pong = ping_pong;
    c.tags = g_tags;
    c.tag_count = TAGS;
    c.duration_scale_q8 = duration_scale_q8;
    c.mode = mode;
    return c;
}

/* The same clip with one flat per-frame time instead of the uneven table, for the
 * arms where the arithmetic is easier to state and the shape is what matters. */
VxpeAnimClip make_flat_clip(uint8_t mode) {
    VxpeAnimClip c = make_clip(mode, 0, 0, 0);
    c.durations_ms = nullptr;
    c.frame_ms = 10;
    return c;
}

/* ------------------------------------------------------------- the reference */

constexpr int REF_SEQ = 512;

/* The frame the cursor visits at the i-th step of a region, for a cursor that
 * started on the region's first frame facing forwards. Ping-pong's period is
 * 2n-2 positions: up to the far end, then back to one short of the near end. */
int ref_visit(int mode, int from, int n, int i) {
    if (n <= 1) {
        return from;
    }
    if (mode == VXPE_ANIM_MODE_PINGPONG) {
        const int period = 2 * n - 2;
        const int p = i % period;
        return p < n ? from + p : from + (period - p);
    }
    if (mode == VXPE_ANIM_MODE_CYCLE) {
        return from + i % n;
    }
    return from + (i < n ? i : n - 1);
}

int ref_period(int mode, int n) {
    if (n <= 1) return n;
    if (mode == VXPE_ANIM_MODE_PINGPONG) return 2 * n - 2;
    return n;
}

struct RefCursor {
    int ok;
    int frame;
    uint32_t elapsed;
    int finished;
};

/*
 * Where the cursor sits after t milliseconds, derived by summing the durations of
 * the frames the reference sequence visits and finding how many of them fit in t.
 * Nothing here reads the core's accumulator, its direction field or its switch, so
 * the comparison below is between two different ways of walking the same law.
 *
 * The core's advance is also capped: once it has spent 4n+4 durations it stops
 * whatever the accumulator says. A t that needs more steps than that is reported as
 * not modelled rather than silently asserted against, so an arm can only pass on the
 * law, never on the cap.
 */
RefCursor ref_cursor(const VxpeAnimClip& clip, int from, int to, int mode,
                     uint32_t t) {
    RefCursor r = {1, from, 0, 0};
    const int n = to - from + 1;
    if (n <= 0) {
        r.ok = 0;
        return r;
    }
    const bool terminal = mode == VXPE_ANIM_MODE_ONCE || mode >= VXPE_ANIM_MODE_COUNT;
    const int cap = 4 * n + 4;
    uint32_t sum = 0;
    int k = 0;
    for (;; ++k) {
        if (k >= REF_SEQ || k >= cap) {
            r.ok = 0;
            return r;
        }
        if (terminal && k == n) {
            r.frame = to;
            r.elapsed = 0;
            r.finished = 1;
            return r;
        }
        const uint16_t dur = vxpe_anim_frame_duration_ms(
            &clip, (uint16_t)ref_visit(mode, from, n, k));
        if (sum + dur > t) {
            break;   /* the remaining time cannot spend this frame */
        }
        sum += dur;
    }
    r.frame = ref_visit(mode, from, n, k);
    r.elapsed = t - sum;
    return r;
}

/* The reference's own duration law: the same product, divided by 256 with the
 * operator the core does not use, so a shift that drops bits disagrees with it. */
uint32_t ref_dur(const uint16_t* table, uint16_t frame, uint16_t flat_ms,
                 uint16_t scale) {
    uint32_t base = table ? table[frame] : flat_ms;
    if (base == 0u) base = 1u;
    const uint32_t mult = scale ? scale : VXPE_ANIM_DURATION_UNIT_Q8;
    uint64_t wide = (uint64_t)base * mult;
    uint32_t scaled = (uint32_t)(wide / 256u);   /* divide, where the core shifts */
    if (scaled == 0u) scaled = 1u;
    if (scaled > 65535u) scaled = 65535u;
    return scaled;
}

/* ---------------------------------------------------------------- onion law */

constexpr int ONION_FB = 24;
uint16_t g_fb_a[ONION_FB * ONION_FB];
uint16_t g_fb_b[ONION_FB * ONION_FB];

/* An 8-frame atlas laid out in one row, cell i filled with (i + 1) in the red
 * field, so a blit of any one cell is distinguishable from any other by reading a
 * single pixel. */
constexpr int ATLAS_W = FRAMES * 8;
constexpr int ATLAS_H = 8;
uint16_t g_atlas[ATLAS_H][ATLAS_W];

VxpeSprite565 make_atlas_sprite() {
    VxpeSprite565 s;
    std::memset(&s, 0, sizeof(s));
    s.pixels = &g_atlas[0][0];
    s.width = ATLAS_W;
    s.height = ATLAS_H;
    s.stride = ATLAS_W;
    s.opaque = 1;
    return s;
}

void build_atlas() {
    for (int y = 0; y < ATLAS_H; ++y) {
        for (int x = 0; x < ATLAS_W; ++x) {
            g_atlas[y][x] = (uint16_t)(((x / 8) + 1) << 11);
        }
    }
}

/* ------------------------------------------------------------------ the arms */

void test_struct_surface() {
    for (int i = 0; i < FRAMES; ++i) {
        g_rects[i].x = (int16_t)(i * 8);
        g_rects[i].y = 0;
        g_rects[i].w = 8;
        g_rects[i].h = 8;
    }

    /* An untouched clip is the clip it always was: the four appended fields read as
     * "no tags, unit scale, legacy cursor", which is what keeps every sample's frame
     * hashes where they are. */
    VxpeAnimClip untouched;
    std::memset(&untouched, 0, sizeof(untouched));
    untouched.frames = g_rects;
    untouched.durations_ms = kDurations;
    untouched.frame_count = FRAMES;
    untouched.frame_ms = 40;
    untouched.loop = 1;
    check(untouched.tags == nullptr, "a zero-filled clip names no tag table");
    check(untouched.tag_count == 0, "and no tag count");
    check(untouched.duration_scale_q8 == 0, "and a zero scale means the unit");
    check(untouched.mode == VXPE_ANIM_MODE_LEGACY, "and mode 0 is the legacy cursor");

    /* Positional initialisation, which is what the sampled atlases use, must still
     * compile and must leave the new fields at their defaults. */
    const VxpeAnimClip positional = {g_rects, kDurations, FRAMES, 40, 1, 0,
                                     nullptr, 0, 0, VXPE_ANIM_MODE_LEGACY, 0};
    check(positional.loop == 1, "the legacy fields keep their positions");
    check(positional.tags == nullptr && positional.tag_count == 0,
          "and the appended ones default to nothing");
    check(positional.duration_scale_q8 == 0 && positional.mode == VXPE_ANIM_MODE_LEGACY,
          "including the cursor mode");

    /* A state is unchanged in layout too: the new laws needed no new field, so an
     * existing caller's zeroed state is still a playable one. */
    VxpeAnimState st;
    std::memset(&st, 0, sizeof(st));
    check(st.frame == 0 && st.elapsed_ms == 0 && st.direction == 0
              && st.finished == 0,
          "a zeroed state still reads as frame zero, not finished");

    /* The tag struct's own shape: from and to are inclusive and zero-based here,
     * where AnimationTag.gd:42-45 is one-based, so an editor tag "1..4" is {0, 3}. */
    const VxpeAnimTag t = {"probe", 0, 3};
    check(t.from == 0 && t.to == 3, "a tag's ends are inclusive frame indices");
    check(VXPE_ANIM_MODE_COUNT == 4, "four cursor modes are named");
    check(VXPE_ANIM_DURATION_UNIT_Q8 == 256, "the duration unit is Q8.8 1.0");
    check(VXPE_ONION_MAX == 8, "the onion descriptor is fixed-capacity");
    checkpoint("the struct surface and its defaults");
}

void test_tag_lookup() {
    const VxpeAnimClip clip = make_clip(VXPE_ANIM_MODE_CYCLE, 0, 0, 0);

    check(vxpe_anim_tag_find(&clip, "idle") == 0, "the first tag resolves");
    check(vxpe_anim_tag_find(&clip, "walk") == 1, "and the second");
    check(vxpe_anim_tag_find(&clip, "attack") == 2, "and the third");
    check(vxpe_anim_tag_find(&clip, "tail") == 3, "and the clamping one");
    check(vxpe_anim_tag_find(&clip, "") == 5, "the empty string is a name");
    check(vxpe_anim_tag_find(&clip, "Idle") == -1,
          "compare is exact: case differs, so the tag does not resolve");
    check(vxpe_anim_tag_find(&clip, "wal") == -1, "a prefix is not a name");
    check(vxpe_anim_tag_find(&clip, "walks") == -1, "and neither is an extension");
    check(vxpe_anim_tag_find(&clip, "ghost") == -1,
          "a null-named tag is never a match, not a null-dereference either");
    check(vxpe_anim_tag_find(&clip, "nope") == -1, "an absent name answers -1");
    check(vxpe_anim_tag_find(&clip, nullptr) == -1, "a null name is refused");
    check(vxpe_anim_tag_find(nullptr, "idle") == -1, "and a null clip");

    VxpeAnimClip bare = clip;
    bare.tags = nullptr;
    check(vxpe_anim_tag_find(&bare, "idle") == -1, "a clip with no tag table finds nothing");

    /* Indexing: the table's ends and past them. */
    check(vxpe_anim_tag_at(&clip, 0) == &g_tags[0], "index 0 is the first tag");
    check(vxpe_anim_tag_at(&clip, (uint16_t)(TAGS - 1)) == &g_tags[TAGS - 1],
          "and the last index is the last tag");
    check(vxpe_anim_tag_at(&clip, (uint16_t)TAGS) == nullptr, "one past is nothing");
    check(vxpe_anim_tag_at(&clip, 0xFFFFu) == nullptr, "and so is the widest index");
    check(vxpe_anim_tag_at(nullptr, 0) == nullptr, "a null clip has no tags");
    check(vxpe_anim_tag_at(&bare, 0) == nullptr, "nor does a clip without a table");

    /* The name really is compared byte for byte rather than by pointer: two
     * different literals with the same text resolve to the same tag. */
    char copied[8];
    std::memcpy(copied, "walk", 5);
    check(vxpe_anim_tag_find(&clip, copied) == 1,
          "a stack copy of the name finds the same tag");
    checkpoint("tags resolve by exact bytes, and indexes stay inside the table");
}

void test_tag_region() {
    const VxpeAnimClip clip = make_clip(VXPE_ANIM_MODE_CYCLE, 0, 0, 0);
    uint16_t from = 0xFFFF, to = 0xFFFF;

    check(vxpe_anim_tag_region(&clip, &g_tags[0], &from, &to) == 1, "idle resolves");
    check(from == 0 && to == 2, "as the frame indices it names");

    from = to = 0xFFFF;
    check(vxpe_anim_tag_region(&clip, &g_tags[3], &from, &to) == 1,
          "a tag whose end runs off the sheet resolves");
    check(from == 4 && to == (uint16_t)(FRAMES - 1),
          "with the far end clamped to the last frame and the near end left alone");

    check(vxpe_anim_tag_region(&clip, &g_tags[2], &from, &to) == 1, "attack resolves");
    check(from == 6 && to == 7, "over its two frames");

    /* Refusals. An origin past the last frame names nothing this clip can play, and
     * a reversed range is not a region; both leave the caller's outputs untouched
     * rather than half-written. */
    const VxpeAnimTag beyond = {"beyond", (uint16_t)(FRAMES + 4),
                                (uint16_t)(FRAMES + 6)};
    from = to = 0xA5A5;
    check(vxpe_anim_tag_region(&clip, &beyond, &from, &to) == 0,
          "an origin past the last frame is refused");
    check(from == 0xA5A5 && to == 0xA5A5, "and its outputs are not written");

    const VxpeAnimTag reversed = {"reversed", 5, 2};
    check(vxpe_anim_tag_region(&clip, &reversed, &from, &to) == 0,
          "a reversed range is refused");
    const VxpeAnimTag single = {"single", 3, 3};
    check(vxpe_anim_tag_region(&clip, &single, &from, &to) == 1,
          "a one-frame region does resolve");
    check(from == 3 && to == 3, "as itself");

    check(vxpe_anim_tag_region(&clip, nullptr, &from, &to) == 0, "no tag resolves nothing");
    check(vxpe_anim_tag_region(nullptr, &g_tags[0], &from, &to) == 0,
          "and neither does a null clip");
    check(vxpe_anim_tag_region(&clip, &g_tags[0], nullptr, &to) == 0,
          "nor a missing output");

    VxpeAnimClip empty = clip;
    empty.frame_count = 0;
    check(vxpe_anim_tag_region(&empty, &g_tags[0], &from, &to) == 0,
          "a clip with no frames has no region");

    /* get_size() at AnimationTag.gd:71-72 is to-from+1 once clamped, which is what
     * the advance guard below is sized from. The null-named ghost is still a region -
     * the name only gates lookup, never resolution - so its 1..3 counts. */
    int width = 0;
    for (int i = 0; i < TAGS; ++i) {
        uint16_t a = 0, b = 0;
        if (vxpe_anim_tag_region(&clip, &g_tags[i], &a, &b)) {
            width += (int)(b - a + 1);
        }
    }
    check(width == 3 + 3 + 2 + 4 + 3 + 1, "the table's usable regions span 16 frames");
    checkpoint("regions clamp their far end and refuse what they cannot play");
}

void test_duration_law() {
    const VxpeAnimClip flat = make_clip(VXPE_ANIM_MODE_CYCLE, 0, 0, 0);
    for (int i = 0; i < FRAMES; ++i) {
        check(vxpe_anim_frame_duration_ms(&flat, (uint16_t)i) == kDurations[i],
              "with no scale set a frame lasts the milliseconds its table says");
    }

    /* The table entries are what they are, including the two odd ones: a 0 duration
     * reads as one tick, exactly as the legacy helper did, so a cursor can never
     * divide by zero time or stall. */
    static const uint16_t with_zero[FRAMES] = {0, 1, 40, 80, 0, 160, 65535, 20};
    VxpeAnimClip zeroed = flat;
    zeroed.durations_ms = with_zero;
    check(vxpe_anim_frame_duration_ms(&zeroed, 0) == 1, "a zero duration is one tick");
    check(vxpe_anim_frame_duration_ms(&zeroed, 4) == 1, "and so is another");
    check(vxpe_anim_frame_duration_ms(&zeroed, 6) == 65535,
          "the widest table entry survives the unit multiplier");

    /* No table: every frame lasts frame_ms. */
    VxpeAnimClip none = flat;
    none.durations_ms = nullptr;
    none.frame_ms = 33;
    for (int i = 0; i < FRAMES; ++i) {
        check(vxpe_anim_frame_duration_ms(&none, (uint16_t)i) == 33,
              "a clip without a duration table uses frame_ms");
    }
    none.frame_ms = 0;
    check(vxpe_anim_frame_duration_ms(&none, 3) == 1,
          "and a frame_ms of zero is still one tick");

    /* An index the clip does not have reads frame zero rather than the memory past
     * the caller's array. */
    check(vxpe_anim_frame_duration_ms(&flat, FRAMES) == kDurations[0],
          "a frame index past the end resolves to frame zero");
    check(vxpe_anim_frame_duration_ms(&flat, 0xFFFFu) == kDurations[0],
          "including the widest index");
    check(vxpe_anim_frame_duration_ms(nullptr, 0) == 1, "a null clip has no duration");
    VxpeAnimClip noframes = flat;
    noframes.frame_count = 0;
    check(vxpe_anim_frame_duration_ms(&noframes, 0) == 1,
          "and neither does a clip without frames");

    /* The duration scale. Every arm is checked against the reference's
     * divide-by-256, which is the same number by a different route, and the two
     * extremes are stated as literals so a shared mistake cannot cover both. Note the
     * direction: this multiplies how long a frame is held, so 512 is half speed and
     * 128 is double - the same reading as Frame.gd:7's per-frame duration. */
    struct { uint16_t scale; uint16_t want40; uint16_t want160; const char* what; }
    arms[] = {
        {0, 40, 160, "zero is the unit, spelled 256"},
        {256, 40, 160, "the unit leaves a duration alone"},
        {128, 20, 80, "half the scale halves every duration, so plays twice as fast"},
        {512, 80, 320, "double the scale doubles every duration, so plays half as fast"},
        {64, 10, 40, "a quarter of the scale"},
        {1, 1, 1, "a 256th of the scale floors both frames to the one-tick minimum"},
        {4, 1, 2, "40 ms floors to the tick while 160 ms floors from 2.5 to 2"},
        {255, 39, 159, "one below the unit floors down, never up"},
        {257, 40, 160, "one above the unit still floors to the same number"},
        {65535, 10239, 40959, "the widest scale saturates inside a uint16"},
    };
    for (size_t a = 0; a < sizeof(arms) / sizeof(arms[0]); ++a) {
        VxpeAnimClip s = flat;
        s.duration_scale_q8 = arms[a].scale;
        const uint16_t got40 = vxpe_anim_frame_duration_ms(&s, 0);
        const uint16_t got160 = vxpe_anim_frame_duration_ms(&s, 5);
        char label[128];
        std::snprintf(label, sizeof(label), "%s: 40 ms -> %u, 160 ms -> %u",
                      arms[a].what, (unsigned)arms[a].want40,
                      (unsigned)arms[a].want160);
        check(got40 == arms[a].want40 && got160 == arms[a].want160, label);
        check(got40 == ref_dur(kDurations, 0, 40, arms[a].scale)
                  && got160 == ref_dur(kDurations, 5, 40, arms[a].scale),
              "and the reference's divide agrees with the core's shift");
    }

    /* Saturation: a duration the scale pushes past a uint16 lands on 65535 and never
     * wraps. The widest table entry is the one-tick clip's 65535, not the uneven
     * clip's 160 - the two fixtures are different arrays. */
    static const uint16_t widest[FRAMES] = {40, 40, 80, 40, 40, 160, 65535, 40};
    VxpeAnimClip sat = flat;
    sat.durations_ms = widest;
    sat.duration_scale_q8 = 65535;
    check(vxpe_anim_frame_duration_ms(&sat, 6) == 65535,
          "the widest entry times the widest scale saturates");
    check(vxpe_anim_frame_duration_ms(&sat, 0) == 10239,
          "and the same pair on a 40 ms frame gives the product over 256, unwrapped");
    checkpoint("the duration law: table, flat time, one-tick floor, scale, saturation");
}

void test_cursor_modes() {
    const VxpeAnimClip once = make_clip(VXPE_ANIM_MODE_ONCE, 0, 1, 1);
    const VxpeAnimClip cycle = make_clip(VXPE_ANIM_MODE_CYCLE, 0, 0, 0);
    const VxpeAnimClip pong = make_clip(VXPE_ANIM_MODE_PINGPONG, 0, 0, 0);

    /* Hand-computed anchors on the uneven table 40, 40, 80, 40, 40, 160, 40, 40.
     * The running totals are 40, 80, 160, 200, 240, 400, 440, 480, so a delta that
     * equals a total lands on the next frame at zero elapsed - the accumulator
     * spends a frame's whole duration before the cursor moves. */
    struct { uint16_t delta; int frame; uint16_t elapsed; } cycle_arms[] = {
        {0, 0, 0}, {39, 0, 39}, {40, 1, 0}, {79, 1, 39}, {80, 2, 0},
        {119, 2, 39}, {120, 2, 40}, {160, 3, 0}, {199, 3, 39}, {200, 4, 0},
        {240, 5, 0}, {360, 5, 120}, {399, 5, 159}, {400, 6, 0}, {480, 0, 0},
    };
    for (size_t i = 0; i < sizeof(cycle_arms) / sizeof(cycle_arms[0]); ++i) {
        VxpeAnimState st;
        vxpe_anim_reset_at(&st, &cycle, nullptr);
        vxpe_anim_step(&st, &cycle, nullptr, cycle_arms[i].delta);
        char label[128];
        std::snprintf(label, sizeof(label),
                      "cycle at %u ms: frame %d, elapsed %u", cycle_arms[i].delta,
                      cycle_arms[i].frame, (unsigned)cycle_arms[i].elapsed);
        check(st.frame == cycle_arms[i].frame && st.elapsed_ms == cycle_arms[i].elapsed
                  && st.finished == 0, label);
    }

    /* ONCE stops on the region's last frame and reports it, with no elapsed time
     * carried over - the same shape the legacy non-looping clip had. Played on idle
     * (0..2: 40, 40, 80) so the stop lands at 160 ms rather than at the sheet's end. */
    struct { uint16_t delta; int frame; uint16_t elapsed; int finished; } once_arms[] = {
        {0, 0, 0, 0}, {39, 0, 39, 0}, {40, 1, 0, 0}, {159, 2, 79, 0},
        {160, 2, 0, 1}, {161, 2, 0, 1}, {2000, 2, 0, 1}, {65535, 2, 0, 1},
    };
    for (size_t i = 0; i < sizeof(once_arms) / sizeof(once_arms[0]); ++i) {
        VxpeAnimState st;
        vxpe_anim_reset_at(&st, &once, &g_tags[0]);
        vxpe_anim_step(&st, &once, &g_tags[0], once_arms[i].delta);
        char label[128];
        std::snprintf(label, sizeof(label), "once at %u ms: frame %d, %u elapsed, finished %d",
                      once_arms[i].delta, once_arms[i].frame,
                      (unsigned)once_arms[i].elapsed, once_arms[i].finished);
        check(st.frame == once_arms[i].frame && st.elapsed_ms == once_arms[i].elapsed
                  && st.finished == (uint8_t)once_arms[i].finished, label);
    }
    /* A finished clip stays put however much time arrives. */
    VxpeAnimState held;
    vxpe_anim_reset_at(&held, &once, &g_tags[0]);
    vxpe_anim_step(&held, &once, &g_tags[0], 400);
    const uint16_t held_frame = held.frame;
    vxpe_anim_step(&held, &once, &g_tags[0], 400);
    vxpe_anim_step(&held, &once, &g_tags[0], 400);
    check(held_frame == 2 && held.frame == held_frame && held.finished == 1,
          "a finished clip does not restart on a later tick");

    /* PINGPONG over idle (0..2) visits 0, 1, 2, 1 with durations 40, 40, 80, 40:
     * the period is 4 steps and 200 ms, and it never reports finished. */
    struct { uint16_t delta; int frame; uint16_t elapsed; } pong_arms[] = {
        {39, 0, 39}, {40, 1, 0}, {80, 2, 0}, {119, 2, 39}, {159, 2, 79},
        {160, 1, 0}, {199, 1, 39}, {200, 0, 0}, {239, 0, 39}, {240, 1, 0},
        {399, 1, 39}, {400, 0, 0},
    };
    for (size_t i = 0; i < sizeof(pong_arms) / sizeof(pong_arms[0]); ++i) {
        VxpeAnimState st;
        vxpe_anim_reset_at(&st, &pong, &g_tags[0]);
        vxpe_anim_step(&st, &pong, &g_tags[0], pong_arms[i].delta);
        char label[128];
        std::snprintf(label, sizeof(label), "ping-pong idle at %u ms: frame %d, %u elapsed",
                      pong_arms[i].delta, pong_arms[i].frame,
                      (unsigned)pong_arms[i].elapsed);
        check(st.frame == pong_arms[i].frame && st.elapsed_ms == pong_arms[i].elapsed
                  && st.finished == 0, label);
    }

    /* The whole visit order, frame by frame, for each mode on a flat 10 ms clip. */
    struct { uint8_t mode; const char* name; int want[20]; int count; } order[] = {
        {VXPE_ANIM_MODE_CYCLE, "cycle visits every frame of the region and wraps",
         {0, 1, 2, 3, 4, 5, 6, 7, 0, 1, 2, 3}, 12},
        {VXPE_ANIM_MODE_PINGPONG, "ping-pong reverses at both ends",
         {0, 1, 2, 3, 4, 5, 6, 7, 6, 5, 4, 3, 2, 1, 0, 1}, 16},
        {VXPE_ANIM_MODE_ONCE, "once walks to the end and stops",
         {0, 1, 2, 3, 4, 5, 6, 7}, 8},
    };
    for (size_t a = 0; a < sizeof(order) / sizeof(order[0]); ++a) {
        VxpeAnimClip c = make_flat_clip(order[a].mode);
        VxpeAnimClip whole = c;
        whole.loop = 0;
        VxpeAnimState st;
        vxpe_anim_reset_at(&st, &whole, nullptr);
        int seen[20];
        seen[0] = st.frame;
        for (int i = 1; i < order[a].count; ++i) {
            vxpe_anim_step(&st, &whole, nullptr, 10);
            seen[i] = st.frame;
        }
        int wrong = 0;
        for (int i = 0; i < order[a].count; ++i) {
            wrong += seen[i] != order[a].want[i];
        }
        check(wrong == 0, order[a].name);
        /* One duration more, past the last frame: ONCE has nowhere to go and says so
         * on the frame it stopped on; a wrapping cursor just keeps moving. */
        const uint16_t last_frame = st.frame;
        vxpe_anim_step(&st, &whole, nullptr, 10);
        if (order[a].mode == VXPE_ANIM_MODE_ONCE) {
            check(st.finished == 1 && st.frame == last_frame && st.elapsed_ms == 0,
                  "and one duration past the end stops the once cursor on its last frame");
        } else {
            check(st.finished == 0, "and a looping cursor never reports stopping");
            check(st.frame != last_frame, "while the wrapping cursor keeps moving");
        }
    }

    /* Region-restricted order: walk (3..5) never shows frames 2 or 6, in any mode. */
    struct { uint8_t mode; int want[16]; int count; } regions[] = {
        {VXPE_ANIM_MODE_CYCLE, {3, 4, 5, 3, 4, 5, 3, 4, 5}, 9},
        {VXPE_ANIM_MODE_PINGPONG, {3, 4, 5, 4, 3, 4, 5, 4, 3}, 9},
        {VXPE_ANIM_MODE_ONCE, {3, 4, 5}, 3},
    };
    for (size_t a = 0; a < sizeof(regions) / sizeof(regions[0]); ++a) {
        VxpeAnimClip c = make_flat_clip((uint8_t)regions[a].mode);
        VxpeAnimState st;
        check(vxpe_anim_reset_at(&st, &c, &g_tags[1]) == 1,
              "the walk region resolves through reset");
        check(st.frame == 3, "and the cursor starts on its first frame");
        int wrong = 0;
        for (int i = 0; i < regions[a].count; ++i) {
            wrong += st.frame != regions[a].want[i];
            vxpe_anim_step(&st, &c, &g_tags[1], 10);
        }
        char label[128];
        std::snprintf(label, sizeof(label),
                      "mode %d stays inside the tagged region", (int)regions[a].mode);
        check(wrong == 0, label);
    }
    /* ref_visit is a periodic sequence for the two wrapping modes, and ref_period
     * states how long that period is: n steps for a cycle, 2n-2 for a reversal
     * because both ends are shown once per round. The claim is checked as both halves
     * - the sequence repeats on the stated period, and on no shorter one - because an
     * off-by-one in the ping-pong bounce shows up as a period that repeats early
     * (2n-1 or 2n) rather than as a wrong frame at a delta the arms above happen to
     * cover. Once and the unknown mode are excluded: they clamp at the end instead of
     * repeating, so periodicity is not their law. */
    const int wrap_modes[] = {VXPE_ANIM_MODE_CYCLE, VXPE_ANIM_MODE_PINGPONG};
    int repeats = 0, shorter = 0, period_arms = 0;
    for (size_t m = 0; m < sizeof(wrap_modes) / sizeof(wrap_modes[0]); ++m) {
        for (int n = 1; n <= FRAMES - 1; ++n) {
            const int p = ref_period(wrap_modes[m], n);
            ++period_arms;
            int same = 1;
            for (int i = 0; i < p; ++i) {
                same &= ref_visit(wrap_modes[m], 1, n, i)
                        == ref_visit(wrap_modes[m], 1, n, i + p);
            }
            repeats += same;
            for (int q = 1; q < p; ++q) {
                int all = 1;
                for (int i = 0; i < p; ++i) {
                    all &= ref_visit(wrap_modes[m], 1, n, i)
                           == ref_visit(wrap_modes[m], 1, n, i + q);
                }
                shorter += all;
            }
        }
    }
    check(period_arms == 14, "both wrapping modes measured across seven region widths");
    check(repeats == 14, "each reference sequence repeats on its stated period");
    check(shorter == 0, "and none of them repeats on a shorter one");
    check(ref_period(VXPE_ANIM_MODE_PINGPONG, 3) == 4
              && ref_period(VXPE_ANIM_MODE_PINGPONG, 2) == 2
              && ref_period(VXPE_ANIM_MODE_CYCLE, 3) == 3,
          "the periods the idle and walk arms above are read from are 4, 2 and 3");
    checkpoint("every cursor mode walks the region it was given");
}

void test_cursor_against_reference() {
    const int modes[] = {VXPE_ANIM_MODE_ONCE, VXPE_ANIM_MODE_CYCLE,
                         VXPE_ANIM_MODE_PINGPONG, 5};
    const uint16_t scales[] = {0, 128, 256, 512, 1024, 40, 65535};
    const uint16_t deltas[] = {0, 1, 7, 13, 39, 40, 41, 79, 80, 101, 160, 233, 400,
                               640, 1023, 4095};
    /* The table's own tags plus one that names a region past the sheet, so the
     * refusal branch below is a swept arm and not an unreachable claim. */
    const VxpeAnimTag offsheet = {"offsheet", (uint16_t)(FRAMES + 3),
                                  (uint16_t)(FRAMES + 5)};
    const VxpeAnimTag* swept[] = {&g_tags[0], &g_tags[1], &g_tags[2], &g_tags[3],
                                  &g_tags[4], &g_tags[5], &offsheet};
    const int swept_count = (int)(sizeof(swept) / sizeof(swept[0]));
    int modelled = 0, capped = 0, refusals = 0;
    for (int mi = 0; mi < 4; ++mi) {
        for (size_t si = 0; si < sizeof(scales) / sizeof(scales[0]); ++si) {
            for (int ti = 0; ti < swept_count; ++ti) {
                VxpeAnimClip c = make_clip((uint8_t)modes[mi], scales[si], 1, 0);
                VxpeAnimState st;
                const int resolves = vxpe_anim_reset_at(&st, &c, swept[ti]);
                uint16_t from = 0, to = 0;
                const int usable = vxpe_anim_tag_region(&c, swept[ti], &from, &to);
                check(resolves == usable,
                      "reset and region resolution agree on a tag's usability");
                if (!usable) {
                    ++refusals;
                    const uint16_t frame_before = st.frame;
                    vxpe_anim_step(&st, &c, swept[ti], 100);
                    check(st.frame == frame_before && st.frame == 0
                              && st.elapsed_ms == 0 && !st.finished,
                          "a refused tag leaves the cursor at the plain reset, forever");
                    continue;
                }
                for (size_t di = 0; di < sizeof(deltas) / sizeof(deltas[0]); ++di) {
                    const uint32_t t = deltas[di];
                    const RefCursor want = ref_cursor(c, from, to, modes[mi], t);
                    if (!want.ok) {
                        ++capped;
                        continue;
                    }
                    ++modelled;
                    VxpeAnimState s2;
                    vxpe_anim_reset_at(&s2, &c, swept[ti]);
                    if (from == to) {
                        vxpe_anim_step(&s2, &c, swept[ti], (uint16_t)t);
                        check(s2.frame == from && s2.elapsed_ms == 0,
                              "a one-frame region holds its frame and gains no time");
                        continue;
                    }
                    vxpe_anim_step(&s2, &c, swept[ti], (uint16_t)t);
                    char label[192];
                    std::snprintf(label, sizeof(label),
                                  "mode %d scale %u tag %d delta %u: frame %d elapsed %u "
                                  "finished %d, reference says %d %u %d",
                                  modes[mi], (unsigned)scales[si], ti, (unsigned)t,
                                  (int)s2.frame, (unsigned)s2.elapsed_ms,
                                  (int)s2.finished, want.frame,
                                  (unsigned)want.elapsed, want.finished);
                    check(s2.frame == (uint16_t)want.frame
                              && s2.elapsed_ms == (uint16_t)want.elapsed
                              && s2.finished == (uint8_t)want.finished, label);
                }
            }
        }
    }
    /* 4 modes x 7 scales x 7 tags x 16 deltas = 3136 requests; the refused tag
     * contributes 28 of them, and the one-frame region is only partly modelled
     * because the reference stops where the core's step guard stops. */
    check(refusals == 28, "every mode and scale swept the tag that resolves to nothing");
    check(modelled > 300, "and the reference-modelled arms count in the hundreds");
    std::printf("  cursor sweep: %d arms compared against the reference, %d refused, "
                "%d skipped because the reference hit the step guard\n",
                modelled, refusals, capped);
    char note[128];
    std::snprintf(note, sizeof(note),
                  "the cursor matches a forward-summing reference over %d arms "
                  "(%d capped by the step guard)", modelled, capped);
    checkpoint(note);
}

void test_cursor_invariants() {
    /* Three claims that hold for every mode, tag, scale and delta inside the
     * bounded sweep below, independent of where the cursor lands: it never leaves
     * the region, it never carries time the current frame's duration would have
     * spent, and a finished cursor never moves again. A wrap that overshoots by one,
     * a consume that spends a frame's time twice, and a stop that leaks past its own
     * flag all break one of these without needing the reference. */
    const int modes[] = {VXPE_ANIM_MODE_ONCE, VXPE_ANIM_MODE_CYCLE,
                         VXPE_ANIM_MODE_PINGPONG, 5};
    const uint16_t scales[] = {0, 128, 256, 512};
    int outside = 0, overfull = 0, leaky = 0, swept = 0;
    for (int mi = 0; mi < 4; ++mi) {
        for (size_t si = 0; si < sizeof(scales) / sizeof(scales[0]); ++si) {
            for (int ti = 0; ti < TAGS; ++ti) {
                VxpeAnimClip c = make_clip((uint8_t)modes[mi], scales[si], 1, 0);
                uint16_t from = 0, to = 0;
                if (!vxpe_anim_tag_region(&c, &g_tags[ti], &from, &to)) {
                    continue;
                }
                VxpeAnimState st;
                vxpe_anim_reset_at(&st, &c, &g_tags[ti]);
                for (uint16_t delta = 0; delta <= 240; delta += 11) {
                    vxpe_anim_step(&st, &c, &g_tags[ti], delta);
                    ++swept;
                    outside += st.frame < from || st.frame > to;
                    if (st.frame >= from && st.frame <= to && !st.finished
                        && from != to) {
                        const uint16_t dur = vxpe_anim_frame_duration_ms(
                            &c, st.frame);
                        overfull += st.elapsed_ms >= dur;
                    }
                    if (st.finished) {
                        const uint16_t before = st.frame;
                        vxpe_anim_step(&st, &c, &g_tags[ti], 7);
                        leaky += st.frame != before || st.elapsed_ms != 0
                                 || st.finished != 1;
                        ++swept;
                    }
                }
            }
        }
    }
    check(swept > 400, "the invariant sweep ran over hundreds of cursors");
    std::printf("  invariant sweep: %d cursor observations, %d outside a region, "
                "%d overfull accumulators, %d leaks past a stop\n",
                swept, outside, overfull, leaky);
    check(outside == 0, "no cursor ever lands outside the region it was given");
    check(overfull == 0,
          "and no unstopped cursor holds time the frame it is on would have spent");
    check(leaky == 0, "a finished cursor ignores every later tick");

    /* The whole-clip case with no tag at all, which is what the dispatcher uses:
     * frames 0..FRAMES-1 only, and the region helpers agree. */
    VxpeAnimClip c = make_clip(VXPE_ANIM_MODE_CYCLE, 0, 0, 0);
    VxpeAnimState st;
    vxpe_anim_reset_at(&st, &c, nullptr);
    int bad = 0;
    for (int i = 0; i < 200; ++i) {
        vxpe_anim_step(&st, &c, nullptr, 17);
        bad += st.frame >= FRAMES;
    }
    check(bad == 0, "an untagged cursor stays inside the clip");
    checkpoint("region, accumulator and stop-flag invariants hold");
}

void test_region_switching() {
    VxpeAnimClip c = make_clip(VXPE_ANIM_MODE_CYCLE, 0, 1, 0);
    VxpeAnimState st;
    vxpe_anim_reset_at(&st, &c, &g_tags[2]);   /* attack 6..7 */
    check(st.frame == 6, "attack starts on its own first frame");
    vxpe_anim_step(&st, &c, &g_tags[2], 40);
    check(st.frame == 7, "and one duration in it is on its last");

    /* Park a partial duration on attack's last frame, so there is carried-over time
     * for the snap to throw away: without the discard those 30 ms would count against
     * idle's 40 ms opening frame and the cursor would already be past it. */
    vxpe_anim_step(&st, &c, &g_tags[2], 30);
    check(st.frame == 7 && st.elapsed_ms == 30,
          "attack holds its last frame 30 ms in");
    /* Switch to idle while the cursor sits at 7: it must land on 0 forwards, not run
     * backwards through 6, 5, 4 ..., and the only time on the clock is the new tick. */
    vxpe_anim_step(&st, &c, &g_tags[0], 12);
    check(st.frame == 0 && st.direction == 1 && st.elapsed_ms == 12,
          "a cursor outside the new region snaps to its first frame, forwards and fresh");

    /* The same snap the other way round, into the middle of the sheet. */
    VxpeAnimState st2;
    vxpe_anim_reset_at(&st2, &c, nullptr);
    vxpe_anim_step(&st2, &c, nullptr, 5);
    check(st2.frame == 0, "the whole-clip cursor starts at frame zero");
    vxpe_anim_step(&st2, &c, &g_tags[1], 1);
    check(st2.frame == 3 && st2.elapsed_ms == 1,
          "entering the walk region from below snaps to its origin, tick included");

    /* A cursor that is inside the region is left alone: switching to a tag that
     * contains it must not restart the frame. */
    VxpeAnimState st3;
    vxpe_anim_reset_at(&st3, &c, &g_tags[3]);  /* tail 4..7 */
    vxpe_anim_step(&st3, &c, &g_tags[3], 45);
    const uint16_t at = st3.frame;
    const uint16_t el = st3.elapsed_ms;
    vxpe_anim_step(&st3, &c, &g_tags[1], 0);   /* walk 3..5, at may be outside */
    if (at >= 3 && at <= 5) {
        check(st3.frame == at && st3.elapsed_ms == el,
              "a cursor already inside the new region keeps its place and its time");
    } else {
        check(st3.frame == 3 && st3.elapsed_ms == 0,
              "and one outside it snaps to the new origin");
    }

    /* reset_at with a refused tag is a plain reset and says so. */
    const VxpeAnimTag beyond = {"beyond", 20, 24};
    VxpeAnimState st4;
    st4.frame = 5;
    check(vxpe_anim_reset_at(&st4, &c, &beyond) == 0, "a refused region is reported");
    check(st4.frame == 0 && st4.elapsed_ms == 0 && st4.direction == 1
              && st4.finished == 0,
          "and the state comes back as a plain reset, not half-initialised");
    check(vxpe_anim_reset_at(nullptr, &c, &g_tags[0]) == 0, "a null state is refused");
    check(vxpe_anim_reset_at(&st4, nullptr, &g_tags[0]) == 0,
          "and so is a null clip, which has no region either");
    checkpoint("regions switch by snapping, not by rewinding through the sheet");
}

void test_unknown_mode_and_once() {
    /* An id past the named four reads as the conservative one: forwards, stop at the
     * end. It must not wrap and must not reverse. */
    VxpeAnimClip c = make_flat_clip(9);
    VxpeAnimState st;
    vxpe_anim_reset_at(&st, &c, nullptr);
    int seen[FRAMES + 2];
    seen[0] = st.frame;
    for (int i = 1; i <= FRAMES; ++i) {
        vxpe_anim_step(&st, &c, nullptr, 10);
        seen[i] = st.frame;
    }
    int wrong = 0;
    for (int i = 0; i < FRAMES; ++i) {
        wrong += seen[i] != i;
    }
    wrong += seen[FRAMES] != FRAMES - 1;
    check(wrong == 0, "an unknown cursor mode walks forwards and stops");
    check(st.finished == 1, "and reports the stop like the once mode does");
    checkpoint("an unnamed cursor mode is the conservative one");
}

void test_legacy_equivalence() {
    /* The mapping the header claims: mode 0 with loop off is ONCE, loop on with
     * ping_pong off is CYCLE, and loop on with ping_pong on is PINGPONG. Each pair is
     * played through vxpe2d_anim_update, which runs the untouched legacy body, and
     * through vxpe_anim_step in LEGACY mode; the two cursors must be identical. */
    const uint8_t pairs[][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    for (size_t p = 0; p < sizeof(pairs) / sizeof(pairs[0]); ++p) {
        VxpeAnimClip legacy = make_clip(VXPE_ANIM_MODE_LEGACY, 0, pairs[p][0],
                                       pairs[p][1]);
        for (uint16_t delta = 0; delta < 900; delta += 7) {
            VxpeAnimState a, b;
            vxpe2d_anim_reset(&a);
            std::memset(&b, 0, sizeof(b));
            b.direction = 1;
            vxpe2d_anim_update(&a, &legacy, delta);
            vxpe_anim_step(&b, &legacy, nullptr, delta);
            char label[192];
            std::snprintf(label, sizeof(label),
                          "loop %d ping_pong %d at delta %u: the step law and the legacy "
                          "body disagree (frame %d vs %d, elapsed %u vs %u)",
                          (int)pairs[p][0], (int)pairs[p][1], (unsigned)delta,
                          (int)a.frame, (int)b.frame, (unsigned)a.elapsed_ms,
                          (unsigned)b.elapsed_ms);
            check(a.frame == b.frame && a.elapsed_ms == b.elapsed_ms
                      && a.finished == b.finished && a.direction == b.direction,
                  label);
        }
    }

    /* And the reverse claim: a clip that leaves the new fields alone runs the legacy
     * body even through the dispatcher, tick by tick. */
    VxpeAnimClip untouched = make_clip(VXPE_ANIM_MODE_LEGACY, 0, 1, 1);
    for (uint16_t delta = 0; delta < 600; delta += 13) {
        VxpeAnimState direct, via;
        vxpe2d_anim_reset(&direct);
        vxpe2d_anim_reset(&via);
        vxpe_anim_step(&direct, &untouched, nullptr, delta);
        vxpe2d_anim_update(&via, &untouched, delta);
        check(direct.frame == via.frame && direct.elapsed_ms == via.elapsed_ms
                  && direct.finished == via.finished,
              "the legacy clip is unaffected by the dispatcher");
    }
    checkpoint("mode 0 maps onto loop/ping_pong, and the dispatcher leaves it alone");
}

void test_dispatcher_honours_new_fields() {
    /* loop is on and ping_pong is on, which the legacy body would play as a
     * ping-pong; the clip names ONCE, so it has to stop. This is the arm that fails
     * if the dispatch in vxpe2d_anim_update is dropped. */
    VxpeAnimClip c = make_clip(VXPE_ANIM_MODE_ONCE, 0, 1, 1);
    VxpeAnimState st;
    vxpe2d_anim_reset(&st);
    for (int i = 0; i < 30; ++i) {
        vxpe2d_anim_update(&st, &c, 200);
    }
    check(st.finished == 1, "a named once mode stops even when loop says cycle");
    check(st.frame == FRAMES - 1, "on the clip's last frame");

    /* A duration scale set without a mode goes through the same door and must change
     * the cadence without changing the shape: 512 doubles every frame's time, so over
     * the same 100 ms the unit clip visits twice as many frames as the scaled one.
     * Counting the visits rather than reading the index is the point - the unit clip
     * wraps inside 100 ms, so its index says nothing about how far it got. */
    VxpeAnimClip slow = make_flat_clip(VXPE_ANIM_MODE_LEGACY);
    slow.duration_scale_q8 = 512;
    slow.loop = 1;
    VxpeAnimState a, b;
    vxpe2d_anim_reset(&a);
    vxpe2d_anim_reset(&b);
    VxpeAnimClip plain = make_flat_clip(VXPE_ANIM_MODE_LEGACY);
    plain.loop = 1;
    int a_steps = 0, b_steps = 0, a_wraps = 0, b_wraps = 0;
    for (int i = 0; i < 5; ++i) {
        const uint16_t before_a = a.frame, before_b = b.frame;
        vxpe2d_anim_update(&a, &plain, 20);
        vxpe2d_anim_update(&b, &slow, 20);
        a_steps += (int)a.frame - (int)before_a + (a.frame < before_a ? FRAMES : 0);
        b_steps += (int)b.frame - (int)before_b + (b.frame < before_b ? FRAMES : 0);
        a_wraps += a.frame < before_a;
        b_wraps += b.frame < before_b;
    }
    check(a_steps == 10 && b_steps == 5,
          "100 ms of a 10 ms clip is ten frames, of a doubled one five");
    check(a_wraps == 1 && b_wraps == 0,
          "and only the fast cursor came round the end of the sheet");
    check(a.elapsed_ms == 0 && b.elapsed_ms == 0, "and both land exactly on a boundary");

    /* The refusals the legacy guard already made still hold on the new path: a clip
     * without frames and a finished state both ignore the call. */
    VxpeAnimClip empty = c;
    empty.frame_count = 0;
    VxpeAnimState st2;
    vxpe2d_anim_reset(&st2);
    vxpe2d_anim_update(&st2, &empty, 500);
    check(st2.frame == 0 && st2.elapsed_ms == 0, "a frameless clip advances nothing");
    st2.finished = 1;
    vxpe2d_anim_update(&st2, &c, 500);
    check(st2.frame == 0, "a finished state does not restart through the dispatcher");

    /* The same refusal on the legacy door, where the guard above the body is the
     * only thing that implements it: &c names a mode, so it is vxpe_anim_step's own
     * `finished` test that stops that one. A clip that names nothing runs the old
     * body, whose branches happily walk a cursor that has already stopped - 500 ms
     * from frame 3 of a 10 ms clip is the last frame. */
    VxpeAnimClip stopped = make_flat_clip(VXPE_ANIM_MODE_LEGACY);
    stopped.loop = 0;
    VxpeAnimState st3;
    vxpe2d_anim_reset(&st3);
    st3.frame = 3;
    st3.direction = 1;
    st3.finished = 1;
    vxpe2d_anim_update(&st3, &stopped, 500);
    check(st3.frame == 3 && st3.elapsed_ms == 0 && st3.finished == 1,
          "the update guard, not the step helper, is what refuses a finished legacy clip");
    checkpoint("mode or a duration scale on a clip routes the whole update into this module");
}

void test_onion_frame_law() {
    /* current -+ i with the in-bounds test of OnionSkinning.gd:30-32. */
    check(vxpe_onion_frame(4, 1, 0, FRAMES) == 3, "one step back is the previous frame");
    check(vxpe_onion_frame(4, 1, 1, FRAMES) == 5, "one step forward is the next");
    check(vxpe_onion_frame(4, 3, 0, FRAMES) == 1, "three back");
    check(vxpe_onion_frame(4, 3, 1, FRAMES) == 7, "three forward, on the last frame");
    check(vxpe_onion_frame(4, 4, 1, FRAMES) == -1,
          "a fourth forward falls off the end and draws nothing");
    check(vxpe_onion_frame(0, 1, 0, FRAMES) == -1, "and one back falls off the start");
    check(vxpe_onion_frame(7, 1, 1, FRAMES) == -1, "the far side likewise");
    check(vxpe_onion_frame(7, 7, 0, FRAMES) == 0,
          "seven back from the last frame is the first");
    check(vxpe_onion_frame(7, 8, 0, FRAMES) == -1, "eight back is off the sheet");
    check(vxpe_onion_frame(0, 0, 0, FRAMES) == -1, "layer zero is the real frame, not a ghost");
    check(vxpe_onion_frame(0, -1, 0, FRAMES) == -1, "and a negative layer is nothing");
    check(vxpe_onion_frame(0, 1, 1, 0) == -1, "a clip with no frames has no neighbour");
    check(vxpe_onion_frame(0, 1, 1, -3) == -1, "nor does a negative count");
    check(vxpe_onion_frame(99, 1, 0, FRAMES) == -1,
          "a cursor past the end resolves to nothing rather than to a frame");
    check(vxpe_onion_frame(-2, 1, 1, FRAMES) == -1,
          "and a cursor before the start likewise");
    /* The two arms above are off-sheet by enough that the offset alone falls off too,
     * so they would pass even without the current test. This is the one that cannot:
     * 9 minus 2 is 7, which is a perfectly good frame - and a ghost of a frame nobody
     * is standing on. */
    check(vxpe_onion_frame(9, 2, 0, FRAMES) == -1,
          "an off-sheet cursor has no neighbours, even when an offset reaches back onto the sheet");
    check(vxpe_onion_frame(-3, 3, 1, FRAMES) == -1,
          "the same from before the start: -3 plus 3 is frame 0, and still nothing");

    /* How many ghosts each side draws around every frame of an 8-frame clip -
     * the count the editor's slider implies, computed here by brute force. */
    for (int current = 0; current < FRAMES; ++current) {
        for (int layer = 1; layer <= VXPE_ONION_MAX; ++layer) {
            const int past = vxpe_onion_frame(current, layer, 0, FRAMES);
            const int future = vxpe_onion_frame(current, layer, 1, FRAMES);
            check(past < 0 || (past == current - layer && past >= 0),
                  "a drawn past layer is exactly current minus its distance");
            check(future < 0 || (future == current + layer && future < FRAMES),
                  "a drawn future layer is exactly current plus its distance");
        }
    }
    checkpoint("the onion offsets land on the neighbour named, or on nothing");
}

void test_onion_falloff_and_tint() {
    VxpeOnionSkin o;
    std::memset(&o, 0, sizeof(o));
    o.past = 2;
    o.future = 2;
    o.opacity = VXPE_ONION_OPACITY_DEFAULT;
    o.blue_red = 1;

    check(VXPE_ONION_OPACITY_DEFAULT == 153,
          "the default opacity is the editor's 0.6 as 8-bit coverage");

    /* opacity / i, truncating: 153, 76, 51, 38, 30, 25, 21, 19. The float law is
     * 0.6, 0.3, 0.2, 0.15 - each integer step is at or below its float, never above,
     * which is what makes a ghost read as faded rather than as solid. */
    const uint8_t want[8] = {153, 76, 51, 38, 30, 25, 21, 19};
    for (int i = 1; i <= 8; ++i) {
        check(vxpe_onion_alpha(i, &o) == want[i - 1], "the falloff is opacity over i");
        check(vxpe_onion_alpha(i, &o) <= (unsigned)(VXPE_ONION_OPACITY_DEFAULT / i),
              "and never brighter than the exact quotient");
    }
    check(vxpe_onion_alpha(0, &o) == 153, "layer below one is the full strength");
    check(vxpe_onion_alpha(-4, &o) == 153, "including a negative layer");
    check(vxpe_onion_alpha(200, &o) == 0, "a far layer fades to nothing");
    check(vxpe_onion_alpha(1, nullptr) == 0, "a null descriptor draws nothing");
    /* Past a byte the divisor no longer fits, and the clamp there is a law, not a
     * convenience: 255 over 256 is zero, so the answer is nothing. Reading it as one
     * instead - the old clamp-to-255 - lights a ghost that the falloff had already
     * faded out, on the layer nobody can see. The C twin sweeps this range. */
    o.opacity = 255;
    check(vxpe_onion_alpha(256, &o) == 0, "the fullest possible opacity still dies at 256");
    check(vxpe_onion_alpha(1000, &o) == 0, "and further out");

    o.opacity = 255;
    check(vxpe_onion_alpha(1, &o) == 255, "full opacity at one step");
    check(vxpe_onion_alpha(2, &o) == 127, "and half at two");
    check(vxpe_onion_alpha(3, &o) == 85, "a third at three, truncated");
    o.opacity = 1;
    check(vxpe_onion_alpha(1, &o) == 1 && vxpe_onion_alpha(2, &o) == 0,
          "the faintest possible ghost is one coverage step and then nothing");
    o.opacity = 0;
    check(vxpe_onion_alpha(1, &o) == 0, "zero opacity is off");

    /* The tints: red behind, blue ahead, neutral when the mode is off. */
    check(o.blue_red == 1, "the descriptor above asks for blue-red");
    check(vxpe_onion_tint565(0, &o) == 0xF800u, "the past ghost is red");
    check(vxpe_onion_tint565(1, &o) == 0x001Fu, "the future ghost is blue");
    o.blue_red = 0;
    check(vxpe_onion_tint565(0, &o) == 0xFFFFu && vxpe_onion_tint565(1, &o) == 0xFFFFu,
          "with blue-red off a ghost keeps its own colours");
    check(vxpe_onion_tint565(0, nullptr) == 0xFFFFu, "and a null descriptor is neutral");
    check((VXPE_ONION_TINT_PAST565 & 0x07E0u) == 0 && (VXPE_ONION_TINT_PAST565 & 0x001Fu) == 0,
          "the past tint carries no green and no blue");
    check((VXPE_ONION_TINT_FUTURE565 & 0xF800u) == 0
              && (VXPE_ONION_TINT_FUTURE565 & 0x07E0u) == 0,
          "the future tint carries no red and no green");
    checkpoint("the falloff truncates, the tints split by side");
}

void test_onion_blit_op() {
    build_atlas();
    const VxpeSprite565 sprite = make_atlas_sprite();
    const VxpeAnimClip clip = make_clip(VXPE_ANIM_MODE_CYCLE, 0, 1, 0);
    VxpeOnionSkin o;
    std::memset(&o, 0, sizeof(o));
    o.past = 3;
    o.future = 3;
    o.opacity = VXPE_ONION_OPACITY_DEFAULT;
    o.blue_red = 1;

    VxpeBlit565 op;
    /* Refusals first: each is a case where drawing would invent a ghost. */
    check(vxpe_onion_blit(&clip, &o, 4, 1, 0, 0, 0, 0, 0, &op) == 1,
          "an in-bounds layer resolves");
    check(vxpe_onion_blit(&clip, &o, 0, 1, 0, 0, 0, 0, 0, &op) == 0,
          "a past layer off the start draws nothing");
    check(vxpe_onion_blit(&clip, &o, FRAMES - 1, 1, 1, 0, 0, 0, 0, &op) == 0,
          "a future layer off the end likewise");
    check(vxpe_onion_blit(&clip, &o, 4, 4, 0, 0, 0, 0, 0, &op) == 0,
          "a layer past the descriptor's own count is not configured");
    check(vxpe_onion_blit(&clip, &o, 4, 0, 0, 0, 0, 0, 0, &op) == 0,
          "layer zero is the real frame, not a ghost");
    check(vxpe_onion_blit(&clip, &o, 4, -1, 0, 0, 0, 0, 0, &op) == 0,
          "and a negative layer is nothing");
    o.opacity = 0;
    check(vxpe_onion_blit(&clip, &o, 4, 1, 0, 0, 0, 0, 0, &op) == 0,
          "a fully transparent onion is off");
    o.opacity = VXPE_ONION_OPACITY_DEFAULT;
    check(vxpe_onion_blit(nullptr, &o, 4, 1, 0, 0, 0, 0, 0, &op) == 0,
          "a null clip has nothing to ghost");
    check(vxpe_onion_blit(&clip, nullptr, 4, 1, 0, 0, 0, 0, 0, &op) == 0,
          "a null descriptor has no rules");
    check(vxpe_onion_blit(&clip, &o, 4, 1, 0, 0, 0, 0, 0, nullptr) == 0,
          "and no output is a refusal, not a crash");

    /* The operation's fields, one by one, against numbers derived here rather than
     * read back from the call. */
    check(vxpe_onion_blit(&clip, &o, 5, 2, 0, 40, 11, 8, 8, &op) == 1,
          "two steps back from frame 5 is frame 3, which the clip has");
    check(op.src.x == 3 * 8 && op.src.y == 0 && op.src.w == 8 && op.src.h == 8,
          "the source rectangle is the neighbour's own cell");
    check(op.dst_x == 40 && op.dst_y == 11, "the destination position passes through");
    check(op.dst_w == 8 && op.dst_h == 8, "and so does the size");
    check(op.alpha == 76, "coverage is the falloff at that distance");
    check(op.tint565 == 0xF800u, "a past ghost carries the red tint");
    check(op.blend == VXPE_BLEND_ALPHA, "and it composites rather than replaces");
    check(op.flip_x == 0 && op.flip_y == 0 && op.flip_d == 0,
          "with no flips smuggled in");
    check(op.clip_w == 0 && op.clip_h == 0, "and no clip rectangle");

    check(vxpe_onion_blit(&clip, &o, 2, 3, 1, 0, 0, 0, 0, &op) == 1,
          "three forward from frame 2 is frame 5");
    check(op.src.x == 5 * 8, "the future cell");
    check(op.tint565 == 0x001Fu, "the blue tint");
    check(op.alpha == 51, "the third-step coverage");

    o.blue_red = 0;
    check(vxpe_onion_blit(&clip, &o, 2, 1, 1, 0, 0, 0, 0, &op) == 1, "an untinted ghost resolves");
    check(op.tint565 == 0xFFFFu, "neutral tint");
    check(op.alpha == 153, "full first-step opacity");

    /* dst 0 means the source size, which is the blitter's contract the helper
     * inherits rather than re-decides. */
    check(vxpe_onion_blit(&clip, &o, 3, 1, 0, 7, 9, 0, 0, &op) == 1
              && op.dst_w == 0 && op.dst_h == 0 && op.src.w == 8,
          "a zero destination size is passed through untouched");
    checkpoint("the returned operation is the neighbour's cell at the falloff's strength");

    /* Now actually draw it. The ghost must land where its frame's cell is, must
     * composite (neither the source nor the destination survives), and must be the
     * frame at current - layer rather than current. */
    o.blue_red = 1;
    std::memset(g_fb_a, 0, sizeof(g_fb_a));
    std::memset(g_fb_b, 0, sizeof(g_fb_b));
    VxpeBlit565 drawn;
    check(vxpe_onion_blit(&clip, &o, 5, 2, 0, 0, 0, 8, 8, &drawn) == 1,
          "the ghost of frame 3, two steps back from 5");
    vxpe2d_blit(&g_fb_a[0], ONION_FB, ONION_FB, &sprite, &drawn);

    VxpeBlit565 hand;
    std::memset(&hand, 0, sizeof(hand));
    hand.src = g_rects[3];
    hand.dst_w = 8;
    hand.dst_h = 8;
    hand.alpha = 153 / 2;
    hand.tint565 = 0xF800u;
    hand.blend = VXPE_BLEND_ALPHA;
    vxpe2d_blit(&g_fb_b[0], ONION_FB, ONION_FB, &sprite, &hand);

    int differs = 0, painted = 0, outside = 0;
    for (int y = 0; y < ONION_FB; ++y) {
        for (int x = 0; x < ONION_FB; ++x) {
            const uint16_t a = g_fb_a[y * ONION_FB + x];
            if ((x < 8 && y < 8)) {
                painted += a != 0;
                differs += a != g_fb_b[y * ONION_FB + x];
            } else {
                outside += a != 0;
            }
        }
    }
    check(painted == 64, "every pixel of the ghost's cell is composited");
    check(differs == 0, "and the result is the same as a hand-built operation for that cell");
    check(outside == 0, "with nothing drawn outside the cell");

    /* Which cell was drawn. An opaque draw of the same cell with the same tint is the
     * reference: cell 3's art is (3+1) in the red field, so the opaque pixel proves
     * the rectangle and the ghost pixel then proves the fade against it. A wrong
     * rectangle - frame 5's, the current frame - is a different field value, not an
     * invisible one. */
    const uint16_t ghost = g_fb_a[0];
    check((ghost & 0x07E0u) == 0 && (ghost & 0x001Fu) == 0,
          "a red-tinted ghost over black carries only the red field");
    VxpeBlit565 wrong;
    std::memset(&wrong, 0, sizeof(wrong));
    wrong.src = g_rects[5];
    wrong.dst_w = 8;
    wrong.dst_h = 8;
    wrong.alpha = 76;
    wrong.tint565 = 0xF800u;
    wrong.blend = VXPE_BLEND_ALPHA;
    uint16_t probe[ONION_FB * ONION_FB];
    std::memset(probe, 0, sizeof(probe));
    vxpe2d_blit(&probe[0], ONION_FB, ONION_FB, &sprite, &wrong);
    check(g_fb_a[0] != probe[0],
          "it is not the current frame's own cell - frame 5 would read brighter");

    VxpeBlit565 opaque;
    std::memset(&opaque, 0, sizeof(opaque));
    opaque.src = g_rects[3];
    opaque.dst_w = 8;
    opaque.dst_h = 8;
    opaque.alpha = 255;
    opaque.tint565 = 0xF800u;
    opaque.blend = VXPE_BLEND_ALPHA;
    std::memset(probe, 0, sizeof(probe));
    vxpe2d_blit(&probe[0], ONION_FB, ONION_FB, &sprite, &opaque);
    const int solid_field = (int)((probe[0] >> 11) & 31u);
    const int ghost_field = (int)((ghost >> 11) & 31u);
    check(solid_field == 4, "an opaque cell 3 carries the red field the atlas was filled with");
    check(ghost_field > 0 && ghost_field < solid_field,
          "and the ghost is that same cell, faded by the falloff rather than solid");
    checkpoint("the cell identity and the fade are both visible in the drawn pixel");

    /* A ghost with blue-red off keeps the source's own colours, which is the
     * difference between a shape and a direction cue. */
    o.blue_red = 0;
    std::memset(g_fb_a, 0, sizeof(g_fb_a));
    check(vxpe_onion_blit(&clip, &o, 5, 1, 0, 0, 0, 8, 8, &drawn) == 1,
          "an untinted ghost resolves");
    vxpe2d_blit(&g_fb_a[0], ONION_FB, ONION_FB, &sprite, &drawn);
    check(g_fb_a[0] != 0 && (g_fb_a[0] & 0x001Fu) == 0,
          "cell 4 is red-only art, so an untinted ghost is still red-only here");
    check((drawn.tint565 & 0x07E0u) != 0,
          "but its tint is neutral, which is what lets coloured art survive the ghost");
    checkpoint("the ghost draws where its frame is, with the strength the law says");
}

void test_onion_capacity() {
    /* The descriptor's counts are the capacity: with past and future at the
     * maximum, a middle frame shows 2*VXPE_ONION_MAX requested layers and the ends
     * show fewer, and the ones that fall off the sheet refuse rather than wrap. */
    VxpeOnionSkin o;
    std::memset(&o, 0, sizeof(o));
    o.past = VXPE_ONION_MAX;
    o.future = VXPE_ONION_MAX;
    o.opacity = 255;
    o.blue_red = 1;
    VxpeBlit565 op;
    const VxpeAnimClip clip = make_clip(VXPE_ANIM_MODE_CYCLE, 0, 1, 0);
    for (int current = 0; current < FRAMES; ++current) {
        int past_drawn = 0, future_drawn = 0;
        for (int layer = 1; layer <= VXPE_ONION_MAX; ++layer) {
            past_drawn += vxpe_onion_blit(&clip, &o, current, layer, 0,
                                          0, 0, 0, 0, &op) == 1;
            future_drawn += vxpe_onion_blit(&clip, &o, current, layer, 1,
                                             0, 0, 0, 0, &op) == 1;
        }
        check(past_drawn == current, "the past side draws exactly the frames before this one");
        check(future_drawn == FRAMES - 1 - current,
              "and the future side exactly the frames after it");
    }
    checkpoint("onion layers saturate at the ends of the sheet, never wrapping");
}

void build_fixture() {
    for (int i = 0; i < FRAMES; ++i) {
        g_rects[i] = {(int16_t)(i * 8), 0, 8, 8};
    }
}

} // namespace

int main() {
    build_fixture();
    test_struct_surface();
    test_tag_lookup();
    test_tag_region();
    test_duration_law();
    test_cursor_modes();
    test_cursor_against_reference();
    test_cursor_invariants();
    test_region_switching();
    test_unknown_mode_and_once();
    test_legacy_equivalence();
    test_dispatcher_honours_new_fields();
    test_onion_frame_law();
    test_onion_falloff_and_tint();
    test_onion_blit_op();
    test_onion_capacity();
    if (g_failures == 0) {
        std::printf("PASS_ALL vxpe_anim2d_regression\n");
        return 0;
    }
    std::printf("FAILED %d checks\n", g_failures);
    return 1;
}
