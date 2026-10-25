# VxpSurface2D — lõi vẽ vector có clip cho RGB565

`VxpSurface2D` bổ sung lớp surface + clip + primitive vector còn thiếu cho
`coremre`. API lấy cảm hứng từ [HAGL](https://github.com/tuupola/hagl): surface
giữ cửa sổ clip, mọi hình được raster bằng span ngang, toán bộ dùng số nguyên và
không cấp phát heap. Khác HAGL, surface ở đây gắn trực tiếp với framebuffer
RGB565 của VXPEngine và mang theo `alpha` + `VxpeBlendMode` để dùng chung quy ước
với `VxpeBlit565`.

Header: `engine/coremre/include/graphics/VxpSurface2D.h`

## Vì sao thêm surface thay vì sửa `VxpRender2D`

`VxpRender2D` hiện có blit, fill rect, gradient, parallax, light và perspective
floor. Các hàm này nhận framebuffer rời và không có trạng thái clip/alpha dùng
chung. `VxpSurface2D` giữ trạng thái đó trong một struct nhỏ, nhờ vậy:

- UI, HUD, radar, khung hội thoại và debug overlay dùng cùng một clip.
- Có thể copy surface rồi `intersect_clip` để lồng clip mà không cần clip stack.
- Alpha/ADD/MULTIPLY áp dụng thống nhất cho mọi primitive.
- Code C sinh từ template vẫn gọi được vì toàn bộ API là `extern "C"`.

## API

```c
#include "graphics/VxpSurface2D.h"

VxpeSurface565 surface;
vxpe2d_surface_init(&surface, framebuffer, 240, 320, 240);
vxpe2d_surface_set_clip(&surface, 16, 40, 208, 240);

vxpe2d_surface_fill_round_rect(&surface, 20, 48, 200, 56, 8, 0x2945);
vxpe2d_surface_round_rect(&surface, 20, 48, 200, 56, 8, 0xFFFF);
vxpe2d_surface_fill_circle(&surface, 120, 170, 28, 0xF800);
vxpe2d_surface_line(&surface, 24, 220, 216, 220, 0x07E0);
```

| Nhóm | Hàm |
|------|-----|
| Surface | `vxpe2d_surface_init`, `set_clip`, `intersect_clip`, `reset_clip`, `set_alpha`, `set_blend` |
| Pixel/span | `surface_pixel`, `surface_hline`, `surface_vline` |
| Đường | `surface_line` (Bresenham + Cohen–Sutherland clip) |
| Chữ nhật | `surface_rect`, `surface_fill_rect`, `surface_round_rect`, `surface_fill_round_rect` |
| Tròn | `surface_circle`, `surface_fill_circle` |
| Ellipse | `surface_ellipse`, `surface_fill_ellipse` (`rx` ngang, `ry` dọc) |
| Đa giác | `surface_triangle`, `surface_fill_triangle`, `surface_polygon`, `surface_fill_polygon` |

### Quy ước hình học

- Clip là nửa mở: `[x, x + w) × [y, y + h)`.
- Endpoint của line, cạnh rect và cạnh polygon là inclusive.
- `w <= 0`, `h <= 0`, radius âm: không vẽ.
- Circle/ellipse `r == 0`: vẽ một pixel tại tâm.
- `rx == 0` hoặc `ry == 0`: ellipse suy biến thành đường thẳng đứng/ngang.
- Polygon tối đa `VXPE2D_POLYGON_MAX_VERTICES` (mặc định 64), dùng even-odd,
  hỗ trợ đa giác lõm. Polygon phẳng (mọi `y` bằng nhau) được vẽ thành một span.
- `stride` tính bằng pixel; `stride == 0` nghĩa là `width`. Surface có thể là
  một cửa sổ con của framebuffer lớn hơn.

### Alpha và blend

`surface.alpha` là coverage 0..255. `COPY` với alpha 255 dùng ghi span trực tiếp;
alpha nhỏ hơn được trộn như `VxpeBlit565`. `surface.blend` nhận
`VXPE_BLEND_COPY`, `VXPE_BLEND_ALPHA`, `VXPE_BLEND_ADD`, `VXPE_BLEND_MULTIPLY`.

Các primitive **fill** phát một span cho mỗi hàng hoặc cặp node, nên mỗi pixel chỉ
được ghi một lần. Vì vậy fill với alpha không bị trộn đúp ở cạnh chung. Các
primitive **outline** có thể gặp một vài pixel chung ở góc bo tròn; nếu cần alpha
tuyệt đối chính xác cho outline, hãy vẽ outline vào surface tạm rồi blit.

## Thuật toán

| Primitive | Cách raster |
|-----------|-------------|
| Line | Clip Cohen–Sutherland bằng `int64`, Bresenham số nguyên |
| Rect fill | Mỗi hàng một `hline` |
| Circle fill | `isqrt(r² - dy²)` cho từng hàng, span `2*dx + 1` |
| Circle outline | Midpoint circle, 8 điểm đối xứng, bỏ điểm trùng |
| Ellipse fill | `isqrt` theo từng hàng, span đối xứng |
| Ellipse outline | Extent từng hàng + connector về phía cực gần nhất, giữ đối xứng trên/dưới |
| Rounded rect fill | Inset từng hàng theo cung tròn, span trung tâm |
| Polygon fill | Scanline even-odd, mảng node cố định 64, insertion sort |

Không có `float`, `double`, `malloc`, `new` hay STL trong hot path.

## Tích hợp

- `VxpGdx.h` đã include `VxpSurface2D.h`, nên project dùng facade VXPGDX có thể
  tạo surface trực tiếp.
- Blit sprite vẫn dùng `vxpe2d_blit` / `VxpeSprite565`; surface này không thay thế
  blitter hay pixel font.
- Với UI cần clip lồng nhau:

```c
VxpeSurface565 panel = screen;
vxpe2d_surface_intersect_clip(&panel, panel_x, panel_y, panel_w, panel_h);
vxpe2d_surface_fill_round_rect(&panel, 0, 0, panel_w, panel_h, 6, 0x18E3);
```

## Kiểm thử

```bat
cmake -S engine\coremre\tests -B engine\coremre\build-vxpgdx-tests -G "MinGW Makefiles"
cmake --build engine\coremre\build-vxpgdx-tests
ctest --test-dir engine\coremre\build-vxpgdx-tests --output-on-failure
```

Regression `vxpe_surface2d_regression` kiểm tra clip thay thế/lồng, line clip
với tọa độ ngoài màn hình, hình học rect/circle/ellipse/rounded rect, đa giác
lõm, alpha/ADD/MULTIPLY, stride có padding và C API (`vxpe_surface2d_c_api`).

### Frame hash trên VXPEmu

`examples/Surface2DLab` giữ một card fixture tĩnh (phím `7`) và
`reports/harness_surface2d_lab.py` build ARM, boot `.vxp` bằng `VXPTest` (core
headless của VXPEmu), băm framebuffer RGB32 rồi so với
`examples/Surface2DLab/tests/frame_hashes.json`. Harness nằm trong
`run_windows.bat test`:

```bat
.venv\Scripts\python.exe reports\harness_surface2d_lab.py
.venv\Scripts\python.exe reports\harness_surface2d_lab.py --update
```

Đổi cách raster/clip/blend mà không cập nhật goldens sẽ fail gate. Quy trình,
hợp đồng pen của VXPEmu và cách chứng minh hash không rỗng: xem
[RUNTIME_VERIFICATION.md](RUNTIME_VERIFICATION.md).

## Giới hạn

- Chưa có arc, dashed line, gradient fill hay text trong module này; dùng
  `VxpPixelFont`, `VxpRender2D` hoặc `VxpVfx2D` cho các nhu cầu đó.
- Bán kính tối đa 32767; toạ độ polygon là `int16_t`.
- Outline bo tròn có thể trùng pixel ở trục giữa khi alpha < 255 (xem mục alpha).
- Chưa đo benchmark ARM cho từng primitive; các hot path đã tránh chia trong vòng
  lặp span và không cấp phát.
