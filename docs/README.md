# Documentation — VXPEngine

Tài liệu VXPEngine được tổ chức như `D:\Tools\VXPEngine\docs` (cơ chế 100% giống):

- `VXPEngine_Manual.md` — hướng dẫn sử dụng chính (26 mục, như VXPEngine_Manual.md).
- `index.html` — phiên bản HTML cho `DocumentationPage` trong IDE (offline docs).
- `RUNTIME_VERIFICATION.md` — VXPTest headless, hợp đồng pen của VXPEmu và
  frame-hash gate trong `run_windows.bat test`.
- `PIXEL_JOINT_TECHNIQUE.md` — lõi pixel-art: sprite index palette, palette lock,
  Bayer dither một pha chung và làm tròn Q8.8; mọi số liệu traces về
  `reports/pixeljoint-survey/survey.json` và `reports/graphics-benchmark/`.
- `CORE_ACTION2D.md` — sáu module game 2D hành động (tilemap, camera, body, combat, HUD, input).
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
