#ifndef VXPE_ANIM2D_H
#define VXPE_ANIM2D_H

/*
 * VxpAnim2D - animation tags, cursor modes, a per-frame duration scale and onion skinning.
 *
 * The four laws this module owns are the ones Pixelorama's timeline runs on,
 * ported to the core's integer-only, allocation-free rules:
 *
 *   - a named frame region, so one atlas clip carries walk, attack and hurt
 *     (AnimationTag.gd:42-45 and the region maths at AnimationTimeline.gd:877-884);
 *   - a per-frame duration multiplier over a base duration (Frame.gd:7,16-17,
 *     which is a float times 1/fps - here a Q8.8 integer times milliseconds);
 *   - the three cursor modes the loop button cycles through, NO, CYCLE and
 *     PINGPONG (AnimationTimeline.gd:13 and its timeout handler at :840-866);
 *   - the afterimage layers behind and ahead of the current frame, with the
 *     opacity/i falloff and the red-past / blue-future tints
 *     (OnionSkinning.gd:3,6,28-38).
 *
 * Like every other graphics module this is pure integer arithmetic, reads no
 * allocation, and clips its own indices: a tag that names frames the clip does
 * not have is refused rather than clamped into a silent different animation.
 * The legacy pair (VxpeAnimClip.loop, VxpeAnimClip.ping_pong) still works -
 * VXPE_ANIM_MODE_LEGACY maps onto the same three behaviours - so a clip built
 * before this module exists plays exactly as it did.
 */

#include "graphics/VxpRender2D.h"

