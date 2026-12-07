# VXP Graphics Kit — tài liệu · prompt · skills đồ họa cho VXPEngine (Nokia S30+)

Bộ công cụ để tự phát triển app/game có đồ họa trên **VXPEngine** (MRE `.vxp`, 240×320), rút ra từ việc dựng
địa cầu 3D phong cách YMGRE (`EarthYMGRE`). Mọi khẳng định mang nhãn **[ĐÃ CHẠY] / [THEO REPO] / [CHƯA ĐO]**.

```
docs/01_GRAPHICS_GUIDE.md       tài liệu chính: ràng buộc, chọn renderer, asset, YMGRE→VXPEngine, ánh sáng từng pixel,
                                kiểm chứng, bài học lỗi thật, quy trình phát triển
ai/PROMPT.md                    system prompt "VXP Graphics Engineer" (dán vào AI agent)
ai/PROMPT_TEMPLATES.md          7 mẫu giao việc (game 2D, vật thể 3D, port YMGRE, tối ưu, asset, debug, review)
ai/skills/                      7 skill (mỗi cái một SKILL.md có frontmatter)
  vxp-graphics-core             điểm vào: ngân sách + cây quyết định
  vxp-soft3d-textured           3D có texture trên VxpSoft3D (lưới, xoay, cull, UV)
  vxp-pixel-lighting            Lambert + Blinn-Phong từng pixel bằng số nguyên
  vxp-asset-bake                ảnh nguồn → dữ liệu RGB565 (relief, tone-map, atlas)
  vxp-ymgre-port                mang demo YMGRE sang VXPEngine + giấy phép
  vxp-gfx-verify                thang kiểm chứng 6 bậc, sanitizer, nm/objdump, hash golden
  vxp-2d-fx                     2D/2.5D: VXPGDX, blit A8, lightmap, VFX, pixel art
snippets/vxp_q14.h              sin/cos Q14, isqrt, ma trận 3×3 (header-only, đã test + biên dịch ARM)
snippets/host_preview/          stub MRE + harness chạy mã trên PC → PPM
tests/test_q14.c                kiểm chứng vxp_q14.h so với libm
```

## Cách dùng
1. **Đọc**: `docs/01_GRAPHICS_GUIDE.md` (mục 3 để chọn renderer, mục 6 cho ánh sáng, mục 8 để kiểm chứng).
2. **Giao việc cho AI**: dán `ai/PROMPT.md` làm system prompt, rồi chọn mẫu trong `ai/PROMPT_TEMPLATES.md`, điền `<…>`.
3. **Cài skills**: chép từng thư mục trong `ai/skills/` vào nơi agent của bạn đọc skill
   (ví dụ Claude Code: `<dự án>/.claude/skills/`; hoặc đính kèm `SKILL.md` khi trò chuyện).
   Dùng **cùng** `ai/skills/vxpengine-agent/` có sẵn trong repo VXPEngine (bộ đó bao quát 2D/VXPGDX, ký, đóng gói; bộ này tập trung đồ họa).
4. **Dùng mã**: `#include "vxp_q14.h"` rồi `vxpq_init()`; chép `snippets/host_preview/` vào `<dự án>/scripts/host_preview/`.

## Kiểm chứng của chính bộ kit
- `tests/test_q14.c`: sai số sin Q14 tối đa 48/16384 (≈0,3%); `isqrt` đúng; xoay Y 90° đúng; **PASS**; biên dịch ARMv5TE sạch, không dùng số thực.
- Mã tham chiếu `EarthYMGRE/src/main.c`: `nm -u` trên `main.c.obj` không có `__aeabi_f*`; chỉ `vxpe_soft3d_ray_triangle` của engine dùng số thực mềm.
- **Chưa kiểm chứng**: chạy trên VXPEmu/máy thật, FPS, ký số. Skills 2D (`vxp-2d-fx`) lấy chữ ký từ header, chưa chạy ví dụ 2D nào.

## Giấy phép & nguồn
Tài liệu/mã trong kit: dùng tự do cho dự án của bạn. Asset và mã YMGRE: **phi thương mại**, cần xin phép tác giả để dùng thương mại.
`VxpSoft3D` và các module `graphics/` là của VXPEngine (xem giấy phép của repo đó).
