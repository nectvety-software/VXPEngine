/* Procedural mesh builders for Soft3DShowcase.
 *
 * Everything is generated at startup from integer math: no model files, no
 * floats, no heap. Each mesh is centred on its own origin with an outward
 * unit normal per vertex (Q14) so the renderer can shade it per vertex.
 */
#pragma once
#include "graphics/VxpSoft3D.h"
#include <stdint.h>

/* Sized for the floor: 20x20 quads (441 vertices, 800 triangles). Smaller
 * meshes simply use less of the pool. */
#define MESH_MAX_V 512
#define MESH_MAX_F 1024
#define MESH_TEX_SIZE 16

typedef struct ShowMesh {
    VxpeSoft3DVertex verts[MESH_MAX_V];
    uint16_t idx[MESH_MAX_F * 3];
    int32_t nrm[MESH_MAX_V][3]; /* unit, Q14 */
    uint8_t illum[MESH_MAX_V];  /* per-vertex illumination / baked shadow */
    uint16_t vcount;
    uint16_t fcount;
} ShowMesh;

/* Q14 sine of a full turn expressed in Q16 (0..65535 = 0..2pi). */
int32_t mesh_sin_q14(uint32_t turn_q16);
int32_t mesh_cos_q14(uint32_t turn_q16);

/* All builders reset the mesh and return 0 on success, -1 if the requested
 * subdivision would overflow the fixed arrays. */
int mesh_sphere(ShowMesh*, int lat, int lon, int32_t radius, int uv_tiles);
int mesh_torus(ShowMesh*, int major_seg, int minor_seg, int32_t major_r,
               int32_t minor_r, int uv_tiles);
int mesh_cylinder(ShowMesh*, int seg, int32_t radius, int32_t half_h,
                  int uv_tiles);
int mesh_cube(ShowMesh*, int32_t half, int uv_tiles);
int mesh_plane(ShowMesh*, int seg, int32_t half, int uv_tiles);
