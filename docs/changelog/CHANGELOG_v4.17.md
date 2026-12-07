# VXPEngine v4.17 — Lõi Pixelorama: blend mode, thư viện dither, tone map, outline, recolour, animation

Yêu cầu: đưa các hiệu ứng mà nghệ sĩ dùng trong Pixelorama lên framebuffer RGB565
240×320 của MRE — máy không có GPU, không float, không heap, không chia biến.
Sáu module mới (`A`–`F`) cộng thêm một khảo sát upstream khóa bằng chứng. Toàn bộ
số liệu đo ngày 2026-10-27 trên chính repo này và traces về
`reports/graphics-benchmark/pixelorama_run_log.txt` (benchmark, 16 frame),
`reports/graphics-benchmark/pixelorama_sheet_log.txt` (census tám panel),
`reports/pixelorama-survey/survey.json`, `reports/arm-core-gate/arm-core.json` và
`reports/qeaf/integration.json`.

## Sáu module

| module | header | `.cpp` (dòng) | gate CTest (runtime + C99) |
| --- | --- | --- | --- |
| A — 21 chế độ blend layer | `graphics/VxpBlend2D.h` | 371 | `vxpe_blend2d_*` |
| B — thư viện dither mở-ended | `graphics/VxpDitherPattern.h` | 229 | `vxpe_dither_pattern_*` |
| C — gradient map + posterise | `graphics/VxpToneMap2D.h` | 330 | `vxpe_tonemap2d_*` |
| C — posterise LUT + lab | `graphics/VxpPosterize2D.h` | 316 | `vxpe_posterize2d_*` |
| D — outline + drop shadow | `graphics/VxpOutline2D.h` | 421 | `vxpe_outline2d_*` |
| E — recolour theo tolerance | `graphics/VxpReplace2D.h` | 202 | `vxpe_replace2d_*` |
| F — tag, cursor mode, onion skin | `graphics/VxpAnim2D.h` | 289 | `vxpe_anim2d_*` |

`COREMRE_SOURCES` hiện có 83 mục và cả bảy `.cpp` trên đều nằm trong đó;
`tools/pack_core.py` từ chối đóng gói khi một header public có bản `.cpp` chưa
khai báo — đó là lỗ hổng mà `VxpSubpix2D.cpp` từng ship thành API không link được.

## Bằng chứng upstream

`reports/harness_pixelorama_survey.py` (603 dòng) đọc bản clone chốt ở commit
`4d1c3289b2b25ec42b6cfa82564026c840ff40d7` và ghi **57 fact / 27 file bằng chứng**,
`checks_failed` rỗng, đo 2026-10-22T14:26:25Z. Các fact quyết định hình dáng port:
22 case trong `BlendLayers.gdshader` (enum 24) → 21 mode integer, ba mode cần
destination alpha bị bỏ có ghi chú; `bayer{2,4,8,16}.png` + `user://dither_matrices`
→ bảng ngưỡng byte và cửa cho ma trận tự viết; `GradientMap.gdshaderinc:13-14`
(Rec.709, sampler `filter_nearest`) → index là shift + clamp, không nội suy;
`Posterize.gdshaderinc:17-27` → làm tròn hai lần theo 2×2 checkerboard;
`OutlineInline.gdshaderinc:19-24` → ba half-extent; `DropShadow.gdshaderinc:14-17`
→ chỉ đọc alpha và tẩy dưới thân; `DrawingAlgos.gd:754` → `abs()` per-channel nên
tolerance là `uint8_t`; `OnionSkinning.gd:28-38` → `opacity / i`,
`VXPE_ONION_OPACITY_DEFAULT 153`.

## Chi phí đo được (ns, đồng hồ host — không phải FPS thiết bị)

A, layer 64×64 full coverage: copy 9.0 · alpha 9.3 · subtract 27.6 · difference
27.8 · divide 34.0 · exclusion 40.0 · screen 48.6 · hard_light 50.7 · multiply
50.8 · overlay 52.5 · soft_light 60.3 · hue 63.7 · saturation 76.9 · color 81.3 ·
luminosity 87.6 → **giãn 9.7× trên cùng một hình chữ nhật**. Cờ dither đổi số học
nhiều hơn coverage: multiply@136 64.2 → 34.4 khi dither, luminosity@136 100.7 → 53.5.
Bước coverage cộng thêm 12.6 ns trên multiply và 14.4 trên luminosity (single-pair:
blend565 multiply 48.2 / luminosity 76.3 → cover565@136 60.8 / 90.7).
Mode id lạ (99) cho ảnh giống COPY từng bit (`differs on 0 px`), đúng `default:`
của shader.

