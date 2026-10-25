# VXPEngine v4.11 — Lõi pixel art: palette index, một pha Bayer, sub-pixel Q8.8

Yêu cầu đặt ra là "nâng cấp lõi đồ họa lấy cảm hứng từ pixeljoint.com". Muốn
không biến nó thành thẩm mỹ chủ quan, việc đầu tiên là **đo** xem pixel art thật
đòi gì ở một renderer, rồi sửa đúng những chỗ lõi RGB565 hiện tại không đáp ứng.

Bản này thêm ba mảng vào `coremre`: **colour** (sprite đánh chỉ số + khoá palette
+ ramp trôi hue), **dither** (alpha/tint/overlay Bayer thay vì blend), và
**presentation** (vị trí Q8.8 làm tròn một lần). Toàn bộ số đo dưới đây lấy từ
artifact trong repo, không phải từ suy luận; lệnh đo lại nằm ở mục Gate.

## 1. Số đo làm căn cứ

`reports/harness_pixeljoint_survey.py` tải 10 ảnh mới nhất trên trang chủ Pixel
Joint (thứ tự của chính site, tức đã qua tuyển chọn), đọc PNG bằng
`libs/ffmpeg.exe` → rgb24, rồi ghi `reports/pixeljoint-survey/survey.json`
(đo ngày 2026-10-22T12:15:44Z). Byte ảnh chỉ sống trong `tmp/`, **không commit**;
thứ commit là measurement + URL trang + sha256 từng file.

| Đại lượng | Kết quả trên 10 ảnh | Hệ quả trong lõi |
| --- | --- | --- |
| Số màu / ảnh | median **20**, min 10, max 25, **10/10 ≤ 32** | `VXPE_PALETTE_MAX 32`, index 1 byte/pixel (5-bit plane) |
| 10 màu đầu phủ | trung bình **92.8%** pixel | cache màu trực tiếp 256 slot đáng bộ nhớ |
| Bảo hoà hai đầu ramp | tối **0.482**, sáng **0.647** (tỷ lệ 0.745) | `vxpe_pal_ramp_default()`: `sat_start = 191/256` |
| Trôi hue **trong một cụm hue** | trung bình **42.15°**, rộng nhất **88.36°** (`Pixelween: Otherwordly Being 2`) | `hue_start_q10 = -60`, `hue_end_q10 = 60` (±21° ⇒ 42°) |

Hai lần phải sửa số đo trước khi tin:

- Lần đo đầu lấy **span hue cả ảnh** (trung bình 99.9°, rộng nhất 172.15°) và
  kết luận sai là ramp phải trôi ~100°. Con số đó so hue của các object không
  liên quan trong cùng một bức (màu da cạnh màu trời), trong khi câu hỏi thật là
  "một vật thể được shade thế nào". Cách đúng: cắt các màu theo cụm hue (ngắt
  tại khoảng tròn > 45°), rồi đo cụm chứa nhiều màu nhất.
- Ngưỡng chọn màu achromatic (loại màu có bảo hoà < 0.10 trước khi đọc hai đầu
  ramp) là quyết định method, ghi thẳng trong docstring của harness.

## 2. `graphics/VxpPalette2D.h` — màu có chỉ số

Module mới (header + `src/graphics/VxpPalette2D.cpp`), C-compatible, không
heap, không float trong hot path:

- `VxpeSpritePal`: một byte chỉ số mỗi pixel, mask 1-bit MSB-first dùng chung
  hợp đồng bit với `VxpeSprite565`, `transparent` là lỗ thứ hai và có thể đặt
  `0xFF` để tắt.
- `vxpe_pal_index` dùng cùng metric với quantizer của editor:
  `2*dR^2 + 4*dG^2 + dB^2` (metric Euclid RGB thuần chọn sai màu khi ảnh có
  vùng tối). `vxpe_pal_index_cached` đi qua `VxpePalCache` 256 slot, giữ cả
  màu **gần nhì** vì đó là cặp mà dither phải xen.
- `vxpe_pal_lock_rect` / `vxpe_pal_lock_rect_dither`: ép một vùng framebuffer
  về palette; bản dither xen hai entries theo ngưỡng Bayer thay vì invent màu
  giữa.
- `vxpe_pal_remap`: cùng index plane, palette khác ⇒ hit flash / poison /
  team colour chỉ là một palette write.
- `vxpe_pal_shift565` + `VxpeRamp2D`: trôi hue/bão hoà/value bằng số nguyên
  Q10 độ (1024 = 360°) và Q8 hệ số (256 = 1.0). `sat_start`/`sat_end` là
  `uint16_t` có lý: preset mặc định cần 256 ở đầu sáng, nếu cắt về byte thì
  256 âm thầm thành 0 và ramp thành ramp xám.

