@echo off
setlocal
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0launcher_usability_history.ps1" -DiagnosticsOnly
set "status=%ERRORLEVEL%"
echo.
if "%status%"=="0" echo Report: "%~dp0diagnostics.txt"
pause
exit /b %status%
