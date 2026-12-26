@echo off
cd /d "%~dp0"
echo === Santoni Bluetooth SMD Driver Installer ===
echo.
echo [1/3] Enabling Test Signing (if not already enabled)...
bcdedit /set testsigning on >nul 2>&1
echo [2/4] Installing Test Certificate into Root and TrustedPublisher...
certutil -addstore -f Root SantoniTestCert.cer
certutil -addstore -f TrustedPublisher SantoniTestCert.cer
echo [3/4] Copying WCNSS RF calibration (WCNSS_qcom_wlan_nv.bin) if present...
if exist WCNSS_qcom_wlan_nv.bin copy /y WCNSS_qcom_wlan_nv.bin C:\Windows\System32\drivers\WCNSS_qcom_wlan_nv.bin
echo [4/4] Installing SantoniBt.inf via pnputil...
pnputil /add-driver SantoniBt.inf /install
echo.
echo Done! Check Device Manager -> Bluetooth!
pause
