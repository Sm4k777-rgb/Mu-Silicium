@echo off
cd /d "%~dp0"
echo === Santoni Adreno 505 GPU Driver Installer (Stage 1 Bring-Up) ===
echo.

echo [1/5] Installing Test Certificate...
certutil -addstore -f Root SantoniTestCert.cer
certutil -addstore -f TrustedPublisher SantoniTestCert.cer

echo [2/5] Stopping old SantoniGpu service if running...
sc stop SantoniGpu >nul 2>&1
sc delete SantoniGpu >nul 2>&1
timeout /t 1 /nobreak >nul

echo [3/5] Copying SantoniGpu.sys and Adreno 505 microcode (a530_pm4.fw / a530_pfp.fw)...
copy /Y "%~dp0SantoniGpu.sys" "C:\Windows\System32\drivers\SantoniGpu.sys"
copy /Y "%~dp0a530_pm4.fw"    "C:\Windows\System32\drivers\a530_pm4.fw"
copy /Y "%~dp0a530_pfp.fw"    "C:\Windows\System32\drivers\a530_pfp.fw"

echo [4/5] Registering and starting SantoniGpu kernel service (demand-start for safety)...
sc create SantoniGpu type= kernel start= demand binPath= "C:\Windows\System32\drivers\SantoniGpu.sys" DisplayName= "Santoni Adreno 505 GPU Driver"
sc start SantoniGpu

echo.
echo [5/5] Running Adreno 505 Hardware Bring-Up + PM4 IB1 Self-Test...
echo.
"%~dp0gpu_test.exe"
echo.
pause
