# VXPEngine v4.18 — Lõi Q14: sin/cos/isqrt/ma trận 3×3 và mẫu FixedPointLab

Yêu cầu: đưa bộ VXP Graphics Kit (đính kèm) vào lõi VXPEngine — toán Q14 phải là
module thật của core, có test, tài liệu, vendored kèm nguồn gốc, đăng ký vào
build/đóng gói, và được chứng minh bằng một mẫu chạy trên VXPEmu. Toàn bộ số liệu
đo ngày 2026-10-28 và traces về `reports/q14-fixed-point/summary.json`,
`reports/fixed_point_lab/`, `examples/FixedPointLab/tests/frame_hashes.json` và
`reports/arm-core-gate/arm-core.json`.

## Module lõi

| tệp | dòng | vai trò |
| --- | --- | --- |
| `include/graphics/VxpFixedQ14.h` | 118 | API C99: `VXPE_Q14_ONE/QUARTER/DEG()`, `vxpe_q14_sin/cos/isqrt`, `vxpe_q14_rot_x/y/z`, `vxpe_q14_mat3_mul/apply`, bảng `vxpe_q14_sin_table[256]` |
| `src/graphics/VxpFixedQ14.cpp` | 112 | nội suy tuyến tính làm tròn xuống, `isqrt` restoring digit-pair, ma trận Q14 |
| `src/graphics/Q14SinTable.inc` | 256 mục | 512 byte `.rodata`, sinh bởi `tools/generate_q14_table.py` |
| `tests/vxpe_q14_regression.cpp` | 506 | gate C++ runtime |
| `tests/vxpe_q14_c_api.c` | 136 | gate C99 cho template C mặc định |

`VxpFixedQ14.cpp` nằm trong `COREMRE_SOURCES`; `vxpe_q14_runtime` và
`vxpe_q14_c_api` nằm trong CTest; `tools/generate_q14_table.py` và
`docs/FIXED_POINT_GRAPHICS.md` được `tools/pack_core.py` đưa vào gói core.

## Bảng sin: năm số hạng, không phải ba

`tools/generate_q14_table.py` dựng 256 mục Q14 từ chuỗi Taylor năm số hạng trên
`[0, pi/4]` rồi áp đối xứng tám phần tư. `reports/q14-fixed-point/summary.json`
(sha256 bảng = `ebd7bb9a…20a8fe`) ghi:

| chuỗi | sai số lớn nhất /16384 | nội suy /16384 | plateau ở đỉnh | góc tệ nhất |
| --- | --- | --- | --- | --- |
| năm số hạng (đang dùng) | 0,76 | 2,3 (0,014%) | 1 mục | 65,46° |
| ba số hạng (kit) | 47,89 | 48,74 (0,2975%) | 4 mục | 264,38° |

Bốn mục bằng đúng 16384 liên tiếp là lý do bản ba số hạng bị loại: vật quay qua
90° đứng hình một nhịp nhìn thấy được. Test C++ dựng lại cả hai bảng và bắt buộc
biến thể ba số hạng vượt ngưỡng sai số, nên không thể "sửa" gate bằng cách quay
lại ba số hạng.

Ghi chú trung thực: `vxpe_q14_mat3_mul` cộng từng hàng trong 64 bit, và ở cờ
`-Os` của các mẫu GCC hạ phép nhân đó xuống `__aeabi_lmul` — helper số nguyên của
libgcc, không phải số thực, một lần gọi mỗi hàng mỗi ma trận. Comment cũ trong
header nói "không kéo helper nào" là sai và đã được sửa; gate ARM chỉ yêu cầu
không có `__aeabi_f*`, đúng với những gì đo được.

## Mẫu FixedPointLab

