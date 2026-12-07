# BlankApp — project MRE VXP trống

Mẫu project 240×320 dành cho ứng dụng/game S30+ MRE VXP.

- Build host dùng w64devkit; build thiết bị dùng ARM GCC.
- MRE headers/libs lấy từ SDK tích hợp của VXPEngine.
- `scripts/run_vxpemu.bat` build ARM rồi mở file `.vxp` bằng VXPEmu.

```text
assets/                  ảnh, âm thanh, scene .dtfe do người dùng quản lý
src/                     mã C và binding scene do người dùng quản lý
resources/gen/           resource sinh tự động, không sửa tay
scripts/                 lệnh build/chạy thuận tiện
.vxpe/                   pipeline MRE được VXPEngine cập nhật an toàn
build-arm/               output ARM .vxp (không commit)
```

```bat
scripts\build_arm.bat
scripts\run_vxpemu.bat
```

VXPEngine chỉ cập nhật tệp do engine quản lý khi chúng chưa bị sửa cục bộ.
Trạng thái đồng bộ nằm trong `.vxpe/template-state.json`; code và asset của dự
án không bao giờ bị ghi đè khi template mới được phát hành.

Mẫu có `src/vxp_public_cache.h`: cache tiến độ nhỏ ở
`<removable-drive>:\@vxp_<APP_ID>\save.bin` (ưu tiên thẻ nhớ; tự chuyển sang
ổ hệ thống nếu không có thẻ). Cache có header
phiên bản, ghi qua file tạm và commit; gọi `vxpe_cache_load/save` cho dữ liệu
game của dự án. Chỉ lưu tiến độ/cài đặt, không sao chép ảnh hoặc âm thanh vào
cache. Thư mục dự án riêng theo App ID nên các game không dùng chung save.

Mẫu bật module `VxpPower` (`platforms/VxpPower.h`): giữ màn hình sáng khi app
đang ở foreground. Mặc định bật, người chơi tắt/mở bằng phím mềm trái; lựa chọn
được lưu cùng save ở trên. Khi app xuống nền hoặc thoát, module luôn trả lại
`turn_on_mode` để timeout hiển thị của máy hoạt động bình thường. Hai giá trị
mặc định nằm trong `src/vxp_power_config.h` (IDE ghi lại khi đổi cài đặt dự án):

- `VXP_POWER_KEEP_ON_DEFAULT` — bật/tắt mặc định.
- `VXP_POWER_IDLE_LIMIT_MS` — tự nhả giữ sáng sau bao nhiêu ms không có phím/chạm
  (0 = giữ đến khi app xuống nền).

Phím/timer MRE dừng khi đèn nền tắt, nên nếu game cần đếm thời gian dài hãy dùng
`vm_get_time()` thay vì cộng dồn tick; timer thường không đáng tin khi màn hình
đã tắt.
