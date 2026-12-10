@echo off
setlocal
pushd "%~dp0" || exit /b 1
type build-info.txt > result.txt
ver >> result.txt
echo Architecture: %PROCESSOR_ARCHITECTURE% >> result.txt
Rift86.Launcher.Tests.exe . >> result.txt 2>&1
set "rc=%ERRORLEVEL%"
echo Launcher test exit: %rc% >> result.txt
type result.txt
echo.
echo Result: "%CD%\result.txt"
pause
popd
exit /b %rc%
