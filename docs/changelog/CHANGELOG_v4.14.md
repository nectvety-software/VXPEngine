# VXPEngine v4.14 — coremre làm lõi phía app trong VXPQeaf

Yêu cầu: "tích hợp lõi mới vào VXPQeaf và test". Phạm vi đã chốt với người dùng:
**coremre là lõi phía app** (guest library mà một `.vxp` link vào), và **chỉ lõi
đã đóng gói** — các module Pixelorama đang làm (Module C–F) nằm ngoài đợt này.

VXPQeaf (`D:\MRE\VXPQeaf Emu`) là host ARM thứ hai, không phải nhánh của VXPEmu:
Unicorn ARM Thumb, firmware phân giải theo **tên symbol xuất ra** qua một
`func_map` ~215 mục. Nó không biết gì về VXPEngine trừ khi một bản build app
chỉ thẳng vào gói lõi. Toàn bộ nội dung: `docs/QEAF_INTEGRATION.md`.

> **Ảnh chụp trạng thái.** Các con số dưới đây đo trên PocketGearDemo panel vuông.
> Từ v4.16 (`docs/changelog/CHANGELOG_v4.16.md`) đã đo lại trên panel 160×128: build
> từ gói **391.911 B** (`sha256 3b0a65af…51ed`, vẫn **3.432 B** nhỏ hơn work tree),
> ba ảnh capture card lệch **66.382** điểm khi giữ nguyên thứ tự kênh và **0** sau
> khi đổi R/B, ảnh control chưa đóng băng lệch **1.115**. Kết luận tích hợp không đổi.

## Đường tích hợp

Bốn mảnh, ba ở phía VXPQeaf, một ở phía engine:

| mảnh | vai trò |
| --- | --- |
| `tools/coremre_sdk.ps1` (VXPQeaf) | tìm, thẩm định, chọn gói coremre đã ký |
| `tools/build_core_app.ps1` (VXPQeaf) | cross-build project với `-DCOREMRE_PACKAGE_DIR` |
| `tools/run_core_app.ps1` (VXPQeaf) | boot trên lõi C++, bấm phím, grab framebuffer |
| `reports/harness_qeaf_core.py` (engine) | gate toàn bộ, `--build` và `--live` là tùy chọn |

Thêm `tools/verify_qeaf_capture.py` so một ảnh chụp của VXPQeaf với golden của
VXPEmu **cả hai thứ tự kênh** và in ra cả hai con số.

## Version string không phải danh tính

Hai gói cùng tự xưng `2.0.0` trên máy này:

| gói | manifest files | sha-256 manifest (16 ký tự đầu) | `VxpPalette2D.h` |
| --- | --- | --- | --- |
| `C:\Program Files\VXPEngine\packaging\coremre\2.0.0` | 271 | `d808eee038f37997` | không có |
| `D:\MRE\VXPEngine\packaging\coremre\2.0.0` | 327 | `82145afafcb6a9fb` | có |
| `D:\MRE\VXPEngine\packaging\coremre\1.0.0` | 194 | `9ff70a372d475136` | không có |

Engine cài bằng bộ cài vì thế đưa cho project một lõi **cũ hơn** trong khi vẫn
báo cùng phiên bản. `coremre_sdk.ps1` không chọn theo version: nó xác minh chữ
ký RSA và digest từng tệp bằng `tools/verify_core.py`, rồi đòi mọi header trong
`-Require` phải có thật trên đĩa. Gói 271 tệp bị loại `MISSING:` dù tên đẹp.
**Không có khóa ký nào được copy vào đâu cả** — gói chỉ mang public pem.

## Build

Sách nhiễu đo ba lần trên cây sạch: `.vxp` **391.855 B** cả ba lần, 15,3 s /
16,8 s / 12,5 s, và

```
sha256(pocket_gear.vxp) = 10b7b9d816454ecfb63d6690944220bf0908c8c670aed436bb72af7727458fd2
```

giống nhau giữa các lần — harness so lại digest đó nên một gói làm thay đổi
binary phát hành sẽ bị bắt ngay. Bản build từ gói **nhỏ hơn bản build từ work
tree 3.432 B** (391.855 so với 395.287): đó là ảnh snapshot của gói trễ hơn
source, không phải lỗi, và chính là lý do sample trong cây engine ưu tiên
`engine/coremre`.

Hai bẫy PowerShell đã trả giá, cả hai đều có comment trong script:
`-DMRE_SDK=$env:MRE_SDK` ở dạng bareword đến cmake **không được mở rộng**, và
`"a" + "b", "c"` trong `@(...)` được parse thành `"a" + ("b","c")` nên toàn bộ
danh sách define dồn vào một tham số.

