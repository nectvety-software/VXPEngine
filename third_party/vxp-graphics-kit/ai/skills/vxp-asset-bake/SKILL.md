---
name: vxp-asset-bake
description: Biến ảnh nguồn (PNG/BMP lớn) thành dữ liệu nhúng cho MRE bằng script Python tất định — đổi cỡ Lanczos, nướng relief từ normal map, tone-map giữ sắc độ, RGB565, cột lặp cho vật thể bọc, xuất header const; và hướng dẫn atlas/tilemap cho game 2D qua công cụ của VXPEngine. Dùng khi cần texture/sprite tối ưu cho Nokia S30+.
---

# vxp-asset-bake

Script tham chiếu đã chạy: `EarthYMGRE/scripts/bake_earth_tex.py` — `python3 bake_earth_tex.py W H relief gain`
(mặc định 256 128 0.85 3.0; cùng tham số → cùng hash; cần Pillow).

## Nguyên tắc
Ảnh nguồn chất lượng cao **không** vào máy. Mỗi ảnh có script + tham số; commit script, không commit file sinh nếu có thể tái tạo.

## Công thức đã dùng
- Đổi cỡ: `Image.resize((W,H), LANCZOS)`. Cột lặp: xuất `W+1` cột, `x % W`.
- **Relief từ normal map** (tangent-space): `f = 1 + K·(nx·LX + ny·LY)`, `n = byte/127.5 − 1`, đèn quy ước `(LX,LY)=(−0.55,0.55)`, kẹp `f∈[0.55,1.45]`.
- **Tone-map giữ sắc độ** (texture quá tối): `lum = 0.30r+0.59g+0.11b` (đã nhân f, /255);
  `out = (1−e^(−G·lum))/(1−e^(−G))`; `k = min(8, out/lum)`; `c' = min(255, c·f·k)` cho cả ba kênh.
  Tone-map **từng kênh** làm biển ngả tím — đã gặp.
- RGB565: `((r>>3)<<11)|((g>>2)<<5)|(b>>3)`; xuất `static const uint16_t g_tex[W*H]`, `#define TEX_W/TEX_H`.

## Chọn kích thước
| Vật thể chiếm trên màn | Texture gợi ý |
|---|---|
| Đĩa ~216 px (địa cầu) | 256×128 (64 KB) — mẫu gần nhất, hơi vỡ hạt |
| ~100 px | 128×64 (16 KB) |
| Tile/sprite 2D | 16×16–32×32, gom atlas |
Kiểm tra bằng host preview, đừng đoán.

## 2D game (công cụ VXPEngine) [THEO REPO]
`tools/vxpgdx_pack_atlas.py atlas.json game.vxat` · `tools/vxpgdx_pack_tiled.py level.tmj level.vxtm`
(nhiều tileset chung atlas: `--atlas-map`). Runtime: VXA8 (RGB565 + A8 alpha) → `vxpe2d_sprite_a8_from_vxa8`.
Không giải mã PNG trong khung hình.

## Dithering/palette (pixel art)
`VxpPalette2D`, `VxpBlend2D`, `VxpToneMap2D`: Bayer 4×4, bảng màu index, gradient-map, posterize (Skill 39 VXPEngine).
Gradient dọc có dither: `vxpe2d_gradient_vertical_dithered` (tránh dải sọc ở trời).

## Nghiệm thu
Chạy lại → cùng hash; ảnh trước/sau; dung lượng KB; nguồn ảnh + giấy phép được ghi trong README.
