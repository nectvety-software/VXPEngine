# VXPEngine v4.12 — Bộ cài Windows: một MSI duy nhất, tự mang trình cài đặt

Yêu cầu đặt ra: "đóng gói thành msi duy nhất có trình cài đặt". Hai việc phải làm
cùng lúc — bỏ artifact thứ hai, và làm cho bản thân file MSI trả lời double-click
bằng đúng bộ trang mà bộ cài cũ từng cho. Phần lõi đồ họa của bản này nằm ở mục
khác (đang làm tiếp); trang chỉ ghi việc đóng gói.

## 1. Trước và sau

Trước: pipeline nhả ra **hai** file — `VXPEngine-2.0.0-x64.msi` (không có UI, chỉ
chạy được với `msiexec`) và `VXPEngine-2.0.0-Setup.exe` (bootstrapper một file, tự
giải nén MSI ra temp rồi gọi Windows Installer). Trang trí và luồng chào mừng → chọn
thư mục → tiến trình → hoàn tất sống ở bootstrapper/NSIS, tức là ở file **không**
phải là gói cài thật.

Sau: chỉ còn `dist-installer/VXPEngine-2.0.0-x64.msi`, **616.427.613 byte**, build
2026-10-23T06:19, SHA-256
`F73DF490883AE3F01E3D1DF267A6C3D1587B7A1AA512D713D667F1FCC70D3505`
(`dist-installer/VXPEngine-2.0.0-x64.msi.sha256`). Bootstrapper và script NSIS nghỉ
chơi; script cũ nằm ở `_archive/nsis-installer-20261023/VXPEngine.nsi`.

Bộ cài trong máy người dùng **không** bị đụng tới: nhánh test cần quyền quản trị kết
thúc bằng `msiexec /x`, tức là gỡ luôn bản VXPEngine 2.0.0 đang cài
(`{E1D14929-9C22-4E39-A7C7-10A421ACE1D0}`). Xem mục 5.

## 2. Trình cài đặt nằm trong MSI

`packaging/windows/VXPEngineUi.wxs` là fragment wizard dùng chung: `WixUI_InstallDir`
+ `WIXUI_INSTALLDIR=INSTALLFOLDER` + hai dòng `Publish` để trang licence bước ra khỏi
đường đi (WiX v3 chèn trang đó giữa chào mừng và thư mục, và không có văn bản licence
nào của VXPEngine để hiển thị — nếu không bypass thì người dùng đọc MIT của toolset
gán nhầm cho sản phẩm). `VXPEngine.wxs` chỉ còn `<UIRef Id="VXPEngineWizard" />`.

Vì là fragment dùng chung nên package probe (`tmp`/temp, một file payload, per-user)
compile **đúng source** mà gói 616 MB link; bằng chứng nhìn bằng mắt không thể lệch
khỏi thứ phát hành.

## 3. Gate

- `packaging/windows/installer_ui.ps1` → `Assert-WizardUi` đọc **database của MSI đã
  link**, không đọc XML: bảng `Dialog`/`Control`/`ControlEvent`, trang nào *thắng* mỗi
  hop theo `Ordering` (chỉ tính dòng mà điều kiện không sai trên máy chưa cài gì),
  `WIXUI_INSTALLDIR`, `Directory.DefaultDir`, `InstallUISequence`,
  `InstallExecuteSequence`. Chạy trong `build_release.ps1` ngay sau `light` và trong
  `test_installer.ps1` ở **cả hai** nhánh.
  Bản phát hành: `VXPEngine-2.0.0-x64.msi: 22 wizard pages, 215 controls, 130 publish
  rows` — dòng gate nằm trong `reports/wizard-pages/build_release.log` (log của chính
  lần link ra file đang phát hành). MSI cũ 2026-10-17 bị gate từ chối đúng vì thiếu ba
  bảng UI — đó là red case đầu tiên, đo trên chính artifact đã phát hành.