`examples/FixedPointLab` (App ID `9821913`, RAM 800 KB) vẽ một hành tinh khí theo
hai lượt: hình học 362 đỉnh / 720 mặt dựng và biến đổi bằng `vxpe_q14_*` rồi
rasterise không ánh sáng ở 120×160 (nâng 2×), sau đó tô từng pixel bằng Lambert +
Blinn-Phong số nguyên với pháp tuyến dựng lại từ bảng `isqrt`.

| số đo | giá trị | artifact |
| --- | --- | --- |
| `.vxp` | 66.579 byte | `frame_hashes.json → vxp_bytes` |
| FPS live | 15–16 | `reports/fixed_point_lab/fixed_point_lab_live.png` |
| pixel được tô | 6.625 (đĩa 93×93) | hình học `ntab_build` |
| pixel bị pass viết lại | 25.572 | `card.png` vs `card-off-4.png` |
| bảng \|nz\| | 2.117 × uint16 = 4.234 byte | `ntab_build` |
| selfcheck trên máy | `SIN30 8191 COS60 8192 ISQ 1000`, `ORT 11`, `CHK 0000 OK` | `card.png` |

Fixture tĩnh: `CARD` cố định pose (yaw 40°, pitch 18°, roll −12°) và đèn
(azimuth −45°, elevation 16°), không in tick/FPS. Bốn phím 1–4 thay một tầng bằng
identity (1 ma trận, 2 đèn phẳng, 3 bỏ specular, 4 bỏ pass từng pixel), nên mỗi
tầng có ảnh "off" riêng và năm khung là năm ảnh khác nhau:

| khung | sha256 (rút gọn) |
| --- | --- |
| `card` | `6353cf2b…` |
| `card-off-1` | `b9cf86e5…` |
| `card-off-2` | `0de9ec7f…` |
| `card-off-3` | `179ddfde…` |
| `card-off-4` | `526c12d9…` |

`card-tap4 == card-off-4` (một tap lên quả cầu = phím 4, tap thứ hai phục hồi
`card`), và `card-again == card` sau khi rời sang LIVE rồi quay lại.

## Mẫu PixeloramaLab

`examples/PixeloramaLab` (App ID `9821907`, RAM 800 KB) là mẫu test sáu module
Pixelorama A–F trên cùng một màn 240×320: sáu panel 116×96, mỗi panel chạy module
ở option canonical (A SCREEN cov 176 dither 1, B line8 tự soạn, C map duo không
posterise, D ring width 2 CIRCLE, E tolerance TOOL dạng 565, F tag walk CYCLE).
LIVE chạy một module + bảng quét toàn bộ option, CARD vẽ cả sáu và đóng băng
cursor animation ở frame 5 — khung tĩnh để hash.

| số đo | giá trị | artifact |
| --- | --- | --- |
| `.vxp` | 121.619 byte | `frame_hashes.json → vxp_bytes` |
| boot | 65 khung / 34,083 s (63–67 giữa các lần) | `frame_hashes.json → boot` |
| golden | 11 khung, 7 khung card đôi một khác nhau | `frame_hashes.json` |
| asset sinh | 12 frame 24×24, strip 96×32, layer đĩa 64×48 | `src/assets_lab.h` (210.225 byte) |
| pixel đổi theo từng identity | A 1.472 · B 4.224 · C 4.022 · D 1.194 · E 3.254 · F 1.175 | `reports/pixelorama_lab/card.png` vs `card-off-N.png` |

Digest `1`..`6` thay module đó bằng identity (COPY/255, fill phẳng, strip thô,
body không ring/shadow, plane+palette chép nguyên, một frame đóng băng), nên
fixture vừa là ảnh golden vừa là phép chứng minh từng primitive có mặt trên
framebuffer. `card-tapA == card-off-1` và tap thứ hai phục hồi `card` chứng minh
một sự kiện pen = một lần đổi trạng thái.

