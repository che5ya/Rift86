@echo off
setlocal
set "kit=%~dp0"
set "report=%kit%notepad2-check.txt"
type "%kit%build-info.txt" >"%report%" || exit /b 1
ver >>"%report%"
>>"%report%" echo Architecture: %PROCESSOR_ARCHITECTURE%
set "trial=%kit%notepad2-check-%RANDOM%-%RANDOM%"
mkdir "%trial%" >>"%report%" 2>&1 || exit /b 1
pushd "%trial%" || exit /b 1
"%kit%notepad2-driver.exe" --rift86 "%kit%rift86-run.exe" "%kit%Notepad2\Notepad2.exe" <nul >>"%report%" 2>&1
set "status=%ERRORLEVEL%"
popd
>>"%report%" echo Driver exit: %status%
echo Report: "%report%"
pause
exit /b %status%
