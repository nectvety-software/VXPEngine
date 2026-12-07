# VXPEngine v4.19 — VxpPower: giữ màn hình luôn sáng bằng một module lõi

Yêu cầu: mọi game phải dùng đúng `vm_switch_power_saving_mode` — chỉ có hiệu lực
khi app ở foreground, phải trả `turn_on_mode` khi mất foreground hoặc thoát, gửi
lại sau khi quay lại, không gọi mỗi frame. Trước bản này mỗi game phải tự nhớ bốn
luật đó. Bản này đóng gói chúng vào `platforms/VxpPower`, nối vào template, IDE,
VXPEmu và một mẫu trong `examples/`. Toàn bộ số liệu đo ngày 2026-12-06 trên chính
repo này và traces về `reports/power-verify/`, log `%APPDATA%\VXPstore\VXPEmu\logs\mkemu.log`,
`reports/qeaf/` (gói lõi) và `examples/MiniFarmDemo/build-arm/`.

## Module lõi

| tệp | dòng | vai trò |
| --- | --- | --- |
| `include/platforms/VxpPower.h` | 110 | API C99 `extern "C"`: init/set_hooks/set_pref_callback/set/get/toggle, on_sysevt, notify_input, tick, is_keeping_on, get_state |
| `src/platforms/VxpPower.cpp` | 173 | state tĩnh, `apply()` idempotent, mặc định MRE dưới `COREMRE_PLATFORM_MRE`, host no-op |
| `tests/vxpe_power_regression.cpp` | 274 | lifecycle, không gọi thừa, toggle + callback, idle nhả/bật lại, tràn clock |
| `tests/vxpe_power_c_api.c` | 87 | gate C99, ghim hằng `VXPE_POWER_MSG_*` |

Luật quyết định:

```text
want_keep = pref_keep_on AND foreground AND (idle_limit_ms == 0 OR idle_ms < idle_limit_ms)
```

Chỉ gọi API khi `want_keep != applied`; `applied` có ba giá trị `-1` chưa biết,
`0` turn_on, `1` turn_off. `CREATE`/`ACTIVE` đặt foreground và `applied = -1` để
lần kế tiếp luôn gửi lại; `INACTIVE`/`QUIT` trả foreground về 0 và gọi `apply`
**trước** khi game xóa timer/layer. `tick()` chỉ cần khi `idle_limit_ms > 0`; mọi
key-down/pen event gọi `notify_input()` để tính lại mốc idle. Thời gian so bằng
phép trừ unsigned nên đúng khi `vm_get_tick_count` tràn 32-bit.

`VxpPower.cpp` nằm trong `COREMRE_SOURCES`; `vxpe_power_runtime` và
`vxpe_power_c_api` nằm trong CTest; `docs/POWER_SCREEN.md` được
`tools/pack_core.py` đưa vào gói core (gói 2.0.0 sau lần đóng gói này có **373
tệp**, `verify_core.py` OK).

## Tích hợp

- **Template:** `template_blank` 2.1.0 đọc `src/vxp_power_config.h` (seed, hai
  macro `VXP_POWER_KEEP_ON_DEFAULT`, `VXP_POWER_IDLE_LIMIT_MS`), lưu lựa chọn
  người chơi qua `vxp_public_cache`, LSK bật/tắt, pip xanh/xám ở góc phải được vẽ
  trong cả `draw_design` lẫn `draw_default`.
- **IDE:** `ProjectInfo` có `keep_screen_on` (mặc định true) và
  `idle_dim_seconds` (mặc định 0); `project.vxp.json` lưu dưới
  `"power"`; menu Settings → "Cài đặt dự án..." mở hộp thoại hai lựa chọn và ghi
  lại cả descriptor lẫn header.
- **VXPEmu:** mọi lần gọi vào `mkemu.log` (module `Power`), mô phỏng timeout 15
  giây khi power saving bật, gửi `VM_MSG_QUIT` trước khi xóa app, cảnh báo nếu app
  thoát khi vẫn keep-on.