B, fill toàn màn hình 240×320 ở coverage 136: bayer2 2.0 · bayer4/8 2.1 · bayer16 2.2 ·
ma trận tự viết 16×16 2.0 · fill thường 1.4 ns/px; `cell()` 8.51–8.61 và
`owned()` 10.13–10.15 ns/call cho **mọi** ma trận — lattice chỉ đắt nhất 0.8 ns/px
so với fill thường. Bảng 3×3 bị `init` từ chối, và khi
vẫn vẽ thì nó rơi về 4×4 dựng sẵn: 1750 ô, đúng số mà 4×4 gọi tên.

C: gradient map 14.8 ns/px · posterise 7.2 ns/px (7.3 ở dither 256) ·
map trên index plane 2.2 ns/byte · `vxpe_luma709_565` 10.51 ns/call. Posterise 4
bậc cho **15** mã kênh khác nhau, không phải 12: luật `n+1` trên mỗi kênh.
`colors 255` là identity — 123 mã kênh, **0/3256** điểm ảnh đổi.

D, sprite 24×24 masked: blit thường 6125.0 ns · outline w1 18062.5 · w2 37562.5 ·
w4 126562.5 (123.60 ns/px trên cửa sổ 32×32 đã phình) → outline **bậc hai theo
width**; brush tại w4: diamond 126562.5 < circle 168375.0 < square 173312.5.
Drop shadow 8750.0 ns (1.43× blit thường) vì nó chỉ lấy một láng giềng. Bản indexed
rẻ như bản 565 (outline_pal 128750.0, shadow_pal 9375.0) và vẽ **giống hệt từng
điểm ảnh**.

E, ba cái giá cho một luật: `vxpe2d_replace_color_rect` 4.8 ns/px (tolerance 0
*và* 24, toàn màn hình) · `vxpe_pal_replace_color` 104.25 ns/call cho 24 palette
entry, plane không chạm · `vxpe_pal_replace_index_rect` 5.274 ns/byte trên 76.800
byte. Luật một cặp `match565` 5.65 ns/call ở tolerance 0 và 6.16 ở 24. Chạy lại lần hai **0 điểm ảnh** ở cả bốn bậc tolerance.

F: một bước cursor 19.13–29.94 ns (once 19.13 cả reset, cycle 22.99, pingpong
23.62, cycle trong tag 29.94, và 4.14 khi duration x2 khiến tick không qua mốc).
`vxpe2d_anim_update` trên clip LEGACY 14.74 ns/call, trên clip có tag+mode 27.19 —
tính năng mới tăng giá mỗi frame kể cả khi game không dùng. Onion là món đắt:
một frame 16×24 một mình 3375.0 ns, kèm sáu ghost (3 trước + 3 sau) 29875.0 ns,
**+4416.7 ns/ghost ≈ 8.9×** cái frame.

*Phương pháp đo F đổi trong lần phát hành này:* năm arm cursor từng in `0.0` vì
đồng hồ host không phân giải nổi một lời gọi; chúng được gộp 4096 lần rồi chia
(`PX_CALLS`). Số của F vì thế so được trong-run, không so được với run trước.

*Số ở trên lấy từ run mới nhất của* `py reports/harness_pixelorama_sheet.py
--benchmark --frames 16` *(2026-10-27, chính tệp `pixelorama_run_log.txt` đang nằm
trong repo). Run lại đổi đúng một loại số: các hàng ns. Fixture checksum
`F4491E068E52B28E`, PNG sha256 và mọi con số đếm được (màu tự sinh, số ô sở hữu,
kích thước ring) lặp lại y hệt — chênh lệch nằm ở lịch CPU, ví dụ multiply 51.3 →
50.8 và luminosity 85.7 → 87.6 trên cùng một hình chữ nhật. Bài học: một trang docs
trích ns thì hoặc trích theo tệp, hoặc ghi rõ "so trong run" — không được dẫn số từ
trí nhớ sau khi đã chạy lại.

