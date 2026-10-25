#!/bin/bash
LOG=/c/Users/doxuanhop/AppData/Local/Temp/VXPEngineRealInstall.log
while true; do
  if ! tasklist //FI "IMAGENAME eq msiexec.exe" 2>/dev/null | grep -qi "msiexec.exe"; then
    break
  fi
  sleep 10
done
sleep 3
echo "=== msiexec finished at $(date) ==="
echo "=== returning ID ==="
grep -a -o "MainEngineThread is returning ID= [0-9]*" "$LOG" | tail -3
grep -a -o "Product: VXPEngine.*" "$LOG" | tail -5
echo "=== errors ==="
grep -a -o "Error [0-9]*\.[0-9]*\.[0-9]*[^|]*" "$LOG" | tail -10
grep -a -c "Return value 3." "$LOG"
echo "=== installed ==="
find "/c/Program Files/VXPEngine" -type f 2>/dev/null | wc -l
du -sh "/c/Program Files/VXPEngine" 2>/dev/null
df -h /c | tail -1
echo "=== reg ==="
powershell -NoProfile -Command "Get-ItemProperty 'HKLM:\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\*' -ErrorAction SilentlyContinue | Where-Object { \$_.DisplayName -like 'VXPEngine*' } | Select-Object DisplayName,DisplayVersion,InstallDate,InstallLocation | Format-List" 2>/dev/null
