@echo off
title PhoneCam Pro — Uninstaller
color 0C

net session >nul 2>&1
if errorlevel 1 (
    echo Run as Administrator. Right-click → "Run as administrator"
    pause & exit /b 1
)

echo.
echo  Uninstalling PhoneCam Pro Virtual Camera...
regsvr32 /u /s "%SYSTEMROOT%\System32\PhoneCamDriver.dll"
del /f /q "%SYSTEMROOT%\System32\PhoneCamDriver.dll" 2>nul
echo  Virtual camera driver removed.
echo  PhoneCam Pro has been uninstalled.
echo.
pause
