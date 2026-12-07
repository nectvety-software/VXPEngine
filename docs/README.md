# Documentation — VXPEngine

Tài liệu VXPEngine được tổ chức như `D:\Tools\VXPEngine\docs` (cơ chế 100% giống):

- `VXPEngine_Manual.md` — hướng dẫn sử dụng chính (26 mục, như VXPEngine_Manual.md).
- `index.html` — phiên bản HTML cho `DocumentationPage` trong IDE (offline docs).
- `RUNTIME_VERIFICATION.md` — VXPTest headless, hợp đồng pen của VXPEmu và
  frame-hash gate trong `run_windows.bat test`.
- `PIXEL_JOINT_TECHNIQUE.md` — lõi pixel-art: sprite index palette, palette lock,
  Bayer dither một pha chung và làm tròn Q8.8; mọi số liệu traces về
  `reports/pixeljoint-survey/survey.json` và `reports/graphics-benchmark/`.
- `PIXELORAMA_TECHNIQUE.md` — sáu module hiệu ứng lấy từ Pixelorama: 21 chế độ
  blend layer, thư viện dither mở (Bayer 2/4/8/16 + ma trận tự nạp), gradient map
  và posterise, outline + drop shadow trên cả hai dạng sprite, recolour theo
  tolerance với ba mức giá, và animation tag/cursor/onion skin; mọi số liệu traces
  về `reports/pixelorama-survey/survey.json` và `reports/graphics-benchmark/`.
- `CORE_ACTION2D.md` — sáu module game 2D hành động (tilemap, camera, body, combat, HUD, input).
- `FIXED_POINT_GRAPHICS.md` — toán Q14 cho đồ họa không FPU: bảng sin 256 mục dựng
  từ chuỗi Taylor năm số hạng (sai số 0,76/16384, nội suy 2,3/16384), `isqrt`
  không chia, ma trận 3×3 (tích 64-bit → `__aeabi_lmul`, không phải float), công
  thức ánh sáng từng pixel và mẫu `FixedPointLab` (66.579 byte, 15–16 FPS). Mọi
  số liệu traces về `reports/q14-fixed-point/summary.json`,
  `examples/FixedPointLab/tests/frame_hashes.json` và `reports/fixed_point_lab/`.
- `POWER_SCREEN.md` — giữ màn hình luôn sáng: API `VxpPower` (C99), luật quyết
  định `want_keep`, thứ tự sự kiện CREATE/ACTIVE/INACTIVE/QUIT, giới hạn timer khi
  đèn nền tắt, mô phỏng timeout 15 giây trong VXPEmu và bằng chứng chạy
  `reports/power-verify/` cùng log `mkemu.log`; `examples/MiniFarmDemo` là mẫu C++
  thứ hai dùng cùng module.
- `HOMESTEAD_VISUALS.md` — life-sim layer `VxpHomestead2D` (C99): pond wave/
  float/ripple/rod line, one-watering growth clock with stage and per-cell tint,
  flame/steam/browning/doneness arc; the `examples/HomesteadFX` fixture (55.279
  byte .vxp, 7 golden hashes) and the mutation proof that a water-phase change
  fails the gate. Numbers trace to `examples/HomesteadFX/tests/frame_hashes.json`
  and `reports/homestead_fx/`.
- `QEAF_INTEGRATION.md` — coremre với tư cách lõi phía app trong VXPQeaf: bộ chọn
  gói lõi đã ký (version string không phải danh tính), cross-build bằng
  `-DCOREMRE_PACKAGE_DIR`, boot trên lõi C++ và so framebuffer với golden
  VXPEmu từng điểm ảnh. Mọi số liệu traces về `reports/qeaf/`.
- `POCKETGEAR_PRESENTATION.md` — trình bày khung hình console: render vào index plane
  rồi đưa vào panel vuông theo hai chế độ (scaled LUT + tap 50/50, crop 1:1 với ba
  anchor), bẫy offset buffer, mặt nạ blend theo thứ tự byte, khoá mode bằng combo
  có latch, và gate frame-hash. Mọi số liệu traces về
  `reports/espboy-gg-survey/survey.json` và `reports/pocketgear/`.
- `VXP_PACKAGING_SIGNING.md` — đóng gói và ký `.vxp`: cấu trúc trailer 86 byte,
  hai đường ký (khoa rieng theo App ID vs cert100 retail) và vì sao chúng cho kết
  luận khác nhau, `will-run` mới là phán quyết (không phải `info`), chứng minh ký
  không đổi hành vi, và các bẫy Windows (CRLF, `for /f`, cp1252, backup tích tụ).
  Mọi số liệu traces về `reports/pocketgear/signing.json`.
- `guides/` — ghi chú kỹ thuật theo chủ đề (DTFE, PixelRoot32, MRE build, runner…).
- `changelog/` — lịch sử thay đổi theo phiên bản (`CHANGELOG_v*.md`).

Tài liệu giới thiệu và khởi động nhanh vẫn nằm tại `README.md` ở thư mục gốc.
Cơ chế nạp docs trong IDE: `app/widgets/documentation_page.py` đọc `docs/index.html` và `docs/guides/*.md` như VXPEngine.
