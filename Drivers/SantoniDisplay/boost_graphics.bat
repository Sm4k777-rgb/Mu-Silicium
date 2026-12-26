@echo off
title 4X Graphics & WARP Optimizer
net session >nul 2>&1
if %errorlevel% neq 0 (
    echo [ERROR] Run as Administrator! (Right-click -^> Run as administrator)
    pause
    exit /b 1
)

:menu
cls
echo ========================================================
echo   Xiaomi Redmi 4X (santoni) - Graphics ^& WARP Boost
echo ========================================================
echo.
echo   [1] Apply Maximum Performance Boost (Recommended)
echo       - Disables heavy Windows 11 Acrylic/Mica blur
echo       - Disables slow fade/shadow/slide DWM animations
echo       - Enables High Performance CPU plan (1.40 GHz)
echo       - Keeps ClearType font smoothing sharp
echo.
echo   [2] Restore Default Windows Visual Effects
echo.
echo   [0] Exit
echo.
set /p choice=Select option [1/2/0]: 
if "%choice%"=="1" goto apply
if "%choice%"=="2" goto restore
if "%choice%"=="0" exit /b 0
goto menu

:apply
echo.
echo [1/4] Disabling Acrylic / Mica transparency (huge WARP CPU savings)...
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize" /v EnableTransparency /t REG_DWORD /d 0 /f >nul
reg add "HKLM\SOFTWARE\Microsoft\Windows\Dwm" /v ForceEffectMode /t REG_DWORD /d 1 /f >nul

echo [2/4] Optimizing DWM visual effects (keeping sharp fonts)...
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\VisualEffects" /v VisualFXSetting /t REG_DWORD /d 3 /f >nul
reg add "HKCU\Control Panel\Desktop" /v UserPreferencesMask /t REG_BINARY /d 9012038010000000 /f >nul
reg add "HKCU\Control Panel\Desktop\WindowMetrics" /v MinAnimate /t REG_SZ /d 0 /f >nul
reg add "HKCU\Software\Microsoft\Windows\DWM" /v EnableAeroPeek /t REG_DWORD /d 0 /f >nul
reg add "HKCU\Software\Microsoft\Windows\DWM" /v AlwaysHibernateThumbnails /t REG_DWORD /d 0 /f >nul
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced" /v TaskbarAnimations /t REG_DWORD /d 0 /f >nul
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced" /v ListviewShadow /t REG_DWORD /d 0 /f >nul

echo [3/4] Setting High Performance CPU power plan...
powercfg /setactive 8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c >nul 2>&1
if %errorlevel% neq 0 (
    powercfg /duplicatescheme 8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c >nul 2>&1
    powercfg /setactive 8c5e7fda-e8bf-4a96-9a85-a6e23a8c635c >nul 2>&1
)

echo [4/4] Restarting Explorer to apply visual settings...
taskkill /f /im explorer.exe >nul 2>&1
start explorer.exe
echo.
echo [OK] Graphics boost applied! Reboot once for full DWM effect.
pause
exit /b 0

:restore
echo.
echo Restoring Windows default transparency and Balanced power plan...
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Themes\Personalize" /v EnableTransparency /t REG_DWORD /d 1 /f >nul
reg delete "HKLM\SOFTWARE\Microsoft\Windows\Dwm" /v ForceEffectMode /f >nul 2>&1
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\VisualEffects" /v VisualFXSetting /t REG_DWORD /d 0 /f >nul
reg add "HKCU\Control Panel\Desktop\WindowMetrics" /v MinAnimate /t REG_SZ /d 1 /f >nul
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Explorer\Advanced" /v TaskbarAnimations /t REG_DWORD /d 1 /f >nul
powercfg /setactive 381b4222-f694-41f0-9685-ff5bb260df2e >nul 2>&1
taskkill /f /im explorer.exe >nul 2>&1
start explorer.exe
echo.
echo [OK] Defaults restored!
pause
exit /b 0
