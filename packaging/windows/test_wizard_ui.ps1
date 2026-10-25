param(
    [switch]$Walk,
    [string]$OutDir = ""
)
<#
    Windows Installer gate for the shipped wizard.

    The MSI is the only published Windows artifact, so it has to answer a double-click
    with the page set the retired single-file bootstrapper gave: welcome, install folder,
    verify ready, progress, finish. installer_ui.ps1 proves that from the linked database
    (page set, which publish wins each hop, the directory the folder page edits). This
    script proves the two things a database query cannot:

      1. the gate rejects the packages that *look* fine - a lost WixUIExtension, a lost
         licence-page bypass, a folder page wired to the wrong directory;
      2. with -Walk, the pages really paint, buttons and all, on a real desktop.

    Everything is built against a throwaway per-user product that compiles the same
    packaging/windows/VXPEngineUi.wxs fragment the 600 MB installer links, so the probe
    cannot drift from what ships and no test has to install VXPEngine to look at its UI.
#>
$ErrorActionPreference = 'Stop'
$Root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$Fragment = Join-Path $PSScriptRoot 'VXPEngineUi.wxs'
$Wix3 = 'C:\Program Files (x86)\WiX Toolset v3.14\bin'
$Candle = Join-Path $Wix3 'candle.exe'
$Light = Join-Path $Wix3 'light.exe'
foreach ($tool in @($Candle, $Light)) {
    if (-not (Test-Path -LiteralPath $tool)) { throw "WiX Toolset 3.14 missing: $tool" }
}
. (Join-Path $PSScriptRoot 'installer_ui.ps1')

