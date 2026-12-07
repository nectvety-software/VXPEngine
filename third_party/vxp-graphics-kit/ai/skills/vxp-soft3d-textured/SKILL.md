---
name: vxp-soft3d-textured
description: Dựng vật thể 3D có texture trên VxpSoft3D (raster mềm số nguyên cho MRE) — lưới tham số (cầu), xoay bằng ma trận Q14, cull mặt sau, UV, depth 16 bit, kèm so sánh với VxpToon3D. Dùng khi cần một vật 3D xoay được trên Nokia S30+ (ví dụ địa cầu EarthYMGRE).
---

# vxp-soft3d-textured

Mã tham chiếu đã chạy: `EarthYMGRE/src/main.c`. Header: `graphics/VxpSoft3D.h`.

## Cấu trúc dữ liệu
```c
VxpeSoft3DTarget   tgt = { fb, depth, 240, 320 };       // depth: static uint16_t[240*320]
VxpeSoft3DCamera   cam;  vxpe_soft3d_camera_init(&cam, 240, 320);      // focal = chiều rộng
VxpeSoft3DMaterial mat;  vxpe_soft3d_material_init(&mat, 0xFFFF);
VxpeSoft3DVertex   v[NV];  // position{x,y,z} (đã trong không gian camera), u_q8, v_q8
VxpeSoft3DMesh16   mesh;   // vertices, indices (uint16), illumination (NULL = 255), vertex_count, face_count
vxpe_soft3d_clear(&tgt, bg565);                          // xoá pixel + depth(65535)
vxpe_soft3d_mesh16(&tgt, &cam, &mesh, &tex, &mat, NULL);
```
`VxpeSpriteA8 tex`: `pixels` (RGB565), `alpha=0`, `width`, `height`, `stride=width`, `opaque=1`.

## Quy tắc rút từ lỗi thật
1. **Không tự cull mặt sau** → VxpSoft3D vẽ cả hai chiều. Tự nén chỉ số mỗi khung: đỉnh nhìn thấy khi `rx²+ry²+rz² + rz*cz < 0`; giữ mặt nếu **bất kỳ** đỉnh nào thấy. (cầu: giảm ~½ tam giác)
2. **UV mẫu gần nhất, kẹp tại W-1**: texture bọc → rộng `W+1`, cột cuối = cột đầu.
3. **Đơn vị thế giới lớn**: R=640, cz=1560 (không phải 64/156) → viền cầu không gợn.
4. `illumination` chỉ theo **mặt** → ô vuông. Cần mượt → skill `vxp-pixel-lighting`.
5. UV phối cảnh đúng là `tu = iu/iz`; test phải kiểm **cả hai màu texel** xuất hiện (bắt lỗi co UV 16×).
6. Toạ độ thế giới tuyệt đối theo camera; vật bám camera phải cộng offset camera mỗi khung.
7. Depth buffer `static`, không đặt trên stack.
8. `vxpe_soft3d_ray_triangle` dùng số thực mềm (đã kiểm `objdump`); các hàm vẽ/camera/clear/material là số nguyên. Không gọi hàm tia mỗi khung.

## Lưới cầu (tham số)
`x=R·sinφ·sinλ, y=R·cosφ, z=-R·sinφ·cosλ` (λ=0 hướng camera, λ tăng → sang phải).
Lưới LAT×LON → (LAT+1)(LON+1) đỉnh, 2·LAT·LON mặt. UV: `u_q8 = i*(W-1)*256/LON`, `v_q8 = j*(H-1)*256/LAT`.
Mặt: `(a,d,c)` và `(a,b,d)` với `a=j*(LON+1)+i, b=a+1, c=a+LON+1, d=c+1`.

## Xoay
`M = Rx(pitch)·Rz(nghiêng trục 23,4° = 4260)·Ry(tự quay)`; dùng `vxpq_mat3_mul` và `vxpq_mat3_apply` (`snippets/vxp_q14.h`).
Mỗi khung: đỉnh `p' = M·p >> 14`; `z += cz`.

## VxpToon3D thì sao
Có xoay yaw+pitch, depth theo pixel, vật liệu cel (shadow/highlight, outline, sương mù), và biến thể
`*_gouraud_textured` (ánh sáng theo đỉnh) — [THEO REPO, chưa thử ở dự án này]. Chọn Toon3D khi phong cách cel/low-poly là chính; chọn Soft3D + hậu kỳ khi cần texture lớn + ánh sáng mịn trên vật có pháp tuyến giải tích.

## Kiểm chứng
Chạy `vxp-gfx-verify`: ảnh PPM ở zoom min/max, đèn cực trị; ASan/UBSan; `nm -u` không có `__aeabi_f*`.
