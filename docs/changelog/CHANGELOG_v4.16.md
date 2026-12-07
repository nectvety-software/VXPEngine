# VXPEngine v4.16 — PocketGearDemo: panel 128×128 → 160×128

Yêu cầu: "PocketGearDemo màn rộng hơn". Cửa sổ LCD của sample nối khung index
160×144 trước đây cắt bỏ 16 cột mỗi bên; lần này nó dùng trọn chiều ngang của
khung. Toàn bộ số liệu dưới đây đo ngày 2026-10-23 trên chính repo này và traces
về `reports/pocketgear/{signing.json,vxptest_report.txt}`,
`examples/PocketGearDemo/tests/frame_hashes.json` và `reports/qeaf/{integration.json,compare-*.json}`.

## Hình học đổi gì

| đại lượng | trước | sau |
| --- | --- | --- |
| `FW` × `FH` (khung index) | 160 × 144 — không đổi | 160 × 144 |
| `LCD_W` × `LCD_H` (panel) | 128 × 128 | **160 × 128** |
| `CROP_X = (FW - LCD_W)/2` | 16 | **0** |
| `LCD_X = (SW - LCD_W)/2` | 56 | **40** |
| `BEZEL_X` / `BEZEL_W` | 48 / 144 | 32 / **176** |
| tâm ngang panel | 120 | 120 — không đổi |
| `LCD_Y`, `BEZEL_H` (144), PSG (166..192), chip (196..210), hàng phím (214..294), legend (298..314) | — | **y nguyên** |

Chỉ trục ngang dịch; mọi hàng dưới bezel giữ nguyên vị trí vì `LCD_H` vẫn 128.

## Hai chế độ sau khi mở rộng

* **Pixel-Perfect Crop** thành crop 1:1 *thật sự*: giữ trọn 160 cột, chỉ cắt 16 dòng,
  và ba anchor 0 / 8 / 16 vẫn còn nghĩa — rủi ro của chế độ này là mất HUD ở hàng
  trên/cùng dưới, không phải mất cột.
* **Fullscreen Scaled** thành resample dọc thuần 144→128. Bảng chọn cột X vẫn được
  xây và vẫn được áp, nhưng `g_sx[i] = i` — bảng đó suy biến thành identity, để một vòng lặp
  duy nhất phục vụ cả hai chế độ và để đường "pick table" không thành code chết.
* **Tap 50/50 dời sang trục dòng.** upstream blend với **hàng xóm bên phải** vì trục
  X của họ là trục bị subsample (160→128). Ở panel 160 cột, X là phép chép, nên
  người bạn cùng blend phải là pixel ở dòng dưới: `row[sx]` với `nxt[sx]`,
  `nxt = row + FW`. Quy tắc đúng không phải "blend ngang" mà là *blend dọc trục
  đang bỏ dòng ảnh*.

Hệ quả đo được: `card` và `card-again` (chế độ scaled) vẫn khác cả ba frame crop,
và `reports/pocketgear/panel_2x_zoom.png` — bốn presentation phóng to 2× — cho thấy
đúng điều phải thấy: bản scaled mềm hơn một bậc ở mép vì mỗi dòng là trung bình cộng
hai dòng nguồn, còn ba bản crop giữ nét cứng 1:1.

## Một lỗi đọc ngoài biên biến mất

Với panel 160 cột mà giữ tap `row[sx+1]`, cột cuối cùng `sx = 159` đọc `g_frame[160·j + 160]`,
tức byte đầu của dòng kế; ở dòng được pick cuối (`g_sy[127] = 142`) đó là chỉ số
23.040 của một mảng 23.040 byte — đọc **một byte ngoài biên** tại pixel góc dưới phải.
Tap sang trục dòng luôn nằm trong: dòng lớn nhất nó chạm là 143 trên `FH = 144`.

## Shell: vì sao chip phải lùi

`BEZEL_W` thành 176 → bezel chiếm 32..208, trong khi nhãn `LFT` (21..39) và `RGT`
(209..227) nằm trên cùng dải hàng. Mode chip cũ ăn theo `BEZEL_X/BEZEL_W` nên viền
của nó đè lên hai nhãn. Sửa bằng hai define mới, dùng chung cho chip và dải PSG:

```c
#define CHIP_X (LCD_X + 2)      /* 42 */
#define CHIP_W (LCD_W - 4)      /* 156 -> 42..198 */
#define PSG_X CHIP_X
#define PSG_W CHIP_W
```

Không counter nào báo chuyện này; chỉ thấy khi phóng to ảnh chụp thật. Nhãn trên
chip cũng đổi theo: `SCALED Y144>128` và `CROP 1:1 Y=`.

## Gate đo lại, nguyên văn

`reports/harness_pocket_gear.py` — PASS, 5/5 golden khớp:

```text
boot: state=Stopped frames=61 fps=5 over seconds=12.021
card = card-again = 8483a4a8d916b1229eea91508f54ad57037b72bb6ac523a94e56a0465ae5de5a
crop-y0  = f352fa5b958412c60ca19ef2ea6e139206afe2e4c138ffa41b59d14622369a89
crop-y8  = c0146fc21b77fdc12698ebee7ced8ae7d28c98bdbae7c99f759a90bef34f754f
crop-y16 = fe9589516a81cc25e0d2bf0738840283b52a9b98145d9db4acbf8f384a8474d7
```

`reports/harness_pocket_gear_signed.py` — PASS_ALL, và các offset trong
`docs/VXP_PACKAGING_SIGNING.md` đổi theo đúng số đo này:

```text
retail byte-neutral size: 395343 bytes == package 395343
retail touched only cert-id tag: tag diffs [(394961, 1, 100)]
retail wrote only the signature field: 64 of 64 sig bytes changed
retail will run: ** RETAIL WILL OPEN **
boot: state=Stopped frames=62 fps=5
behaviour neutral: signed package matches all 5 golden frames
```

Bản dev `395.333 B` (−10, signer viết lại tag IMSI thành `*` — byte độ dài 12→2 tại
395.037). Gói chưa ký `395.343 B`, sha-256
`65cfbbef2f4ade4081d98b10a68497e36c496a3c18b98d0bca1c586dc8546c1d`, tagpos 394.924.

`reports/harness_qeaf_core.py` — PASS trên nguồn đã mở rộng. Build từ gói lõi
`packaging/coremre/2.0.0`: **391.911 B** (sha-256 `3b0a65af0eb8914d419c0d0064940d8eb3c467c460f33ed856f815945bf351ed`,
10.7 s), vẫn nhỏ hơn build work-tree đúng 3.432 B. Ba ảnh capture card so với
golden: **0/76.800** điểm ảnh khác sau khi đổi kênh R/B (66.382 khác nếu giữ nguyên
thứ tự ảnh như file ghi — đó là defect `ShotRec::capture()` đã ghi ở
`docs/QEAF_INTEGRATION.md`). Ảnh control không đóng băng frame báo 1.115 điểm khác,
chứng minh phép so sánh vẫn biết phân biệt.

## Chứng minh gate vẫn cắn

`reports/mutate_pocketgear_geometry.py` (mới, chạy tay — nó sửa `src/main.c` rồi
restore và build lại bản nguyên vẹn; không đăng ký vào `run_windows.bat test`).
Mỗi lần chỉ đổi một số:

| mutation | frame golden lệch |
| --- | --- |
| `CROP_X +1` cột | `crop-y0`, `crop-y8`, `crop-y16` |
| `LCD_W 160 → 156` | cả 5 frame |
| pick Y `+1` dòng | `card`, `card-again` |
| bỏ blend ở chế độ scaled | `card`, `card-again` |
| restore | sạch, 5/5 khớp |

Hai dòng cuối kiểm đúng phần hình học đã dời trong lần mở rộng này: bảng pick dọc
và tap blend giờ là đường duy nhất còn subsample, nên nếu một trong hai không chạy
thì gate nói ngay.

## Tài liệu đã cập nhật