## Render

`reports/qeaf/vxpqeaf-symbol-log.txt`: **22** lần `vm_get_sym_entry` khác nhau,
tất cả trả địa chỉ guest khác 0, **0** lần `-> 00000000`. `Bridge.cpp` trả NULL
kèm warning khi không tìm thấy, nên một symbol thiếu sẽ thành no-op im lặng chứ
không phải lỗi nạp — đó là lý do so khung hình mới là test thật.

Ép phím `7` (`ACT_CARD` → `card_enter()`, ghim mode/anchor/player/camera/score/
lives/timer/g_anim/PSG) rồi chụp bằng `ShotRec::capture()` ở độ phân giải gốc:

| ảnh chụp | golden | khác khi lưu nguyên bản | khác sau đổi R/B |
| --- | --- | --- | --- |
| build work tree | `reports/pocketgear/card.png` | 67.578 | **0** |
| build từ gói | same | 67.578 | **0** |
| `--live` của harness | same | 67.578 | **0** |
| ảnh chụp khi **chưa** bấm 7 | same | 67.722 | 1.053 |

Dòng cuối là đối chứng: cùng tool, khung hình chỉ khác ở chỗ còn chạy, báo
1.053 điểm ảnh khác trong vùng LCD. Gate còn thêm chứng cứ độc lập thứ hai — một
điểm ảnh bị sửa cũng bị từ chối (`differing=1`). Kết luận: app biên dịch từ gói
đã ký, cross-build bằng toolchain của VXPQeaf, chạy trên lõi C++ của VXPQeaf,
cho khung hình **giống hệt** khung hình VXPEmu tạo ra từ bản build work tree —
76.800/76.800 điểm ảnh.

## Lỗi của VXPQeaf tìm thấy khi test (không sửa)

- **`ShotRec::capture()` tráo đỏ/xanh.** `core/ShotRec.cpp:53-59` nạp B,G,R,A
  rồi `:87` đưa thẳng cho `sf::Image::create` vốn đợi R,G,B,A. Ảnh PNG lưu ra bị
  đảo hai kênh; đo được 67.578/76.800 điểm ảnh lệch, 0 sau khi đổi lại. Render
  trên màn hình vẫn đúng — chỉ đường ghi PNG sai, vì đầu ghi AVI dùng cùng buffer
  ở dạng 24-bit BGR vốn *là* thứ tự DIB đúng. Không sửa: cần build lại cả emulator
  bằng MSVC, và `verify_qeaf_capture.py` báo cả hai thứ tự nên lỗi vẫn nhìn thấy
  được thay vì bị hấp thụ im lặng. Harness **đoán ngược**: nó assert lỗi còn tồn
  tại, ai sửa sẽ bị bắt cập nhật verifier.
- **Không có headless.** `core/VXPQeafEmu.cpp:176` và `:187` dựng
  `sf::RenderWindow` trên mọi nhánh → `--live` cần desktop. `harness_qeaf_core.py`
  không cờ là nửa headless của gate.
- **Click rail đua với activation.** Nút đầu sau `SetForegroundWindow` thỉnh
  thoảng bị ImGui bỏ (`RUN-ABORT ShotRec produced no file` đã gặp một lần);
  `run_core_app.ps1` giờ chờ 1,5 s và thử lại tới 4 lần.
- **`core/ArmApp.cpp:85` mở `vxpqeaf_debug.log` theo working directory**, nên
  script khởi động emulator từ temp dir.

## Gate

`harness_qeaf_core.py` đã đăng ký vào `run_windows.bat test`. Nó in `SKIP` và
exit 0 khi `D:\MRE\VXPQeaf Emu\tools\coremre_sdk.ps1` không tồn tại, để bộ test
không đỏ trên máy không cài host thứ hai.

## Còn mở

- `docs/POCKETGEAR_PRESENTATION.md` vẫn được whitelist trong `tools/pack_core.py`
  nhưng chưa vào gói nào: đóng gói lúc này sẽ nung công việc Pixelorama dở dang
  vào gói đã ký.
- Gói 271 tệp ở `C:\Program Files\VXPEngine` cần `pack_core.py` chạy lại sau đợt
  Pixelorama để hai bản `2.0.0` không còn khác nội dung.
- Chưa gate ký `.vxp`: `core/ArmApp.cpp:43-53` chấp nhận tệp chỉ theo magic
  byte (`\x7fELF` hoặc header zlib), và không có đường nào trong
  `ArmApp.cpp`/`MreTags.cpp`/`AppManager.cpp` kiểm chữ ký hay cert của app, nên
  VXPQeaf nhận cả bản chưa ký. Đây là hành vi host, không phải lỗi tích hợp.
