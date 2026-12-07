---
name: vxp-pixel-lighting
description: Ánh sáng và phản chiếu từng pixel bằng số nguyên (Lambert + Blinn-Phong) cho vật thể có pháp tuyến giải tích như cầu, trên MRE không FPU — bảng pháp tuyến 1D theo d², hậu kỳ chỉ trên pixel thuộc vật thể, mặt nạ "màu biển" cho glint. Dùng khi renderer chỉ đổ bóng theo mặt hoặc khi muốn giống pixel-lighting của YMGRE.
---

# vxp-pixel-lighting

Hàm tham chiếu đã chạy: `rebuild_normal_table`, `shade_pass` trong `EarthYMGRE/src/main.c`.

## Khi nào dùng
Vật thể mà pháp tuyến tại pixel tính được bằng công thức (cầu, mặt phẳng, trụ, mặt nước). Không dùng cho mesh tuỳ ý — khi đó bake ánh sáng vào đỉnh/texture hoặc thử Toon3D Gouraud.

## Bước 1 — bán kính màn hình và bảng |nz|
```
q  = cz² − R²;   rs = focal·R / isqrt(q)            // bán kính viền thật trên màn hình (px)
tab[d2] = isqrt( ((rs²−d2) << 16) / rs² )  (0..255)  // |nz| Q8, d2 = dx²+dy², 0..rs²
```
Dựng khi khởi động và **khi đổi zoom**. Kích thước `rs²+1` byte (≤30 000 ở zoom gần nhất).
Kẹp `d2 ≤ rs²` khi tra (viền đa giác lưới có thể lệch 1 px).

## Bước 2 — một lượt qua hình chữ nhật bao đĩa
```
for pixel (x,y): bỏ nếu depth[y*W+x] == 0xFFFF          // không phải vật thể
  nx = (dx*inv)>>2  (inv = 65536/rs),  ny = (−dy*inv)>>2,  nz = −(tab[d2]<<6)     // Q14
  ndl = max(0,(nx*Lx+ny*Ly+nz*Lz)>>14);  sh = AMBIENT + (DIFFUSE*ndl>>14)         // AMBIENT+DIFFUSE=255
  màu = màu·(sh+1)>>8
  ndh = (n·H)>>14;  nếu ndh > SPEC_T: t=(ndh−T)*256/(16384−T); t4=((t²>>8)²)>>8
      w = clamp((b8−max(r8,g8))*6, 0,255);  cộng (t4*w*{70,120,170})>>16 vào R,G,B, kẹp 255
```
`L` = hướng **tới** đèn (Q14, đơn vị hoá), `H = normalize(L + (0,0,−1))`. Chuẩn hoá H bằng `isqrt` một lần/khung.
Giá trị đã dùng: `AMBIENT 26, DIFFUSE 229, SPEC_T 15450` (≈0,94).

## Ghi chú chất lượng
- Xấp xỉ **trực giao** (V cố định): sai lệch nhỏ, viền khớp chính xác.
- Đèn: hướng từ azimuth/elevation góc 16 bit; mặc định az −45°, el ~16° tạo đường phân chia sáng-tối rõ.
- Texture phải **đủ sáng** vì `sh ≤ 255` chỉ làm tối → nướng độ phơi sáng lúc bake (`vxp-asset-bake`).
- Mặt nạ glint lấy từ chính pixel: đổi điều kiện cho vật liệu khác (kim loại, kính).
- Rim/khí quyển (tuỳ chọn): cộng xanh theo `(256−|nz|)²` ở phía sáng — chưa làm, thêm vào cùng vòng lặp.

## Chi phí
~35–40 nghìn pixel × vài chục phép nguyên mỗi khung; **[CHƯA ĐO trên ARM]**. Giảm: thu nhỏ đĩa (zoom ra), render 120×160, bỏ nhánh specular khi `use_spec=0`.

## Bẫy
Chia từng pixel làm chậm (ở `-Os` GCC gọi `__aeabi_idiv` cả với hằng số) — dùng `inv = 65536/rs` rồi nhân/dịch. `int64` trong vòng pixel gọi libgcc. Không dùng `float`. Nhánh specular trong mã tham chiếu còn một phép chia, nhưng chỉ chạy ở vùng glint nhỏ.
