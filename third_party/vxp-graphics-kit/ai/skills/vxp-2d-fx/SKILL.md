---
name: vxp-2d-fx
description: Đồ họa 2D/2.5D cho game MRE bằng VXPEngine — VXPGDX (atlas, tilemap, SpriteBatch, Scene2D), blit RGB565/A8, gradient có dither, ánh sáng 2D bằng lightmap thấp, VFX (vệt, tia, vòng), pixel art (palette, blend, tone-map, sub-pixel), upscale 2× từ 120×160. Dùng khi làm game 2D, UI, hiệu ứng, hoặc khi 3D không cần thiết.
---

# vxp-2d-fx

Mọi chữ ký dưới đây lấy từ header hiện tại [THEO REPO]; **vẫn mở header trước khi gọi** (struct có thêm trường).

## Stack game mới (VXPGDX)
`AssetManager → TextureAtlas → TiledMap/TiledMapRenderer → OrthographicCamera → SpriteBatch → Animation → Scene2D Stage/UI → VxpeParticlePool`
Header: `vxpgdx/{VxpGdx,TextureAtlas,TiledMap,Scene2D,Scene2DUI}.h`. Mẫu: `examples/MiniFarmDemo`.

## Primitive hay dùng (`graphics/`)
```c
// VxpRender2D.h
uint16_t vxpe2d_rgb565(uint8_t r, uint8_t g, uint8_t b);
void vxpe2d_fill_rect(uint16_t* fb, int fb_w, int fb_h, int x, int y, int w, int h, uint16_t color);
void vxpe2d_gradient_vertical(uint16_t* fb, int fb_w, int fb_h, int x, int y, int w, int h,
                              uint16_t top_color, uint16_t bottom_color);       // có bản *_dithered
int  vxpe2d_upscale2x565(uint16_t* dst, int dst_w, int dst_h, const uint16_t* src, int src_w, int src_h);
// VxpSpriteFx.h  (sprite = RGB565 + A8 alpha, định dạng VXA8)
int  vxpe2d_sprite_a8_from_vxa8(const void* data, uint32_t size, VxpeSpriteA8* out);
void vxpe2d_blit_a8(uint16_t* fb, int fb_w, int fb_h, const VxpeSpriteA8* sprite, const VxpeBlit565* op);
void vxpe2d_draw_sprite_fx(uint16_t* fb, int fb_w, int fb_h, const VxpeSpriteA8*, const VxpeBlit565*, const VxpeSpriteFxStyle*);
// VxpLight2D.h  (lightmap thấp, mặc định 60x80)
int  vxpe2d_lightmap_init(VxpeLightmap2D*, uint16_t map_w, uint16_t map_h, uint16_t screen_w, uint16_t screen_h);
void vxpe2d_lightmap_clear(VxpeLightmap2D*);
void vxpe2d_lightmap_add_radial(VxpeLightmap2D*, int sx, int sy, int radius, uint16_t color565, uint8_t intensity);
void vxpe2d_lightmap_composite_add(const VxpeLightmap2D*, uint16_t* fb, int fb_w, int fb_h, uint8_t global_alpha, int clip_h);
```
`VxpeBlit565`: `src` (rect), `dst_x/dst_y/dst_w/dst_h`, `tint565` (0xFFFF = trung tính), **`alpha`** (0 = không vẽ gì, blit thường phải truyền 255),
`blend`, `flip_x/y/d`, vùng clip (`clip_w/h==0` = cả màn).

## Mẫu khung hình 2D
```
nền (gradient dithered hoặc tile) → thế giới (tilemap, vật thể xa→gần) → ánh sáng (lightmap composite_add)
→ VFX (trail/beam/ring/burst) → UI/HUD → vm_graphic_flush_layer
```
Chỉ vẽ phần nhìn thấy (cull theo camera / hàng nhìn thấy); gom sprite qua `vxpe2d_batch_*`.

## Đồ họa phong phú rẻ tiền
Parallax (`vxpe2d_blit_parallax_x`), sàn phối cảnh (`vxpe2d_perspective_floor`), glow cộng, shade nhân, rung camera,
vệt hạt (`VxpVfx2D`). Phong cách thống nhất: `VxpArtStyle` (`vxpe_artstyle_init/apply_*`, `postprocess565`).

## Pixel art
`VxpPalette2D` (index màu, remap, ramp), `VxpBlend2D` (blend kiểu Pixelorama, số nguyên), `VxpToneMap2D` (gradient-map, posterize),
`VxpSubpix2D` (chuyển động Q8.8 → pixel nguyên, "walk"). Đọc Skill 39 của VXPEngine trước khi dùng.

## Render nhỏ rồi phóng
Cảnh nặng: vẽ ở 120×160 (76,8 KB color+depth) → `vxpe2d_upscale2x565` → HUD/chữ ở 240×320.

## Nghiệm thu
Host preview 3 trạng thái; không alloc trong khung; ngân sách; `vxp-gfx-verify`.