## Tám panel tự chứng minh luật của mình

`engine/coremre/tests/vxpe_pixelorama_sheet.cpp` (1651 dòng) vẽ tám panel 320×240
và tự assert — ảnh là `reports/graphics-benchmark/pixelorama_sheet.png`
(73.402 B, sha256 `1e3b08247b24407f1d05092febed75dc8d9da565cb3d29b9fa4ec637cd8b1a72`,
**7.842 màu distinct**, backdrop `100c10` chiếm 62% sheet). Census ghi trong
`pixelorama_sheet_log.txt`:

* P1: 21 ô mode trên một cặp ramp → **20 ảnh distinct**, 1 trùng có lý do
  (`ALPHA` ở coverage 255 chính là `COPY`), 0 ô để nguyên ramp.
* P2: nhánh blend bịa **9719 màu** ngoài cặp backdrop/source trong khi nhánh
  dither bịa **0** và sở hữu đúng số ô ma trận gọi tên (cov 160: 2062/3300;
  cov 80: 1053; cov 32: 412; bayer16 ở 128: 1659/1659).
* P3: bayer2 2700 · bayer4 2025 · bayer8 1856 · bayer16 1816 trên 3600 ô, mỗi số
  khớp bảng ngưỡng của chính nó; sọc tự viết 5000/10000, số cột nguyên theo parity
  62/0/63/0.
* P4: duotone 4 bậc dùng 640/729/830/1057 điểm, **0 điểm ngoài ramp**, 22 điểm nằm
  trong một mã luma gần mép bin; dạng palette đổi 16/16 entry, vẽ lại 290/290 ô,
  byte plane không đổi.
* P5: nhẫn diamond 506 < circle 606 < square 672; khối đặc w4 phình đúng
  `side + 2*width` = 448 ô nhẫn, inside ăn 320 và để lại 256, 0 màu thứ ba;
  `keep_border_only` ở width 0 đổi **0 điểm ảnh**.
* P6: shadow dự đoán từ silhouette khớp cả bốn offset (284, 284, 347, 284;
  1199/1199 cả panel), **0 điểm thân bị shadow làm dịch**.
* P7: ladder 64 → 128 → 576 → 3072 trên 3072 điểm ở tolerance 0/8/24/100, khớp
  luật box; palette form đổi đúng 44 điểm mà band gọi tên; byte form chuyển 44 byte,
  0 lỗ trong suốt bị phá.
* P8: ba mode cursor đúng dãy (`ONCE 0 1 2 3|3 3 3 3`, `CYCLE` về nhà mỗi 4 bước,
  `PINGPONG` không bao giờ báo xong), 0 lỗi sequence, 0 lỗi endpoint; tag `walk`
  ở 0, `Walk` ở −1, region `4..40` kẹp về `[4,5]`; onion falloff khớp `opacity/i`
  trên cả 8 layer.

Mỗi panel còn pixel: 18.352 (P6) đến 43.370 (P1) điểm khác backdrop, nên một panel
chết âm thầm không lọt.

## Luật layout mới, sinh ra từ một lỗi không phải lỗi vẽ

Label đặt bằng mắt từng in lên hàng đầu của ô ảnh và làm hai panel "storage form
phải giống nhau" lệch nhau 18 và 23 điểm ảnh — khác nhau chỉ vì chữ. Sheet giờ có
luật tự kiểm: `label_above()` đo nhãn bằng `vxpe_font_measure`/`vxpe_font_height`
cộng `INK_SLACK = 2` hàng bóng, đòi nhãn nằm gọn trong khe giữa ô phía trên và ô
nó gọi tên, **và** không vượt quá mép phải của ô kế bên; vi phạm là in chuẩn đoán
và `check()` fail. P6 phải dời pitch 66 → 150 và P5/P8 phải ngắn nhãn đi; run hiện
at in **0** diagnostic.

## Gate, nguyên văn số

