# host_preview — chạy mã MRE trên PC để xem hình

Dùng cho dự án layout v2 (đặt thư mục này ở `<dự án>/scripts/host_preview/`; `build_host.sh` suy ra gốc dự án = `../..`).

- `stubs/vm*.h` — giả lập tối thiểu API MRE (layer, timer, phím, tick). Thêm hàm khi mã của bạn dùng thêm API.
- `host_main.c` — tạo layer RGB565 240×320, gọi `vm_main`, bắn `VM_MSG_CREATE`, tick timer N lần, lưu `earth*.ppm`;
  tham số thứ hai (`./host_test 40 stress`) giữ từng phím 120 khung để thử cực trị.
- `build_host.sh <VXPEngine>` — biên dịch `src/main.c` + `VxpSoft3D.cpp` bằng gcc/g++. Thêm `-fsanitize=address,undefined`
  vào các lệnh để bắt tràn bộ nhớ.
Xem ảnh: `python3 -c "from PIL import Image; Image.open('earth30.ppm').save('o.png')"`.
Giới hạn: không mô phỏng timing/ARM/RAM thật — chỉ kiểm hình và lỗi logic/bộ nhớ.