- `packaging/windows/test_wizard_ui.ps1` dựng probe từ fragment thật, đòi gate **xanh**
  với bản gốc và **đỏ** với ba mutant: mất hẳn wizard (`carries no Dialog`), mất bypass
  licence (`Welcome/Next resolves to 'LicenseAgreementDlg'`), và trang thư mục trỏ sai
  directory (`WIXUI_INSTALLDIR is 'TARGETDIR'`). Cả ba đều đỏ đúng triệu chứng; không
  có control xanh thì gate "luôn ném lỗi" cũng báo PASS.
- `-Walk` gọi `walk_wizard_pages.ps1` chụp ảnh từng trang thật trên desktop:
  `welcome -> folder -> ready -> finish`, 4 ảnh, 21 s. Ảnh + log commit ở
  `reports/wizard-pages/`.

## 4. Bẫy đã trả giá

- Đặt `<Property>` trong fragment mà không UI nào tham chiếu → `light` bỏ im; bảng
  Property không có `WIXUI_INSTALLDIR`, trang thư mục mở ra trống.
- WiX v3 gọi trang hoàn tất là `ExitDialog` (`FinishDlg` là v4); `InstallFinalize`
  thuộc `InstallExecuteSequence` chứ không phải `InstallUISequence`.
- Cột sequence tên là `Action` (không `_` cuối), `ControlEvent` dùng `Dialog_`/`Control_`,
  `Directory` có `DefaultDir` chứ không có `Target`.
- `WixUI_InstallDir` **đã khai báo sẵn** `ARPNOMODIFY=1`; khai lại trong
  `VXPEngine.wxs` thành duplicate symbol và `light` chết với LGHT0091 ngay lần link đầu
  tiên có `-ext WixUIExtension`. Probe không bắt được vì nó không định nghĩa property
  đó — lỗi cấp product chỉ lộ khi link gói thật.
- Dialog MSI đóng trên class `MsiDialogCloseClass` và ở **tiến trình msiexec thứ hai**;
  `PrintWindow` không vẽ hàng nút Back/Next → phải `CopyFromScreen` +
  `SetProcessDPIAware()` (125% scaling cắt mất đúng dải nút).
- Nhận diện trang theo **chữ trên trang**, không theo HWND: handle được cấp lại ngay khi
  dialog đóng nên walk theo handle đọc nhầm sang trang kế tiếp, báo giả rằng trang thư
  mục bị bỏ qua. `VerifyReadyDlg` cũng chứa `&Change` của bộ nút maintenance — thứ tự
  match là bắt buộc.
- Probe dựng lại có ProductCode mới sau mỗi lần `candle`, nên `msiexec /x <đường dẫn>`
  không gỡ được bản cũ (1605); dọn theo tên trong Add/Remove Programs.

## 5. Việc còn mở

- Nhánh test cần quyền quản trị (`/i` thật → kiểm file đã cài → `/x`) **chưa chạy** với
  MSI này, vì nó sẽ gỡ bản VXPEngine 2.0.0 đang cài trên máy
  (`{E1D14929-9C22-4E39-A7C7-10A421ACE1D0}`). Đã chạy ở mức không quản trị, nguyên văn
  trong `reports/wizard-pages/test_installer.log`: `Assert-WizardUi` trên package phát
  hành + administrative extraction + `verify_release.py`
  (`gui_subsystem=WINDOWS_GUI`, `private_keys_in_release=0`, `arm_toolchain_probe=OK`,
  `qt_msvc_runtime=MATCHED`) →
  `PASS: non-elevated MSI extraction -> GUI/SDK/Qt collision smoke`.
- Wizard vẫn dùng ảnh nền mặc định của WiX (đỏ). NSIS cũ cũng không có banner riêng
  nhưng có `app-icon.ico` cho cửa sổ setup; MSI không đổi được icon cửa sổ của
  msiexec, muốn khác thương hiệu thì phải supply `WixUI_Bmp_Banner`/`WixUI_Bmp_Dialog`.
- Trang trí/icon Add/Remove Programs vẫn lấy `app-icon.ico` qua `ARPPRODUCTICON`.
