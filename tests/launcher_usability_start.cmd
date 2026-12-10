@echo off
setlocal
pushd "%~dp0SumatraPDF" || exit /b 1
if not exist settings mkdir settings
powershell.exe -NoLogo -NoProfile -ExecutionPolicy Bypass -File "%~dp0sumatra_release.ps1" > "%~dp0setup-result.txt" 2>&1
set "sumatra_status=%ERRORLEVEL%"
type "%~dp0setup-result.txt"
popd
if not "%sumatra_status%"=="0" echo SumatraPDF could not be prepared. See setup-result.txt. You can still try the other two apps.
start "" /D "%~dp0." "%~dp0Rift86.exe"
exit /b 0
