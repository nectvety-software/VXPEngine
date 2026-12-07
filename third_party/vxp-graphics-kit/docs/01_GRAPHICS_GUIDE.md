# Hướng dẫn đồ họa cho ứng dụng/game MRE (Nokia S30+) với VXPEngine

Tài liệu này gom những gì đã học và kiểm chứng khi dựng địa cầu 3D phong cách YMGRE trên VXPEngine
(dự án `EarthYMGRE`), cộng với bản đồ các module đồ họa của VXPEngine, để bạn tự phát triển app/game sau này.

Nhãn độ tin cậy dùng trong tài liệu:
- **[ĐÃ CHẠY]** — mình đã chạy/biên dịch/đo trong phiên làm việc này.
- **[THEO REPO]** — đọc từ header/tài liệu của VXPEngine hoặc YMGRE, chưa tự chạy. Luôn đối chiếu header hiện tại.
- **[CHƯA ĐO]** — chưa đo trên máy thật/VXPEmu; đừng công bố như sự thật.

---

## 1. Ràng buộc phần cứng quyết định mọi thứ

| Ràng buộc | Giá trị | Hệ quả thiết kế |
|---|---|---|
| Màn hình | **240×320 dọc** hoặc **320×240 ngang** (không có lựa chọn khác) [THEO REPO] | Tính ngân sách theo 76 800 pixel |
| Định dạng điểm ảnh | **RGB565** (16 bit) | Mọi blend/ánh sáng làm trên 5-6-5; tách kênh bằng dịch bit |
| CPU | ARM9 (ARMv5TE), **không FPU** — `float` chạy mềm, rất chậm [THEO REPO] | Dùng **số nguyên/Q-format**; tránh `float`, `sinf`, `sqrtf` trong vòng khung hình |
| Bộ nhớ | Khai báo `set(RAM "800")` trong CMake (đơn vị theo công cụ MRE); giới hạn thật tuỳ máy [CHƯA ĐO] | Buffer lớn là `static`; không dùng stack lớn; không cấp phát heap trong khung hình |
| Vòng lặp | Timer (`vm_create_timer(50, tick)`), vẽ vào layer rồi `vm_graphic_flush_layer` | Mỗi tick = một khung; không vòng `while` chờ |
| Kích thước ứng dụng | Earth: ~110 KB `.vxp` [ĐÃ CHẠY] | Texture nhúng phải nhỏ (257×128×2 B = 64 KB) |

Bảng bộ nhớ thường gặp (tính tay, [ĐÃ CHẠY] ở EarthYMGRE):

| Buffer | Kích thước |
|---|---|
| Layer RGB565 240×320 | 150 KB |
| Depth `uint16` 240×320 (VxpSoft3D/Toon3D) | 150 KB |
| Depth `float` 240×320 (YMGRE) | 300 KB — **quá lớn**, đổi sang `uint16` |
| Color + depth ở 120×160 | 76,8 KB (render nhỏ rồi phóng 2×, xem Skill 32 của VXPEngine) |
| Bảng pháp tuyến cầu (RS²≤30000) | 30 KB |

---

## 2. Nguyên tắc vàng

1. **Bake trên PC, chơi trên máy.** Việc nặng (đổi cỡ ảnh, tone-map, nướng relief/ánh sáng, tạo LUT) làm bằng Python ở máy tính, xuất ra header `const` hoặc resource. Máy chỉ nhân/dịch/tra bảng.
2. **Số nguyên toàn bộ.** Q14 cho lượng giác/ma trận, Q8 cho UV/màu, góc 16 bit (65536 = 360°). Xem `snippets/vxp_q14.h`.
3. **Cố định dung lượng.** Mảng `static` kích thước hằng; không `malloc` trong khung hình; không giải mã PNG trong vòng lặp.
4. **Loại bỏ trước khi vẽ.** Cull mặt sau, cull ngoài màn hình, chỉ xử lý pixel thuộc vật thể (kiểm tra depth ≠ 65535).
5. **Kiểm chứng bằng hình thật.** Chạy cùng mã trên PC với stub MRE, xuất PPM, nhìn bằng mắt (mục 8). Một test "đếm pixel" từng bỏ sót lỗi UV bị co 16× (Skill 34 của VXPEngine).
6. **Không công bố FPS khi chưa đo trên máy.** Thời gian đo trên PC chỉ so sánh tương đối.