**`VxpeBlitPal` cố ý không có `dst_w`/`dst_y`**: đường index là 1:1. Scale
silhouette 1bpp là cách pixel art chết; muốn to thì tác giả art to.

## 3. Một pha điểm ảnh cho cả frame

`vxpe_bayer4` / `vxpe_bayer8` (cluster-ordered, 0..15 / 0..63) định nghĩa
**một lần** trong `VxpRender2D.cpp`. Gradient, overlay fade, blit RGB565 và
blit index đều threshold theo

```c
alpha > vxpe_bayer4[(y & 3) * 4 + (x & 3)] * 17   /* alpha >= 255 sở hữu mọi ô */
```

`VxpPalette2D.h` re-export đúng cặp đó để lớp index cùng pha với lớp RGB565.
Hai ma trận khác nhau trên cùng frame đọc ra là nhiễu, dù mỗi lớp tự đúng.

API mới: `VxpeBlit565.dither`, `VxpeBlitPal.dither`, và
`vxpe2d_overlay_rect_dithered()` cho fade/tint cả vùng. Các field thêm vào
đứng **cuối struct** vì caller hiện tại 0-init — `dither = 0` giữ nguyên hành
vi cũ.

## 4. `graphics/VxpSubpix2D.h` — vị trí Q8.8

Vật lý đã làm việc Q8.8, nhưng mọi chỗ vẽ trong action2d làm `x_q8 >> 8`
(floor). Hệ quả đo được: ảnh luôn **trễ** trung bình nửa pixel, và chuyển động
chậm thì giật — 96 tick ở 85/256 px/tick, `floor` chỉ dịch **31** lần, trễ worst
**255/256** px, **0** tick đi sớm (xem `pixelart_sheet_log.txt`, panel P6).

Module mới cung cấp:

- `vxpe_spx_round_q8` / `vxpe_spx_floor_q8` / `vxpe_spx_screen_q8` — làm tròn
  nửa-up đối xứng quanh 0 mà không cộng 128 vào số học (tránh overflow vị trí
  lớn), và làm tròn **một lần sau khi trừ** gốc camera. Round riêng hai operand
  có thể lệch nguyên 1 px vì world và camera mỗi bên mang bias nửa pixel của nó.
- `VxpeSpxWalker` + `walk_init/set_vel/tick/shift/settle/place/shown`: giữ
  phần dư nên n tick luôn trong 1 px của `n*vel`; cùng 96 tick walker dịch
  **32** lần, sai số worst **117/256** px, sớm 64 / trễ 32 — sai số đối xứng,
  không tích luỹ. `settle()` khi chạm đất (giữ 0.6 px hơi dưới chân thì frame
  sau round kéo xuống 1 px, idle animation nhấp nhô); `shift()` cho knockback
  (giữ fraction), `place()` teleport; đổi tốc độ phải qua `set_vel()` để không
  dịch nhân vật bằng phần dư còn lại.
- `vxpe_cam_to_screen_x_q8/_y_q8` trong `VxpCamera2D`: body sau `vxpe_body_update`
  vẫn còn Q8.8, bẻ tròn ở đây thay vì ở call site. Shake nằm trong `origin`,
  tức **trước** phép trừ.
- Ba hàm convert là `static inline` trong header vì mỗi sample tree tự compile
  danh sách source core; nếu một hàm làm rounding kéo theo object file riêng thì
  project chỉ cần quantiser sẽ build hỏng. **Walker thì bắt buộc link**
  `VxpSubpix2D.cpp` — xem mục 7.

## 5. Bảng chi phí (host, median 16 frame)

Từ `reports/graphics-benchmark/pixelart_run_log.txt` (`vxpe_graphics_benchmark`,
`python reports/harness_pixelart_sheet.py --benchmark`). Clock máy tính, **không**
phải FPS thiết bị. Run ghi ở đây là 2026-10-22 19:36 (16 frame).

| Đường | Blend | Bayer | Màu ngoài palette phát minh (copy / blend / dither) |
| --- | ---: | ---: | --- |
| Blit 16×24 mask, alpha 136 | 0.0081 ms | 0.0044 ms | 0 / 190 / 0 |
| ADD flash 16×24, alpha 128 | 0.0058 ms | 0.0062 ms | — |
| Fade cả màn 240×320 | 0.900 ms | 0.282 ms | 76,800 / 0 |
| Gradient trời cả màn (không khoá palette) | 0.120 ms | 0.192 ms (**+60.2%**) | — |

