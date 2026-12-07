---
name: vxp-graphics-core
description: Điểm vào cho mọi việc đồ họa trên VXPEngine/MRE (Nokia S30+, 240x320 hoặc 320x240, RGB565, ARM9 không FPU). Dùng đầu tiên khi người dùng muốn làm app/game có hình ảnh, chọn renderer, tính ngân sách bộ nhớ/pixel, hoặc hỏi "nên dùng module đồ họa nào". Định tuyến sang các skill vxp-* chuyên biệt.
---

# vxp-graphics-core

## Việc đầu tiên
1. Xác định hướng màn: **240×320 dọc** hay **320×240 ngang** (chỉ có hai lựa chọn).
2. Lập ngân sách trước khi code (bảng dưới). 3. Chọn renderer. 4. Gọi skill chuyên biệt.

## Ngân sách mẫu
| Mục | Giá trị |
|---|---|
| Pixel/khung | 76 800 |
| Layer RGB565 | 150 KB |
| Depth `uint16` | 150 KB (YMGRE dùng `float` = 300 KB → đổi) |
| 120×160 color+depth | 76,8 KB (render nhỏ, phóng 2× bằng `vxpe2d_upscale2x565`) |
| Texture nhúng | W×H×2 B (257×128 = 64 KB) |
CMake khai báo `set(RAM "800")` nhưng giới hạn thật tuỳ máy → **chưa đo = nói chưa đo**.

## Cây quyết định
| Cần | Dùng | Skill |
|---|---|---|
| Tile/sprite/UI | VXPGDX | `vxp-2d-fx` |
| Blit alpha, glow, shadow, ánh sáng 2D, VFX, pixel art | VxpRender2D/SpriteFx/Light2D/Vfx2D/Palette2D | `vxp-2d-fx` |
| Billboard + mặt phẳng phối cảnh | VxpScene25D | (đọc Skill 25/32 của VXPEngine) |
| Đua xe | VxpSuperScaler | (Skill 33) |
| 3D low-poly/cel | VxpToon3D | `vxp-soft3d-textured` (phần so sánh) |
| 3D có texture UV đúng phối cảnh | VxpSoft3D | `vxp-soft3d-textured` |
| Ánh sáng/specular từng pixel | hậu kỳ số nguyên | `vxp-pixel-lighting` |
| Ảnh nguồn → dữ liệu nhúng | script bake | `vxp-asset-bake` |
| Mang demo YMGRE sang | bảng quy đổi | `vxp-ymgre-port` |
| Chạy thử, sanitizer, ARM, golden hash | harness | `vxp-gfx-verify` |

## Luật cứng
- Số nguyên (Q14/Q8/góc 16 bit); `snippets/vxp_q14.h` có sẵn sin/cos/isqrt/ma trận.
- Không heap trong khung; buffer lớn `static`.
- Mở **header hiện tại** trước khi gọi hàm; không viết chữ ký từ trí nhớ.
- Không công bố FPS khi chưa đo trên VXPEmu/máy thật.
- Dự án layout v2: sửa `src/`, `assets/`, `scripts/`; **không** sửa tay `.vxpe/`.

## Đầu ra mong đợi
Ngân sách + lý do chọn renderer (1 câu) + đường dẫn skill kế tiếp.
