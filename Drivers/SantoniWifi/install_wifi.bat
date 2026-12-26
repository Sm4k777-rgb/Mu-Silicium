@echo off
cd /d "%~dp0"
echo === Santoni WCN3620 Wi-Fi Driver Installer (Stage 1) ===
echo.
echo [1/3] Installing Test Certificate...
certutil -addstore -f Root SantoniTestCert.cer
certutil -addstore -f TrustedPublisher SantoniTestCert.cer
echo [2/3] Installing SantoniWifi.inf via pnputil...
pnputil /add-driver SantoniWifi.inf /install
echo [3/3] Done! Now launch "4X Wi-Fi.exe"!
pause
