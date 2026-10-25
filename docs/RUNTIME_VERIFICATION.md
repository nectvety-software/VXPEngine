# Kiểm chứng runtime: VXPEmu, pen input và frame hash

Tài liệu này mô tả cách chứng minh một app MRE **thật sự chạy** trong VXPEmu,
không chỉ build xong. Chuỗi gate bắt buộc:

```text
host regression → ARM build → .vxp → VXPEmu boot → behavior thật
```

"Mở được cửa sổ" hoặc "chụp được một ảnh" không phải bằng chứng. Muốn gọi PASS
phải có: app load không lỗi, có frame thật, và trạng thái đổi đúng **một lần**
theo đúng input đã gửi.

## 1. VXPTest — runner headless của core VXPEmu

`VXPTest.exe` (repo `D:\MRE\VXPEmu`, target `VXPTest`) load `.vxp` bằng chính
`EmulatorCore` mà GUI dùng, nhưng chạy bằng `QCoreApplication`: không cửa sổ,
không phụ thuộc desktop, nên dùng được trong pipeline.

```bat
VXPTest.exe <app.vxp tuyệt đối> <seconds> <outdir> [script]
```

Đường dẫn `.vxp` phải **tuyệt đối**. Với đường dẫn tương đối, loader báo
`VXP file format not recognized` trong console, nhưng `loadError` vẫn rỗng và
exit code vẫn `0` — chỉ `frames=0` và console tail trong `report.txt` mới lộ ra.

| Tham số | Ý nghĩa |
|---------|---------|
| `app.vxp` | file ARM đã pack (`build-arm\main\<app>.vxp`) |
| `seconds` | thời gian chạy, tối thiểu 3 |
| `outdir` | nơi ghi report/ảnh/hash, được tạo nếu thiếu |
| `script` | file script điều khiển input + hash (tùy chọn) |

Output trong `outdir`:

| File | Nội dung |
|------|----------|
| `report.txt` | `vxp`, `seconds`, `state`, `frames`, `fps`, `loadError`, `consoleLines` + 60 dòng console cuối |
| `shot_NN.bmp` | framebuffer mỗi 2 giây (BMP: không cần image plugin) |
| `shot_final.bmp` | frame cuối trước khi runner thoát |
| `<label>.bmp` | ảnh tại thời điểm `hash`/`shot` trong script |
| `<label>.hash` | `sha256` của pixel RGB32 + `size` |
| `test.log` | log của core |

Exit code: `0` khi state cuối là `Running` hoặc `Stopped`; `1` khi `Error`,
`Starting` hoặc `Paused`; `2` khi sai tham số, script sai cú pháp hoặc không mở
được file (chưa có `report.txt`). Vì vậy `0` chỉ nói runner kết thúc bình
thường, **không** chứng minh app render — phải đọc `report.txt`
(`frames > 0`, `loadError` rỗng, `state != Error`).

### Cú pháp script

Mỗi dòng một lệnh; `#` bắt đầu comment. Mọi lệnh cộng dồn một con trỏ mili-giây
tính từ lúc app start, nên thứ tự trong file là thứ tự thực thi.

```text
wait 1200         # cộng 1200 ms vào con trỏ, không gửi gì
key 55            # MRE key code: 55 = NUM7, 53 = NUM5, -5 = OK, -1 = UP
tap 120 300       # pen TAP tại (120,300), rồi RELEASE sau 80 ms
hash card         # ghi card.bmp + card.hash
shot frame2       # chỉ ghi ảnh
```

`key` tự chiếm 180 ms (press rồi release sau 80 ms), `tap` 260 ms, `hash` 120 ms,
`shot` 60 ms. Dòng không hợp lệ → in `Bad script line N` và exit `2`.

Không truyền script thì VXPTest chạy script demo mặc định (OK/UP/DOWN và vài
tap) để app kiểu menu thoát khỏi màn attract.

## 2. Hợp đồng pen của VXPEmu

Guest MRE phân nhánh trong `handle_penevt` theo mã sự kiện MRE, không theo
action của Qt:

```c
#define VM_PEN_EVENT_TAP       1
#define VM_PEN_EVENT_RELEASE   2
#define VM_PEN_EVENT_MOVE      3
#define VM_PEN_EVENT_LONG_TAP  4
#define VM_PEN_EVENT_DOUBLE_CLICK 5
#define VM_PEN_EVENT_REPEAT    6
#define VM_PEN_EVENT_ABORT     7
```

Vì vậy `EmulatorWidget` (`src/ui/EmulatorWidget.cpp`) phải phát **đúng mã MRE**
qua signal `touchInput(int type, int x, int y)`:

| Qt | Gửi cho guest |
|----|----------------|
| `mousePressEvent` | `VM_PEN_EVENT_TAP` |
| `mouseMoveEvent` (khi đang giữ chuột) | `VM_PEN_EVENT_MOVE` |
| `mouseReleaseEvent` | `VM_PEN_EVENT_RELEASE` |

Toạ độ trong signal là pixel thiết bị (đã trừ offset của phone skin và chia
scale), không phải toạ độ widget.

### Lỗi đã gặp (2026-10)

