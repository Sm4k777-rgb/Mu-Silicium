@echo off
cd /d "%~dp0"
echo === Santoni WCN3620 Wi-Fi Driver Installer (v2.0 NDIS) ===
echo.
echo [1/4] Installing Test Certificate...
certutil -addstore -f Root SantoniTestCert.cer
certutil -addstore -f TrustedPublisher SantoniTestCert.cer
echo [2/4] Removing old Stage 1 device instance (if present)...
pnputil /remove-device "ACPI\SANT3621\0" >nul 2>&1
echo [3/4] Installing SantoniWifi.inf (NDIS 6.20)...
pnputil /add-driver SantoniWifi.inf /install
echo [4/4] Rescanning devices...
pnputil /scan-devices
echo.
echo Done! Now launch "4X Wi-Fi.exe", scan, enter password and connect!
pause
