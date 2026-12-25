@echo off
cd /d "%~dp0"
echo === Santoni Bluetooth SMD Driver Installer ===
echo.
echo [1/3] Enabling Test Signing (if not already enabled)...
bcdedit /set testsigning on >nul 2>&1
echo [2/3] Installing Test Certificate into Root and TrustedPublisher...
certutil -addstore -f Root SantoniTestCert.cer
certutil -addstore -f TrustedPublisher SantoniTestCert.cer
echo [3/3] Installing SantoniBt.inf via pnputil...
pnputil /add-driver SantoniBt.inf /install
echo.
echo Done! Check Device Manager -> Bluetooth!
pause