- **Mẫu thứ hai:** `examples/MiniFarmDemo` (C++) gọi cùng bảy bước, LSK toggle và
  vẽ pip sau Scene2D; ARM `.vxp` build được với core đóng gói.

## Số đo

| gate | kết quả |
| --- | --- |
| `ctest -R vxpe_power` | 2/2 pass (0,28 s) |
| ARM | template `.vxp` 371.299 byte; `examples/MiniFarmDemo` build xong với gói 2.0.0 (chỉ cảnh báo newlib có sẵn) |
| `tools/verify_core.py` | OK, 373 tệp |

Chuỗi log template (cùng cửa sổ `--screen-only`):

```text
21:08:06.557 turn_off_mode   (CREATE)
21:08:08.332 turn_on_mode    (LSK tắt keep-on)
21:08:09.480 turn_off_mode   (LSK bật lại)
21:08:10.662 turn_on_mode    (QUIT, close check không cảnh báo)
```

Idle 30 giây (dự án có `idle_dim_seconds = 30`): `21:12:00.207 turn_off_mode`,
`21:12:31.305 turn_on_mode` (nhả đúng hạn), `21:12:37.109 turn_off_mode` (phím UP
bật lại). Ảnh pip: `reports/power-verify/power-initial.png` (xanh),
`power-off.png` (xám), `power-on.png` (xanh, hash trùng ảnh đầu);
`idle2-released.png`/`idle2-rearmed-a.png`.

Mẫu MiniFarmDemo: `reports/power-verify/mini-farm/power-log.txt` ghi CREATE
`21:52:51.496 turn_off_mode`, LSK `21:52:54.397 turn_on_mode`, LSK
`21:52:55.531 turn_off_mode`, RSK/QUIT `21:52:56.820 turn_on_mode` + close check
không cảnh báo. Mẫu này chỉ trích log: cửa sổ screen-only của guest vẽ liên tục
trả mãi khung đầu cho `PrintWindow`/`CopyFromScreen` khi không phải foreground
tương tác, nên không tuyên bố ảnh cho nó.

## Bẫy đã trả giá

- **App không nhận `VM_MSG_QUIT` thì không bao giờ trả `turn_on_mode`.** Phải sửa
  emulator gửi QUIT trước khi xóa app, kèm cảnh báo khi app quên.
- **`INACTIVE`/`QUIT` phải vào module trước khi xóa timer/layer.** API cần app còn
  foreground; đảo thứ tự thì lần trả mode mất tác dụng.
- **`vmtimer.h`: `vm_create_timer` dừng khi đèn nền tắt.** Game giữ màn hình sáng
  bình thường không thấy, nhưng nếu người chơi tắt keep-on/idle nhả thì timer có
  thể đứng — mốc thời gian dài phải lấy từ `vm_get_time()`/`vm_get_tick_count()`.
- **Template design mode vẽ đè toàn màn.** Pip phải có trong cả hai đường vẽ, nếu
  không mọi ảnh chụp giống nhau và tưởng app đứng.
- **`FindWindow` với lớp `$null` trong PowerShell có thể marshal thành chuỗi
  rỗng.** Poll `Process.MainWindowHandle` sau `Refresh()`; truyền một chuỗi đã
  quote cho `Start-Process -ArgumentList`; cắt stdout/stderr của emulator để
  pipeline không treo.
- **Bật keep-on là đánh đổi pin.** IDE mặc định bật cho dễ chơi nhưng vẫn để
  người chơi tắt bằng LSK; game có HUD trạng thái hoặc idle limit thì tốt hơn.

## Còn mở

- Chưa có máy thật; toàn bộ hành vi backlight được mô phỏng trong VXPEmu.
- Mẫu MiniFarmDemo không có frame-hash gate riêng; nó dùng chung core và được
  kiểm bằng log. Nếu cần gate ảnh cho mẫu này, phải khóa fixture và chứng minh
  hash đỏ khi đổi pip trước khi thêm vào `run_windows.bat test`.
