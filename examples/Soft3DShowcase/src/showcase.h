/* Soft3DShowcase scene: three stages that walk the same ladder YMGRE documents
 * (rasterise -> light -> trace), sized for a 240x320 MRE S30+ handset.
 *
 * This header is deliberately free of MRE headers so the exact same scene code
 * runs in the host regression test.
 */
#pragma once
#include <stdint.h>
#include "graphics/VxpSoft3D.h"

enum {
    SHOW_STAGE_PRIMITIVES = 0,
    SHOW_STAGE_LIGHTING = 1,
    SHOW_STAGE_SHADOW = 2,
    SHOW_STAGE_SPRITES = 3,
    SHOW_STAGE_COUNT = 4
};

enum {
    SHOW_LIGHT_FLAT = 0,   /* one illumination value for the whole mesh */
    SHOW_LIGHT_FACE = 1,   /* NdotL per triangle */
    SHOW_LIGHT_VERTEX = 2, /* NdotL per vertex, interpolated (Gouraud) */
    SHOW_LIGHT_BAKED = 3   /* per-vertex values baked at startup (shadow) */
};

typedef struct ShowState {
    uint8_t stage;
    uint8_t spin;
    uint8_t auto_spin;
    uint8_t wireframe;
    uint8_t depth_view;
} ShowState;

void show_init(void);
void show_reset_state(ShowState* st);

/* Renders into caller-owned RGB565 + depth buffers of w x h.
 * Returns the number of pixels the rasteriser actually wrote. */
int show_draw(uint16_t* pixels, uint16_t* depth, int w, int h,
              const ShowState* st);

int show_faces_submitted(void);
const char* show_stage_name(int stage);
const char* show_stage_caption(int stage);
