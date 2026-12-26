@echo off
cd /d "%~dp0"
echo === Santoni HID Sensors Driver Installer (Auto-Rotate + Auto-Brightness) ===
echo.
echo [1/3] Enabling Test Signing (if not already enabled)...
bcdedit /set testsigning on >nul 2>&1
echo [2/3] Installing Test Certificate into Root and TrustedPublisher...
certutil -addstore -f Root SantoniTestCert.cer
certutil -addstore -f TrustedPublisher SantoniTestCert.cer
echo [3/3] Installing SantoniSensors.inf via pnputil...
pnputil /add-driver SantoniSensors.inf /install
echo.
echo Done! Check Device Manager -> Sensors (HID Sensor Collection v2)!
pause
