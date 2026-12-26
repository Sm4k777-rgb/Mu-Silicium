@echo off
cd /d "%~dp0"
echo === Santoni WCN3620 Wi-Fi Driver Installer (v2.0.1 NDIS 6.30) ===
echo.
echo [1/5] Installing Test Certificate...
certutil -addstore -f Root SantoniTestCert.cer
certutil -addstore -f TrustedPublisher SantoniTestCert.cer

echo [2/5] Removing old Stage 1 driver packages and device instances...
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "$devs = Get-PnpDevice | Where-Object { $_.InstanceId -like 'ACPI\SANT3621*' }; " ^
  "foreach ($d in $devs) { Write-Host ('Removing device: ' + $d.InstanceId); pnputil /remove-device $d.InstanceId | Out-Null }; " ^
  "$infs = pnputil /enum-drivers | Select-String -Pattern 'Published Name|Original Name' -Context 0,1; " ^
  "$lines = pnputil /enum-drivers; " ^
  "for ($i = 0; $i -lt $lines.Count; $i++) { " ^
  "  if ($lines[$i] -match 'Published Name\s*:\s*(oem\d+\.inf)') { $pub = $Matches[1] } " ^
  "  if ($lines[$i] -match 'Original Name\s*:\s*santoniwifi\.inf') { Write-Host ('Deleting old driver: ' + $pub); pnputil /delete-driver $pub /uninstall /force | Out-Null } " ^
  "}"

echo [3/5] Installing SantoniWifi.inf (NDIS 6.30 Network Adapter)...
pnputil /add-driver SantoniWifi.inf /install

echo [4/5] Rescanning hardware...
pnputil /scan-devices

echo [5/5] Checking device status...
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "Start-Sleep -Seconds 2; Get-PnpDevice | Where-Object { $_.InstanceId -like 'ACPI\SANT3621*' } | Format-Table Class, Status, FriendlyName, InstanceId -AutoSize"

echo Done! Now launch "4X Wi-Fi.exe".
pause
