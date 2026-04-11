@echo off
:: ============================================================
:: PhoneCam Pro — Installer
:: Installs the virtual camera driver + Python dependencies
:: MUST run as Administrator
:: ============================================================
title PhoneCam Pro — Installer
color 0A

:: Check Administrator
net session >nul 2>&1
if errorlevel 1 (
    echo.
    echo  [ERROR] Please run this as Administrator.
    echo  Right-click install.bat → "Run as administrator"
    echo.
    pause
    exit /b 1
)

echo.
echo  ============================================================
echo    PhoneCam Pro — Installation
echo  ============================================================
echo.

:: ── Step 1: Python packages ──────────────────────────────────
echo  [1/3] Installing Python packages...
python --version >nul 2>&1
if errorlevel 1 (
    echo  [ERROR] Python not found.
    echo  Download: https://www.python.org/downloads/
    echo  Check "Add Python to PATH" when installing.
    pause
    exit /b 1
)

pip install flask flask-socketio opencv-python numpy pillow eventlet --quiet
if errorlevel 1 (
    echo  [WARN] Some pip packages may have failed — trying individually...
    pip install flask --quiet
    pip install flask-socketio --quiet
    pip install opencv-python --quiet
    pip install numpy --quiet
    pip install eventlet --quiet
)
echo  [1/3] Python packages installed.

:: ── Step 2: Build the driver DLL ─────────────────────────────
echo  [2/3] Building virtual camera driver...

:: Check for pre-built DLL first
if exist "..\driver\PhoneCamDriver.dll" (
    echo         Using pre-built driver DLL.
    copy "..\driver\PhoneCamDriver.dll" "%SYSTEMROOT%\System32\PhoneCamDriver.dll" >nul
    goto :register
)

:: Try to build with MSVC
set BUILT=0
for %%V in (2022 2019 2017) do (
    for %%E in (Community Professional Enterprise BuildTools) do (
        if exist "C:\Program Files\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat" (
            call "C:\Program Files\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
            pushd ..\driver
            cl /LD /O2 /W3 /nologo PhoneCamDriver.cpp ^
               /link strmiids.lib ole32.lib oleaut32.lib uuid.lib kernel32.lib advapi32.lib ^
               /OUT:PhoneCamDriver.dll /DEF:PhoneCamDriver.def >nul 2>&1
            if not errorlevel 1 (
                set BUILT=1
                popd
                goto :built
            )
            popd
        )
    )
)

:built
if "%BUILT%"=="0" (
    echo.
    echo  [IMPORTANT] Could not build driver automatically.
    echo.
    echo  Options:
    echo    A) Install Visual Studio Build Tools (free) then re-run:
    echo       https://visualstudio.microsoft.com/visual-cpp-build-tools/
    echo       Select "Desktop development with C++"
    echo.
    echo    B) Download pre-built PhoneCamDriver.dll from the GitHub Releases page
    echo       and place it in the driver\ folder, then re-run this installer.
    echo.
    pause
    exit /b 1
)

copy "..\driver\PhoneCamDriver.dll" "%SYSTEMROOT%\System32\PhoneCamDriver.dll" >nul
echo  [2/3] Driver DLL copied to System32.

:register
:: ── Step 3: Register the DLL as a DirectShow camera ──────────
echo  [3/3] Registering virtual camera with Windows...
regsvr32 /s "%SYSTEMROOT%\System32\PhoneCamDriver.dll"
if errorlevel 1 (
    echo  [ERROR] Driver registration failed.
    echo  Make sure you ran as Administrator.
    pause
    exit /b 1
)

echo  [3/3] Virtual camera registered successfully.

:: Done!
echo.
echo  ============================================================
echo    Installation complete!
echo  ============================================================
echo.
echo  "PhoneCam Pro Virtual Camera" is now available system-wide.
echo.
echo  To use:
echo    1. Double-click  start.bat  to start the server
echo    2. Open the phone URL on your phone browser
echo    3. In Teams / Zoom / WhatsApp: Settings → Camera
echo       Select "PhoneCam Pro Virtual Camera"
echo.
pause
