#include "graphics/VxpAnim2D.h"

#include <string.h>

namespace {

/* A clip the cursor can actually be placed in: no frames means no animation, and
 * the legacy update has refused that shape since it was written. */
inline bool anim_ready(const VxpeAnimClip* clip) {
    return clip != nullptr && clip->frames != nullptr && clip->frame_count > 0u;
}

/* The cursor mode in force. A named mode wins; otherwise the legacy pair is read
 * exactly the way vxpe2d_anim_update reads it - loop off stops, loop on with
 * ping_pong on reverses at the ends, loop on with ping_pong off wraps. */
inline uint8_t effective_mode(const VxpeAnimClip* clip) {
    if (clip->mode != VXPE_ANIM_MODE_LEGACY) {
        return clip->mode;
    }
    if (clip->loop == 0u) {
        return VXPE_ANIM_MODE_ONCE;
    }
    return clip->ping_pong != 0u ? VXPE_ANIM_MODE_PINGPONG
                                 : VXPE_ANIM_MODE_CYCLE;
}

} // namespace

int vxpe_anim_tag_find(const VxpeAnimClip* clip, const char* name) {
    if (clip == nullptr || clip->tags == nullptr || name == nullptr) {
        return -1;
    }
    for (uint16_t i = 0; i < clip->tag_count; ++i) {
        const char* other = clip->tags[i].name;
        if (other == nullptr) {
            continue;
        }
        int k = 0;
        while (other[k] != '\0' && name[k] != '\0' && other[k] == name[k]) {
            ++k;
        }
        if (other[k] == '\0' && name[k] == '\0') {
            return static_cast<int>(i);
        }
    }
    return -1;
}

const VxpeAnimTag* vxpe_anim_tag_at(const VxpeAnimClip* clip, uint16_t index) {
    if (clip == nullptr || clip->tags == nullptr || index >= clip->tag_count) {
        return nullptr;
    }
    return &clip->tags[index];
}

int vxpe_anim_tag_region(const VxpeAnimClip* clip, const VxpeAnimTag* tag,
                         uint16_t* from, uint16_t* to) {
    if (!anim_ready(clip) || tag == nullptr || from == nullptr || to == nullptr) {
        return 0;
    }
    uint16_t first = tag->from;
    uint16_t last = tag->to;
    /* The far end clamps because a tag may name a region that runs off the end of a
     * shorter sheet (AnimationTimeline.gd:884's mini()); the near end does not,
     * because an origin past the last frame names nothing this clip can play and
     * silently moving it to the end would animate a different region than asked. */
    const uint16_t clip_last = static_cast<uint16_t>(clip->frame_count - 1u);
    if (last > clip_last) {
        last = clip_last;
    }
    if (first > last) {
        return 0;
    }
    *from = first;
    *to = last;
    return 1;
}

uint16_t vxpe_anim_frame_duration_ms(const VxpeAnimClip* clip, uint16_t frame) {
    if (!anim_ready(clip)) {
        return 1;
    }
    const uint16_t index = frame < clip->frame_count ? frame : static_cast<uint16_t>(0);
    uint32_t base = clip->durations_ms ? clip->durations_ms[index] : clip->frame_ms;
    if (base == 0u) {
        base = 1u;
    }
    const uint32_t mult = clip->duration_scale_q8 != 0u ? clip->duration_scale_q8
                                               : VXPE_ANIM_DURATION_UNIT_Q8;
    /* One multiply and one shift - the product of two 16-bit values always fits a
     * uint32, so there is no 64-bit path and no divider on ARMv5TE. The shift is a
     * floor, so a scale of 256 divides exactly and a longer frame rounds down. */
    uint32_t scaled = (base * mult) >> 8;
    if (scaled == 0u) {
        scaled = 1u;
    }
    if (scaled > 65535u) {
        scaled = 65535u;
    }
    return static_cast<uint16_t>(scaled);
}

