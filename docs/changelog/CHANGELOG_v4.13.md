# VXPEngine v4.13 — Mẫu PocketGearDemo: đường trình bày của một console cầm tay

Yêu cầu đặt ra: "tạo dự án mẫu tham khảo
https://github.com/ESPboy-edu/ESPboy_GameGear". upstream là **giả lập Game Gear**
(Z80) chạy trên ESPboy (ESP8266 @ 160 MHz, ~80 KB RAM, panel ST7735 128×128).
Một engine Z80 chu-kỳ-chính-xác không phải thứ một sample MRE QVGA chứng minh
được, nên phạm vi chốt lại là **lớp trình bày**: cách máy đó đưa khung hình
160×144 lên một panel vuông. Toàn bộ quyết định phạm vi ghi trong
`reports/espboy-gg-survey/survey.json → transfer_to_vxpengine`.

> **Ảnh chụp trạng thái.** Trang này ghi số đo của panel vuông 128×128. Từ v4.16
> (`docs/changelog/CHANGELOG_v4.16.md`) panel là **160×128**: `LCD_X` 56 → 40,
> `CROP_X` 16 → 0, `src/main.c` 42.064 B/1.113 dòng → **44.573 B/1.154 dòng**, gói
> `.vxp` 395.287 → **395.343 B**, và bảng mutation một-số đã đo lại thành bốn dòng
> (xem `reports/mutate_pocketgear_geometry.py`). Ý tưởng và các bẫy thì không đổi.

Sample mới: `examples/PocketGearDemo`, app_name `pocket_gear`, App ID **7490181**,
240×320. Trang của nó: `examples/PocketGearDemo/README.md`. Trang kỹ thuật tái sử dụng
được: `docs/POCKETGEAR_PRESENTATION.md`.

## 1. Con đường đã đi

```text
snapshot upstream + digest  →  harness khảo sát đo từ source  →  sample
  reports/reference/            reports/espboy-gg-survey/         examples/PocketGearDemo
  ESPboy_GameGear/              survey.json + survey_run.log
```

Bốn file mã nguồn, bốn header, `.ino` và README của upstream được giữ lại làm bằng
chứng (8 file, tổng 35.450 byte). `SOURCE.md` trong cùng thư mục ghi repo, nhánh
`main`, commit `abe2b6ce6b6591c5d3c08d23e936b5753fd86480`, ngày lấy 2026-10-23,
từng digest, và **8 digest đó vừa đo lại bằng `certutil` — khớp cả 8** với khối
`source.files` trong `survey.json`. Tức là bản chụp trên đĩa vẫn là bản mà khảo sát
đã đọc.

Commit này không có file LICENSE; upstream chỉ ghi công SMS Plus và nhân Z80 của
Juergen Buchmueller. Vì vậy không có dòng code nào được copy, và asset của sample
do `tools/generate_pocketgear_assets.py` vẽ thủ tục 100%.

## 2. Cái chuyển sang, và con số của nó

**Index plane thay cho framebuffer.** Game vẽ hết vào `uint8_t g_frame[160*144]`
— 23.040 byte, so với 46.080 byte nếu cùng cửa sổ đó để RGB565. Lõi của kiểu
trình bày này là một hàm `lcd_present()` duy nhất, và HUD cũng nằm **trong** plane
để nó đi qua bộ resample cùng game.

**Hai chế độ, đúng số của upstream.** `render.c:251-283` là LUT subsample 160→128
và 144→128 với một tap 50/50 chỉ trên trục X; `render.c:20-28` + `:286-305` là crop
1:1 cắt 16 cột mỗi bên và 16 dòng tổng cộng, neo theo `ESPBOY_Y_OFFSET` ∈ {0, 8, 16}.
`survey.json → modes` đếm ra đúng: giữ 128/160 cột và 128/144 dòng, loại 32 cột và
16 dòng có tên; `horizontal_only_aa: true`.

