param(
    [Parameter(Mandatory = $true)][string]$Msi,
    [Parameter(Mandatory = $true)][string]$OutDir,
    [string]$TitleMatch = 'Setup',
    [string]$ProductName = ''
)
<#
    Photographs the Windows Installer wizard page by page on this desktop and asserts the
    install page set painted: welcome, install folder, verify ready, finish.

    Driven by packaging/windows/test_wizard_ui.ps1 against the probe package so nobody has
    to install a 600 MB VXPEngine build to look at five dialogs; both compile the same
    VXPEngineUi.wxs fragment. Run standalone it takes any MSI:
      .\walk_wizard_pages.ps1 -Msi .\dist-installer\VXPEngine-2.0.0-x64.msi `
        -OutDir .\reports\wizard-pages -TitleMatch 'VXPEngine Setup'
    Against the real product it needs elevation and lays VXPEngine down, so the probe is
    the normal path.
#>
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
if (-not (Test-Path -LiteralPath $OutDir)) { New-Item -ItemType Directory -Path $OutDir | Out-Null }
Get-ChildItem -LiteralPath $OutDir -Filter 'step*.png' -ErrorAction SilentlyContinue | Remove-Item -Force

Add-Type @"
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;
using System.Text;

public class MsuiRow {
    public IntPtr H;
    public string Class;
    public string Title;
    public int Pid;
}

public class Msui {
    delegate bool EnumProc(IntPtr h, IntPtr p);

    [DllImport("user32.dll")] static extern bool EnumWindows(EnumProc cb, IntPtr p);
    [DllImport("user32.dll")] static extern bool EnumChildWindows(IntPtr h, EnumProc cb, IntPtr p);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetWindowTextW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] static extern int GetClassNameW(IntPtr h, StringBuilder s, int n);
    [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] static extern bool IsWindow(IntPtr h);
    [DllImport("user32.dll")] static extern IntPtr SendMessageW(IntPtr h, uint msg, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] static extern bool BringWindowToTop(IntPtr h);
    [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
    [DllImport("user32.dll")] static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
    [DllImport("user32.dll")] static extern bool SetProcessDPIAware();

    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
    const int BM_CLICK = 0x00F5;

    static string Str(IntPtr h, bool className) {
        StringBuilder sb = new StringBuilder(1024);
        if (className) GetClassNameW(h, sb, sb.Capacity); else GetWindowTextW(h, sb, sb.Capacity);
        return sb.ToString();
    }

    public static string Title(IntPtr h) { return Str(h, false); }
    public static string Class(IntPtr h) { return Str(h, true); }

    public static List<MsuiRow> Windows() {
        List<MsuiRow> found = new List<MsuiRow>();
        EnumWindows((h, p) => {
            if (!IsWindowVisible(h)) return true;
            MsuiRow row = new MsuiRow();
            row.H = h;
            row.Class = Str(h, true);
            row.Title = Str(h, false);
            uint pid; GetWindowThreadProcessId(h, out pid);
            row.Pid = (int)pid;
            found.Add(row);
            return true;
        }, IntPtr.Zero);
        return found;
    }

    public static List<IntPtr> Children(IntPtr parent) {
        List<IntPtr> found = new List<IntPtr>();
        EnumChildWindows(parent, (h, p) => { found.Add(h); return true; }, IntPtr.Zero);
        return found;
    }

    public static bool Push(IntPtr h, string label) {
        foreach (IntPtr child in Children(h)) {
            string text = Title(child).Replace("&", "");
            if (string.Equals(text, label, StringComparison.OrdinalIgnoreCase)) {
                SetForegroundWindow(h);
                SendMessageW(child, BM_CLICK, IntPtr.Zero, IntPtr.Zero);
                return true;
            }
        }
        return false;
    }

    public static string Labels(IntPtr h) {
        if (!IsWindow(h)) return "";
        List<string> outLabels = new List<string>();
        foreach (IntPtr child in Children(h)) {
            string text = Title(child);
            if (!string.IsNullOrEmpty(text)) outLabels.Add(text);
        }
        return string.Join(" | ", outLabels.ToArray());
    }

    public static RECT Rect(IntPtr h) { RECT r; GetWindowRect(h, out r); return r; }
    public static bool Paint(IntPtr h, IntPtr hdc) { return PrintWindow(h, hdc, 2); }
    public static void Raise(IntPtr h) { BringWindowToTop(h); SetForegroundWindow(h); }
    public static void MakeAware() { SetProcessDPIAware(); }
    public static bool Alive(IntPtr h) { return IsWindow(h); }
}
"@

# Without this the host process is DPI-virtualised: at 125% scaling GetWindowRect
# reports a rect about 80% of the dialog's physical size, so every capture below crops
# off the Back/Next/Cancel strip - the one row of pixels that proves the wizard has
# buttons. Set it before any window is measured.
[Msui]::MakeAware() | Out-Null

function Grab-Window([IntPtr]$h, [string]$path) {
    $r = [Msui]::Rect($h)
    $w = $r.Right - $r.Left
    $ht = $r.Bottom - $r.Top
    if ($w -lt 20 -or $ht -lt 20) { throw "dialog has no usable rectangle: $w x $ht" }
    $bmp = New-Object System.Drawing.Bitmap $w, $ht
    [Msui]::Raise($h)
    Start-Sleep -Milliseconds 450
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    # Screen capture first, not PrintWindow: the Windows Installer dialog does not
    # service WM_PRINT for its child buttons, so a PrintWindow grab renders the page
    # text and leaves the Back/Next/Cancel strip blank - hiding exactly the controls
    # this walk is pressing. PrintWindow is the fallback for an off-screen rectangle.
    $screen = [System.Windows.Forms.SystemInformation]::VirtualScreen
    if ($r.Left -ge $screen.Left -and $r.Top -ge $screen.Top -and
        $r.Right -le $screen.Right -and $r.Bottom -le $screen.Bottom) {
        $g.CopyFromScreen($r.Left, $r.Top, 0, 0, (New-Object System.Drawing.Size $w, $ht))
    } else {
        $hdc = $g.GetHdc()
        [Msui]::Paint($h, $hdc) | Out-Null
        $g.ReleaseHdc($hdc)
        Write-Host '  (window is off-screen, used PrintWindow)'
    }
    $g.Dispose()
    $bright = 0
    for ($i = 0; $i -lt 40; $i++) {
        $c = $bmp.GetPixel([int]($w / 2), [int]($i * $ht / 40))
        if (($c.R + $c.G + $c.B) -gt 12) { $bright++ }
    }
    if ($bright -eq 0) { throw "capture is entirely black: $path" }
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Host "  saved $path ($w x $ht)"
}

function Get-WizardWindow {
    param([string]$Pattern)
    # Windows Installer hosts the wizard on MsiDialogCloseClass, not the classic #32770,
    # and msiexec hands the UI to a second instance, so neither the started process id
    # nor one window class is a reliable filter. Match on the title: every page of a WiX
    # wizard is captioned "[ProductName] Setup".
    $found = @(
        [Msui]::Windows() | Where-Object {
            ($_.Class -eq '#32770' -or $_.Class -eq 'MsiDialogCloseClass') -and $_.Title -match $Pattern
        }
    )
    if ($found.Count -eq 0) { return $null }
    return $found[0]
}

# A page is named from the words painted on it, not from its window handle. Handles are
# recycled the moment one dialog closes, so a handle-keyed walk can read the *next* page
# while still holding the previous page's identity - which is how an earlier run reported
# welcome -> ready and looked like the folder page had been skipped.
#
# Order is load-bearing. VerifyReadyDlg carries the repair/maintenance control set
# (&Change, &Repair, &Remove) even on a plain install, so matching a folder page on
# 'Change' misread the ready page as the folder page a second time and stopped the walk.
function Get-PageId([string]$Labels) {
    if ($Labels -match 'Welcome to the') { return 'welcome' }
    if ($Labels -match 'Destination Folder') { return 'folder' }
    if ($Labels -match 'Ready to (install|change|repair|remove|update)') { return 'ready' }
    if ($Labels -match 'prepares') { return 'preparing' }
    if ($Labels -match 'Completed the|has been installed') { return 'finish' }
    if ($Labels -match 'Installing|Please wait') { return 'progress' }
    if ($Labels -match 'cancelled|canceled|user canceled') { return 'cancelled' }
    if ($Labels -match 'error') { return 'error' }
    if ($Labels -match 'maintenance') { return 'maintenance' }
    return 'other'
}

function Wait-SettledPage {
    param([int]$TimeoutSeconds = 30)
    # Two reads of the same handle with the same control text, 400 ms apart, means the
    # transition animation has finished and the children enumerated are the ones the
    # user (and this walk) can actually click. A progress page repaints its status line
    # for the whole install, so when the window exists but never settles it is still
    # returned, flagged, rather than reported as "no wizard window left".
    $lastH = [IntPtr]::Zero
    $lastLabels = $null
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    while ((Get-Date) -lt $deadline) {
        $page = Get-WizardWindow -Pattern $TitleMatch
        if ($null -eq $page) {
            $lastH = [IntPtr]::Zero
            $lastLabels = $null
            Start-Sleep -Milliseconds 400
            continue
        }
        $labels = [Msui]::Labels($page.H)
        if ($labels.Length -gt 0 -and $page.H -eq $lastH -and $labels -eq $lastLabels) {
            return [pscustomobject]@{ Page = $page; Labels = $labels; Settled = $true }
        }
        $lastH = $page.H
        $lastLabels = $labels
        Start-Sleep -Milliseconds 400
    }
    $page = Get-WizardWindow -Pattern $TitleMatch
    if ($null -eq $page) { return $null }
    return [pscustomobject]@{ Page = $page; Labels = [Msui]::Labels($page.H); Settled = $false }
}

$log = New-Object System.Collections.Generic.List[string]
function Add-Log([string]$Line) {
    Write-Host $Line
    $log.Add($Line)
}

function Wait-PageChange {
    param($Before, [int]$TimeoutSeconds = 40)
    # Wait for the page to change rather than for a fixed delay: the progress page paints
    # over a second but stays, while a fast local install can leave it in under 300 ms.
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    while ((Get-Date) -lt $deadline) {
        Start-Sleep -Milliseconds 250
        $next = Get-WizardWindow -Pattern $TitleMatch
        if ($null -eq $next) { return $true }
        if (-not ($next.H -eq $Before.Page.H) -or ([Msui]::Labels($next.H) -ne $Before.Labels)) { return $true }
    }
    return $false
}

function Dismiss-Leftover {
    # A walk that stops early (or that finishes on the ready page) leaves a modal Windows
    # Installer dialog on screen. That dialog is then picked up by the next run's
    # pre-flight check, so the harness cleans up before it reports.
    for ($round = 0; $round -lt 6; $round++) {
        $page = Get-WizardWindow -Pattern $TitleMatch
        if ($null -eq $page) { return }
        foreach ($label in @('Cancel', 'Finish', 'Close', 'OK')) {
            if ([Msui]::Push($page.H, $label)) { break }
        }
        Start-Sleep -Milliseconds 800
    }
}

function Get-InstalledProductCode([string]$Name) {
    # Windows Installer registers every installed product under a key named for its
    # product code, and a wizard probe is rebuilt with a fresh product code every time
    # candle runs. So `msiexec /x <path>` only removes the copy that path installed, and
    # a copy left by an earlier run survives. Removing by display name reaches those.
    $roots = @(
        'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall',
        'HKLM:\SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall',
        'HKCU:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall'
    )
    $codes = @()
    foreach ($root in $roots) {
        if (-not (Test-Path -LiteralPath $root)) { continue }
        foreach ($key in Get-ChildItem -LiteralPath $root -ErrorAction SilentlyContinue) {
            $display = (Get-ItemProperty -LiteralPath $key.PSPath -Name DisplayName -ErrorAction SilentlyContinue).DisplayName
            if ($display -eq $Name) { $codes += $key.PSChildName }
        }
    }
    return $codes
}

function Remove-InstalledProbe([string]$Why) {
    $codes = @()
    if ($ProductName) { $codes = Get-InstalledProductCode -Name $ProductName }
    foreach ($code in $codes) {
        $run = Start-Process -FilePath msiexec.exe -ArgumentList @('/x', $code, '/qn') -PassThru -Wait
        Add-Log "cleanup ($Why) msiexec /x $code exit=$($run.ExitCode)"
    }
    # The path form still matters: it is the only one that works when the product is
    # registered per-user under a name the caller did not pass.
    $byPath = Start-Process -FilePath msiexec.exe -ArgumentList @('/x', ('"' + $Msi + '"'), '/qn') -PassThru -Wait
    Add-Log "cleanup ($Why) msiexec /x path exit=$($byPath.ExitCode) (1605 = nothing was installed)"
}

# Refusing to install a second copy is the whole point of a wizard, and a maintenance
# dialog read as an install page would silently prove nothing.
$already = Get-WizardWindow -Pattern $TitleMatch
if ($null -ne $already) { throw "a wizard window is already on screen before this walk starts: '$($already.Title)'" }

# /x on a product that is not installed returns 1605 and changes nothing, so running it
# unconditionally is the cheapest way to guarantee this walk sees the install page set
# rather than the repair/remove pages of a copy left by an earlier run.
Remove-InstalledProbe -Why 'pre-clean'

$started = Get-Date
Start-Process -FilePath msiexec.exe -ArgumentList @('/i', ('"' + $Msi + '"')) | Out-Null

$forward = @('Install', 'Next >', 'Next', 'Finish', 'Close', 'OK')
# Pages with no forward button: the installer leaves them on its own, so the walk waits.
$waitPages = @('preparing', 'progress')
$seq = New-Object System.Collections.Generic.List[string]
$pressedOn = @{}
$captured = 0

for ($step = 1; $step -le 14; $step++) {
    $settled = Wait-SettledPage -TimeoutSeconds 15
    if ($null -eq $settled) {
        if ($step -eq 1) { throw "no wizard window appeared within 15 s for $Msi" }
        Add-Log "step ${step}: no wizard window left (walk finished)"
        break
    }
    if (-not $settled.Settled) { Add-Log "  note: page kept repainting, captured anyway" }
    $page = $settled.Page
    $id = Get-PageId $settled.Labels
    $png = Join-Path $OutDir ("step{0:d2}_{1}.png" -f $step, $id)
    Add-Log ("step {0}: page='{1}' class='{2}' pid={3}" -f $step, $id, $page.Class, $page.Pid)
    Add-Log "  controls: $($settled.Labels)"
    if ($seq.Count -gt 0 -and $seq[$seq.Count - 1] -eq $id -and $waitPages -notcontains $id) {
        Add-Log "  stopped: page '$id' repeated - the walk would press the same button twice"
        break
    }
    $seq.Add($id)
    Grab-Window $page.H $png
    $log.Add("  image: $png")
    $captured++
    $pushed = $null
    foreach ($label in $forward) {
        if ([Msui]::Push($page.H, $label)) { $pushed = $label; break }
    }
    if (-not $pushed) {
        if ($waitPages -contains $id) {
            Add-Log '  no forward button (wait page) - waiting for the installer to move on'
            if (-not (Wait-PageChange -Before $settled -TimeoutSeconds 60)) {
                Add-Log "  stopped: wait page '$id' never advanced"
                break
            }
            continue
        }
        Add-Log '  stopped: no forward button found'; break
    }
    Add-Log "  pushed: $pushed"
    $pressedOn[$id] = $pushed
    if (-not (Wait-PageChange -Before $settled -TimeoutSeconds 25)) {
        Add-Log "  stopped: '$($pushed)' produced no page change"
        break
    }
}

$observed = $seq -join ' -> '
Add-Log "sequence: $observed"
Add-Log "captures: $captured"
foreach ($row in @([Msui]::Windows())) {
    if (($row.Class -eq '#32770' -or $row.Class -eq 'MsiDialogCloseClass') -and $row.Title -match $TitleMatch) {
        Add-Log "  leftover window: class=$($row.Class) title='$($row.Title)'"
    }
}
Add-Log ("elapsed seconds: " + [Math]::Round(((Get-Date) - $started).TotalSeconds, 1))
$log | Set-Content -LiteralPath (Join-Path $OutDir 'walk.log') -Encoding ascii
Write-Host ("log written: " + (Join-Path $OutDir 'walk.log'))

# The four pages the retired NSIS build showed and the MSI must replace, in that order.
# Progress is matched loosely: it is the one page whose lifetime is set by disk speed.
try {
    $missing = @()
    foreach ($want in @('welcome', 'folder', 'ready', 'finish')) {
        if ($seq -notcontains $want) { $missing += $want }
    }
    if ($missing.Count -gt 0) {
        throw ("wizard walk did not paint: $($missing -join ', '). Observed: $observed")
    }
    if ($seq.IndexOf('folder') -gt $seq.IndexOf('ready')) {
        throw ("folder page came after the ready page. Observed: $observed")
    }
    if ($seq -contains 'error' -or $seq -contains 'maintenance' -or $seq -contains 'cancelled') {
        throw ("wizard walked into $observed - expected a fresh install flow")
    }
    Write-Host "[Installer UI] wizard walk painted welcome -> folder -> ready -> finish ($captured images)"
} finally {
    Dismiss-Leftover
}

# The walk installs what it walks, so it takes the copy back out: a leftover per-user
# probe in Add/Remove Programs is noise the next run's pre-clean would have to undo
# anyway, and a leftover machine-wide install would be worse.
Remove-InstalledProbe -Why 'post-walk'