* `ctest` trong `engine/coremre/build-vxpgdx-tests`: **100% pass out of 53**,
  15.46 s. Sau khi đóng băng docs, **build lại từ đầu** bằng
  `PATH=/d/MRE/lib/w64devkit/bin:$PATH cmake --build . -j 8` (generator
  "MinGW Makefiles" — `make` không có trên PATH nên lệnh thiếu prefix đó từng báo
  "'make' is not recognized"): chạm lại bảy header + bảy `.cpp` Pixelorama buộc
  **19 lần compile CXX và 55 lần link**, exit 0, và log build 137 dòng có **0** dòng
  chứa `warning` hoặc `error`. `ctest` trên binary vừa liên kết: vẫn **53/53**,
  9.28 s (wall-clock host, không phải một đại lượng ổn định giữa hai lần chạy).
  Run lần nữa sau khi re-trace các con số ns: **53/53** trong 4.72 s, và riêng
  `ctest -R 'blend2d|dither_pattern|tonemap2d|posterize2d|outline2d|replace2d|anim2d'`
  là **14/14** trong 0.72 s; bảng 14 dòng của ba lần lặp lại giống nhau từng ký tự.
  Mười bốn target mới (#5–#16, #52–#53) là runtime + C99 include gate cho bảy
  module. Sheet probe cố ý nằm ngoài CTest vì nó ghi ảnh.
* `python reports/harness_pixelorama_sheet.py --benchmark --frames 16`: probe exit 0,
  `pixelorama_sheet: OK`, tám panel census, và một gate mới — **mọi dòng timing có
  `ns/` phải khác 0**; `0.0` là đồng hồ chưa phân giải chứ không phải việc miễn phí.
* `python reports/harness_arm_core_gate.py`: **11/11 nguồn build** với
  `-mthumb -march=armv5te -fno-exceptions -fno-rtti` đọc từ toolchain file của
  sample, 0 warning, `.data` = `.bss` = 0 trên mọi object. Năm module Pixelorama
  đo `.rodata` = 0 nên ngân sách của chúng trong gate là **0**: thêm một bảng LUT
  phải là quyết định có tài liệu. Blend giữ 384 B, dither 382 B + 48 B `.data.rel.ro`.
  Chạy lại sau toàn bộ re-stage: vẫn **11/11**, mọi cột `text` số-byte y hệt
  (blend 2024, outline 2186, posterise 2316, tonemap 1838, dither 574, replace 934,
  anim 938) — đúng như dự kiến vì phần re-stage chỉ là docs.
* `python tools/pack_core.py` + `py tools/verify_core.py`: gói
  `packaging/coremre/2.0.0` **361 tệp**, chữ ký và toàn vẹn OK, manifest sha-256
  (16 ký tự đầu) `f44377e713d9d93a`, zip **1.003.454 B**, 16 file `docs/`
  (`PIXELORAMA_TECHNIQUE.md` và `QEAF_INTEGRATION.md` đều đã nằm trong gói).
  Bản cài `C:\Program Files\VXPEngine\packaging\coremre\2.0.0` được
  `tools/sync_core_to_install.ps1` mirror lại (robocopy exit 1, hai bên cùng
  363 mục thư mục / 361 mục manifest) và verify OK **361 tệp**; sha-256 của
  `manifest.json` hai bên bằng nhau từng ký tự (`f44377e713d9d93a`).
  Số tệp tăng **327 → 360 → 361** trong một release và cả hai bước tăng đều do gate
  ép: bước đầu trả khoản nợ docs mà v4.13–v4.16 ghi lại, bước sau là luật
  "SDK docs không được link tới file không ship" — `PIXEL_JOINT_TECHNIQUE.md` link
  `QEAF_INTEGRATION.md`, nên trang đó buộc phải ship. Từ 361 trở đi mỗi lần re-pack
  là một manifest mới, **không phải vì gói to ra**: `a8575da5…` (đóng băng docs lần
  một) → `a8c08ac5…` (re-trace các hàng ns của module A–F) → `f44377e7…` (bổ sung
  hai run QEAF vào bảng transcript).
  *Vì chính manifest chứa sha-256 của từng file, trong đó có các trang docs, một
  trang docs đã ship không được trích digest của gói nó đang nằm trong: con số đó
  sai ngay ở lần sửa docs kế tiếp.* Ba trang ship (`QEAF_INTEGRATION.md`,
  `PIXELORAMA_TECHNIQUE.md`, `PIXEL_JOINT_TECHNIQUE.md`) vì thế chỉ còn nêu **số
  tệp**; giá trị sống nằm trong `reports/qeaf/integration.json`
  (`package_build.package_manifest`) do gate ghi mỗi lần chạy. Con số ở đầu mục này
  là chữ ký của **lần re-stage cuối cùng**, ghi được sau khi ba trang đó đã đóng băng.
  changelog và SKILLS.md không nằm trong 16 file `docs/` của gói, nên hai mục này
  được phép trích digest mà không tự làm mình sai.
* Thiết bị thật vẫn link: `examples/VampireVeilDemo/scripts/build_arm.bat` →
  `vampire_veil.vxp` **488.999 B** (485.739 B ở bản pixel-art, +3.260 B). build lại
  ở cuối release báo `ninja: no work to do` và file vẫn 488.999 B, tức con số đo
  được trên đúng cây source đã đóng gói.
  Cơ chế nhìn thấy được: `engine/coremre/src/graphics/VxpRender2D.cpp:644` gọi
  `vxpe_anim_step`, nên game nào có animation cũng phải mang `VxpAnim2D.cpp`.
* Host ARM thứ hai: `py reports/harness_qeaf_core.py --build` →
  `pocket_gear.vxp` **395.343 B**, 12 lần chạy sạch trong ngày (8.9–11.1 s), sha256
  `81a58368c4af4e32d2511d36399b641dc23b378453723eae69e2837d751454d7` — **không đổi
  qua cả tám thế hệ manifest** `30d7d177…` → `2fbd1d5b…` → `bb41010b…` → `102bb353…` →
  `a2410ad3…` → `a8575da5…` → `a8c08ac5…` → `f44377e7…` (bảy lần dịch); sáu lần dịch
  sau lần đầu chỉ là docs nên hoàn toàn trung tính với binary. Gate đi cả hai nhánh
  thật: 6 lần "package manifest changed …
  new baseline, not a regression" và 6 lần "cross-build reproduced the recorded .vxp
  digest for this manifest" (trước đây bảng chỉ có chứng cứ nhánh re-baseline). Cột giây là cột duy nhất không tái lập nổi — 8.9 s và 11.1 s
  cho cùng một binary byte-identical — nên gate khóa vào manifest + digest, không khóa
  vào thời gian chạy.
  Ba capture VXPQeaf vẫn khớp golden **0/76.800** điểm
  sau khi đổi kênh R/B; resolver in `resolver selected C:\Program Files\VXPEngine\packaging\coremre\2.0.0 (files=361 manifest=f44377e713d9d93a)`
  và `MISSING` với gói 194 tệp. Bảng run trong `docs/QEAF_INTEGRATION.md` là transcript
  và dừng ở run 10 (`a8c08ac5…`); hai run cuối của thế hệ `f44377e7…` chỉ có ở đây và
  trong `reports/qeaf/integration.json`, vì ghi chúng vào trang ship được sẽ lại đổi
  manifest và mở thêm một run nữa.

## Ba gate tự viết trong lần này

**`pack_core.py` trước đây copytree nguyên `engine/coremre/tests/`.** Một lần
cấu hình build MSVC ngay trong thư mục đó để lại `build-posterize` + `Testing`
(1.013 tệp), và manifest gói phình thành **1.371 tệp** — vẫn ký OK, vẫn verify OK,
nhưng là source SDK chứa `CMakeCache.txt` của máy khác. Giờ bộ lọc loại vết build
khi copy và một vòng quét **trước khi ghi manifest** từ chối gói có `CMakeCache.txt`,
`*.exe`, `*.obj`, `Testing`, `build*`. Cây lạc đó đã move vào
`_archive/core-builds-in-tests-20261027/` (không xóa; hai file
`tests/Testing/Temporary/*` vốn đang được git theo dõi đã restore nguyên vẹn).

Cả hai lớp của gate này đã được test đỏ bằng probe tạo rồi xóa ngay trong phiên:

* **Lớp lọc khi copy** — thả `tests/probejunk/CMakeCache.txt` + `fake.exe` +
  `CMakeFiles/` rồi pack: vẫn ra **361 tệp**, tức vết build bị loại im lặng trước
  khi kịp vào manifest (đúng hành vi mong muốn, không phải gate không chạy).
* **Lớp quét sau stage** — vì bộ lọc chỉ áp cho `include/`, `src/`, `tests/`, vòng
  quét phủ toàn cây nên đặt một file giả `fonts/probe_build.pdb` là nó bắt được:

```text
RuntimeError: Gói core chứa 1 vết build (danh sách tệp 2.0.0): fonts/probe_build.pdb
```

Probe đã xóa và re-pack cho lại đúng manifest của lần pack ngay trước nó; ở thế hệ
cuối, hai lần `pack_core.py` liên tiếp trên cùng input (không sửa gì giữa hai lần)
đều in ra `f44377e713d9d93a` với 361 tệp — nên danh tính gói là hàm của input
chứ không phải của đồng hồ, và mọi bước dịch manifest trong release này đều traced
được về một edits cụ thể.

**Gate reproducibility của `harness_qeaf_core.py` so digest `.vxp` với lần trước
mà không hỏi input có đổi không.** Run đầu sau re-stage fail đúng như thiết kế
chưa tính: `3b0a65af... -> 81a58368...`, tức lõi to ra bị gọi là "không tái lập".
Giờ điều kiện là *cùng manifest mà khác digest* → FAIL (không xác định), *khác
manifest* → re-baseline và nói rõ là baseline mới. Đã chứng minh gate vẫn cắn bằng
cách poison digest đã ghi trong khi giữ nguyên manifest:

```text
FAIL same package manifest, different .vxp digest: the cross-build is not
     deterministic (0000000000000000... -> 81a58368c4af4e32...)
```

rồi chạy lại để state tự ghi đúng. `REQUIRE` của harness cũng tăng từ 3 lên 7
header (thêm `VxpBlend2D.h`, `VxpToneMap2D.h`, `VxpOutline2D.h`, `VxpAnim2D.h`) —
chính vì bản cài trước lần này có `VxpBlend2D.h` mà không có docs của release.
Cùng luật đó nay có thêm chứng cứ dày hơn nhiều: năm lần re-stage liên tiếp
(`30d7… → 2fbd… → bb41… → 102b… → a241… → a857…`) đều re-baseline và digest `.vxp`
vẫn là `81a58368…`, xen kẽ năm lần "reproduced the recorded digest for this
manifest"; tức gate phân biệt đúng giữa "lõi đổi" và "docs đổi" trên dữ liệu thật
chứ không chỉ trên lập luận.

**Gate link nội bộ của `pack_core.py` đã bắt chính sửa đổi của phiên này.** Sau khi
`PIXEL_JOINT_TECHNIQUE.md` link `QEAF_INTEGRATION.md`, pack fail. Transcript dưới
đây lấy bằng cách bỏ đúng một dòng copy trong whitelist rồi chạy lại pack, không
phải chép lại từ trí nhớ; chạy cùng lệnh với `PYTHONIOENCODING=utf-8` vì console
cp1252 in ra `\u1ee9`:

```text
RuntimeError: SDK docs chứa link tới file không được đóng gói: PIXEL_JOINT_TECHNIQUE.md -> QEAF_INTEGRATION.md
```

Dòng copy đã được đặt lại ngay sau đó và re-pack cho ra đúng manifest trước thí
nghiệm (`102bb353b2d0d902`), tức probe không để lại vết. Công tắc này sinh ra từ
một lỗi thật (guide ship link `RUNTIME_VERIFICATION.md` không tồn tại trong gói),
và lần này nó chặn đúng kiểu hỏng hóc đó ở chiều ngược lại: tài liệu được tham
chiếu phải đi kèm. Hệ quả kéo theo là quy trình ở mục trên — trang đã ship không
được tự trích manifest digest của chính gói chứa nó.

## Tài liệu đã cập nhật

* `docs/PIXELORAMA_TECHNIQUE.md` (mới) — toàn bộ six-module write-up, mỗi con số
  trỏ về artifact; nằm trong whitelist `pack_core.py` vì `VXPGDX.md` link tới nó
  và packager fail khi SDK docs chứa link nội bộ hỏng.
* `docs/VXPGDX.md` — mục "Pixelorama effects" với sáu header và link sang trang mới.
* `docs/README.md` — dòng index tiếng Việt cho `PIXELORAMA_TECHNIQUE.md`.
* `docs/QEAF_INTEGRATION.md` — bảng danh tính gói (1.371 → 361, và hai ô digest
  của gói hiện tại được thay bằng "xem chú thích" vì lý do ở mục trên), output
  resolver nguyên văn, bảng build 10 lần chạy với cột verdict, luật re-baseline theo
  manifest, và khoảng hở docs mà trang này ghi nhận từ v4.13–v4.16 **đã đóng**.
  Trang này từ v4.17 cũng là một file trong gói.
* `docs/PIXEL_JOINT_TECHNIQUE.md` — chú thích 327 → 361 tệp cho cùng lệnh pack,
  kèm quy tắc "trang đã ship không tự trích digest của gói chứa nó".
* `docs/PIXELORAMA_TECHNIQUE.md` — mục gate: số tệp, 16 file docs, và toàn bộ số
  QEAF viết lại sao cho không phụ thuộc giá trị digest sẽ đổi.

## Còn mở

* **Sửa docs là đổi danh tính gói.** Lần đóng gói cuối của release này đi qua tám
  thế hệ manifest (`30d7d177… → f44377e7…`) chỉ vì chữ trong `docs/`, và mỗi lần
  `tools/pack_core.py` chạy
  là `packaging/coremre/2.0.0` + zip + bản cài đều thay bytes. Cách né hiện tại là
  quy tắc ở trên (docs đã ship không trích digest của chính gói); cách đúng đắn hơn
  là để packager *đóng dấu* digest vào placeholder lúc stage rồi ghi manifest sau,
  hoặc loại `docs/` khỏi digest dùng làm danh tính. Chưa làm, vì cả hai đều đổi
  cách `coremre_sdk.ps1` và `reports/qeaf/integration.json` so sánh — tức là việc
  của một lần phát hành lõi, không phải của release tài liệu.
* **Một log benchmark không phải nguồn sự thật cho mọi trang docs.** Cùng một lệnh
  `vxpe_graphics_benchmark` vừa in các hàng pixel-art (v4.16) vừa in các hàng A–F
  (v4.17), và `--benchmark` ghi đè cả tệp. Run lại vì thế đã làm `PIXELORAMA_TECHNIQUE.md`
  lệch khỏi `pixelorama_run_log.txt` của nó, trong khi `PIXEL_JOINT_TECHNIQUE.md`
  vẫn đúng với `pixelart_run_log.txt` (tệp cũ, không bị đụng). Nửa đầu của bẫy này
  đã trả giá thật: bản sửa đầu tiên của phiên này lấy số từ log mới đi đổi cả bốn
  đoạn số của trang v4.16, và phải revert từng đoạn — vì hai trang trích hai tệp
  khác nhau của cùng một chương trình.
* **Chưa có sample game nào dùng sáu module này.** Chứng cứ hiện tại là regression
  53/53, census tám panel, link thiết bị và boot trên hai host ARM — chưa phải một
  trò chơi thật bấm nút.
* Blend mode mới chỉ được **định giá 15/21** mode trong benchmark; add, darken, lighten,
  color burn, color dodge, linear burn có regression test nhưng chưa có số ns.
* `harness_pixelorama_sheet.py` chưa đăng ký vào `run_windows.bat test` (danh sách
  ở đó là harness phía IDE). Nó là gate chạy tay, như sheet pixel-art trước đây.
* +3.260 B của `vampire_veil.vxp` là tổng delta liên kết; chưa tách được đóng góp
  từng module, và cây này còn mang sửa đổi Soft3D/PrismSpire3D/PocketGear của phiên
  song song.
* Onion skin 8.9× một frame: rẻ nhất cũng 29.875 ns cho sprite 16×24, tức là tính
  năng editor/debug, không phải thứ nên bật trong gameplay.
* Chưa có máy thật; mọi số ns là đồng hồ host, so sánh chỉ có nghĩa trong cùng run.
