@echo off
echo === SantoniDisplay Emergency Rollback to Safe WDDM 1.2 KMDOD ===
net session >nul 2>&1
if %errorlevel% neq 0 (
    echo [ERROR] Please right-click and "Run as administrator"!
    pause
    exit /b 1
)
reg add "HKLM\SYSTEM\CurrentControlSet\Services\SantoniDisplay\Parameters" /v ForceKmdod /t REG_DWORD /d 1 /f
reg add "HKLM\SYSTEM\CurrentControlSet\Services\SantoniDisplay\Parameters" /v BootStrikes /t REG_DWORD /d 0 /f
echo.
echo [OK] ForceKmdod=1 set. Reboot now to return cleanly to proven KMDOD display mode!
pause
