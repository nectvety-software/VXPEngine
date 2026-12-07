# VXPEngine v4.20 — VxpHomestead2D: lớp hình ảnh câu cá, nấu ăn và nông trại

Yêu cầu: nâng cấp đồ họa engine theo ba skill game-development của MengTo
(fishing, cooking, farming). Ba cảnh này cần cùng một bộ tín hiệu mà game nào
cũng tự vẽ lại: mặt nước có phao và dây câu, cây lớn theo một đồng hồ và đổi màu
khi tưới, lửa/hơi/độ chín của bếp. Bản này gom chúng vào một module lõi C99
`graphics/VxpHomestead2D`, thêm mẫu `examples/HomesteadFX` và một frame-hash
gate có chứng minh mutation. Số liệu đo ngày 2026-12-06 trên repo này; traces về
`examples/HomesteadFX/tests/frame_hashes.json`,
`reports/homestead_fx/` và `reports/harness_homestead_fx.py`.

## Module lõi

| tệp | dòng | vai trò |
| --- | --- | --- |
| `include/graphics/VxpHomestead2D.h` | 206 | API C99 `extern "C"`: water style/band/wave/float/ring/rod, `VxpeGrowClock` + progress/stage/tint/flash/pulse, heat style/flame/steam/brown/arc |
| `src/graphics/VxpHomestead2D.cpp` | 278 | hai sine Q14 cho sóng, band ba tầng + glint, ring elip 64-bit, dây câu 16 đoạn; 5/4 sau mốc tưới; flame hline + steam; lerp nâu hoá và cung 128 bước |
| `tests/vxpe_homestead_regression.cpp` | 221 | biên sóng, phao = band + wave, ví dụ 47.000/46.999 ms, stage/tint/flash/pulse, flame/steam/brown/arc |
| `tests/vxpe_homestead_c_api.c` | 74 | gate C99, gọi đủ ba nhóm qua ABI |

Ba hợp đồng chính:

```text
water   wave_y in [-amp, amp]; float_y == base + wave_y
grow    elapsed = watered_at + (elapsed - watered_at) * 5 / 4   (chỉ sau khi tưới)
        progress = min(255, elapsed * 255 / cycle); cycle 0 -> 1
heat    brown = lerp565(raw, cooked, doneness); intensity 0 -> không vẽ
```

Ví dụ chốt trong test và tài liệu: chu kỳ 55.000 ms, tưới ở 15.000 ms thì
47.000 ms đạt 255, 46.999 ms chỉ 254, không tưới ở 47.000 ms chỉ 217; tại đúng
mốc tưới tiến độ không nhảy (69 -> 69). `grow_stage` là
`(progress * stages) >> 8`, 255 ghim stage cuối. `grow_tint` dùng jitter
`{-6,-3,0,2,5,-1,3,-4}` theo `seed & 7` và kênh `(level+10, level, level-14)`.

`src/graphics/VxpHomestead2D.cpp` nằm trong `COREMRE_SOURCES`;
`vxpe_homestead_runtime` và `vxpe_homestead_c_api` nằm trong CTest;
`docs/HOMESTEAD_VISUALS.md` được `tools/pack_core.py` đưa vào gói core. Gói
2.0.0 sau lần đóng gói này có **378 tệp**, `verify_core.py` OK.

## Mẫu và fixture

`examples/HomesteadFX` (240x320, C99, App ID 9821914, `src/main.c` 526 dòng) chia
một màn thành ba vùng:

- **pond** (y 54..118): band 224x64, phao x=150 cùng sóng, hai ring mở rộng,
  dây câu từ (10,30) sag 10 px và siết 0 px mỗi 6 giây;
- **beds** (y 154..222): sáu ô 68x34 trên một clock 20 s tưới ở 5 s, stage 1..4,
  tint theo seed, sheen 1,5 s và ripe pulse sau 20 s;
- **fire** (y 250..320): nồi, flame cao 26 px, ba làn hơi, ba dải thức ăn nâu hoá
  và cung doneness.

