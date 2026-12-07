# VXPEngine 2.0 — Tài liệu chuẩn MRE VXP

VXPEngine là IDE + SDK C/C++17 cho game/app S30+ MRE VXP (Nokia 225/220, QVGA
240x320). Tài liệu này là **một trang duy nhất, chuẩn xác**, thay thế mọi ghi
chú rời rạc trước đây.

## 1. Chạy IDE

- Chạy `run_windows.bat` (double-click, không cần tham số).
- Kiểm tra môi trường: `run_windows.bat check`. Cài lại lib: `run_windows.bat deps`.
- IDE là PySide6, **chỉ dark mode**, không có light mode. Cửa sổ frameless, ẩn
  thanh tiêu đề hệ điều hành, dùng custom Title Bar (giống 2Dutiful Engine).

## 2. Tạo dự án mới (mặc định blank chuẩn)

- Home → Dự án mới. Mặc định là **dự án trống MRE VXP**, không dùng dự án mẫu.
- Chọn sẵn `240x320 — Dọc` hoặc `320x240 — Ngang`. Frame Camera2D chỉ nhận đúng
  một trong hai kích thước vật lý này.
- Dự án mới sinh đúng cấu trúc `D:\MRE\VXPstore\CungThuBongDen`:
  `CMakeLists.txt`, `src/main.c`, `assets/`, `resources/`, `maps/`, `cmake/`,
  `common/`, `main/`, `mreapi/`, `run/`, `scripts/`.
- Mỗi dự án được engine cấp một **App ID riêng** (không trùng). App ID nằm trong
  `project.vxp.json` và `CMakeLists.txt` (`set(APPID ...)`).

## 3. Quy tắc App ID: debug và release đã ký

Theo `BUILD_VA_KY_VXP.md` (đóng gói MRE `.vxp` cho Nokia 225):

- `.vxp` = ELF ARM + `resources.res` + khối tag (tên, appid, certid, API, RAM)
  + chữ ký RSA. `.vc.vxp` chỉ dùng cho giả lập, không chạy máy thật.
- Máy retail chỉ mở app có **appid không âm** và ký bằng **certid = 100**.
- `PackApp` chỉ tạo chữ ký khi `appid != -1` **và** `certid != 1`.
- Trong dự án: bản **debug** để `APPID 0 / CERTID 1` (chưa ký, chạy máy dev).
  Bản **release** do engine ký bằng khóa của engine (`certid 100`, App ID riêng
  của dự án). Khóa ký **không bao giờ** nằm trong thư mục dự án.
- Kiểm chứng: đọc tag cuối file — bản ký đúng có `appid > 0`, `certid 100`,
  64 byte chữ ký khác 0.

## 4. Core riêng: vxpstore / corevxp (MRE VXP + Arduino)

- Core duy nhất tên **vxpstore** (alias ngắn **corevxp**, target `coremre`).
- Dựa trên PixelRoot32-Game-Engine nhưng đã tách độc lập: chỉ hỗ trợ
  **MRE VXP và Arduino**, không dùng cho Java, không còn tên PixelRoot32 ở tầng
  người dùng. Header umbrella: `vxpstore/Core.h`.
- Game include `vxpstore/Core.h` và dùng `vxpstore::Engine`, `Scene`, `Renderer`.

## 5. Thiết kế màn hình

- Tab **UI** trong TitleSet/Component Library: kéo Canvas, Button, Label,
  Checkbox, Image, ProgressBar, Slider, Switch vào Camera2D.
- Hai mẫu nền pixel 240x320 và 320x240 nằm trong tab UI; kéo vào frame để có
  đúng kích thước, đưa xuống lớp nền.
- Bảng Scene xếp lớp kiểu Photoshop: lớp trên che lớp dưới. Camera2D ghim riêng.
- Kéo ảnh từ Assets/Nhân vật/Tiles vào frame để tạo Sprite2D. Scene `.dtfe` và
  `src/scene_bindings.h` tự cập nhật. Nút **Áp dụng & lưu** trong Editor Assets
  đưa PNG mới vào Component Library.
- Paint Tile quét lưới 16px trong Camera2D; chuột phải xóa tile.

## 6. Build và chạy giả lập

- Build thiết bị: nút Build → Build ARM (bản debug `APPID 0`, chưa ký).
- Build release: Build ARM Signed (engine ký `certid 100` bằng khóa của engine).
- Chạy: F6. IDE build ARM rồi mở VXPEmu thật trong cửa sổ Nokia 225 riêng
  (CPU Registers, Hex, Memory, FPS, TestAPI, Runtime Log lấy trực tiếp từ
  Unicorn và app MRE). Nút xoay đổi hướng 240x320 ↔ 320x240.
