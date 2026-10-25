# Windows installer wizard, page by page

Photographs of the setup wizard the shipped MSI carries, taken from a real desktop:
each PNG is a screen grab of the live dialog (not a render, not a mockup), and
`walk.log` records the page each image is, the control text Windows Installer painted
on it, and which button the harness pressed.

Produced by:

```powershell
.\packaging\windows\test_wizard_ui.ps1 -Walk
```

which builds a throwaway per-user package from the same
`packaging/windows/VXPEngineUi.wxs` fragment that
`dist-installer/VXPEngine-2.0.0-x64.msi` links, walks it with
`packaging/windows/walk_wizard_pages.ps1`, and uninstalls it again. The probe is used
instead of the product because the alternative is installing 616,427,613 bytes to look
at five dialogs — that size is `dist-installer/VXPEngine-2.0.0-x64.msi` as built
2026-10-23T06:19, SHA-256
`F73DF490883AE3F01E3D1DF267A6C3D1587B7A1AA512D713D667F1FCC70D3505`.

| Image | Page | What it proves |
| --- | --- | --- |
| `step01_welcome.png` | welcome | the wizard opens on a page that says what it will install, with Back disabled and Next live |
| `step02_folder.png` | install folder | the path is shown *and editable* with a Change button — the page the MSI-only packaging had to reproduce |
| `step03_ready.png` | verify ready | the summary names the destination and the Install button is the default |
| `step04_finish.png` | finish | the install completed and the wizard closes instead of vanishing |

The progress page is deliberately not in this set: it is painted from
`InstallUISequence` while the payload lands, and its lifetime on a one-file probe is
under a second. `installer_ui.ps1` asserts `ProgressDlg` is sequenced instead, and the
same walk against a real install is where a screenshot of it would come from.

Sequence and timings of the archived run: `welcome -> folder -> ready -> finish`,
4 captures, 21 s elapsed (`walk.log`). The same run also records the cleanup, including
`msiexec /x <path>` returning 1605 — a rebuilt probe gets a fresh product code from
candle, so removal is done by Add/Remove Programs display name.

Two more logs sit here because the numbers in the changelog have to point at
something:

- `build_release.log` — the release build that linked this MSI, including the
  `[Installer UI] VXPEngine-2.0.0-x64.msi: 22 wizard pages, 215 controls, 130 publish
  rows` gate line and the `[SHA256]` it printed.
- `test_installer.log` — `packaging/windows/test_installer.ps1` run against the shipped
  MSI at the non-elevated level (wizard gate, administrative extraction, `verify_release.py`).
