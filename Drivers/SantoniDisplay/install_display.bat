@echo off
title Install Santoni Display Driver (KMDOD + Brightness)
net session >nul 2>&1
if %errorlevel% neq 0 (
    echo [ERROR] Run as Administrator! (Long-press -^> Run as administrator)
    pause
    exit /b 1
)
cd /d "%~dp0"
echo [1/2] Installing test certificate...
certutil -addstore -f Root SantoniTestCert.cer >nul 2>&1
certutil -addstore -f TrustedPublisher SantoniTestCert.cer >nul 2>&1
echo [2/2] Installing SantoniDisplay.inf...
pnputil /add-driver SantoniDisplay.inf /install
echo.
echo Done! Check Device Manager -^> Display adapters and Action Center brightness slider!
pause
