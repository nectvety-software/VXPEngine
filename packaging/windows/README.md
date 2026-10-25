# Windows release

VXPEngine is installed per-machine under Program Files and bundles the GUI, coremre, MRE SDK,
w64devkit, ARM GCC, restricted SDK Python and VXPEmu. Updating the
MSI replaces this frozen set atomically, so libraries cannot drift independently.

The release pipeline emits one Windows artifact: `VXPEngine-2.0.0-x64.msi`. It
carries its own setup wizard, so double-clicking it walks welcome, install
folder, verify ready, progress and finish - the page set the retired
single-file `Setup.exe` bootstrapper used to provide before the MSI replaced it.
The wizard source is `VXPEngineUi.wxs`, a shared fragment that
`test_wizard_ui.ps1` also compiles into a throwaway per-user package
(`test_wizard_ui.ps1 -Walk` photographs every page of that package into
`reports/wizard-pages/`, because linking a 600 MB product installer to look at five
dialogs is not a loop anyone will run twice). `installer_ui.ps1` gates both builds by
reading the linked database: page set, the welcome -> folder -> ready hops, and
the `WIXUI_INSTALLDIR` the folder page edits. `test_wizard_ui.ps1` additionally demands
that the gate reject three wizard mutants - no fragment at all, the licence bypass
deleted, and the folder page pointed at the wrong directory - before it accepts the
real fragment.

## Local test build

```powershell
.\packaging\windows\build_release.ps1 -SkipSecurityScan
.\packaging\windows\test_installer.ps1 -Installer .\dist-installer\VXPEngine-2.0.0-x64.msi
```

`test_installer.ps1` runs the wizard gate first, in both its elevated and
non-elevated branches, so a package that installs cleanly but paints nothing
fails before anything is copied to disk.

## Trusted public build

Import a trusted Code Signing certificate into the current user's certificate
store, then build with its SHA-1 thumbprint:

```powershell
.\packaging\windows\build_release.ps1 `
  -RequireSignature `
  -SigningCertificateThumbprint "CERTIFICATE_SHA1_THUMBPRINT"
```

The pipeline signs `VXPEngine.exe`, the restricted SDK host and the MSI with
SHA-256 plus an RFC3161 timestamp. It fails if signing or signature validation
fails. Upload the MSI and its `.sha256`; that is the file users download and the
file administrators deploy. The in-app updater consumes the same pair - it reads
`VXPEngine-{version}-x64.msi` only, so retiring the bootstrapper did not change
`app/update_installer.py`.


An unsigned local build is suitable only for testing. No technical setting can
guarantee that SmartScreen, Smart App Control, enterprise policy, or antivirus
will allow an unsigned binary on every computer. Use a publicly trusted OV/EV
Code Signing certificate and keep its publisher reputation for public releases.
