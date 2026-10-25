# VXPEngine v4.15 — đóng gói và ký `pocket_gear.vxp`

Yêu cầu: "đóng gói và ký ứng dụng". Đối tượng là `examples/PocketGearDemo` — gói
`.vxp` đã được gate bằng frame-hash từ v4.13 và được build bằng gói lõi đã ký từ
v4.14. Toàn bộ nội dung: `docs/VXP_PACKAGING_SIGNING.md`; mọi số liệu trong trang
này traces về `reports/pocketgear/signing.json`.

> **Ảnh chụp trạng thái.** Các kích thước và offset dưới đây đo trên gói panel
> 128×128. Từ v4.16 (`docs/changelog/CHANGELOG_v4.16.md`) panel rộng 160×128 nên
> gói đổi thành **395.343 B** / sha-256 `65cfbbef…6c1d` / tagpos 394.924, byte tag
> cert-id lệch ở **394.961**, chữ ký đổi **64/64** byte, và bản dev còn
> **395.333 B**. Cơ chế hai đường ký, hai phán quyết thì không đổi — chỉ số đo thì
> hãy lấy trong `docs/VXP_PACKAGING_SIGNING.md`, vốn đã đo lại.

## Gói

`scripts/build_arm.bat` → `build-arm/main/pocket_gear.vxp`, **395,287 byte**,
sha-256 `ca648cd5e1ca68644ae8693faf8b3e5ef2d29bc4f79efcd7213819a9bc46a2ff`,
tagpos 394,868, App ID 7490181 / Vendor VXPstore, RAM tag 800 KB,
chữ ký 0/64 byte khác 0.

## Hai đường ký, hai cam kết khác nhau

|  | khóa riêng theo App ID | khóa retail cert100 |
| --- | --- | --- |
| tool | `engine/coremre/tools/vxp_signer.py` | `vxpsign.exe go` |
| hash | SHA-1 | MD5(MD5(part1) + MD5(tags)) |
| kích thước sau khi ký | **395,277** (−10 byte) | **395,287** (không đổi) |
| byte bị viết lại | 133 byte tag + chữ ký | **1 byte tag + chữ ký** |
| `vxpsign info` | `S30+: PASS` | `S30+: PASS` |
| `vxpsign will-run` | **retail REFUSES** | **RETAIL WILL OPEN** |
| chạy được trên | VXPEmu, máy dev | mọi máy S30+ bán lẻ |

Đường thứ nhất là đường của IDE (menu *Build ARM Signed*). Nó tạo khóa RSA-512
riêng cho cặp App ID/Vendor ngay lần chạy đầu, nằm trong
`%LOCALAPPDATA%\VXPEngine\signing\apps\7490181-VXPstore\` — **không có khóa nào
rơi vào thư mục project**, và `leaked_signing_artifacts()` của project trả về
rỗng. File nó sinh ra có certid 100 và chữ ký 61/64 byte khác 0, nên `info` báo
PASS — nhưng ROM giải mã bằng khóa cert100 công khai, nên máy bán lẻ từ chối.

Đường thứ hai mới là file đưa lên máy thật. Dấu vết của nó trên cả gói đúng bằng:

* một byte tag tại offset **394,905**: `0x01` → `0x64` (cert id 1 → 100);
* **63/64** byte chữ ký (một byte trùng giá trị cũ nên không đổi).

Không có gì khác dịch, và **kích thước không đổi**. Đường retail giữ nguyên IMSI
`91234567890` trong descriptor; đường engine viết lại tag IMSI thành `*` (byte
độ dài 12 → 2 tại 394,981) — đó chính là 10 byte bị mất, một thay đổi đối tượng
sử dụng có chủ ý chứ không phải hỏng, nhưng nó khiến đường engine **không**
byte-neutral.

## Cert id nằm ở bảng tag, không phải ở trailer

```text
engine-signed  const = B45644453130 64000000   cert id trong trailer = 100
retail-signed  const = B45644453130 01000000   cert id trong trailer = 1
```

File retail — file mà firmware thật sự mở — vẫn mang `1` ở word trailer. Giá trị
ROM đọc là byte trong bảng tag. Nên một tool chỉ soi trailer sẽ đoán sai cả bản
ký thật lẫn bản ký giả.

## Gate

`reports/harness_pocket_gear_signed.py`, đã đăng ký vào `run_windows.bat test`.
Nó đòi ba thứ tách rời, và **chấp nhận SKIP (exit 0) khi máy không có keystore**:

1. container — bản retail phải cùng kích thước gói gốc, chỉ được đụng byte cert-id
   và vùng chữ ký 64 byte;
2. phán quyết — `will-run` của gói chưa ký phải là UNSIGNED, của bản khóa riêng
   phải là REFUSES, của bản retail phải là RETAIL WILL OPEN. Gate **đòi** `info`
   và `will-run` bất đồng ở bản dev, để nếu `info` học được cách kiểm khóa thì gate
   báo lỗi chứ không im lặng chuyển sang xanh;
3. hành vi — chạy đúng tour VXPTest mà `harness_pocket_gear.py` dùng, nhưng trên
   file đã ký retail: `state=Stopped frames=51 fps=4`, bốn cách trình bày vẫn khác
   nhau, card vẫn deterministic, và **cả 5 frame golden khớp từng bit**.

`--shots` giữ các frame của bản đã ký trong `reports/pocketgear/signed/` để xem
bằng mắt; ảnh contact sheet bốn chế độ hiển thị xác nhận chữ ký không làm mất gì.

## Script của project

* `scripts/build_arm_signed.bat` — gói rồi ký cả hai bản, in `will-run` của từng bản.
* `tools/sign_build.py` — toàn bộ logic nằm ở đây. Batch file chỉ gọi Python vì
  `for /f` không parse được một đường dẫn có dấu ngoặc kép.

## Bẫy đã gặp

* **Lệch kích thước nghĩa là có gì đó đã đóng gói lại**, không phải đã ký.
* **`vxpsign info` nói dối được.** Chỉ `will-run` là phán quyết.
* **`vxp_signer.py` để lại một bản backup theo timestamp mỗi lần ký.** Một gate ký
  lại ở mọi lần test sẽ tích tụ ~395 KB/lần; cả script lẫn gate giờ giữ đúng một bản.
* **`.bat` cần CRLF**, trong khi `* text=auto` lưu nó bằng LF — file batch toàn LF
  parse sai ngay trong khối có dấu ngoặc đơn.
* **Console là cp1252**: chuỗi của `signing_service.describe()` đầy dấu tiếng Việt
  và thành mojibake khi đi qua `cmd`; script in ra batch phải giữ ASCII.

## Còn mở

* `has_retail_key()` trong `app/signing_service.py` vẫn là code chết: engine chưa
  có đường tự ký retail, nên menu *Build ARM Signed* chỉ ra bản dev. Đường retail
  hiện đi qua `vxpsign` + keystore ngoài repo.
* VXPQeaf **không kiểm tra chữ ký app** (`core/ArmApp.cpp:43-53`), nên chưa chứng
  minh được bản đã ký trên host ARM thứ hai — chỉ trên VXPEmu.
* Chưa có máy thật; "RETAIL WILL OPEN" là kết quả mô phỏng firmware của `will-run`
  (RSA decrypt bằng khóa cert100 trong ROM), không phải ảnh chụp từ Nokia 225/220/230.
