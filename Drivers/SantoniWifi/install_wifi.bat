@echo off
cd /d "%~dp0"
echo === Santoni WCN3620 Native Wi-Fi Driver Installer (v3.0.0 Native 802.11) ===
echo.

echo [1/6] Installing Test Certificate...
certutil -addstore -f Root SantoniTestCert.cer
certutil -addstore -f TrustedPublisher SantoniTestCert.cer

echo [2/6] Checking WCNSS NV calibration file...
if not exist "C:\Windows\System32\drivers\WCNSS_qcom_wlan_nv.bin" (
    if exist "%~dp0WCNSS_qcom_wlan_nv.bin" (
        copy /Y "%~dp0WCNSS_qcom_wlan_nv.bin" "C:\Windows\System32\drivers\WCNSS_qcom_wlan_nv.bin"
        echo Copied WCNSS_qcom_wlan_nv.bin to System32\drivers.
    ) else (
        echo WARNING: WCNSS_qcom_wlan_nv.bin not found in System32\drivers!
    )
) else (
    echo WCNSS_qcom_wlan_nv.bin already present.
)

echo [3/6] Removing old SantoniWifi driver packages and device instances...
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "$devs = Get-PnpDevice | Where-Object { $_.InstanceId -like 'ACPI\SANT3621*' }; " ^
  "foreach ($d in $devs) { Write-Host ('Removing device: ' + $d.InstanceId); pnputil /remove-device $d.InstanceId | Out-Null }; " ^
  "$lines = pnputil /enum-drivers; " ^
  "for ($i = 0; $i -lt $lines.Count; $i++) { " ^
  "  if ($lines[$i] -match 'Published Name\s*:\s*(oem\d+\.inf)') { $pub = $Matches[1] } " ^
  "  if ($lines[$i] -match 'Original Name\s*:\s*santoniwifi\.inf') { Write-Host ('Deleting old driver: ' + $pub); pnputil /delete-driver $pub /uninstall /force | Out-Null } " ^
  "}"

echo [4/6] Installing SantoniWifi.inf (Native 802.11 Wi-Fi Adapter)...
pnputil /add-driver SantoniWifi.inf /install

echo [5/6] Ensuring WLAN AutoConfig service (WlanSvc) is enabled...
sc config WlanSvc start= auto >nul 2>&1
net start WlanSvc >nul 2>&1

echo [6/6] Rescanning hardware and checking status...
pnputil /scan-devices
powershell -NoProfile -ExecutionPolicy Bypass -Command ^
  "Start-Sleep -Seconds 2; Get-PnpDevice | Where-Object { $_.InstanceId -like 'ACPI\SANT3621*' } | Format-Table Class, Status, FriendlyName, InstanceId -AutoSize"

echo.
echo =======================================================================
echo  DONE! Please REBOOT your phone now so WCN3620 starts fresh in Native
echo  Windows 11 Wi-Fi mode (no 4X Wi-Fi.exe needed!).
echo =======================================================================
pause