* `examples/PocketGearDemo/README.md` — bảng hai chế độ, đoạn correction về offset
  LUT (`(i*FW)/LCD_W`, `(i*FH)/LCD_H`, `CROP_X 0`), kích thước package/signed,
  số dòng `main.c` (44.573 B / 1.154 dòng), bảng mutation bốn dòng.
* `docs/POCKETGEAR_PRESENTATION.md` — snippet `lcd_present()` viết lại theo tap dòng
  và đoạn giải thích vì sao tap phải theo trục bỏ dòng, đoạn mới về byte ngoài biên,
  §2 bảng so sánh hai chế độ, §3 bảng constants mới, §7 bảng mutation đo lại
  2026-10-23, §8 thêm case "chip đè nhãn LFT/RGT" và quy tắc *hash ảnh trình bày,
  chụp ảnh shell*.
* `docs/VXP_PACKAGING_SIGNING.md` §1, §2, §4 — toàn bộ offset và kích thước.
* `docs/QEAF_INTEGRATION.md` — bảng build, digest, bảng so sánh capture, số liệu
  channel-swap.
* `docs/changelog/CHANGELOG_v4.15.md` — thêm dòng cảnh báo rằng các con số của nó là
  ảnh chụp trạng thái trước lần mở rộng.
* `docs/changelog/CHANGELOG_v4.13.md`, `CHANGELOG_v4.14.md` — cùng một dòng cảnh báo
  ở đầu trang, kèm số mới, vì artifact của hai trang đó giờ đã bị lần đo này ghi đè.
* Ảnh bằng chứng giữ lại trong `reports/pocketgear/`: `shell_sideband_zoom.png`
  (chính là ảnh nhìn ra chip đè nhãn LFT/RGT), `shell_topband_zoom.png`,
  `shell_legend_zoom.png`, `panel_2x_zoom.png` và `boot_title.png`.

## Còn mở

* **Gói lõi 2.0.0 chưa mang `docs/POCKETGEAR_PRESENTATION.md`.** — ĐÃ ĐÓNG ở v4.17
  (`docs/changelog/CHANGELOG_v4.17.md`): re-stage thành **361 tệp**, manifest cuối
  `a8575da5a31dafc0`, 16 file `docs/`, mirror sang bản cài và verify OK cả hai bên.
  `pack_core.py` đã copy file đó vào gói từ v4.13, nhưng manifest của cả ba
  gói lúc đó — `packaging/coremre/2.0.0` (327 tệp, 13 file `docs/`),
  `packaging/coremre/1.0.0` (194, 0) và bản cài ở `C:\Program Files\VXPEngine`
  (271, 8) — đều không có nó. Re-stage thành 328 tệp và **đổi digest manifest**
  mà `docs/QEAF_INTEGRATION.md` + `reports/qeaf/integration.json` đang trích, tức
  phải ký lại gói lõi — nên lúc đó chỉ ghi lại khoảng hở (đã ghi ở
  `docs/QEAF_INTEGRATION.md`). Con số cuối là **361 tệp**, không phải 328: lần
  re-stage ở v4.17 còn mang theo bảy module Pixelorama, rồi thêm chính
  `QEAF_INTEGRATION.md` khi gate link nội bộ của packer phát hiện
  `PIXEL_JOINT_TECHNIQUE.md` tham chiếu nó. Bản cài 271-tệp cũng đã được mirror
  lại; digest cũ `d808eee038f37997` không còn trên máy này.
* **Cái giá của lựa chọn:** panel rộng bằng khung nên trục X không còn là nơi
  subsample. Sample vẫn dạy LUT + tap 50/50, nhưng dạy trên trục Y; ai muốn lại
  nguyên hình "160→128 ngang" thì phải hẹp hơn `FW`.
* **LFT+RGT vẫn chỉ xác minh bằng tay.** Đầu vào headless bấm một mã mỗi lần 180 ms,
  nên gate đi đường `ACT_MODE` (tap chip) — như đã ghi từ v4.13.
* Chưa có máy thật; "RETAIL WILL OPEN" vẫn là mô phỏng firmware của `will-run`.
