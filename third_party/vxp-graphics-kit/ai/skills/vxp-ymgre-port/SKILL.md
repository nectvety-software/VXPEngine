---
name: vxp-ymgre-port
description: Mang đồ họa/demo của YMGRE (github.com/Yao-Mi/YMGRE, engine 3D C99 chạy CPU) sang VXPEngine cho Nokia S30+ — đọc demo, lập bảng quy đổi giữ/xấp xỉ/bỏ, chuyển float→số nguyên, texture/normal map→bake, pixel-lighting→hậu kỳ, và nhắc giấy phép phi thương mại. Dùng khi người dùng nói "làm giống YMGRE" hoặc cho một demo YMGRE cụ thể.
---

# vxp-ymgre-port

Ví dụ đã làm: `Demo/demo_advanced_earth_normal_map.c` → `EarthYMGRE`.

## Quy trình
1. Clone/đọc repo YMGRE; đọc **demo cần port** và `Resource/` của nó. Liệt kê: mesh, texture, normal/height map, đèn, `renderMode`, camera (góc), vật liệu (`mirrorKs`, specular…).
2. Lập **bảng quy đổi** TRƯỚC khi code (giữ / xấp xỉ / bỏ + lý do), đưa cho người dùng.
3. Dựng cảnh bằng VXPEngine (`vxp-soft3d-textured`), bake asset (`vxp-asset-bake`), ánh sáng (`vxp-pixel-lighting`).
4. So sánh ảnh YMGRE gốc (biên dịch trên PC) với bản VXPEngine; nêu khác biệt thẳng thắn.

## Sự thật đã kiểm tra về YMGRE [THEO REPO / ĐÃ CHẠY khi liên kết]
- RGB565 + index16: `-DYMGRE_INDEX_BITS=16 -DYMGRE_CAMERA_COLOR_DEPTH=16`.
- Ghi thẳng vào buffer ngoài: `YMGRE_Creat_CameraFromTarget(id, &gre_render_target{width,height,data,zbuff}, góc…)`; `zbuff` là `float`.
- Góc camera tính bằng **độ**: demo địa cầu dùng ±42° ngang, ±40° dọc ở 300×340. Ở 240×320 giữ pixel vuông: dọc = `atan(tan42°·320/240)` ≈ 50,2°.
- Pipeline: `YMGRE_Camera_TanglePipline_wN` + vật liệu `advanced` (`normalPixel`) + `GRE_RenderMode_Pixel`.
- Mesh cầu demo: UV equirectangular, pháp tuyến đổi dấu cho hướng ra ngoài, `mirrorKs=0.35`, đèn điểm cường độ 2.0, ambient ~0.18.
- Hook cấp phát: `YMGRE/CONFIG/YMGRE_Mem.c` (`GRE_malloc0/1`…) → `vm_malloc` nếu chạy YMGRE gốc trên MRE.
- Thư viện dựng sẵn: chỉ Linux x86_64 và **cũ hơn mã nguồn**; biên dịch từ `YMGRE/{CONFIG,CORE,DEBUG,IOFILE,OPOBJ}/*.c` + `extern_lib/image_decode/image_decode.c`.
- **Giấy phép phi thương mại**; thương mại cần xin phép tác giả. Ghi trong README của dự án port.

## Quy đổi chuẩn
| YMGRE | VXPEngine |
|---|---|
| texture 24-bit 640×320 | RGB565 đổi cỡ, nhúng header |
| normal map | nướng relief vào màu (góc trên-trái) |
| pixel-lighting | hậu kỳ từng pixel, pháp tuyến tra bảng (cầu/mặt phẳng) |
| specular xanh | Blinn-Phong × mặt nạ màu biển |
| đèn điểm | đèn hướng cố định |
| height map | bỏ |
| `float` depth | `uint16` depth |
| SceneManager, loader Ogre | không mang sang |

## Cảnh báo trung thực
Demo có mesh bất kỳ (nhân vật, phòng) **không** có công thức pháp tuyến theo pixel → hậu kỳ không dùng được; bake ánh sáng
hoặc thử `vxpe_toon3d_*_gouraud_textured` (chưa thử). Nói rõ giản lược, đừng hứa "giống 100%".
