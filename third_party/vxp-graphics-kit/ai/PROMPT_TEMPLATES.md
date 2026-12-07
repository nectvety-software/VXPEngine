# Mẫu giao việc đồ họa cho AI (điền `<…>` rồi dán sau `ai/PROMPT.md`)

Mỗi mẫu có **tiêu chí nghiệm thu**; AI phải báo cáo theo mẫu mục 6 của PROMPT.md.

---
## A. Game 2D mới (tile + sprite + UI)
```
Tạo dự án VXPEngine layout v2 tên <Tên>, <240x320|320x240>, phong cách <profile VxpArtStyle>.
Game: <mô tả 2–3 câu>. Cảnh đầu: <mô tả>. Điều khiển: <phím/cảm ứng>.
Dùng VXPGDX (AssetManager→TextureAtlas→TiledMap→SpriteBatch→Scene2D). Asset gốc ở <đường dẫn>; bake bằng script.
Nghiệm thu: build ARM sạch; ảnh host preview của 3 trạng thái; không alloc trong khung; ngân sách RAM/ROM nêu rõ.
```

## B. Vật thể 3D có texture + ánh sáng (kiểu địa cầu EarthYMGRE)
```
Dựng <vật thể: cầu/trụ/hộp/...> với texture <ảnh> trên VxpSoft3D, 240x320.
Ánh sáng từng pixel bằng hậu kỳ số nguyên nếu vật thể có pháp tuyến giải tích; nếu không, bake ánh sáng và nói rõ giản lược.
Điều khiển: xoay, zoom, đèn. Bake texture ở PC (có tham số gain/relief). Mã tham chiếu: EarthYMGRE/src/main.c.
Nghiệm thu: ảnh PC ở zoom nhỏ nhất/lớn nhất và đèn cực trị; ASan/UBSan sạch; không float trong ARM nm -u.
```

## C. Port một demo YMGRE sang VXPEngine
```
Port YMGRE demo <tên file Demo/*.c> sang VXPEngine (VxpSoft3D/Toon3D), 240x320.
Liệt kê tính năng YMGRE được dùng → bảng quy đổi (giữ/xấp xỉ/bỏ) TRƯỚC khi viết mã.
Texture/asset YMGRE: ghi nguồn + nhắc giấy phép phi thương mại. Không mang loader/SceneManager sang.
Nghiệm thu: ảnh so sánh <bản gốc YMGRE trên PC> với bản VXPEngine; nêu khác biệt thẳng thắn.
```

## D. Tối ưu một khung hình đồ họa
```
Khung này chậm/giật: <mô tả>. Mã: <đường dẫn>. Mục tiêu: <FPS/ms> trên <VXPEmu|máy>.
Làm: (1) đo trước (tick count/đếm tam giác/pixel xử lý); (2) tìm 3 điểm nóng; (3) áp dụng cull, giảm lưới,
render 120x160 + phóng 2x, bỏ chia/float; (4) đo lại; (5) so ảnh trước/sau giống nhau (hash PPM).
Nghiệm thu: bảng trước/sau; không đổi hình ngoài ý muốn; ghi rõ số đo trên PC chỉ tương đối.
```

## E. Pipeline asset (ảnh nguồn → header RGB565 / atlas)
```
Biến <thư mục ảnh> thành <header const RGB565 | VXA8 atlas | VXTM map>. Kích thước đích <WxH>, kiểu <tone-map/dither/palette>.
Script Python tất định (cùng tham số → cùng hash), tham số dòng lệnh, đặt trong scripts/. Có cột lặp nếu bọc vật thể.
Nghiệm thu: chạy lại cho cùng hash; ảnh trước/sau; dung lượng nêu rõ.
```

## F. Debug "màn hình đen/không thấy gì"
```
Dự án <đường dẫn>; triệu chứng <…>. Đi theo thứ tự: .vxp có tạo? → resource có dữ liệu? → layer tạo được? →
kích thước màn đúng? → timer chạy? → depth đã xoá 65535? → chạy host preview. Đưa bằng chứng từng bước, đừng đoán.
```

## G. Review mã đồ họa
```
Review <tệp>. Kiểm: float/double lọt vào đường nóng; alloc trong khung; mảng lớn trên stack; chia/int64 trong vòng pixel;
tràn bảng ở cực trị; cull thiếu; thứ tự vẽ; depth chưa xoá; UV kẹp/wrap; giấy phép asset.
Trả danh sách lỗi theo mức nghiêm trọng, kèm dòng mã và cách sửa; không sửa nếu chưa được yêu cầu.
```