void vxpe_anim_step(VxpeAnimState* state, const VxpeAnimClip* clip,
                    const VxpeAnimTag* tag, uint16_t delta_ms) {
    if (state == nullptr || !anim_ready(clip) || state->finished) {
        return;
    }
    uint16_t from = 0;
    uint16_t to = static_cast<uint16_t>(clip->frame_count - 1u);
    if (tag != nullptr && !vxpe_anim_tag_region(clip, tag, &from, &to)) {
        return;
    }
    if (state->frame < from || state->frame > to) {
        /* Switching regions mid-play: land on the new region's first frame, facing
         * forwards, with no carried-over time. Letting the cursor run backwards
         * through the frames between the two regions is how an attack started during
         * a walk ends up showing walk's tail. */
        state->frame = from;
        state->direction = 1;
        state->elapsed_ms = 0;
    }
    if (from == to) {
        /* A one-frame region has nowhere to advance to, and the editor refuses to
         * play one rather than letting the timer burn time on it
         * (AnimationTimeline.gd:891-896). The cursor stays and gains no elapsed. */
        state->frame = from;
        return;
    }
    if (state->direction == 0) {
        state->direction = 1;
    }

    const uint8_t mode = effective_mode(clip);
    uint32_t elapsed = static_cast<uint32_t>(state->elapsed_ms) + delta_ms;
    /* The guard is the region's width, not the clip's: a cycle can cross every frame
     * of the region in one tick and needs one more step to report the wrap, times the
     * slack a zero-clamped duration would otherwise allow. */
    uint32_t guard = static_cast<uint32_t>(to - from + 1u) * 4u + 4u;

    while (guard-- > 0u) {
        const uint16_t dur = vxpe_anim_frame_duration_ms(clip, state->frame);
        if (elapsed < dur) {
            break;
        }
        elapsed -= dur;
        switch (mode) {
        case VXPE_ANIM_MODE_CYCLE:
            state->frame = state->frame < to ? static_cast<uint16_t>(state->frame + 1)
                                             : from;
            break;
        case VXPE_ANIM_MODE_PINGPONG:
            if (state->direction > 0) {
                if (state->frame < to) {
                    ++state->frame;
                } else {
                    state->direction = -1;
                    if (state->frame > from) {
                        --state->frame;
                    }
                }
            } else {
                if (state->frame > from) {
                    --state->frame;
                } else {
                    state->direction = 1;
                    if (state->frame < to) {
                        ++state->frame;
                    }
                }
            }
            break;
        default:
            /* ONCE, and any mode id past the named four: the conservative reading,
             * walk forwards and stop at the end rather than invent a cursor shape no
             * caller asked for. */
            if (state->frame < to) {
                ++state->frame;
            } else {
                state->finished = 1;
                elapsed = 0;
            }
            break;
        }
        if (state->finished != 0u) {
            break;
        }
    }

    state->elapsed_ms = static_cast<uint16_t>(elapsed > 65535u ? 65535u : elapsed);
}

int vxpe_anim_reset_at(VxpeAnimState* state, const VxpeAnimClip* clip,
                       const VxpeAnimTag* tag) {
    if (state == nullptr) {
        return 0;
    }
    uint16_t from = 0;
    if (tag != nullptr) {
        uint16_t to = 0;
        if (!vxpe_anim_tag_region(clip, tag, &from, &to)) {
            state->frame = 0;
            state->elapsed_ms = 0;
            state->direction = 1;
            state->finished = 0;
            return 0;
        }
    }
    state->frame = from;
    state->elapsed_ms = 0;
    state->direction = 1;
    state->finished = 0;
    return 1;
}

int vxpe_onion_frame(int current, int layer, int future, int frame_count) {
    if (frame_count <= 0 || layer < 1) {
        /* Layer 0 is the current frame, which the caller draws for real rather than
         * as a ghost. */
        return -1;
    }
    if (current < 0 || current >= frame_count) {
        /* A cursor that is not on the sheet has no neighbours. Without this, a
         * caller that advanced past the last frame and forgot to wrap still gets a
         * ghost - current 9 with layer 2 of an 8-frame clip lands back on the sheet
         * at frame 7, which reads as a legal afterimage of a frame nobody is on. */
        return -1;
    }
    const int index = future ? current + layer : current - layer;
    return (index >= 0 && index < frame_count) ? index : -1;
}

uint8_t vxpe_onion_alpha(int layer, const VxpeOnionSkin* o) {
    if (o == nullptr) {
        return 0;
    }
    if (layer < 1) {
        return o->opacity;
    }
    if (layer > 255) {
        /* 255 is the largest numerator the descriptor can hold and 256 the smallest
         * divisor past the clamp, so the truncating quotient is zero for every
         * setting - the law has already settled on the answer, and reading it off
         * the comparison is what keeps a far layer from coming back as one instead
         * of nothing. */
        return 0;
    }
    /* opacity / i, truncating: the editor's float falloff is 0.6, 0.3, 0.2, and the
     * integer reading lands one quantum below it rather than one above. */
    return static_cast<uint8_t>(o->opacity / layer);
}

uint16_t vxpe_onion_tint565(int future, const VxpeOnionSkin* o) {
    if (o == nullptr || o->blue_red == 0u) {
        return VXPE_ONION_TINT_NEUTRAL565;
    }
    return future != 0 ? VXPE_ONION_TINT_FUTURE565 : VXPE_ONION_TINT_PAST565;
}

int vxpe_onion_blit(const VxpeAnimClip* clip, const VxpeOnionSkin* o, int current,
                    int layer, int future, int x, int y, uint16_t dst_w,
                    uint16_t dst_h, VxpeBlit565* out) {
    if (clip == nullptr || o == nullptr || out == nullptr ||
        !anim_ready(clip) || o->opacity == 0u) {
        return 0;
    }
    /* The descriptor's counts are the capacity: asking for layer 4 of a 2-layer past
     * is a caller that has fallen out of step with its own settings, and drawing a
     * ghost it never configured would put light on the canvas nobody asked for. */
    if (layer < 1 || layer > (future != 0 ? o->future : o->past)) {
        return 0;
    }
    const int index = vxpe_onion_frame(current, layer, future,
                                       static_cast<int>(clip->frame_count));
    if (index < 0) {
        return 0;
    }
    VxpeBlit565 op;
    memset(&op, 0, sizeof(op));
    op.src = clip->frames[index];
    op.dst_x = static_cast<int16_t>(x);
    op.dst_y = static_cast<int16_t>(y);
    op.dst_w = dst_w;
    op.dst_h = dst_h;
    op.tint565 = vxpe_onion_tint565(future, o);
    op.alpha = vxpe_onion_alpha(layer, o);
    op.blend = VXPE_BLEND_ALPHA;
    *out = op;
    return 1;
}
