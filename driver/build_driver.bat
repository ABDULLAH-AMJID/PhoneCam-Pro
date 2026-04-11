@echo off
:: ============================================================
:: PhoneCam Pro — Driver Build Script
:: Builds PhoneCamDriver.dll using Visual Studio compiler
:: ============================================================
title PhoneCam Pro — Building Driver

echo.
echo  Building PhoneCam Pro Virtual Camera Driver...
echo.

:: Find Visual Studio compiler
set FOUND=0
for %%V in (2022 2019 2017) do (
    for %%E in (Community Professional Enterprise BuildTools) do (
        if exist "C:\Program Files\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat" (
            call "C:\Program Files\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
            set FOUND=1
            goto :found
        )
        if exist "C:\Program Files (x86)\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat" (
            call "C:\Program Files (x86)\Microsoft Visual Studio\%%V\%%E\VC\Auxiliary\Build\vcvars64.bat" >nul 2>&1
            set FOUND=1
            goto :found
        )
    )
)

:found
if "%FOUND%"=="0" (
    echo  [ERROR] Visual Studio not found.
    echo.
    echo  Install Visual Studio Build Tools (free):
    echo  https://visualstudio.microsoft.com/visual-cpp-build-tools/
    echo  Make sure to select "Desktop development with C++"
    echo.
    echo  Alternatively: Use the pre-built DLL from the releases page.
    pause
    exit /b 1
)

echo  [1/2] Compiling driver...
cl /LD /O2 /W3 /nologo ^
   PhoneCamDriver.cpp ^
   /link ^
   strmiids.lib ole32.lib oleaut32.lib uuid.lib kernel32.lib advapi32.lib ^
   /OUT:PhoneCamDriver.dll ^
   /DEF:PhoneCamDriver.def

if errorlevel 1 (
    echo.
    echo  [ERROR] Compilation failed. See errors above.
    pause
    exit /b 1
)

echo  [2/2] Driver built successfully: PhoneCamDriver.dll
echo.
echo  To install:   run install_driver.bat (as Administrator)
echo  To uninstall: run uninstall_driver.bat (as Administrator)
echo.
pause
