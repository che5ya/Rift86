@echo off
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0" || exit /b 1
set "kit=%CD%"
set "route=Rift86"
if not "%~2"=="" goto :usage
if "%~1"=="" goto :start
if /i not "%~1"=="--native-reference" goto :usage
if /i not "%PROCESSOR_ARCHITECTURE%"=="AMD64" if /i not "%PROCESSOR_ARCHITECTURE%"=="x86" goto :usage
if defined PROCESSOR_ARCHITEW6432 if /i not "%PROCESSOR_ARCHITEW6432%"=="AMD64" goto :usage
set "route=Native"
:start
set "report=%kit%\result.txt"
set "app=%kit%\notepad2\Notepad2.exe"
set "driver=%kit%\notepad2-driver.exe"
type build-info.txt >"%report%" || goto :setup_error
ver >>"%report%"
>>"%report%" echo Architecture: %PROCESSOR_ARCHITECTURE%
>>"%report%" echo Route: %route%
set "trial=notepad2-%RANDOM%-%RANDOM%"
>>"%report%" echo Test directory: %trial%
mkdir "%trial%" >>"%report%" 2>&1 || goto :setup_error
pushd "%trial%" || goto :setup_error
set "control_rc=0"
call :control window-control 42 || set "control_rc=1"
call :control cpp-string 49 || set "control_rc=1"
call :control crt-sort 49 || set "control_rc=1"
if "%route%"=="Native" goto :native
"%driver%" --rift86 "%kit%\rift86-run.exe" "%app%" <nul >driver.log 2>&1
set "rc=%ERRORLEVEL%"
goto :complete
:native
"%driver%" --native "%app%" <nul >driver.log 2>&1
set "rc=%ERRORLEVEL%"
:complete
type driver.log >>"%report%"
>>"%report%" echo Driver exit: %rc%
if not "%rc%"=="0" goto :leave
for %%S in (open edit undo redo save close reopen) do (
    "%SystemRoot%\System32\findstr.exe" /l /x /c:"[%%S] PASS" driver.log >nul || goto :invalid
)
"%SystemRoot%\System32\findstr.exe" /l /x /c:"Notepad2 workflow: PASS" driver.log >nul || goto :invalid
set "checked="
for %%F in (*.txt) do if exist "%%~fF" (
    "%SystemRoot%\System32\fc.exe" /b "%kit%\fixtures\expected.txt" "%%~fF" >nul || goto :wrong_bytes
    set "checked=1"
)
if not defined checked goto :wrong_bytes
>>"%report%" echo Saved document matches fixtures/expected.txt byte for byte.
if not "%control_rc%"=="0" set "rc=1"
goto :leave
:control
if "%route%"=="Native" goto :control_native
"%kit%\rift86-run.exe" --trace --process "%kit%\fixtures\%~1.exe" <nul >"%~1.log" 2>&1
set "marker=%ERRORLEVEL%"
goto :control_result
:control_native
"%kit%\fixtures\%~1.exe" <nul >"%~1.log" 2>&1
set "marker=%ERRORLEVEL%"
:control_result
type "%~1.log" >>"%report%"
if "%marker%"=="%~2" (
    >>"%report%" echo [%~1] PASS
    exit /b 0
)
>>"%report%" echo [%~1] FAIL ^(exit %marker%, expected %~2^)
exit /b 1
:wrong_bytes
>>"%report%" echo Verification failed: saved document differs from the expected UTF-8 BOM fixture.
set "rc=1"
goto :leave
:invalid
>>"%report%" echo Verification failed: driver exit 0 without all required GUI stage markers.
set "rc=1"
:leave
popd
popd
exit /b %rc%
:setup_error
>>"%report%" echo Setup failed: could not read build-info.txt or create a new trial directory.
popd
exit /b 1
:usage
echo Usage: run-test.cmd [--native-reference on x86 or x64 Windows]
popd
exit /b 1