- Toolbar Nokia: chạy/dừng, nạp `.vxp`, chụp PNG, mở thư mục capture, quay MP4,
  xoay, toàn màn hình.
- Tool host: w64devkit; compiler thiết bị: ARM GCC.
- Chuột trong cửa sổ máy được chuyển thành sự kiện pen MRE
  (`VM_PEN_EVENT_TAP/MOVE/RELEASE`) đúng như firmware; bấm một lần chỉ phát
  một tap, kéo trong màn hình phát MOVE. Xem
  [RUNTIME_VERIFICATION.md](RUNTIME_VERIFICATION.md).

## 7. Thư mục dự án chuẩn

```
MyGame/
  CMakeLists.txt        # APP_NAME, APPID riêng, CERTID 1, CERT none
  project.vxp.json      # app_id riêng, screen 240x320/320x240
  src/main.c            # vm_main + handle_keyevt/handle_penevt
  src/scene_bindings.h  # sinh từ .dtfe
  assets/scenes/        # main.dtfe, screens.dtfe
  assets/sprites|maps|audio|fonts
  resources/gen|pack
  maps/  docs/  scripts/build_arm.bat|run_vxpemu.bat
  .vxpe/ (cmake, common, main, mreapi, resources, run)
```

## 8. Đồ họa 3D mềm (clean-room, RGB565, fixed-point)

- Module `graphics/VxpSoft3D.h` (C API, caller owns buffers, không cấp phát):
  raster tam giác hàm-cạnh (edge-function) số nguyên, kiểm tra chiều mặt,
  depth buffer 16-bit, UV phối cảnh đúng qua nội suy `1/z`, sampling RGB565
  nearest, sáng Lambert phẳng + fog theo khoảng cách, hỗ trợ index 16-bit
  (`mesh16`) và 32-bit (`mesh32`).
- **Cắt near/far.** Mọi đường vẽ tam giác và mesh đều cắt đa giác theo mặt
  near và far trước khi chiếu: tam giác vắt qua mặt phẳng được cắt còn phần
  nhìn thấy rồi vẽ, thay vì bị bỏ nguyên cả cái như trước. Điểm cắt mang
  đúng `near_z`/`far_z` (không phải giá trị nội suy) nên mép cắt nằm trên mặt
  phẳng chứ không trôi qua; UV và kênh sáng theo đỉnh cũng được nội suy tại
  chỗ cắt nên texture không bị dồn về một texel.
- **`cull_backface` và `wrap_uv` trên `VxpeSoft3DMaterial`** (mặc định 0, nên
  vật liệu cũ giữ nguyên hành vi). Culling bỏ mặt quay lưng theo dấu diện tích
  có hướng trên màn hình — giảm khoảng nửa lượng tô trên khối kín, và trên
  khối kín thì **không đổi pixel nào** của ảnh. Wrap lặp texture theo modulo,
  dùng phép `&` khi cạnh texture là luỹ thừa của 2 (ARMv5TE không có lệnh chia
  số nguyên, nên `%` mỗi pixel sẽ đắt hơn cả phần sampler).
- **`vxpe_soft3d_billboard`** — quad luôn hướng camera, depth-test như hình học
  thường, chiếu thành hình chữ nhật thẳng trục màn hình nhưng vẫn co giãn theo
  phối cảnh. Đây là sprite 2.5D: đặt trong không gian 3D, bị vật gần hơn che.
- **Đường tô không chia mỗi pixel.** Ba hàm cạnh và mọi đại lượng nội suy
  (depth, `1/z`, `u/z`, `v/z`, `illum/z`) đều là hàm affine của (x, y), nên được
  cộng dồn bằng hằng số thay vì tính lại từng pixel. Riêng phép chia cho `aa`
  (hai lần diện tích, khác nhau ở từng tam giác nên không gộp được vào đỉnh)
  được thay bằng DDA chia-dư: mỗi bước cộng phần dư, tràn thì nhớ 1 — **đúng
  y nguyên** phép chia cũ mà chỉ tốn một phép cộng và một phép so sánh. Kênh
  sáng và trộn màu dùng `div255` nhân-dịch thay `/255`. Shader là tham số
  template nên mỗi chế độ có vòng lặp inline riêng, bỏ được lời gọi hàm gián
  tiếp mỗi pixel. Đo trên ARM (`objdump`, đếm `__aeabi_*div*` mà mỗi pixel đã
  tô phải đi qua, bật fog): phẳng 8 → 1, textured 13 → 3, Gouraud 9 → 2,
  textured+Gouraud 14 → 4 phép chia mỗi pixel. Vòng lặp pixel **không còn
  `__aeabi_lmul`** — nhân 64-bit chỉ còn trong `tri_setup`/`dda_make`, mỗi tam
  giác một lần. Đổi lại mã lớn hơn: `.axf` text +3.440 B, `.vxp` +3.424 B
  (75.987 → 79.411), còn `data`/`bss` không đổi. Ảnh ra **giống hệt từng bit**
  so với trước (10 cảnh, 768.000 pixel, cả màu lẫn depth); đường tô chỉ dùng số
  nguyên nên kết quả không phụ thuộc kiến trúc.