#ifdef __cplusplus
extern "C" {
#endif

/* VxpeAnimClip.mode. LEGACY is 0 on purpose: a zero-initialised or positionally
 * initialised clip must keep the loop/ping_pong law its callers already depend
 * on, so the field only changes anything once it is named. */
#define VXPE_ANIM_MODE_LEGACY 0
#define VXPE_ANIM_MODE_ONCE 1       /* stop on the region's last frame */
#define VXPE_ANIM_MODE_CYCLE 2      /* last frame wraps to the first */
#define VXPE_ANIM_MODE_PINGPONG 3   /* reverse at both ends, never finishes */
#define VXPE_ANIM_MODE_COUNT 4

/* Q8.8 unit for VxpeAnimClip.duration_scale_q8: 256 leaves a frame's duration alone, and
 * 0 is the zero-initialised spelling of the same thing. */
#define VXPE_ANIM_DURATION_UNIT_Q8 256

/* Onion layers. VXPE_ONION_MAX is the fixed capacity: Pixelorama's slider goes to
 * 10 but a phone frame does not read past the fourth neighbour, and a bounded
 * struct is what lets a caller keep the whole descriptor in static data. */
#define VXPE_ONION_MAX 8

/* The editor's default onion opacity of 0.6 (OnionSkinning.gd:6) as 8-bit
 * coverage: 0.6 * 255 = 153. */
#define VXPE_ONION_OPACITY_DEFAULT 153

/* The default past / future tints, Color.RED and Color.BLUE at Global.gd:468,477
 * quantised to RGB565. A blue-red-off descriptor uses 0xFFFF and keeps the
 * neighbour's own colours, which is what makes a ghost read as shape rather than
 * as direction. */
#define VXPE_ONION_TINT_PAST565 0xF800u
#define VXPE_ONION_TINT_FUTURE565 0x001Fu
#define VXPE_ONION_TINT_NEUTRAL565 0xFFFFu

typedef struct VxpeOnionSkin {
    uint8_t past;      /* neighbours drawn from before the current frame, 0..MAX */
    uint8_t future;    /* neighbours drawn from after it, 0..MAX */
    uint8_t opacity;   /* coverage of the layer one step away; 0 disables the draw */
    uint8_t blue_red;  /* 1 = tint past red and future blue, 0 = untinted */
} VxpeOnionSkin;

/*
 * Tags.
 *
 * vxpe_anim_tag_find() is an exact byte compare, not a case-folded one: the tag
 * names a clip's region and the caller typed it into a field, so two spellings
 * that differ only in case are two different names here. Returns the index into
 * clip->tags, or -1. Tags with no name are skipped - they cannot be found by
 * name, only reached by index.
 *
 * vxpe_anim_tag_at() is bounded by clip->tag_count, which is the only length the
 * descriptor states: an index at or past it answers NULL. The core cannot know how
 * many rows the caller actually allocated, so a table that claims more rows than it
 * has is the caller's bug and resolves into it, exactly as a clip that claims more
 * frames than its atlas carries would.
 *
 * vxpe_anim_tag_region() resolves a tag to the inclusive index pair the cursor
 * advances over. It returns 0 - and leaves the outputs untouched - for a null
 * clip, a null tag, a tag whose origin is past the last frame, or a reversed
 * range, because playing half of the wrong region is worse than not playing.
 * A `to` past the last frame is legal and clamps, the way AnimationTimeline.gd:884
 * clamps with mini().
 */
int vxpe_anim_tag_find(const VxpeAnimClip* clip, const char* name);
const VxpeAnimTag* vxpe_anim_tag_at(const VxpeAnimClip* clip, uint16_t index);
int vxpe_anim_tag_region(const VxpeAnimClip* clip, const VxpeAnimTag* tag,
                         uint16_t* from, uint16_t* to);

/*
 * Timing. One frame's duration in milliseconds: the per-frame entry when
 * durations_ms is set, else frame_ms, with 0 read as 1 exactly as the legacy
 * helper does, then scaled by clip->duration_scale_q8 (0 meaning 256) with the quotient
 * floor and a floor of 1 millisecond so a fast clip can never reach a zero
 * duration and stall the advance loop.
 *
 * A frame index at or past frame_count reads frame 0 rather than the memory past
 * the caller's array: this is public, so it cannot assume the frame is in range
 * the way the internal advance loop does.
 */
uint16_t vxpe_anim_frame_duration_ms(const VxpeAnimClip* clip, uint16_t frame);

/*
 * Advancing.
 *
 * vxpe_anim_step() is vxpe2d_anim_update() with the three new laws honoured:
 * `tag` restricts the cursor to that region (NULL means the whole clip), mode
 * picks once/cycle/ping-pong, duration_scale_q8 scales every duration. A state whose
 * frame sits outside the region snaps to the region's first frame, which is what
 * makes switching from walk to attack land on attack's first frame instead of
 * running backwards through the gap.
 *
 * The advance consumes delta_ms one frame at a time, so one call can cross
 * several frames - a 16 ms tick on a 4 ms clip moves four frames - and the
 * iteration guard is derived from the region's width, not the whole clip.
 *
 * vxpe_anim_reset_at() puts the cursor at the region's first frame with no
 * elapsed time, forwards, not finished. It returns 0 and falls back to the plain
 * reset when the region does not resolve.
 */
void vxpe_anim_step(VxpeAnimState* state, const VxpeAnimClip* clip,
                    const VxpeAnimTag* tag, uint16_t delta_ms);
int vxpe_anim_reset_at(VxpeAnimState* state, const VxpeAnimClip* clip,
                       const VxpeAnimTag* tag);

/*
 * Onion skinning.
 *
 * `layer` counts steps away from the current frame and starts at 1: layer 1 is
 * the immediate neighbour, and layer 0 - the frame itself - is refused, because
 * the caller draws the real frame through its own blit. vxpe_onion_frame()
 * returns that neighbour's index, or -1 when it falls off either end - the same
 * in-bounds test OnionSkinning.gd:32 gets from comparing against clampi(),
 * expressed without a clamp to compare. A `current` that is itself off the sheet
 * answers -1 too: frame 9 of an 8-frame clip has no neighbours, and letting its
 * layer-2 ghost resolve to frame 7 would light the canvas for a frame nobody is
 * standing on.
 *
 * vxpe_onion_alpha() is the falloff law opacity/i, integer and truncating, so a
 * ghost is never brighter than the editor's float version draws it. A layer below
 * 1 answers the descriptor's full opacity; a null descriptor answers 0, which
 * draws nothing; and a layer past 255 answers 0 whatever the opacity is, because
 * 255 is the largest numerator the descriptor can hold - the quotient has already
 * run out before the divisor stops fitting in a byte.
 *
 * vxpe_onion_blit() fills a ready-to-use op for neighbour `layer` on the
 * requested side: the region rectangle from clip->frames, coverage from the
 * falloff, tint from the blue-red flag, and VXPE_BLEND_ALPHA so a ghost lays over
 * whatever is already on screen instead of replacing it. Returns 0 and writes
 * nothing when the layer is off the ends, when the descriptor asks for no ghost,
 * or when the clip cannot resolve the frame - a caller that ignores the return
 * value draws nothing rather than frame 0 twice.
 */
int vxpe_onion_frame(int current, int layer, int future, int frame_count);
uint8_t vxpe_onion_alpha(int layer, const VxpeOnionSkin* o);
uint16_t vxpe_onion_tint565(int future, const VxpeOnionSkin* o);
int vxpe_onion_blit(const VxpeAnimClip* clip, const VxpeOnionSkin* o, int current,
                    int layer, int future, int x, int y, uint16_t dst_w,
                    uint16_t dst_h, VxpeBlit565* out);

#ifdef __cplusplus
}
#endif

#endif /* VXPE_ANIM2D_H */