if (-not $OutDir) {
    $OutDir = Join-Path ([IO.Path]::GetTempPath()) 'VXPEngineWizardProbe'
}
$OutDir = [IO.Path]::GetFullPath($OutDir).TrimEnd('\')
if (-not (Test-Path -LiteralPath $OutDir)) { New-Item -ItemType Directory -Path $OutDir | Out-Null }

$ProductWxs = Join-Path $OutDir 'wizard_probe.wxs'
# One name for the probe package, the Add/Remove Programs entry the walk has to clean up,
# and the caption the page walker matches on.
$ProbeName = 'VXPEngine Wizard Probe'
$Files = Join-Path $OutDir 'payload'
if (-not (Test-Path -LiteralPath $Files)) { New-Item -ItemType Directory -Path $Files | Out-Null }
Set-Content -LiteralPath (Join-Path $Files 'probe.txt') -Value 'wizard probe payload' -Encoding ascii

# The probe product is generated rather than committed: its only job is to give the
# shared fragment something to attach to, and a checked-in copy would drift from
# VXPEngine.wxs without anyone noticing.
$ProductXml = @'
<?xml version="1.0" encoding="UTF-8"?>
<Wix xmlns="http://schemas.microsoft.com/wix/2006/wi">
  <Product Id="*" Name="<!--PROBENAME-->" Language="1033" Codepage="1252"
           Version="1.0.0" Manufacturer="Probe"
           UpgradeCode="1A1A1A1A-1A1A-4A1A-8A1A-1A1A1A1A1A1A">
    <Package InstallerVersion="500" Compressed="yes" InstallScope="perUser"
             Platform="x64" SummaryCodepage="1252" Description="wizard probe" />
    <MajorUpgrade DowngradeErrorMessage="A newer probe is already installed." />
    <MediaTemplate EmbedCab="yes" CompressionLevel="high" />
    <!--WIREF-->
    <Directory Id="TARGETDIR" Name="SourceDir">
      <Directory Id="LocalAppDataFolder">
        <Directory Id="INSTALLFOLDER" Name="VXPEngineWizardProbe" />
      </Directory>
    </Directory>
    <DirectoryRef Id="INSTALLFOLDER">
      <Component Id="ProbeFile" Guid="2B2B2B2B-2B2B-4B2B-8B2B-2B2B2B2B2B2B">
        <RegistryValue Root="HKCU" Key="Software\VXPEngineWizardProbe" Name="InstallDir"
                       Type="string" Value="[INSTALLFOLDER]" KeyPath="yes" />
        <File Id="probe.txt" Source="payload\probe.txt" />
        <RemoveFolder Id="RemoveInstallFolder" Directory="INSTALLFOLDER" On="uninstall" />
      </Component>
    </DirectoryRef>
    <Feature Id="Complete" Title="Probe" Level="1">
      <ComponentRef Id="ProbeFile" />
    </Feature>
  </Product>
</Wix>
'@

function Write-ProductWxs([bool]$WithWizard) {
    # The no-wizard mutant has to drop the reference as well as the fragment: a product
    # that still points at VXPEngineWizard fails to link (LGHT0094) instead of producing
    # the silent, UI-less package the release gate exists to catch.
    $ref = '<UIRef Id="VXPEngineWizard" />'
    if (-not $WithWizard) { $ref = '' }
    $xml = $ProductXml -replace '<!--WIREF-->', $ref
    $xml = $xml -replace '<!--PROBENAME-->', $ProbeName
    Set-Content -LiteralPath $ProductWxs -Encoding ascii -Value $xml
}

function Invoke-WixTool {
    param([string]$Exe, [string[]]$Arguments)
    # Native output is captured rather than streamed: this function's own return value is
    # the package path, and candle's chatter would otherwise land in front of it.
    $output = @(& $Exe @Arguments 2>&1 | ForEach-Object { [string]$_ })
    if ($LASTEXITCODE -ne 0) {
        foreach ($line in $output) { Write-Host ('   wix: ' + $line) }
        throw "$([IO.Path]::GetFileName($Exe)) failed with exit $LASTEXITCODE"
    }
    return $output
}

function Build-WizardPackage([string]$FragmentPath, [string]$Out, [string[]]$SuppressICE = @()) {
    $productObj = Join-Path $OutDir 'wizard_probe.wixobj'
    $fragmentObj = Join-Path $OutDir 'fragment.wixobj'
    Write-ProductWxs ([bool]$FragmentPath)
    Push-Location $OutDir
    try {
        Invoke-WixTool -Exe $Candle -Arguments @('-nologo', '-arch', 'x64', '-out', $productObj, $ProductWxs) | Out-Null
        $objs = @($productObj)
        if ($FragmentPath) {
            Invoke-WixTool -Exe $Candle -Arguments @('-nologo', '-arch', 'x64', '-out', $fragmentObj, $FragmentPath) | Out-Null
            $objs += $fragmentObj
        }
        $ice = @('-sice:ICE60', '-sice:ICE91') + ($SuppressICE | ForEach-Object { "-sice:$_" })
        # WixUIExtension is only passed when a fragment references the dialog set; a
        # build without it is the "installer with no wizard" mutant.
        $ext = @()
        if ($FragmentPath) { $ext = @('-ext', 'WixUIExtension') }
        Invoke-WixTool -Exe $Light -Arguments ($ice + $ext + @('-out', $Out) + $objs) | Out-Null
    } finally {
        Pop-Location
    }
    return $Out
}

function New-MutantFragment([string]$Name, [string]$Body) {
    $path = Join-Path $OutDir $Name
    Set-Content -LiteralPath $path -Encoding ascii -Value $Body
    return $path
}

Write-Host '[Wizard UI] building the probe package from the shipping fragment'
$ProbeMsi = Build-WizardPackage -FragmentPath $Fragment -Out (Join-Path $OutDir 'probe.msi')
Write-Host '[Wizard UI] control: the shipping fragment must pass'
$null = Assert-WizardUi -Path $ProbeMsi

# Mutants: each differs from the shipping fragment in exactly one thing, and the gate
# has to name that thing. A gate with no green control proves nothing, and a gate with
# no red case is a gate nobody believes.
$Mutants = @()

$Mutants += [pscustomobject]@{
    Label = 'no wizard fragment at all (lost -ext WixUIExtension / UIRef)'
    Path  = Build-WizardPackage -FragmentPath '' -Out (Join-Path $OutDir 'no_ui.msi') `
              -SuppressICE @('ICE43', 'ICE57', 'ICE64')
    Needle = 'carries no Dialog'
}

$Mutants += [pscustomobject]@{
    Label = 'licence bypass deleted'
    Path  = Build-WizardPackage -FragmentPath (New-MutantFragment 'licence_bypass.wxs' @'
<?xml version="1.0" encoding="UTF-8"?>
<Wix xmlns="http://schemas.microsoft.com/wix/2006/wi">
  <Fragment>
    <UI Id="VXPEngineWizard">
      <UIRef Id="WixUI_InstallDir" />
      <Property Id="WIXUI_INSTALLDIR" Value="INSTALLFOLDER" />
    </UI>
  </Fragment>
</Wix>
'@) -Out (Join-Path $OutDir 'licence_bypass.msi')
    Needle = 'LicenseAgreementDlg'
}

$Mutants += [pscustomobject]@{
    Label = 'folder page edits the wrong directory'
    Path  = Build-WizardPackage -FragmentPath (New-MutantFragment 'wrong_dir.wxs' @'
<?xml version="1.0" encoding="UTF-8"?>
<Wix xmlns="http://schemas.microsoft.com/wix/2006/wi">
  <Fragment>
    <UI Id="VXPEngineWizard">
      <UIRef Id="WixUI_InstallDir" />
      <Property Id="WIXUI_INSTALLDIR" Value="TARGETDIR" />
      <Publish Dialog="WelcomeDlg" Control="Next" Event="NewDialog"
               Value="InstallDirDlg" Order="2">1</Publish>
      <Publish Dialog="InstallDirDlg" Control="Back" Event="NewDialog"
               Value="WelcomeDlg" Order="2">1</Publish>
    </UI>
  </Fragment>
</Wix>
'@) -Out (Join-Path $OutDir 'wrong_dir.msi')
    Needle = "WIXUI_INSTALLDIR is 'TARGETDIR'"
}

$failed = $false
foreach ($mutant in $Mutants) {
    try {
        $null = Assert-WizardUi -Path $mutant.Path -Quiet
        Write-Host ("UNEXPECTED GREEN: " + $mutant.Label)
        $failed = $true
    } catch {
        if ($_.Exception.Message -match [regex]::Escape($mutant.Needle)) {
            Write-Host ('RED OK: ' + $mutant.Label)
        } else {
            Write-Host ('RED BUT WRONG REASON: ' + $mutant.Label)
            Write-Host ('      ' + (($_.Exception.Message -split "`r?`n")[0]))
            $failed = $true
        }
    }
}
if ($failed) { throw 'wizard UI gate: a mutant slipped or the control broke' }
Write-Host '[Wizard UI] control green, 3 mutants caught'

if (-not $Walk) {
    Write-Host "[Wizard UI] packages built in $OutDir - rerun with -Walk to photograph the pages"
    exit 0
}

& (Join-Path $PSScriptRoot 'walk_wizard_pages.ps1') -Msi $ProbeMsi -OutDir $OutDir `
    -TitleMatch ([regex]::Escape($ProbeName)) -ProductName $ProbeName