LIVE chạy tick 50 ms và in tick/growth/doneness/FPS **chỉ trong header 30 px**.
CARD cố định t=1.200 ms, elapsed=6.000 ms (tiến độ 79/255), doneness=150, không
có tick/FPS. Phím 1..3 thay một nhóm bằng identity phẳng (1 pond phẳng, 2 bed
phẳng, 3 không lửa/hơi/cung), 0 xoá hết. Pen tap trong pond bằng đúng phím 1.
Fixture gồm 7 frame: `card`, `card-off-1..3`, `card-tap1`, `card-tap-back`,
`card-again`; hash vùng scene y 30..320 nên nhãn header không thể làm một nhóm
"đạt".

## Số đo

| gate | kết quả |
| --- | --- |
| `ctest -R vxpe_homestead` | 2/2 pass (0,07 s) |
| ARM | `examples/HomesteadFX/build-arm/main/homestead_fx.vxp` 55.279 byte (chỉ cảnh báo newlib có sẵn) |
| VXPTest | `state=Stopped`, `frames=109`, `fps=3`, `loadError` rỗng |
| goldens | 7/7 khớp; `card == card-again`, `card-tap-back == card`, `card-tap1 == card-off-1` |
| scene strip | `live-a`, `live-b`, `live-c` khác nhau; card + 3 off là 4 scene khác nhau |
| `tools/verify_core.py` | OK, 378 tệp |

Mutation proof: đổi `time_ms * 32u` thành `33u` trong `VxpHomestead2D.cpp`,
build lại ra `.vxp` cùng kích thước 55.279 byte và gate đỏ:

```text
FAIL card: golden=caa102c8a0669759d928abb0bd0e35d7d3654dcd17ae48ad31ded0598d96f943
           actual=cfd625e734086cda8cc028d134d600ef0bcd9e6fa7af148f9555f4f5c86c14a9
FAIL card-off-2, card-off-3, card-tap-back, card-again
```

`card-off-1` vẫn xanh vì pond phẳng không lấy sóng — đúng biên của test. Nguồn
đã khôi phục và gate trở lại `PASS_ALL`. Kích thước không phải bằng chứng
(đều 55.279 byte); hash đỏ mới là bằng chứng. Log giữ ở
`reports/homestead_fx/mutation_wave.txt`; ảnh và contact sheet ở
`reports/homestead_fx/`.

## Bẫy đã trả giá

- **Text động nằm trong vùng hash làm fixture luôn đỏ.** Header phải nằm ngoài
  vùng hash, và CARD phải bỏ hẳn tick/FPS chứ không chỉ đặt về 0.
- **Đừng suy ra "chưa tưới" từ một frame LIVE.** Boot VXPTest mất vài giây nên
  elapsed có thể đã qua mốc 5 s; sheen phải kiểm bằng CARD với elapsed cố định
  (6.000 ms, tuổi sheen 1.000 ms).
- **`grow_wet_flash` phủ checkerboard lên cả đất và mầm.** Ở alpha 60/180 đất
  đổi sang xanh-teal; đây là sheen có chủ đích, nhưng đừng đánh giá mầm bằng
  ảnh thu nhỏ — kiểm bằng màu vùng hoặc giảm tuổi sheen trong fixture.
- **CARD phải đóng băng cả ba đầu vào.** Quên growth hoặc doneness thì
  `card-again` khác `card` dù thời gian đã cố định.
- **Pen chỉ xử lý `VM_PEN_EVENT_TAP`.** Nhận cả MOVE/RELEASE sẽ lật hai lần và
  `card-tap1` không còn bằng `card-off-1`.
- **Thêm target test trước khi tạo source làm configure đỏ.** Phải có cả `.cpp`
  (runtime) và `.c` (C99); file C dùng `LINKER_LANGUAGE CXX` vì test lib là C++.
- **Host build trong repo này dùng `build-hosttests` (msys64 mingw64).** Driver
  w64devkit không tự tìm `as`/`cc1`/`ld` khi PATH chỉ có thư mục của nó; nếu
  buộc dùng thì thêm `-B D:/MRE/lib/w64devkit/bin` cho cả C và CXX.

## Còn mở

- Chưa chạy trên máy thật; toàn bộ phép đo là VXPEmu + host.
- Chưa có sprite art; mầm cây và thức ăn là hình chữ nhật màu, đủ để chứng minh
  tint/nâu hoá nhưng chưa phải asset cuối.
- Fixture chưa khóa ảnh live (chỉ hash vùng scene); nếu cần golden cho LIVE phải
  bỏ tick/FPS khỏi màn hoặc thêm chế độ LIVE-freeze riêng.
