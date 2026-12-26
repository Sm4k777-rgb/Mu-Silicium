@echo off
title Install Santoni Display Driver (KMDOD + Brightness + Flashlight)
net session >nul 2>&1
if %errorlevel% neq 0 (
    echo [ERROR] Run as Administrator! (Long-press -^> Run as administrator)
    pause
    exit /b 1
)
cd /d "%~dp0"

echo [1/4] Installing test certificate...
certutil -addstore -f Root SantoniTestCert.cer >nul 2>&1
certutil -addstore -f TrustedPublisher SantoniTestCert.cer >nul 2>&1

echo [2/4] Removing old SantoniDisplay driver packages (if any)...
powershell -NoProfile -Command "$out = pnputil /enum-drivers | Out-String; $blocks = $out -split '(\r?\n){2,}'; foreach ($b in $blocks) { if ($b -match 'santonidisplay\.inf' -and $b -match '(oem\d+\.inf)') { pnputil /delete-driver $matches[1] /uninstall /force | Out-Null } }" >nul 2>&1

echo [3/4] Installing new SantoniDisplay.inf...
pnputil /add-driver SantoniDisplay.inf /install

echo [4/4] Rescanning & restarting ACPI\SANT0505\0...
pnputil /scan-devices >nul 2>&1
pnputil /restart-device "ACPI\SANT0505\0" >nul 2>&1

echo.
echo Done! Check Device Manager -^> Display adapters (v1.1.2.0).
pause
