"""Run prismspire3d.vxp in VXPEmu and capture two frames as proof.

Everything happens inside ONE PowerShell session: the emulator is a child of
the shell that launched it, so launching here and capturing from a second call
would photograph a dead window.

Usage:  python tests/capture_emulator.py
Writes: tests/out/emu_1.png, tests/out/emu_2.png
"""
import subprocess
import sys
from pathlib import Path

PROJ = Path(__file__).resolve().parent.parent
APP = PROJ / "build-arm" / "main" / "prismspire3d.vxp"
OUT = PROJ / "tests" / "out"
EXE_CANDIDATES = [
    Path(r"D:\MRE\VXPEmu\deploy\VXPEmu.exe"),
    Path(r"D:\MRE\VXPEmu\build\Release\VXPEmu.exe"),
]

PS = r'''
$ErrorActionPreference = "Stop"
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.Windows.Forms
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public class Cap {
    [StructLayout(LayoutKind.Sequential)]
    public struct RECT { public int L, T, R, B; }
    [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr a, int x, int y, int w, int ht, uint f);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
}
"@

function Grab($hwnd, $path) {
    $r = New-Object Cap+RECT
    [void][Cap]::GetWindowRect($hwnd, [ref]$r)
    $w = $r.R - $r.L
    $h = $r.B - $r.T
    if ($w -le 0 -or $h -le 0) { Write-Output "BAD_RECT $w x $h"; return }
    $bmp = New-Object System.Drawing.Bitmap $w, $h
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $dc = $g.GetHdc()
    [void][Cap]::PrintWindow($hwnd, $dc, 2)
    $g.ReleaseHdc($dc)
    $g.Dispose()
    $bmp.Save($path, [System.Drawing.Imaging.ImageFormat]::Png)
    $bmp.Dispose()
    Write-Output ("SAVED " + $path + " " + $w + "x" + $h)
}

Get-Process VXPEmu -ErrorAction SilentlyContinue | Stop-Process -Force
Start-Sleep -Milliseconds 600

$p = Start-Process -FilePath "EXEPATH" -ArgumentList @("`"APPPATH`"", "--autostart") -PassThru
Start-Sleep -Seconds 6
$p.Refresh()
$h = $p.MainWindowHandle
if ($h -eq [IntPtr]::Zero) { Write-Output "NO_WINDOW"; exit 1 }

# HWND_TOPMOST so the capture is not of whatever window happens to be in front.
[void][Cap]::SetWindowPos($h, [IntPtr]::new(-1), 0, 0, 0, 0, 0x0001 -bor 0x0002)
Start-Sleep -Milliseconds 800

Grab $h "OUTDIR\emu_1.png"
Start-Sleep -Milliseconds 1400
Grab $h "OUTDIR\emu_2.png"

Start-Sleep -Milliseconds 300
Stop-Process -Id $p.Id -Force
Write-Output "DONE"
'''


def main() -> int:
    exe = next((p for p in EXE_CANDIDATES if p.is_file()), None)
    if exe is None:
        print("VXPEmu.exe not found in:", [str(p) for p in EXE_CANDIDATES])
        return 1
    if not APP.is_file():
        print("missing app:", APP, "- build first")
        return 1
    OUT.mkdir(parents=True, exist_ok=True)

    script = (PS.replace("EXEPATH", str(exe))
                .replace("APPPATH", str(APP))
                .replace("OUTDIR", str(OUT)))
    r = subprocess.run(
        ["powershell", "-NoProfile", "-NonInteractive", "-Command", "-"],
        input=script, capture_output=True, text=True,
        encoding="utf-8", errors="replace", timeout=180,
    )
    print(r.stdout.strip())
    if r.stderr.strip():
        print("STDERR:", r.stderr.strip()[:800])
    ok = "DONE" in (r.stdout or "") and (OUT / "emu_2.png").is_file()
    print("CAPTURE OK" if ok else "CAPTURE FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