- Ba mức chiếu sáng: phẳng (một giá trị), theo mặt (`mesh->illumination`
  hoặc `light`), và theo đỉnh — `vxpe_soft3d_triangle_gouraud`,
  `vxpe_soft3d_triangle_textured_gouraud`, `vxpe_soft3d_mesh16_gouraud`,
  `vxpe_soft3d_mesh32_gouraud`. Kênh sáng nội suy cùng trọng số `1/z` với UV,
  nên một mặt cong lớn chuyển sắc mượt mà không phải chia nhỏ thêm tam giác.
  Mặt phẳng nên giữ đường phẳng rẻ hơn; truyền `NULL` cho mảng sáng theo đỉnh
  sẽ tự rơi về đường theo mặt.
- Ví dụ chạy được ở 240×320: `examples/Soft3DShowcase` (bốn chặng primitives →
  lighting → baked shadow → 2.5D billboards, kèm kiểm thử host).
- Tổ chức pipeline (transform → cắt near/far → raster → depth → sample → light)
  học theo ý tưởng đã công bố của YMGRE (engine C99 CPU ~200KB, raster +
  depth + texture + lighting + bake offline); toàn bộ mã là viết lại độc lập,
  không bundling mã YMGRE (YMGRE dùng giấy phép noncommercial riêng).
- Bake offline: `tools/vxp_bake_light.py` nướng sáng từng đỉnh trên máy host,
  kèm `vxpe_soft3d_ray_triangle` / `vxpe_soft3d_bake_vertex_light` cho truy vấn
  bóng; chỉ dữ liệu đã bake lên thiết bị — thiết bị không ray-trace realtime.
- Kiểm thử: `vxpe_soft3d_runtime` (phẳng, texture, mesh16/32, ray, bake;
  Gouraud: gradient so với phẳng, giá trị tại trọng tâm, mesh16 ≡ mesh32;
  cắt near/far: tam giác vắt qua mặt phẳng vẫn vẽ và không ghi depth ngoài
  frustum; culling: đúng chiều thì giữ, đảo chiều thì bỏ, và sống sót qua cắt;
  wrap: texture lặp cân bằng hai màu còn clamp thì dồn về texel cuối;
  billboard: thẳng trục màn hình, bị vật gần hơn che, không bị vật xa che;
  depth nội suy: so từng pixel bên trong với oracle barycentric dạng dấu phẩy
  động, đòi lệch ≤ 1 và ≥ 90% khớp tuyệt đối — bắt cả trôi số chậm lẫn lệch
  một đơn vị có hệ thống; chiếu sáng: `illum = 255` tái tạo đúng albedo,
  `illum = 0` ra đen — bắt lỗi ở `div255`).
  Mỗi nhóm đều đã được kiểm chứng ngược bằng cách tiêm lỗi vào lõi
  (`tests/fault_inject_soft3d.py`, 6 lỗi) để chắc rằng bài kiểm thử thật sự bắt được.

## 9. Phím tắt

F5 Debug, F6 Run/Build ARM + VXPEmu, Ctrl+N dự án mới, Ctrl+O mở, Ctrl+S lưu,
Ctrl+Z/Y undo/redo, F1 tài liệu, Ctrl+J console.

## 10. Khắc phục sự cố

- Máy retail không mở app → đang dùng bản debug chưa ký; build Signed.
- `PackApp` không in `Creating signature` → kiểm tra `APPID`/`CERTID`.
- CMake báo không biên dịch được → PATH phải dạng `/c/...`, không `C:/...`.
- Phím cứng không phản hồi → xử lý trong `handle_keyevt`, không chỉ pen event.
- Chạm/kéo trong VXPEmu không tới app, hoặc mỗi lần chạm bị xử lý hai lần →
  emulator đang gửi action Qt thay vì mã MRE; build bản `EmulatorWidget` phát
  `VM_PEN_EVENT_TAP/MOVE/RELEASE` và deploy đúng đường dẫn IDE dùng
  (`app/sdk_layout.py`). Kiểm chứng bằng preset trong
  [RUNTIME_VERIFICATION.md](RUNTIME_VERIFICATION.md).
- Giả lập screen-only dừng sau vài giây (crash Qt6Widgets): dùng VXPEmu build
  đã vá `setScreenOnlyMode` (detach layout trước khi reparent view); kiểm tra
  bằng `tools/screen_only_smoke.py <VXPEmu.exe> <app.vxp> 15` phải PASS.
