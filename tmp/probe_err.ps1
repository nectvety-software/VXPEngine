$installer = New-Object -ComObject WindowsInstaller.Installer
$db = $installer.GetType().InvokeMember("OpenDatabase","InvokeMethod",$null,$installer,@("D:\MRE\VXPEngine\dist-installer\VXPEngine-2.0.0-x64.msi",0))
try { $v = $db.GetType().InvokeMember("OpenView","InvokeMethod",$null,$db,@('SELECT `Dialog` FROM `Dialog`')); Write-Host "view ok" }
catch { Write-Host ("RAW: [" + $_.Exception.Message + "]") }
$ok = $db.GetType().InvokeMember("OpenView","InvokeMethod",$null,$db,@('SELECT `Name` FROM `_Tables`'))
$ok.GetType().InvokeMember("Execute","InvokeMethod",$null,$ok,$null) | Out-Null
$names=@(); while($true){$r=$ok.GetType().InvokeMember("Fetch","InvokeMethod",$null,$ok,$null); if($null -eq $r){break}; $names+=$r.GetType().InvokeMember("StringData","GetProperty",$null,$r,@(1))}
Write-Host ("old msi tables: " + ($names -join ", "))
