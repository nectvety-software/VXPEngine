---
name: vxp-gfx-verify
description: Quy trình kiểm chứng đồ họa cho dự án VXPEngine/MRE — chạy cùng mã trên PC bằng stub MRE để xuất PPM và nhìn hình, thử đầu vào cực trị với ASan/UBSan, build ARM bằng CMake dự án, kiểm số thực lọt vào ARM, hash khung golden, và những gì chỉ VXPEmu/máy thật mới xác nhận. Dùng sau mọi thay đổi đồ họa hoặc khi báo cáo kết quả.
---

# vxp-gfx-verify

Hạ tầng sẵn có: `snippets/host_preview/` (stub + `host_main.c` + `build_host.sh`), `EarthYMGRE/scripts/build_arm.sh`.

## Thang kiểm chứng (ghi rõ đã đến bậc nào)
| Bậc | Việc | Bắt được |
|---|---|---|
| 1 | Host preview: PPM → PNG → **nhìn hình** | tối/lật/méo/sai màu/UV |
| 2 | Cực trị: giữ từng phím 120 khung (zoom min/max, đèn, nghiêng) | tràn bảng, chia 0, kẹp sai |
| 3 | `-fsanitize=address,undefined` | tràn bộ nhớ, UB |
| 4 | Build ARM (CMake dự án) + `arm-none-eabi-nm -u main.obj` | lỗi liên kết; `__aeabi_fmul/fdiv/dadd…` = số thực lọt vào |
| 5 | VXPEmu (Windows) | hành vi MRE thật, FPS đo được |
| 6 | Máy thật + ký | RAM thật, tốc độ thật, từ chối chữ ký |
Báo cáo phải nói **đã đến bậc mấy**. Bậc 5–6 chưa làm = "chưa kiểm chứng", không "chắc chạy được".

## Lệnh đã dùng
```sh
sh scripts/host_preview/build_host.sh /đường/dẫn/VXPEngine && ./host_test 40            # bậc 1
./host_test 40 stress                                                                  # bậc 2
VXPE_ROOT=/đường/dẫn/VXPEngine sh scripts/build_arm.sh                                  # bậc 4 (Linux/macOS)
```
Sanitizer: thêm `-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined` cho cả `g++` (Soft3D) và `gcc`.
Debug biến `static` từ test riêng: biên dịch với `-Dstatic=` rồi `extern` chúng (mẹo đã dùng để in `illum min/max`).

## Cách nhìn hình
Ghép 3–4 khung cạnh nhau, và các trạng thái cực trị; đọc mắt: có đúng hướng sáng? viền mịn? texture không lật? sao không bị che sai?
Một con số "pixel khác nền" không đủ — nó từng cho kết quả hợp lý khi hình quá tối.

## Hash khung golden (chống hồi quy)
Sau khi hình **đã đúng bằng mắt**, lưu hash PPM của vài khung cố định (tick và đầu vào cố định). Thay đổi tối ưu phải giữ nguyên hash,
nếu không phải giải thích khác biệt (Skill 38 của VXPEngine).

## Kiểm số thực
```sh
arm-none-eabi-nm -u build-arm/main/CMakeFiles/main.dir/__/__/__/src/main.c.obj | grep -E "__aeabi_(f|d)"
```
EarthYMGRE: không có dòng nào [ĐÃ CHẠY]. Còn dòng nào ở đường nóng → thay bằng số nguyên.
`__aeabi_idiv/uidiv/lmul` có mặt thật (GCC `-Os` gọi cả khi chia cho hằng) — chấp nhận ngoài vòng pixel, tránh trong vòng pixel.
Để biết hàm nào của engine dùng số thực: `arm-none-eabi-objdump -dr <obj> | awk` gom `R_ARM_THM_CALL` tới `__aeabi_f*` theo hàm
(VxpSoft3D: chỉ `vxpe_soft3d_ray_triangle`).

## Bẫy phiên làm việc
- Đừng nối `| head` sau lệnh build (SIGPIPE → `returncode 2` dù build xong).
- Sửa file bằng script → **biên dịch ngay** (đã từng làm mất `*/` đóng comment).
- Shell `sh` không có brace expansion `{a,b}` → tạo thư mục tên lạ; dùng `mkdir -p a b`.
- `.vxp` chưa ký chỉ là bản dev.

## Khi báo cáo
Đã chạy bậc nào + kết quả cụ thể; chưa chạy bậc nào; ngân sách; đánh đổi; đường dẫn tệp.