---

## 3. Chọn renderer nào? (cây quyết định)

[THEO REPO] — header nằm ở `engine/coremre/include/graphics/` và `vxpgdx/`.

| Bạn muốn làm… | Dùng | Ghi chú |
|---|---|---|
| Game 2D tile/sprite, UI, bản đồ Tiled | **VXPGDX**: `AssetManager → TextureAtlas → TiledMap → OrthographicCamera → SpriteBatch → Scene2D` | Đường mặc định cho game mới; mẫu `examples/MiniFarmDemo` |
| Hiệu ứng 2D giàu màu: blit, alpha A8, glow, shadow, outline | `VxpRender2D.h`, `VxpSpriteFx.h` | `vxpe2d_blit_a8`, `vxpe2d_draw_sprite_fx`, `vxpe2d_fill_rect`, `vxpe2d_gradient_vertical` |
| Ánh sáng/bloom giả cho 2D | `VxpLight2D.h` | Lightmap thấp (mặc định 60×80), `add_radial`, `composite_add` |
| VFX: vệt, tia, vòng, nổ | `VxpVfx2D.h`, `particles/VxpParticlePool.h` | |
| Pixel art: bảng màu, dither, hoà trộn lớp, tone | `VxpPalette2D.h`, `VxpBlend2D.h`, `VxpToneMap2D.h`, `VxpSubpix2D.h` | Skill 39 của VXPEngine |
| Cảnh phối cảnh bằng billboard + mặt phẳng (viện bảo tàng, hành lang) | `VxpScene25D.h` | `vxpe25d_draw_billboard/plane/ground`, sương mù |
| Đua xe arcade pseudo-3D | `VxpSuperScaler.h` | `vxpe_superscaler_draw` |
| Low-poly/cel, có xoay yaw+pitch, depth theo pixel | `VxpToon3D.h` | Có biến thể Gouraud + texture |
| 3D có texture, UV đúng phối cảnh, depth 16 bit | **`VxpSoft3D.h`** | Dùng ở EarthYMGRE; chỉ đổ bóng **phẳng theo mặt** |
| Phong cách thị giác nhất quán | `VxpArtStyle.h` | Profile: Pixel Classic, Cozy Farm, Dark Fantasy, Neon Action… |

Quy tắc chọn nhanh: **cuộn là chính → 2D/2.5D; cần xoay tự do → Toon3D/Soft3D; cần cảm giác "ánh sáng từng pixel" → thêm bước hậu kỳ (mục 6).**

---

## 4. Quy trình asset chuẩn

```
ảnh nguồn (PNG/BMP, chất lượng cao, KHÔNG đóng gói vào máy)
   └─ script Python trên PC (deterministic, có tham số)
        ├─ đổi cỡ (Lanczos) → tone-map/relief/dither → RGB565
        └─ xuất  src/<tên>_tex.h  (static const uint16_t[])  hoặc resource .vxa8/.vxat/.vxtm
   └─ runtime: tra bảng / blit / raster
```

Đã làm cho địa cầu: `scripts/bake_earth_tex.py 256 128 0.85 3.0` (W H relief gain) [ĐÃ CHẠY, kết quả tái lập được — cùng tham số cho cùng hash].
Với game 2D dùng công cụ của VXPEngine: `tools/vxpgdx_pack_atlas.py`, `vxpgdx_pack_tiled.py` [THEO REPO].

Mẹo texture cho vật thể bọc (cầu, trụ): thêm **một cột lặp** (`W+1`, cột cuối = cột đầu) để đường nối không lộ [ĐÃ CHẠY].

---

## 5. YMGRE → VXPEngine: bảng quy đổi

YMGRE (`github.com/Yao-Mi/YMGRE`) là engine C99 chạy CPU, float, có pixel-lighting và normal map. Ghi chú đã kiểm tra khi đọc mã [THEO REPO]:

- Build RGB565 + index16: `-DYMGRE_INDEX_BITS=16 -DYMGRE_CAMERA_COLOR_DEPTH=16`.
- Có thể ghi thẳng vào buffer ngoài: `YMGRE_Creat_CameraFromTarget(id, &gre_render_target{width,height,data,zbuff}, …)`; `zbuff` là `float`.
- Hook cấp phát ở `YMGRE/CONFIG/YMGRE_Mem.c` (`GRE_malloc0/1`, `GRE_free0/1`, `GRE_memset/memcpy`) — thay bằng `vm_malloc/vm_free` nếu muốn chạy YMGRE gốc trên MRE.
- Thư viện dựng sẵn trong repo YMGRE là Linux x86_64 và **cũ hơn mã nguồn** (thiếu `YMGRE_Material_EnsureAdvanced`) [ĐÃ CHẠY khi liên kết]. Muốn dùng, biên dịch từ nguồn.
- **Giấy phép: phi thương mại.** Dùng thương mại cần xin phép tác giả.

| Tính năng YMGRE | Cách làm bằng VXPEngine (không FPU) | Mức độ |
|---|---|---|
| Texture 24-bit lớn | Đổi cỡ + RGB565, nhúng header | ✔ [ĐÃ CHẠY] |
| Normal map (chi tiết địa hình) | **Nướng relief vào màu** lúc bake (đèn quy ước góc trên-trái texture) | ✔ xấp xỉ, không đổi theo hướng đèn |
| Ánh sáng từng pixel (`RenderMode_Pixel`) | **Hậu kỳ số nguyên**: pháp tuyến cầu tra bảng 1D theo d² → Lambert (mục 6) | ✔ [ĐÃ CHẠY] cho **cầu** |
| Specular/phản chiếu (`mirrorKs`) | Blinn-Phong từng pixel, nhân mặt nạ "pixel màu biển" | ✔ [ĐÃ CHẠY] |
| Đèn điểm | Đèn **hướng** (hướng tới đèn cố định) | ✔ đơn giản hoá |
| Height map / displacement | Bỏ (lưới quá nặng) | ✘ |
| Mesh bất kỳ (nhân vật, phòng) | Cần pháp tuyến/UV từng pixel → dùng Toon3D Gouraud, hoặc bake ánh sáng vào texture/đỉnh | ◐ chưa thử |
| Depth `float` | `uint16`, xoá về 65535 mỗi khung | ✔ |
| Scene manager, loader Ogre | Không mang sang; dựng dữ liệu bằng script bake | — |

Thử khi cần ánh sáng mượt trên mesh tuỳ ý: `vxpe_toon3d_triangle_gouraud_textured` [THEO REPO, **chưa thử** — kiểm tra header]. Với vật thể có pháp tuyến giải tích (cầu, mặt phẳng, trụ), hậu kỳ từng pixel ở mục 6 rẻ và mượt hơn.

---

## 6. Ánh sáng từng pixel bằng số nguyên (công thức đã chạy)

Bối cảnh: `VxpSoft3D` chỉ có `illumination` **theo mặt** (0..255). Với lưới 20×40 sẽ thấy ô vuông. Giải pháp: vẽ vật thể **không tối** (illumination = 255, tức `NULL`), rồi **một lượt hậu kỳ** nhân sáng từng pixel.

### 6.1 Pháp tuyến cầu từ bảng 1D (không sqrt từng pixel)

Cầu bán kính màn hình `rs` px, tâm `(cx,cy)`. Với pixel cách tâm `(dx,dy)`, `d2 = dx²+dy²`:

```
nx = dx/rs,  ny = -dy/rs,  |nz| = sqrt(1 - d2/rs²)        (nz < 0: quay về camera)
bảng:  tab[d2] = isqrt(((rs² - d2) << 16) / rs²)   → |nz| ở Q8 (0..255), dựng 1 lần khi đổi zoom
```
Q14: `nx_q14 = (dx*inv)>>2`, `inv = 65536/rs`; `nz_q14 = -(tab[d2] << 6)`.
Đây là xấp xỉ **trực giao**; bán kính `rs` lấy theo viền thực: `rs = focal*R / sqrt(cz² - R²)` (cz = khoảng cách camera→tâm). Viền khớp chính xác.

### 6.2 Lambert + Blinn-Phong

```
ndl = (nx*Lx + ny*Ly + nz*Lz) >> 14;  if (ndl<0) ndl=0;     // L = hướng TỚI đèn, Q14
sh  = AMBIENT + ((DIFFUSE*ndl) >> 14);                       // AMBIENT+DIFFUSE = 255
màu = màu * (sh+1) >> 8                                      // từng kênh
H = normalize(L + V), V = (0,0,-1)
ndh > SPEC_T (≈0.94·16384) → t=(ndh-T)*256/(16384-T); t4 = t^4 (hai lần bình phương Q8)
w = clamp((b8 - max(r8,g8)) * 6, 0, 255)                     // mặt nạ "màu biển" lấy từ chính pixel
cộng (t4*w*{70,120,170}) >> 16 vào R,G,B, kẹp 255
```
Chỉ pixel có `depth != 65535` mới bị xử lý (không động vào sao/nền). Mã tham chiếu: `EarthYMGRE/src/main.c`, hàm `shade_pass`, `rebuild_normal_table` [ĐÃ CHẠY].

