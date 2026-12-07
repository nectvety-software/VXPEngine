# Soft3D Showcase — 240×320 cho MRE S30+

Dự án mẫu dùng **VxpSoft3D** — bộ rasterizer 3D thuần phần mềm của coremre — chạy trên
máy MRE S30+ màn hình dọc 240×320, không FPU, không cấp phát bộ nhớ trong vòng lặp vẽ.

Ý tưởng và trình tự kỹ thuật tham chiếu từ dự án **YMGRE**
(<https://github.com/Yao-Mi/YMGRE>) — một engine 3D CPU viết bằng C99, đi từ biến đổi
đỉnh, cắt, tô tam giác, depth buffer, lấy mẫu texture, đến chiếu sáng và dựng bóng
bằng tia. **Không một dòng mã nào của YMGRE được chép, trích dẫn hay dịch lại.** Toàn
bộ phần dựng hình ở đây là mã gốc của VXPEngine, viết cho RGB565 và ARMv5TE. YMGRE
phát hành theo giấy phép phi thương mại, cần xin phép riêng nếu dùng cho mục đích
thương mại; dự án này không thay đổi điều đó.

## Bốn chặng

Chuyển bằng `4`/`6` hoặc phím trái/phải.

| Chặng | Nội dung | Kỹ thuật được chứng minh |
|---|---|---|
| **PRIMITIVES** | Cầu, xuyến, trụ, lập phương sinh bằng toán số nguyên | Mesh có chỉ số, UV hiệu chỉnh phối cảnh, depth buffer 16-bit, back-face culling |
| **LIGHTING** | Cùng một khối cầu, ba chế độ chiếu sáng cạnh nhau | Flat → per-face (N·L mỗi tam giác) → per-vertex (Gouraud nội suy) |
| **SHADOW** | Cầu lơ lửng trên sàn, bóng đổ nằm lệch theo hướng nắng | Nướng bóng một lần lúc khởi động, vẽ lại mỗi khung hình với chi phí bằng 0 |
| **2.5D** | Sàn lát gạch + cầu đặc + năm quả cầu phát sáng | Billboard luôn hướng về camera nhưng **dùng chung depth buffer** với khối đặc; texture lặp (wrap) |

Chặng LIGHTING là phần dễ thấy nhất: khối bên trái phẳng lì, khối giữa lộ rõ từng mặt
tam giác, khối bên phải chuyển sắc mượt. Cùng một lưới, chỉ khác cách tính sáng.

Chặng 2.5D đáng để ý ở chỗ thứ tự vẽ **cố tình sai**: khối cầu đặc được vẽ trước, rồi
mới tới hai quả cầu ở xa (z = 400 và 430, sau lưng khối cầu ở z = 300). Nếu chỉ dựa vào
thứ tự vẽ thì chúng sẽ đè lên khối cầu; chúng bị che khuất **chỉ vì depth buffer**.
Quả ở `(-32, 40, 430)` nằm vắt qua mép trái khối cầu nên nửa trái hiện ra, nửa phải bị
nuốt mất — đó là toàn bộ câu chuyện depth test gói trong một vật thể.

## Điều khiển

| Phím | Tác dụng |
|---|---|
| `4` / `6` hoặc ←/→ | Đổi chặng |
| `2` / `8` hoặc ↑/↓ | Xoay tay |
| `5` / OK | Bật/tắt tự xoay |
| `*` | Chồng lưới wireframe |
| `#` | Xem depth buffer dạng thang xám |
| Phím mềm phải | Thoát |

## Cách dựng hình

- **120×160 rồi phóng 2×.** Rasterizer tính tiền theo từng pixel; máy S30+ không có
  FPU nên phép chia 64-bit là hàm phần mềm. Vẽ ở nửa kích thước rồi
  `vxpe2d_upscale2x565` lên 240×320 giảm 4 lần khối lượng tô. HUD vẽ ở 240×320
  nguyên bản để chữ không bị nhân đôi.
- **Bộ đệm:** 120×160 RGB565 (38.400 B) + depth 16-bit (38.400 B) = 76.800 B.
- **Toán số nguyên toàn bộ.** `sin`/`cos` lấy từ bảng Q14 dựng một lần bằng chuỗi
  Taylor số nguyên (5 số hạng — ba số hạng để lại `cos(0)=16382`, đủ để nghiêng mọi
  phép quay).
- **Bóng nướng sẵn.** Cầu và sàn đều đứng yên; cầu quay quanh trục Y nhưng hình
  chiếu của khối cầu không đổi theo góc quay, nên một trường chiếu sáng theo đỉnh là
  đúng cho mọi khung hình. Không có phép dựng tia nào chạy trên máy.
- **Culling trên khối kín.** `cull_backface = 1` cho cầu, xuyến, trụ, lập phương: bỏ
  hẳn nửa số mặt quay lưng lại camera. Trên khối kín việc này *không đổi một pixel nào*
  của ảnh (đo được: chặng SHADOW và 2.5D giống nhau tuyệt đối, PRIMITIVES lệch 18 pixel
  ở mép silhouette) nhưng giảm khoảng một nửa lượng tô. Sàn để `0` vì nó một mặt.
- **Sàn lặp texture.** `wrap_uv = 1` cùng `uv_tiles = 8`: một texture 16×16 phủ kín sàn
  340 đơn vị thành 8 vòng lặp sạch. Với texture có cạnh là luỹ thừa của 2, phép lặp là
  một phép `&` chứ không phải `%` — ARMv5TE không có lệnh chia số nguyên.
- **Billboard.** `vxpe_soft3d_billboard` dựng một quad luôn hướng về camera (camera chỉ
  yaw, nên vector phải của nó là `(cos_yaw, 0, sin_yaw)`); quad này chiếu thành một hình
  chữ nhật **thẳng trục màn hình** nhưng vẫn co giãn theo phối cảnh và vẫn thua depth
  test trước vật gần hơn. Đó chính là sprite 2.5D.

## Dựng và kiểm thử

```powershell
# Bản .vxp có ký (App ID 6053401)
scripts\build_arm.bat
# -> build-arm\main\soft3d_showcase_signed.vxp

# Chạy trong giả lập
scripts\run_vxpemu.bat

# Kiểm thử trên máy host
cmake -S tests -B build-host -G Ninja
cmake --build build-host
ctest --test-dir build-host --output-on-failure
```

Bài kiểm thử host dựng đúng cảnh ở 120×160 và khẳng định: bảng lượng giác đúng ở các
góc mốc, mọi mesh kín và pháp tuyến đơn vị, **chiều quay của mọi tam giác khớp với pháp
tuyến đã lưu**, sàn không thủng pixel nào, ba chế độ sáng cho ra ba ảnh khác nhau, tâm
bóng đổ rơi đúng chỗ mà hướng nắng chỉ ra (sáng hơn 25 đơn vị độ chói so với sàn trống),
và chặng 2.5D có đủ billboard lẫn khối cầu trong cùng một vùng ảnh.

Ảnh xem trước ở `docs/preview/` — dựng bằng `tools/render_preview.cpp`.

## Hai lỗi chiều quay mà culling phát hiện ra

Thêm back-face culling làm lộ ra hai lỗi đã nằm sẵn trong `mesh.cpp` mà không ai thấy,
vì **chiếu sáng đọc pháp tuyến đã lưu chứ không đọc chiều quay** — mesh quay ngược vẫn
sáng đúng, chỉ đến khi có culling mới lộ.

1. **`mesh_cylinder` quay ngược toàn bộ.** Tích có hướng của hai cạnh ra pháp tuyến
   *hướng vào trong* trong khi pháp tuyến khai báo hướng ra. Culling xoá sạch thân trụ
   (đo được: 462 pixel đổi). Sửa bằng cách đảo chiều cả bốn lệnh `push_t`.
2. **`mesh_sphere` quét cả vòng 360°.** Nửa sau của vòng quét vẽ lại đúng bề mặt đó lần
   hai với chiều quay ngược — gấp đôi số tam giác cho một bề mặt, và một nửa trong số đó
   bị culling xoá. Sửa: quét nửa vòng (0…180°) từ cực này sang cực kia.

Cùng lúc đó `mesh_plane` cũng lộ ra: hai tam giác của mỗi ô được quay ngược nhau
(`(a,c,b)` hướng lên, `(b,d,c)` hướng xuống). Sửa thành `(b,c,d)` — vẫn chia trên cùng
đường chéo `b–c` nên độ kín của sàn không đổi.

Bài kiểm thử giờ khẳng định trực tiếp bất biến này: với mọi mặt, tích có hướng của hai
cạnh phải cùng hướng với tổng pháp tuyến ba đỉnh (bỏ qua các mặt suy biến ở cực, nơi
tích có hướng sụp về 0 và hướng của nó chỉ còn là nhiễu làm tròn).

## Ghi chú về một lỗi đã sửa

Bản đầu tiên chia mỗi ô sàn thành hai tam giác `(a,c,b)` và `(a,d,c)`. Hai tam giác
này chỉ chung đỉnh `a`, chồng lên nhau một nửa và **để hở 21% diện tích sàn** — nhìn
như hoa văn chứ không như lỗi. Cách chia đúng là `(a,c,b)` và `(b,d,c)`, dùng chung
đường chéo `b–c`. Bài kiểm thử giờ đếm pixel chưa tô trong dải sàn và đòi dưới 2%.
