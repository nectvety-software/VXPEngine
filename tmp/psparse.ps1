param([string]$Files)
$ErrorActionPreference = 'Stop'
$bad = 0
foreach ($f in ($Files -split ';')) {
    if (-not $f.Trim()) { continue }
    $tokens = $null
    $errors = $null
    [void][System.Management.Automation.Language.Parser]::ParseFile($f.Trim(), [ref]$tokens, [ref]$errors)
    if ($errors.Count -gt 0) {
        $bad++
        Write-Host "FAIL $f"
        foreach ($e in $errors) { Write-Host ("   line " + $e.Extent.StartLineNumber + ": " + $e.Message) }
    } else {
        Write-Host "OK   $f"
    }
}
if ($bad -gt 0) { throw "$bad script(s) do not parse" }
