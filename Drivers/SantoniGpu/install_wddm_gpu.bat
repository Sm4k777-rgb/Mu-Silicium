@echo off
setlocal
cd /d "%~dp0"

echo ============================================================================
echo  Santoni Adreno 505 Full WDDM 2.2 + Direct3D 10/11 + OpenGL 3.1 Installer
echo  (Xiaomi Redmi 4X / MSM8940 / Windows 11 ARM64)
echo ============================================================================
echo.

net session >nul 2>&1
if %errorlevel% neq 0 (
    echo [ERROR] Please right-click and "Run as administrator"!
    pause
    exit /b 1
)

echo [1/6] Installing unified Santoni WoA Test Certificate (2020-2040)...
certutil -addstore -f Root "%~dp0SantoniTestCert.cer" >nul
certutil -addstore -f TrustedPublisher "%~dp0SantoniTestCert.cer" >nul
echo       Certificate installed.

echo [2/6] Copying SantoniGpu.sys v1.2.0 and Adreno 505 microcode...
sc stop SantoniGpu >nul 2>&1
timeout /t 1 /nobreak >nul
copy /y "%~dp0SantoniGpu.sys" "%SystemRoot%\System32\drivers\SantoniGpu.sys" >nul
if errorlevel 1 (
    echo [ERROR] Failed to copy SantoniGpu.sys!
    pause
    exit /b 1
)
copy /y "%~dp0a530_pm4.fw" "%SystemRoot%\System32\drivers\a530_pm4.fw" >nul
copy /y "%~dp0a530_pfp.fw" "%SystemRoot%\System32\drivers\a530_pfp.fw" >nul
echo       Files copied to System32\drivers.

echo [3/6] Registering SantoniGpu as system-start service (boot-safe ignore)...
sc delete SantoniGpu >nul 2>&1
timeout /t 1 /nobreak >nul
sc create SantoniGpu type= kernel start= system error= ignore binPath= "System32\drivers\SantoniGpu.sys" DisplayName= "Santoni Adreno 505 GPU Accelerator" >nul
sc start SantoniGpu
if errorlevel 1 (
    echo [ERROR] SantoniGpu service failed to start! Check TestSigning (bcdedit /set testsigning on).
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
echo [5/6] Resetting SantoniDisplay Boot-Safe Guard (ForceKmdod=0, BootStrikes=0)...
reg add "HKLM\SYSTEM\CurrentControlSet\Services\SantoniDisplay\Parameters" /v ForceKmdod /t REG_DWORD /d 0 /f >nul
reg add "HKLM\SYSTEM\CurrentControlSet\Services\SantoniDisplay\Parameters" /v BootStrikes /t REG_DWORD /d 0 /f >nul

echo [6/6] Installing SantoniDisplay WDDM 2.2 + SantoniD3d10.dll + libgallium_wgl.dll...
pnputil /add-driver "%~dp0SantoniDisplay.inf" /install
if errorlevel 1 (
    echo [WARNING] pnputil returned %errorlevel% (reboot may be required to activate).
)

echo.
echo ============================================================================
echo  INSTALLATION COMPLETE!
echo  1. Reboot your Redmi 4X now to start Windows 11 DWM on Adreno 505 WDDM 2.2.
echo  2. After reboot check:
echo     - Rounded window corners, Acrylic/Mica transparency, shadows, animations
echo     - Device Manager ^> Display adapters: Qualcomm Adreno 505 GPU (Santoni WDDM 2.2)
echo     - Task Manager ^> Performance ^> GPU, and dxdiag ^> Display
echo  3. Boot-Safe Protection: if anything ever fails 3 boots in a row, the driver
echo     automatically falls back to safe KMDOD. You can also run rollback_kmdod.bat.
echo ============================================================================
pause