Dòng cuối là counter-case phải nói thẳng: Bayer **đắt hơn** khi không có palette
khoá, vì gradient plain đã tự nóc ở bậc RGB565. Dither chỉ đáng khi có palette.
Dòng ADD flash là **phát hiện khi đo lại**: run trước ghi blend nhanh hơn dither
1.28×, run này ngược lại (0.93×). Ở cỡ 384 px hai đường nằm trong dải nhiễu lịch
của máy host, nên **không** được lấy tỷ số thời gian của một blit nhỏ làm kết
luận — thứ ổn định là số màu phát minh (0 / 190 / 0), và đó mới là lý do chọn dither.

| Đường | Chi phí |
| --- | ---: |
| indexed 1:1 / indexed+dither / 565 copy / 565 scale 48×72 | 0.0036 / 0.0032 / 0.0041 / **0.0713** ms (scale ≈ 20× bản 1:1) |
| Art 32×24, 2 frame | RGB565 plane 1536 B → indexed 768 B + mask 96 B + palette 3×2 B |
| Palette lock 240×320 một pass | không cache 26.294 ms (342.4 ns/px) · cache reset mỗi pass 0.526 ms (6.8 ns/px) · dithered 3.011 ms (39.2 ns/px) |
| Palette lock, cache ấm trên art đã khoá | plain 0.546 ms · dithered 0.531 ms |
| Map camera mỗi sprite call (1400 call) | floor 3.9 ns · round-once 5.8 ns |
| Walker tick / ramp 32 bước / quantise 768 px | 4.6 ns · 1.3 µs · 0.258 ms (uncached) → 0.004 ms (cached) |
| Fixture checksum | `8CDC127A32C5A4A9` |

Run này cũng chạy lại toàn bộ dòng 2.5D/3D của bảng cũ và **khớp** checksum
`2.5D ground+batch` đã công bố (`1E6C0940283BFD9A` / `181D66D8710A1531`), tức là
các dòng pixel-art ở trên đo trên đúng renderer mà bảng 2026-10-11 mô tả; thời
tuyệt đối của chúng lệch tối đa ~10% (3D exact 240×320: 4.706 → 5.189 ms).

## 6. Contact sheet và lỗi thật mà nó bắt được

`engine/coremre/tests/vxpe_pixelart_sheet.cpp` vẽ ảnh 640×768 sáu panel (sprite
blend vs dither, fade blend vs dither, gradient plain vs dither, re-skin,
palette lock, floor vs round) rồi **kiểm đếm trên chính pixel nó vẽ**;
`reports/harness_pixelart_sheet.py` build lại từ đầu (xoá exe cũ — binary stale
làm gate trông như pass), đọc PPM, kiểm mỗi panel có >1000 px lệch nền tự suy
ra, tự viết PNG bằng stdlib và ghi census vào `pixelart_sheet_log.txt`.

Defect thật tìm thấy khi xem ảnh, không phải khi chạy test: **ba panel trống
hoàn toàn**. `VxpeBlit565.clip_x/clip_y` là **toạ độ framebuffer** và struct
0-init để chúng bằng 0, nên mọi blit nằm bên phải `x = 0` bị clip sạch — và
assert "0 màu phát minh" vẫn xanh vì một vùng không vẽ gì thì không invent màu
nào. Cách sửa:

- thread `clip_x/clip_y` qua helper blit của sheet;
- mỗi claim "không phát minh màu" nay **bắt buộc** đi kèm số pixel thực đổi
  (`count_changed`).

Chứng minh gate không rỗng (red gate K): đặt lại `clip_x = clip_y = 0` →
`P1 bayer sprite: 0 of 38400 pixels changed`, **6 FAILURES**, harness abort;
revert rồi chạy lại → pass. Panel P4 cũng phải sửa: blit 1:1 bị dồn chết góc,
nay đặt dưới ô swatch với caption và assert `landed == visible` (236/236).

Ảnh: `reports/graphics-benchmark/pixelart_sheet.png`
(sha256 `a9e3ced0fc49c1aa132a5d3c07af5cb52d0fa8fc3180c340f68752f4380031a6`),
kèm bốn ảnh crop từng panel.

## 7. Gate đóng gói: hai lỗi "trông như không có lỗi"

- `VxpPalette2D.cpp` được khai báo trong `COREMRE_SOURCES`, còn
  **`VxpSubpix2D.cpp` thì không** — package vẫn "đẹp" vì `pack_core.py` copy
  nguyên thư mục `include/`, và lỗi chỉ nổ ở bước link của project dùng walker.
  `tools/pack_core.py` nay chặn: mọi header public `Vxp*.h` có bản `.cpp` tương
  ứng phải nằm trong `COREMRE_SOURCES`.