**`merge_lut`** (`render.c:70`, `:120-139`): byte nền = index 5 bit | `PG_MERGE_SPRITE`
(0x20), màu 0 là lỗ, sprite đầu chạm pixel thắng. Blit sprite thành một phép thử
`!= 0` và **không cần mặt nạ**: 12 sprite = 1.984 byte index, 0 byte mask.

**Bảng màu GG** 4 bit/kênh mở rộng `(n<<4)|n` (`render.c:446-462`). Generator không
tuyên bố mà **đo**: 16 bậc cả ba kênh sống sót 4→8→RGB565 (in ra `16/16/16` mỗi lần chạy).

**Combo LFT+RGT** (`ESPboy_GameGear.ino:114-144`): latch khi cả hai cùng giữ,
debounce 2 frame, và đường một-key **cố ý chết** — đó là cách upstream không để
PAUSE (một NMI) reset nhầm hệ máy trong khi vẫn dùng được phím bên.

**PSG 4 kênh chỉ là visualiser** cho blip của game. Không sóng, không register.

## 3. Một sửa đổi có chủ ý: mặt nạ blend

Upstream dùng `0xDEF6`. Con số đó chỉ ổn vì panel ESPboy được đẩy sang SPI theo thứ
tự **đảo byte**. `reports/harness_espboy_gg_survey.py` đo 5.115 cặp màu thật, bốn tổ
hợp (`survey_run.log` là log nguyên văn):

| pixel | mask | max lệch R/G/B | mean R/G/B |
|-------|------|----------------|------------|
| native | `0xF7DE` | 0 / 0 / 0 | 0.0 / 0.0 / 0.0 |
| native | `0xDEF6` | 2 / **36** / 20 | 0.2186 / 3.8583 / 4.7914 |
| đảo byte | `0xDEF6` | 0 / 4 / 0 | 0.0 / 0.897 / 0.0 |
| đảo byte | `0xF7DE` | 18 / 36 / 20 | 9.6684 / 3.8583 / 4.7767 |

`0xF7DE` là floor-mean chính xác trên buffer native; `0xDEF6` trên native lệch tới
36/64 bậc xanh lá. Sample dùng `0xF7DE` và ghi lý do ngay trên macro.

## 4. Bẫy đã trả giá

Cả sáu bẫy dưới đây đều là **số đúng**, không phải suy luận:

- **Offset của LUT.** `48 + (i*160)/128` và `24 + (i*144)/128` chỉ đúng khi index
  `internal_buffer` 256×192 của VDP (cửa sổ visible bắt đầu ở cột 48, dòng 24).
  Trên plane 160×144 *đã là cửa sổ visible*, cùng một phép phải là `(i*FW)/LCD`,
  `(i*FH)/LCD`, và crop `&internal_buffer[64]` thành 16 cột. Chép nguyên văn là
  đọc rác 48 cột.
- **Vòng level chạy 0 lần.** `for (row = FH/PG_TILE; row < LVL_H; ++row)` là
  `18..18` vì 144 dòng đúng bằng 18 hàng tile 8 px — màn chơi **trống hoàn toàn**
  mà mọi assert ngữ nghĩa vẫn xanh. Chỉ contact sheet nhìn ra.
- **Shell tràn ra ngoài màn.** khối cartridge đặt ở `CARD_Y = DPAD_CY + 44` = 306
  với block 34 px, tức quá SH=320: sprite không hiển thị, chữ đè viền dưới. Phải
  tính lại nguyên ngân sách dọc (title 6..18, bezel 16..160, PSG 166..192, chip
  196..210, controls 214..294, legend 298..314).
- **Fixture phụ thuộc tick.** animation lấy từ `g_tick` và shell giảm vạch PSG mỗi
  frame, nên hash card trôi theo lần chạy. Phải thêm `g_anim` tách khỏi tick, chốt
  `g_on_ground`/vận tốc/`g_start_flash` trong `card_enter()`, và **dừng** decay khi
  card đang bật.
