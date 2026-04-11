@echo off
title PhoneCam Pro
color 0A
echo.
echo  Starting PhoneCam Pro...
start /b "" cmd /c "timeout /t 2 >nul && start http://localhost:5000"
python src\server.py
pause