- Docs của SDK là danh sách copy tường minh và đã **thiếu** guide của ba module
  (kể cả `CORE_ACTION2D.md` từ bản trước). Thêm `PIXEL_JOINT_TECHNIQUE.md`,
  `CORE_ACTION2D.md`, `SPRITE_FORGE_INTEGRATION.md`, `RUNTIME_VERIFICATION.md`
  vào danh sách, cộng gate **link nội bộ**: file `*.md` trong package không được
  trỏ tới file không đóng gói. Gate này đỏ ngay lần chạy đầu
  (`SURFACE2D_PRIMITIVES.md -> RUNTIME_VERIFICATION.md`) — tức nó bắt được lỗi
  thật chứ không phải decor.
- PPM của các panel pixel art **không chứa byte 0 nào** (nền của sheet không có
  kênh nào chạm 0), nên auto-detection của `* text=auto` coi nó là text và
  `core.autocrlf=true` chèn CR trước mỗi byte pixel `0x0A`. Đo trong repo tạm
  với autocrlf=true: file 213 byte commit rồi checkout ra **387 byte**, digest
  lệch; với `*.ppm binary` thì về đúng 213 byte từng byte. Đã thêm
  `*.ppm/*.pgm/*.pbm binary` vào `.gitattributes` (ảnh PPM hỏng vẫn giải mã được
  thành ảnh "có vẻ đúng", nên không gate nào phía dưới tự phát hiện).
  89 PPM đang tracked vẫn byte-exact giữa worktree và index (chứa NUL nên tự
  bị coi là binary); hai file lệch digest trong `tmp/host25d-mingw/` lệch **kích
  thước bằng nhau**, tức là build output cũ bị commit rồi chạy lại, không phải
  lỗi EOL.

## 8. Test, build, package

- CTest host: **39/39 pass** (7.93 s). Thêm `vxpe_palette2d_runtime/_c_api`,
  `vxpe_dither2d_runtime/_c_api`, `vxpe_subpix2d_runtime/_c_api`; twin `_c_api`
  compile header bằng C99 để game C không vỡ khai báo.
- ARM build `examples/VampireVeilDemo` sau khi đổi preset ramp: rc=0,
  `vampire_veil.vxp` 485.739 B, APP ID `9591686`, bản **chưa ký**.
- `python tools/pack_core.py` → 327 tệp; `python tools/verify_core.py` →
  "chữ ký và toàn vẹn OK (327 tệp)".
- Link check **bản package** (không phải repo tree) bằng
  `C:/msys64/mingw64/bin/g++` trên `packaging/coremre/2.0.0`: gọi
  `vxpe_spx_walk_tick` 96 tick + `vxpe_pal_lock_rect_dither` + `vxpe_pal_ramp`
  → `pkg link OK shown=32 ramp=8`. `shown=32` khớp con số walker trong census
  panel P6, nên bản phát hành đi đúng code vừa đo.

## 9. Tài liệu

- Mới: `docs/PIXEL_JOINT_TECHNIQUE.md` (guide + mọi số đo kèm artifact),
  `docs/changelog/CHANGELOG_v4.11.md`.
- Sửa: `docs/VXPGDX.md` (mục "Pixel art (palette, dither, sub-pixel)"),
  `docs/GAME_ART_STYLES.md` (mục palette index + gate mới trong "Kiểm tra"),
  `docs/README.md` (index), `reports/graphics-benchmark/README.md` (bảng
  pixel-art + ảnh sheet), `ai/skills/vxpengine-agent/SKILLS.md` +
  `.agents/skills/vxpengine-agent/SKILLS.md` (**Skill 39**, hai bản giống
  nhau từng byte) và `SKILL.md` của cả hai cây.

## 10. Việc còn mở

- Bộ cài Windows đang cài trên PC (build 2026-10-17T06:28, khi đó còn phát hành
  dưới dạng `VXPEngine-2.0.0-Setup.exe`) là **trước** các thay đổi lõi này; phải
  build lại installer rồi cài lại mới có module pixel-art. Chưa tự ý làm.
  Từ lần đóng gói kế tiếp, `VXPEngine-2.0.0-x64.msi` là artifact Windows duy nhất
  và tự mang trình cài đặt (bootstrapper một file đã nghỉ).
- `packaging/windows/verify_release.py` vẫn chưa so manifest core với bản đã cài
  (gate parity đang chờ quyết định).
- Trang **Documentation** trong IDE chỉ đọc `docs/VXPEngine_Manual.md`
  (`app/widgets/documentation_page.py:345`) — không nạp `docs/index.html` hay
  `docs/guides/*.md` như `docs/README.md` mô tả. Guide module vì thế vào được
  qua SDK package và repo, **chưa** hiện trong IDE — cùng tình trạng với
  `CORE_ACTION2D.md`/`SURFACE2D_PRIMITIVES.md`.
- Chi phí thiết bị thật (S30+) chưa đo lại cho các đường mới; mọi con số ms ở
  trên là host clock.
