@echo off
setlocal
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0launcher_usability_report.ps1"
set "status=%ERRORLEVEL%"
echo.
echo Report: "%~dp0result.txt"
pause
exit /b %status%
