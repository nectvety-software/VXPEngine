# Nguồn: ESPboy_GameGear

Bản chụp **để làm bằng chứng**, không phải code của VXPEngine. Thư mục này không
build, không được `packaging/windows/build_release.ps1` đưa vào bộ cài, và không có
file nào ở đây được `#include`.

## 1. Xuất xứ

| Mục | Giá trị |
|-----|---------|
| Repo | <https://github.com/ESPboy-edu/ESPboy_GameGear> |
| Nhánh | `main` |
| Commit | `abe2b6ce6b6591c5d3c08d23e936b5753fd86480` |
| Ngày lấy | 2026-10-23 |
| Thiết bị gốc | ESPboy handheld — ESP8266 @ 160 MHz, ~80 KB RAM, ST7735 128×128 SPI TFT, MCP23017 qua I2C, audio sigma-delta trên D3 |
| Vai trò trong repo | tham chiếu cho `examples/PocketGearDemo` |

## 2. Giấy phép

Commit này **không có file LICENSE**. `README.md` của upstream ghi công SMS Plus
(Charles Mac Donald / Eke-Eke) và nhân Z80 của Juergen Buchmueller. Vì vậy:

- Không copy nguyên dòng code upstream vào `coremre` hay vào sample.
- Những gì chuyển sang VXPEngine là **kỹ thuật trình bày** đã được viết lại bằng API
  của core (bảng màu 4 bit/kênh, LUT subsample, crop 1:1 với ba anchor, bảng ưu tiên
  kiểu `merge_lut`, combo LFT+RGT có latch + debounce).
- `examples/PocketGearDemo` tự quản asset: mọi sprite/tile/digit do
  `tools/generate_pocketgear_assets.py` vẽ thủ tục, không có pixel nào lấy từ upstream.

## 3. File đã giữ, và digest đo lại ngày 2026-10-23

Digest dưới đây đo **bằng chính thư mục này** (`certutil -hashfile <file> SHA256`),
khớp 8/8 với khối `source.files` trong `reports/espboy-gg-survey/survey.json` — tức
bản chụp trên đĩa vẫn là bản mà khảo sát đã đọc.

| File | Byte | SHA-256 |
|------|------|---------|
| `render.c` | 15.830 | `deae5bca6eb3d486196f766bc14884b29304df5c874fe9b2111944368e98fd3d` |
| `render.h` | 970 | `50f990041385360f9c33a0e04e8d174781168d1e069f0d51bdcfd119c507f408` |
| `ESPboy_GameGear.ino` | 6.403 | `fe544809f24471665dbe790c29d47645cf566c83ebfac7307fb7e1e2c747d4a7` |
| `vdp.h` | 1.351 | `43252726f7d848652b2288621b92aa171e337ae9d50d928ad521f3c249b8842c` |
| `shared.h` | 339 | `e875aca68cd29485b56ac3c3e09bbbb0923e383bb5876a0323a63fc48a5b36f4` |
| `system.c` | 2.894 | `96da6aed4caa1fb4e7673ce9c1c9fce640e7d5d432743a8180d4eb52e8b161ce` |
| `ESPboyMCP.cpp` | 2.613 | `8de93a5e4cdeb504fbdf83637f5d0bc4d1b3d19f6b4775f76f7f0b41737a2e59` |
| `README.md` | 5.050 | `6c598644e9f5dcd8c3aea13a9999b2fccbaff477770315f6670f98bb88db281d` |

## 4. Dòng nào đã được đọc

| upstream | Nội dung đã rút | Dùng ở đâu trong sample |
|----------|-----------------|-------------------------|
| `render.c:52` | `internal_buffer[512]` — đường 256 cột của VDP, một byte một pixel | khung index 160×144 trong `main.c` (`g_frame`) |
| `render.c:20-28`, `:286-305` | `ESPBOY_Y_OFFSET` 0/8/16 cho crop 1:1 | `ANCHORS[3]`, nhãn `CROP 1:1 Y=` |
| `render.c:251-283` | LUT subsample 160→128 / 144→128, chỉ trục X có tap 50/50 | `build_scale_lut()`, `g_sx`/`g_sy`, `lcd_present()` |
| `render.c:7` | `BLEND_50(a,b) = (a&b) + (((a^b) & m) >> 1)` | `BLEND_50` — **có sửa mask**, xem mục 5 |
| `render.c:70`, `:120-139` | `merge_lut`: byte nền = index 5 bit | cờ `PG_MERGE_SPRITE` (0x20) |
| `render.c:446-462` | CRAM 4 bit/kênh mở rộng `(n<<4)\|n` | `PALETTE` trong generator |
| `ESPboy_GameGear.ino:114-144` | LFT+RGT có latch, debounce 2 frame; LFT một mình **cố ý** không làm gì | `g_side_latch`/`g_side_timer`, ACT_LFT không có hành động đơn |

## 5. Một sửa đổi có chủ ý, và số đo của nó

Upstream mask bằng `0xDEF6`. Con số đó chỉ đúng gần đúng vì panel ESPboy được đẩy
sang SPI theo thứ tự **đảo byte**. Framebuffer MRE ở đây là RGB565 native, nên mask
phải bỏ bit thấp nhất của từng kênh: `0xF7DE`.

`reports/espboy-gg-survey/survey.json` (khối `blend`, log chạy ở
`survey_run.log`, 29 fact được assert) đo 5.115 cặp màu thật:

| Pixel | Mask | Max lệch R/G/B | Mean R/G/B |
|-------|------|----------------|------------|
| native | `0xF7DE` | 0 / 0 / 0 | 0.0 / 0.0 / 0.0 |
| native | `0xDEF6` (upstream) | 2 / **36** / 20 | 0.2186 / 3.8583 / 4.7914 |
| đảo byte | `0xDEF6` | 0 / 4 / 0 | 0.0 / 0.897 / 0.0 |
| đảo byte | `0xF7DE` | 18 / 36 / 20 | 9.6684 / 3.8583 / 4.7767 |

Bốn dòng này là toàn bộ luận điểm: `0xDEF6` chỉ ổn trên pixel **đã đảo byte**
(max 4/64 bậc xanh lá), còn trên framebuffer native của MRE nó lệch tới 36/64 bậc.
Sample dùng `0xF7DE` và ghi lý do ngay trên macro `BLEND_50`
(`examples/PocketGearDemo/src/main.c:108-112`).

## 6. Cái KHÔNG chuyển sang

Z80, VDP, SN76489, đường audio sigma-delta, bơm DMA/nbSPI, và kiến trúc heap/IRAM.
Lý do ghi trong khối `transfer_to_vxpengine` của `reports/espboy-gg-survey/survey.json`:
một emulator Z80 chu-kỳ-chính-xác không phải thứ một sample MRE QVGA chứng minh,
còn panel PSG trong sample chỉ là **visualiser** cho blip của game, không phát tiếng.

## 7. Đọc lại / làm mới bản chụp

```bash
git clone --depth 1 https://github.com/ESPboy-edu/ESPboy_GameGear tmp/espboy_gg
cp tmp/espboy_gg/{render.c,render.h,shared.h,system.c,vdp.h,ESPboy_GameGear.ino,ESPboyMCP.cpp,README.md} \
   reports/reference/ESPboy_GameGear/
PYTHONUTF8=1 .venv/Scripts/python.exe reports/harness_espboy_gg_survey.py   # sinh lại survey.json
```

Sau đó đối chiếu 8 digest ở mục 3 với khối `source.files` trong `survey.json`; lệch
nghĩa là bản chụp và khảo sát không còn nói về cùng một code.