### 6.3 Khi nào không dùng được
Vật thể không có công thức pháp tuyến theo pixel (nhân vật, phòng): bake ánh sáng vào texture/đỉnh, hoặc Toon3D Gouraud. Đèn **không nên** quay cùng vật khi bake vào texture nếu muốn phân chia sáng-tối cố định theo camera.

---

## 7. Mẫu lặp: vật thể 3D xoay trên VxpSoft3D

```
start():  tạo layer; build_sin(); dựng lưới (đối tượng, UV); camera_init; material_init
tick():   cập nhật góc/đầu vào
draw():   clear(+depth) → nền/sao → biến đổi đỉnh (ma trận Q14) → cull mặt sau
          → vxpe_soft3d_mesh16(...) → hậu kỳ pixel → HUD → flush_layer
```
Chi tiết đã chạy (EarthYMGRE):
- **Cull mặt sau tự làm** (VxpSoft3D vẽ cả hai chiều): đỉnh hướng camera khi `rx²+ry²+rz² + rz*cz < 0` (camera ở gốc, tâm cầu ở z=cz). Mặt được giữ nếu **bất kỳ** đỉnh nào nhìn thấy → nén lại mảng chỉ số mỗi khung; giảm ~một nửa tam giác.
- **Số thực trong VxpSoft3D:** kiểm `objdump` trên bản ARM cho thấy chỉ `vxpe_soft3d_ray_triangle` (kiểm tra tia/chọn vật) gọi hàm số thực mềm; raster, clear, camera, material là số nguyên [ĐÃ CHẠY]. Đừng gọi hàm tia mỗi khung trên máy thật.
- **UV mẫu gần nhất, kẹp ở W-1** → texture rộng `W+1` để nối kinh tuyến 0.
- **Đơn vị thế giới lớn** (R=640, cz=1560 thay vì 64/156) để toạ độ nguyên không bị méo viền (bước 1 đơn vị ≈ 0,17 px).
- Ma trận xoay hợp: `M = Rx(pitch)·Rz(nghiêng trục)·Ry(tự quay)` bằng `vxpq_mat3_mul`; đỉnh `p' = M·p >> 14`.
- Sao nền: LCG cố định, vẽ **trước** vật thể (depth chưa bị ghi nên vật thể che đúng).
- Điều khiển: phím giữ → cờ trạng thái, áp dụng trong `tick`; cảm ứng chỉ dùng mã MRE `VM_PEN_EVENT_TAP/MOVE/RELEASE`.

---

## 8. Kiểm chứng (bắt buộc cho mọi thay đổi đồ họa)

| Bước | Lệnh/việc | Bắt được gì |
|---|---|---|
| 1. Chạy trên PC bằng stub MRE | `scripts/host_preview/build_host.sh <VXPEngine>` → `./host_test 40` → `earth*.ppm` | Hình sai, tối, lật, méo — **nhìn bằng mắt** |
| 2. Cực trị đầu vào | Giữ từng phím 120 khung (zoom, đèn, nghiêng) | Tràn bảng/mảng, chia 0 |
| 3. Sanitizer | Thêm `-fsanitize=address,undefined` | Tràn bộ nhớ, UB (đã sạch ở EarthYMGRE) |
| 4. Build ARM | `scripts/build_arm.sh` (hoặc IDE) | Lỗi liên kết, `__aeabi_fmul/fdiv` lọt vào (kiểm tra `arm-none-eabi-nm -u` trên `main.c.obj`) |
| 5. VXPEmu (Windows) | IDE → Run | Hành vi thật của MRE, FPS đo được — **[CHƯA ĐO] trong dự án này** |
| 6. Máy thật | Chép `.vxp` | Ký số, RAM thật, tốc độ thật |

Ghi chú: [ĐÃ CHẠY] bước 1–4. Bước 5–6 bạn cần làm. Khung hash golden (Skill 38 của VXPEngine) để chống hồi quy hình ảnh.

