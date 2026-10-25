# Surface2DLab

Mẫu 240×320 dành riêng cho lõi **`VxpSurface2D`** — lớp surface RGB565 có
clip/alpha/blend và primitive vector lấy cảm hứng từ HAGL. Sample không dùng
asset ảnh; toàn bộ nội dung được vẽ bằng toán số nguyên và framebuffer.

| CLIP ON | CLIP OFF |
| --- | --- |
| ![CLIP ON](screenshots/clip-on.png) | ![CLIP OFF](screenshots/clip-off.png) |

![Static primitive card](screenshots/card.png)

## Lõi mới được kiểm tra

- `vxpe2d_surface_init` / `set_clip` / `reset_clip` / `set_alpha` / `set_blend`
- `vxpe2d_surface_intersect_clip` cho lớp HUD lồng bên trong viewport
- `surface_pixel` / `surface_hline` / `surface_vline` / `surface_line`
- `surface_rect` / `surface_fill_rect` / `surface_round_rect` /
  `surface_fill_round_rect`
- `surface_circle` / `surface_fill_circle`
- `surface_ellipse` / `surface_fill_ellipse`
- `surface_triangle` / `surface_fill_triangle`
- `surface_polygon` / `surface_fill_polygon` với ngôi sao 10 đỉnh lõm
- alpha fill, ADD blend cho halo ellipse / radar sweep / orbit dots / scanline
- clip toggle: tắt clip để thấy grid tràn ra ngoài viewport

## Màn hình

- **Viewport radar**: grid 16 px vẽ bằng span, vòng tròn, crosshair, halo
  ellipse alpha/ADD, sweep có trail, ellipse orbit, sao lõm xoay, blip, pointer
  tam giác (fill + outline), scanline alpha và 8 compass tick 1 px.
- **Nested clip**: scanline và bốn góc bracket dùng một bản copy surface đã
  `intersect_clip`, không cần clip stack.
- **Bottom panel**: 8 thanh rounded-rect span với alpha + top cap ADD, pill
  CLIP ON/OFF và palette hiện tại.
- **Header**: frame time `MS`, palette, trạng thái clip.

## Điều khiển

- `4/6` hoặc Left/Right: tốc độ sweep/star.
- `2/8` hoặc Up/Down: zoom (48/56/64 px).
- `5` hoặc OK: bật/tắt clip.
- `0`: đổi palette (4 bộ).
- `7`: bật/tắt card fixture tĩnh dùng cho regression frame hash.
- Clear: reset vị trí/tốc độ/zoom/clip.
- Back hoặc right softkey: thoát.
- Pen tap/drag: di chuyển core; tap bottom panel: bật/tắt clip.

## Build và chạy

```bat
build_arm.bat
run_vxpemu.bat
```

`build_arm.bat` dùng w64devkit + ARM GCC giống các example khác và tạo:

```text
build-arm\main\surface2d_lab.vxp
```

Khi mở project trong VXPEngine, IDE truyền `COREMRE_PACKAGE_DIR` để build với
gói core đã ký trong `packaging/coremre/2.0.0`; `build_arm.bat` build trực tiếp
từ `engine/coremre` như các example khác.

## Ghi chú kỹ thuật

- Viewport dùng một bản copy `VxpeSurface565` với clip riêng; panel/header vẫn
  dùng surface full-screen. Nhờ vậy không cần clip stack.
- Khi CLIP OFF, grid/radar được vẽ với clip full-screen; border và HUD được vẽ
  lại sau cùng nên vẫn đọc được, đồng thời thấy rõ phần tràn clip.
- Fill polygon/ellipse/circle dùng span nên mỗi pixel chỉ được ghi một lần; alpha
  không bị trộn đúp.
- Sine table lưu Q7, `sin_q8()` scale lên Q14 để phép nhân bán kính giữ đúng
  pixel; mọi mảng đều cố định, không cấp phát heap trong frame loop.

## Card fixture và frame hash

`7` mở một card tĩnh 240×320: 12 ô primitive (pixel/span/line, rect, rounded
rect, circle, ellipse, triangle, polygon lõm, alpha/ADD blend), mỗi ô vẽ qua
một bản surface đã clip vào ô, cộng thêm dải hatch để thấy clip spill. Card
dùng màu cố định và không đọc tick nên khung hình giống nhau tuyệt đối giữa
các lần chạy, kể cả khi đổi palette.

`reports/harness_surface2d_lab.py` build ARM, chạy VXP qua `VXPTest` (core của
VXPEmu), gửi `7`/`5`/`0`, băm framebuffer RGB32 và so với
[tests/frame_hashes.json](tests/frame_hashes.json). Harness nằm trong
`run_windows.bat test`, nên thay đổi primitive/clip/blend làm lệch hash sẽ fail
gate. Sau khi sửa primitive có chủ ý, cập nhật goldens bằng:

```bat
.venv\Scripts\python.exe reports\harness_surface2d_lab.py --update
```

## Kiểm chứng

- Build ARM từ engine và từ gói `packaging/coremre/2.0.0`: thành công.
- VXPEmu 240×320: app boot, animate, `5` đổi clip (grid tràn ở hàng 236 khi
  OFF), `0` đổi palette, `2` zoom, Back dừng frame loop.
- Pen trong VXPEmu: VXPEmu đã được sửa để gửi đúng mã MRE
  (`VM_PEN_EVENT_TAP`/`MOVE`/`RELEASE`) thay vì action Qt `0/1/2`; click panel
  đổi clip đúng một lần (release không bị hiểu thành tap) và drag trong
  viewport di chuyển core.
- `reports/harness_surface2d_lab.py`: build + boot + 3 frame hash khớp goldens.
