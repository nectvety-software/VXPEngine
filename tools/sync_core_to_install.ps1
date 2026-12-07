# Push the freshly packed coremre package into an installed VXPEngine IDE.
#
# Why this exists: the installed IDE links its OWN bundled core. vxp_runner.py
# resolves packaging/coremre/<version> relative to the IDE root, so running
# tools/pack_core.py only refreshes the copy inside the repository. A build
# launched from C:\Program Files\VXPEngine keeps compiling the core that shipped
# with the installer, and the symptom is a link error naming a function that is
# plainly declared in the header it just compiled against.
#
# Run this after every pack_core.py. Re-runnable and idempotent: it mirrors the
# source tree onto the target, so a second run copies nothing.
#
#   powershell -ExecutionPolicy Bypass -File tools\sync_core_to_install.ps1 -DryRun
#   powershell -ExecutionPolicy Bypass -File tools\sync_core_to_install.ps1
#
# The second form needs an elevated shell (or will raise one UAC prompt).

param(
    [string]$Source = "",
    [string]$Target = "",
    [switch]$DryRun
)

$ErrorActionPreference = "Stop"

$repo = Split-Path -Parent $PSScriptRoot

if (-not $Source) {
    $base = Join-Path $repo "packaging\coremre"
    if (-not (Test-Path $base)) { throw "No packed core: run tools/pack_core.py first." }
    $newest = Get-ChildItem $base -Directory | Sort-Object Name -Descending | Select-Object -First 1
    if (-not $newest) { throw "No version directory under $base." }
    $Source = $newest.FullName
}

if (-not $Target) {
    # The outer @() is load bearing: Where-Object unrolls a single hit into a
    # bare string, and $candidates[0] would then return its first character.
    $candidates = @(@(
        "C:\Program Files\VXPEngine",
        "C:\Program Files (x86)\VXPEngine"
    ) | Where-Object { Test-Path $_ })
    if ($candidates.Count -eq 0) { throw "No installed VXPEngine found; pass -Target explicitly." }
    $Target = Join-Path $candidates[0] "packaging\coremre\$(Split-Path -Leaf $Source)"
}

Write-Output "source : $Source"
Write-Output "target : $Target"

if (-not (Test-Path (Join-Path $Source "manifest.json"))) {
    throw "Source is not a coremre package (no manifest.json): $Source"
}
if (-not (Test-Path $Target)) {
    throw "Target does not exist: $Target  (is the IDE installed there?)"
}

$srcFiles = (Get-ChildItem $Source -Recurse -File).Count
$dstFiles = (Get-ChildItem $Target -Recurse -File).Count
Write-Output "files  : source $srcFiles, target $dstFiles"

if ($DryRun) {
    Write-Output ""
    Write-Output "Dry run: nothing copied. Without -DryRun this would mirror the source"
    Write-Output "onto the target, deleting files the source does not have."
    exit 0
}

$elevated = ([Security.Principal.WindowsPrincipal] `
    [Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole( `
    [Security.Principal.WindowsBuiltInRole]::Administrator)

if (-not $elevated) {
    Write-Output ""
    Write-Output "Not elevated: raising one UAC prompt for robocopy."
}

$log = Join-Path $env:TEMP "vxpengine-core-sync.log"
$roboArgs = @("`"$Source`"", "`"$Target`"", "/MIR", "/R:2", "/W:1", "/NP", "/NJH", "/LOG:$log")

# -Wait is mandatory: a released robocopy is killed when this call returns and
# can leave the target half mirrored.
$proc = Start-Process -FilePath "robocopy.exe" -ArgumentList $roboArgs `
    -Verb RunAs -PassThru -Wait
$code = $proc.ExitCode
Write-Output "robocopy exit = $code  (0 = already in sync, 1 = files copied, 8+ = failure)"

if ($code -ge 8) {
    Write-Output "See $log"
    exit 1
}

$after = (Get-ChildItem $Target -Recurse -File).Count
Write-Output "target now holds $after files (source has $srcFiles)"
if ($after -ne $srcFiles) {
    Write-Output "MISMATCH: target file count does not match the package."
    exit 1
}

Write-Output ""
Write-Output "Done. Verify the installed copy with:"
Write-Output "  .venv\Scripts\python.exe tools\verify_core.py `"$Target`""
