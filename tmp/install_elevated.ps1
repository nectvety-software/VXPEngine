$ErrorActionPreference = 'Stop'
$msi = 'D:\MRE\VXPEngine\dist-installer\VXPEngine-2.0.0-x64.msi'
$log = Join-Path $env:TEMP 'VXPEngineRealInstall.log'
if (Test-Path -LiteralPath $log) { Remove-Item -LiteralPath $log -Force }
Write-Host "launching elevated msiexec for $msi"
$p = Start-Process msiexec.exe -Verb RunAs -Wait -PassThru -ArgumentList @(
    '/i', ('"' + $msi + '"'), '/qn', '/norestart', '/l*v', ('"' + $log + '"'))
Write-Host "MSIEXEC_EXITCODE=$($p.ExitCode)"