Bản cũ emit action Qt `0/1/2` cho press/move/release. Vì `0` và `2` không trùng
mã MRE, guest nhận `0` (không phải TAP) nên **touch không bao giờ tới app**;
ở một số build khác `RELEASE` bị hiểu thành `TAP` và mọi thao tác bị nhân đôi.
Triệu chứng điển hình: "click được nhưng toggle hai lần", "drag không ăn",
"nút trên máy thật bấm được mà giả lập không".

Sửa: include `<vmio.h>` trong widget và emit `VM_PEN_EVENT_*`. Comment trong
`EmulatorWidget.h` ghi rõ hợp đồng này — đừng đổi về số của Qt.

### Cách kiểm chứng (không nhìn ảnh đoán)

Dùng panel CLIP ON/OFF của `examples/Surface2DLab` làm điều khiển nhị phân.
Panel bắt đầu ở `BOTTOM_Y = 242`, nên tap phải có `y >= 242`; tap phía trên chỉ
di chuyển core. Card fixture (phím `7`) tự đóng khi bị tap, nên nó dùng làm
"thước đo": tap đổi clip → mở card → hash card, so với goldens.

```text
wait 1200
tap 120 270       # TAP + RELEASE sau 80 ms: clip ON -> OFF
wait 300
key 55            # mở card
wait 500
hash pen1         # phải bằng golden "card-clip-off"
key 55            # đóng card
wait 300
tap 120 270       # tap thứ hai: OFF -> ON
wait 300
key 55
wait 500
hash pen2         # phải bằng golden "card"
```

Đo thật: `pen1 = 0fc97cf7…` (= `card-clip-off`), `pen2 = 249c019c…` (= `card`),
frame idle trước đó `1547ad46…`. Vì vậy:

- TAP tới guest và đổi trạng thái (`pen1` khác idle);
- mỗi tap đúng **một** toggle, `RELEASE` không bị đọc thành `TAP` (nếu sai,
  `pen1` sẽ bằng `card`);
- hash frame idle khác cả hai goldens ⇒ app đang animate, không phải ảnh tĩnh.

`MOVE` chưa có verb trong script: chứng minh bằng GUI (drag trong viewport, so
framebuffer với lúc idle — Surface2DLab đổi ~9.155 px so với ~1.705 px animation
nền), hoặc thêm verb `drag` vào `VXPTest` khi cần lặp lại headless.

## 3. Frame-hash regression

Hash framebuffer chỉ ổn định khi app có **fixture tĩnh**:

- không đọc tick/frame counter, không random, không phụ thuộc thời gian;
- màu và toạ độ cố định, không đọc palette/theme hiện tại;
- cùng một đường vẽ với code thật (primitive/clip/blend của core), không vẽ
  lại bằng tay để "khớp" ảnh.

Ví dụ chuẩn: card fixture phím `7` của [examples/Surface2DLab](../examples/Surface2DLab/README.md).
Harness: `reports/harness_surface2d_lab.py`.

```bat
.venv\Scripts\python.exe reports\harness_surface2d_lab.py
```

Harness làm bốn việc: build ARM qua `build_arm.bat`, boot `.vxp` bằng `VXPTest`,
gửi `7` / `5` / `0` qua script, rồi so `card`, `card-clip-off`, `card-palette`
với `examples/Surface2DLab/tests/frame_hashes.json`. Thêm hai assert ngữ nghĩa:
`card == card-palette` (fixture phải độc lập palette) và `card != card-clip-off`
(đổi clip phải đổi ảnh thật).

- Máy không có `VXPTest.exe` (SDK chỉ có core, không có emulator) → in
  `SKIP ... set VXPE_VXPTEST` và trả `0`, để gate SDK không đỏ vì thiếu emulator.
- Sai hash → in golden/actual từng frame và **giữ lại** thư mục `card*.bmp` để
  mở bằng mắt.
- Sửa primitive có chủ ý → cập nhật goldens trong cùng thay đổi:

```bat
.venv\Scripts\python.exe reports\harness_surface2d_lab.py --update
```

Luôn chứng minh hash **không rỗng**: sửa một tham số hình học nhỏ (ví dụ bán
kính ngôi sao 10 → 12 px) phải làm fail, rồi revert. Hash pass ở mọi thay đổi
nghĩa là fixture đang vẽ đường khác với code thật.

Harness nằm trong `run_windows.bat test`, nên gate này chạy cùng bộ tự kiểm tra
editor/SDK.

## 4. Triển khai VXPEmu đã sửa cho IDE

Sửa `src/ui/*` trong repo VXPEmu **không** tự ảnh hưởng IDE: `app/sdk_layout.py`
tìm emulator theo thứ tự

```text
engine/coremre/sdk/vxpemu/VXPEmu.exe        (bản đóng gói)
%VXPE_VXPEMU%
D:/MRE/VXPEmu/deploy/VXPEmu.exe
D:/MRE/VXPEmu/build/Release/VXPEmu.exe
```

Nên sau khi build lại (MSVC/NMake) phải copy binary + `VXPTest.exe` sang đúng
đường dẫn trên (và `deploy/stage` nếu đóng gói), rồi chạy lại smoke/pen check.
Bản build thử ở `build-new\` không được IDE dùng.