- **Tile trời thành lưới chấm.** `tile_sky` lặp trên ~84 dòng trời mà dải parallax
  không phủ; 4 pixel sáng trong tile 8×8 đặt lên lattice 8 px và nền thành ô kẻ
  chéo. Sửa thành tile **phẳng**, chuyển sao và gradient sang `band_far` (strip
  32×24 vẽ một lần theo scroll, không tile).
- **State chết.** `g_start_flash` được set và giảm nhưng không hề vẽ; `g_pose` và
  `ACT_BACK` không dùng (CLEAR/BACK bị `handle_keyevt` chặn trước khi tới input
  map). Flash giờ hiện trên nút RGT, hai cái kia bị xoá.

## 5. Gate

`reports/harness_pocket_gear.py` đã đăng ký vào `run_windows.bat test` (cạnh
`harness_surface2d_lab.py`). Một lần chạy: build ARM → boot `.vxp` bằng `VXPTest`
→ assert ngữ nghĩa → giữ PNG + contact sheet → so golden.

Số của lần chạy được archive (`reports/pocketgear/vxptest_report.txt`):
`state=Stopped`, `frames=53`, `fps=4`, `seconds=12.02`, `loadError` rỗng,
`consoleLines=4`. Artifact: `pocket_gear.vxp` **395.287 byte**; `src/main.c`
42.064 byte / 1.113 dòng; `src/assets_gen.h` 37.889 byte / 556 dòng; tổng const
asset 5.156 byte. 28 hàm core khác nhau được gọi từ `main.c`.

Golden gồm **5 label**: `card`, `card-again`, `crop-y8`, `crop-y16`, `crop-y0`.
Assert không chỉ so bằng: `live-a != live-b` (game có sim), `card == card-again`
(nghĩa là **đóng băng**, không phải tạm dừng), bốn presentation đôi một khác và
không cái nào giống frame live. `live-*` **không** phải golden: sim tiến theo tick
và số tick tại một mốc thời gian thật thay đổi giữa các lần chạy (49..64 frame
trong 12 s), chúng chỉ cần khác nhau.

Gate đã được chứng minh là **cắn được**, bằng hai mutation một-số rồi revert:

| mutation | label đỏ |
|----------|----------|
| `CROP_X 16 → 15` | đúng `crop-y0`, `crop-y8`, `crop-y16` |
| tap scaled `row[sx+1] → row[sx+2]` | đúng `card`, `card-again` |

Mỗi đường trình bày vì thế có một hash chỉ nó mới phá được.

Bằng chứng bằng mắt: `reports/pocketgear/pocketgear_presentations.png` (6 frame,
có nhãn) và ba ảnh cắt riêng cửa sổ LCD — hàng close-up cho thấy chế độ scaled
làm mềm nét 1 px của chữ số, còn ba anchor crop cắt dần HUD (y16 mất hết, y8 mất
một phần, y0 còn nguyên).

## 6. Việc còn mở

- **Combo LFT+RGT chỉ xác minh bằng tay.** Verb `key` của VXPTest nhấn một mã rồi
  nhả sau 180 ms, không diễn đạt được "hai phím cùng giữ", nên gate điều khiển
  `ACT_MODE` (tương đương một ngón trên chip mode). Đường latch + debounce chạy
  thật trong VXPEmu GUI, chưa có script headless.
- **PSG là visualiser, không phát tiếng.** Muốn có âm SN76489 thật là một việc
  khác phạm vi (cần mixer + timer của MRE), và nó không chứng minh thêm điều gì
  về lớp trình bày.
- Sample **cố ý không** dùng `VxpTilemap2D`/`VxpBody2D`: toàn bộ khung hình ở đây
  *chính là* renderer, đặt resample lên fast path của tilemap sẽ che mất thứ cần
  xem.
- Bản chụp upstream là evidence-only, không vào bộ cài:
  `packaging/windows/build_release.ps1` stage `docs/`, còn `reports/reference/` thì
  không.
