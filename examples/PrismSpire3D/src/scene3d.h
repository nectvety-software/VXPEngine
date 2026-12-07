/* scene3d.h - PrismSpire3D scene, isolated from the MRE shell.
 *
 * The scene lives in its own translation unit with no MRE dependency at all
 * (no vmsys.h, no vm_graphic_*), so the exact same code that ships to the
 * handset can also be compiled on the host and rendered to a file for
 * verification. main.c owns the layer, the timer and the HUD; this module owns
 * the 3D world.
 *
 * Nothing here allocates: every buffer is a file-scope array and the caller
 * passes in the colour and depth buffers.
 */
#ifndef PRISMSPIRE_SCENE3D_H
#define PRISMSPIRE_SCENE3D_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Build the procedural textures and meshes. Call once before scene_draw. */
void scene_init(void);

/* Render one frame. `fb` is width*height RGB565, `depth` is width*height
 * 16-bit depth (nearer = smaller). Both are owned by the caller and are fully
 * written: colour is cleared to the fog colour, depth to 65535. */
void scene_draw(uint16_t* fb, uint16_t* depth, int width, int height, uint32_t tick);

/* Faces submitted on the last scene_draw, for the HUD. */
int scene_faces(void);

/* Pixels the spire orb actually won on the last scene_draw. A pillar standing
 * between the camera and the orb does not remove the orb's triangles, it makes
 * them lose the depth test, so this number is the honest measure of whether
 * the hero object is visible. */
int scene_orb_pixels(void);

/* Short label for the HUD. */
const char* scene_caption(void);

#ifdef __cplusplus
}
#endif

#endif /* PRISMSPIRE_SCENE3D_H */