Đột biến `BLEND_COVERAGE` 176 → 128 rồi build lại: gate đỏ 9/11 khung — mọi khung
có panel A, còn `card-off-1` xanh vì khung đó chính là identity của A. Khôi phục
176, gate xanh lại. Cùng phép thử đo luôn độ phân giải của gate: 176 → 172 vẫn
xanh, vì 4/255 không vượt thang Bayer 4×4 (bước 17/255) lẫn làm tròn RGB565 —
thay đổi dưới ngưỡng lượng tử thì ảnh cũng không đổi. Harness đã vào danh sách
`run_windows.bat test`.

## Gate và chứng minh độ nhạy

`reports/harness_fixed_point_lab.py` build ARM, boot VXPEmu, so 8 golden và kiểm
tra: dải cảnh không chữ (y 30..236) của hai khung LIVE phải khác nhau (chứng minh
quả cầu/đèn thật sự động, không chỉ con số tick đổi), card tái nhập khớp pixel,
năm khung card đôi một khác nhau, và tap = đúng một tầng.

Đột biến `AMBIENT` 30 → 34 rồi build lại: gate đỏ đúng `card`, `card-off-1`,
`card-off-3`, `card-tap-back`, `card-again`; `card-off-2` (đèn phẳng) và
`card-off-4` (pass tắt) không đổi, đúng như phải thế. Khôi phục hằng số, gate xanh
lại (`PASS_ALL`). Harness đã vào danh sách `run_windows.bat test`.

## Kit đính kèm

`third_party/vxp-graphics-kit/` là cây kit (20 tệp, 60.118 byte,
digest `d64d2c40…64bdc9`) vendored từ `files (1).zip` → `VXP_Graphics_Kit.zip`,
mọi tệp so byte-for-byte với zip trước khi ghi manifest. Nguồn gốc, phạm vi và
điều khoản giấy phép (asset YMGRE: phi thương mại) nằm trong
`third_party/VENDOR-vxp-graphics-kit.json`. `.gitattributes` ghim
`third_party/vxp-graphics-kit/** -text` để `core.autocrlf` không đổi byte.

## Kiểm chứng chạy được

- `vxpe_q14_regression`: `PASS_ALL`, in sai số 2,30/16384, 0,76/16384, biến thể
  ba số hạng 48,74/16384, `rot_y(90)` đúng, `|m·mᵀ − I|` tệ nhất 4/16384.
- `vxpe_q14_c_api`: exit 0.
- `examples/FixedPointLab/scripts/build_arm.bat`: `.vxp` 66.579 byte; `nm -u`
  trên `main.c.obj` chỉ có `__aeabi_idiv/idivmod/uidiv/uidivmod` và hai helper
  switch Thumb, không có `__aeabi_f*`.
- `reports/harness_fixed_point_lab.py`: `PASS_ALL` sau khi khôi phục đột biến.
- `reports/harness_pixelorama_lab.py`: `PASS_ALL` (11 golden) trước và sau đột
  biến `BLEND_COVERAGE`; đột biến 128 làm đỏ 9/11 khung đúng như mô tả ở trên.
- `ctest`: 55/55 pass (7,13 s), gồm `vxpe_q14_runtime` và `vxpe_q14_c_api`.
- `reports/harness_arm_core_gate.py`: 12/12 nguồn (thêm `VxpFixedQ14.cpp`), 0
  warning, `.data`/`.bss` rỗng, `.rodata` của module đúng 512 byte (bảng sin),
  `text=480`; gate giờ đọc `nm -u` và fail nếu có ký hiệu soft-float (`flt=0` ở
  cả 12 nguồn; đối chứng probe `a*b+1.0f` bị bắt là `__aeabi_fadd/__aeabi_fmul`,
  còn `__aeabi_lmul`/`__aeabi_idiv` không bị bắt).
- `tools/pack_core.py` → `tools/verify_core.py`: 368 tệp, chữ ký và toàn vẹn OK;
  gói chứa `VxpFixedQ14.{h,cpp}`, `Q14SinTable.inc`, hai test Q14,
  `tools/generate_q14_table.py` và `docs/FIXED_POINT_GRAPHICS.md`.
