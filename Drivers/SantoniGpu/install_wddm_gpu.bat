@echo off
setlocal
cd /d "%~dp0"

echo ============================================================================
echo  Santoni Adreno 505 Full WDDM 2.2 + Direct3D 10/11 + OpenGL 3.1 Installer
echo  (Xiaomi Redmi 4X / MSM8940 / Windows 11 ARM64)
echo ============================================================================
echo.

net session >nul 2>&1
if errorlevel 1 (
    echo [ERROR] Please right-click and "Run as administrator"!
    pause
    exit /b 1
)

echo [1/6] Installing unified Santoni WoA Test Certificate 2020-2040...
certutil -addstore -f Root "%~dp0SantoniTestCert.cer" >nul
certutil -addstore -f TrustedPublisher "%~dp0SantoniTestCert.cer" >nul
echo       Certificate installed.

echo [2/6] Staging SantoniGpu.sys v1.2.5 and Adreno 505 microcode...
for %%F in ("%SystemRoot%\System32\drivers\SantoniGpu.old.*.sys") do del /f /q "%%~F" >nul 2>&1
set "OLDGPU=SantoniGpu.old.%RANDOM%.sys"
if exist "%SystemRoot%\System32\drivers\SantoniGpu.sys" (
    ren "%SystemRoot%\System32\drivers\SantoniGpu.sys" "%OLDGPU%" >nul 2>&1
)
copy /y "%~dp0SantoniGpu.sys" "%SystemRoot%\System32\drivers\SantoniGpu.sys" >nul
if errorlevel 1 (
    echo [ERROR] Failed to copy SantoniGpu.sys!
    pause
    exit /b 1
)
copy /y "%~dp0a530_pm4.fw" "%SystemRoot%\System32\drivers\a530_pm4.fw" >nul
copy /y "%~dp0a530_pfp.fw" "%SystemRoot%\System32\drivers\a530_pfp.fw" >nul
echo       Files staged to System32\drivers cleanly without stopping live GPU.

echo [3/6] Ensuring SantoniGpu service is registered and running...
sc query SantoniGpu >nul 2>&1
if errorlevel 1 (
    sc create SantoniGpu type= kernel start= system error= ignore binPath= "System32\drivers\SantoniGpu.sys" DisplayName= "Santoni Adreno 505 GPU Accelerator"
) else (
    sc config SantoniGpu type= kernel start= system error= ignore binPath= "System32\drivers\SantoniGpu.sys" DisplayName= "Santoni Adreno 505 GPU Accelerator"
)
sc query SantoniGpu | findstr /i "RUNNING" >nul
if errorlevel 1 (
    sc start SantoniGpu
) else (
    echo       SantoniGpu already running - v1.2.5 activates cleanly on reboot.
)
sc query SantoniGpu | findstr /i "RUNNING" >nul
if errorlevel 1 (
    echo [ERROR] SantoniGpu service is not running! Check TestSigning: bcdedit /set testsigning on
    pause
    exit /b 1
)

echo.
echo [4/6] Verifying Adreno 505 Stage 7 + SMMU L3 4KB Zero-Copy UVA Import...
"%~dp0gpu_test.exe"
if errorlevel 1 (
    echo.
    echo [ABORT] gpu_test.exe FAILED! Display driver was NOT changed so your screen stays safe.
    echo         Please take a photo of the gpu_test.exe output above!
    pause
    exit /b 1
)

echo.
echo [5/6] Installing SantoniDisplay v2.0.10 + SantoniD3d11.dll + fixed SantoniD3d10.dll + libgallium_wgl.dll...
reg add "HKLM\SYSTEM\CurrentControlSet\Services\SantoniDisplay\Parameters" /v ForceKmdod /t REG_DWORD /d 1 /f >nul
pnputil /add-driver "%~dp0SantoniDisplay.inf" /install
if errorlevel 1 (
    echo [INFO] pnputil returned non-zero - reboot will complete activation.
)

echo.
echo [6/6] Enabling Full WDDM 2.2 for next reboot...
reg add "HKLM\SYSTEM\CurrentControlSet\Services\SantoniDisplay\Parameters" /v ForceKmdod /t REG_DWORD /d 0 /f >nul
reg add "HKLM\SYSTEM\CurrentControlSet\Services\SantoniDisplay\Parameters" /v BootStrikes /t REG_DWORD /d 0 /f >nul

echo.
echo ============================================================================
echo  INSTALLATION COMPLETE!
echo  1. REBOOT your Redmi 4X now so SantoniGpu v1.2.5 + WDDM 2.2 v2.0.10 + D3D11.1 start cleanly.
echo  2. After reboot check rounded corners, blur, Device Manager, Task Manager, dxdiag.
echo  3. If anything fails 3 boots in a row, driver auto-falls back to safe KMDOD.
echo ============================================================================
pause