Debug "không thấy gì" (Skill 21): `.vxp` có tạo? resource có dữ liệu? layer tạo được? kích thước màn đúng? timer chạy? chụp đúng cửa sổ?

---

## 9. Bài học từ EarthYMGRE (lỗi thật và cách sửa)

| Triệu chứng | Nguyên nhân | Cách sửa |
|---|---|---|
| Địa cầu gần như đen dù đèn đúng | Texture gốc YMGRE rất tối (trung bình ~54/255); YMGRE bù bằng đèn cường độ 2.0, còn `illumination` chỉ làm tối (≤255) | **Nướng độ phơi sáng** vào texture (tone-map mềm `1-exp(-g·x)`) |
| Biển ngả tím sau khi tăng sáng | Tone-map từng kênh làm đổi sắc độ | Tone-map theo **độ sáng**, nhân cả 3 kênh cùng hệ số (`k = out/lum`) |
| Thấy ô vuông theo lưới | `illumination` theo mặt, bước lớn | Hậu kỳ từng pixel (mục 6) |
| Điểm sáng quá to/phẳng | Ngưỡng `SPEC_T` thấp | Nâng ngưỡng (0,94), mũ 4 |
| Chỉ có 1 hàm thiếu khi liên kết YMGRE | Thư viện `.a` dựng sẵn cũ | Biên dịch từ mã nguồn |
| Build chạy "lỗi" `returncode 2` | `| head` đóng ống làm SIGPIPE | Không cắt đầu ra lệnh build; lọc bằng `grep` ở lệnh riêng |
| Bản bake của VXPEngine sáng cả mặt sau | `vxp_bake_light.py` dùng `abs(N·L)` (hai mặt) [THEO REPO] | Tự tính `max(0, N·L)` khi cần vùng tối |
| Comment đầu file nuốt `#include` | Mất `*/` khi thay đoạn bằng script | Luôn biên dịch ngay sau khi sửa bằng script |
| Tưởng chia cho hằng số là rẻ | Ở `-Os` GCC vẫn gọi `__aeabi_idiv` cho `x / 640`, `x * 256 / K` (thấy trong `nm -u` của EarthYMGRE) [ĐÃ CHẠY] | Trong vòng pixel: nhân với nghịch đảo Q16 (`inv = 65536/rs`) rồi dịch; chỉ chia ở khởi tạo hoặc nhánh hiếm |

---

## 10. Quy trình phát triển một game/app đồ họa mới

1. **Chọn hướng + phong cách**: 240×320 hay 320×240; art style (`VxpArtStyle`).
2. **Chọn renderer** theo bảng mục 3; viết 1 câu "vì sao".
3. **Tính ngân sách** (pixel, buffer, texture) trước khi code.
4. **Tạo dự án bằng IDE/`ProjectStore`** (layout v2): `src/` + `assets/` của bạn, `.vxpe/` do engine quản lý, App ID riêng.
5. **Bake asset** bằng script trong `scripts/`; commit script, không commit khoá ký.
6. **Prototype trên PC** (stub MRE) → nhìn hình → sửa.
7. **Build ARM** → chạy VXPEmu → đo FPS thật → tối ưu (giảm lưới, 120×160, cull).
8. **Ký** bằng luồng của VXPEngine; thử máy thật.
9. **Definition of Done**: hình đúng ở mọi trạng thái cực trị; không `float` lọt vào ARM; không cảnh báo; FPS đo được ghi lại; giấy phép asset rõ ràng.

---

## Phụ lục — Tham chiếu nhanh

- `snippets/vxp_q14.h` — sin/cos Q14 (sai số ≤0,3%), `isqrt`, ma trận 3×3 Q14. Kiểm chứng: `tests/test_q14.c`.
- `ai/PROMPT.md`, `ai/PROMPT_TEMPLATES.md`, `ai/skills/` — dùng để giao việc đồ họa cho AI.
- VXPEngine: `ai/skills/vxpengine-agent/SKILLS.md` (Skill 14, 25, 27, 31–34, 38, 39), `docs/CORE_25D_3D_RENDERING.md`, `docs/GAME_ART_STYLES.md`, `docs/SUPERSCALER_ROAD.md`.
- Mã tham chiếu đã chạy: `EarthYMGRE/src/main.c`.
