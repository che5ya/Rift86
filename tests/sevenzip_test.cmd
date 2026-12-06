@echo off
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0" || exit /b 1
type build-info.txt >result.txt || goto :setup_failed
ver >>result.txt
>>result.txt echo Architecture: %PROCESSOR_ARCHITECTURE%
>>result.txt echo Archive workflow: untested
set "trial=startup-%RANDOM%-%RANDOM%"
>>result.txt echo Test directory: %trial%
mkdir "%trial%" >>result.txt 2>&1 || goto :setup_failed
pushd "%trial%" || goto :setup_failed
set "control_failed="
call :control resource 42 || set "control_failed=1"
call :control relocation 43 || set "control_failed=1"
call :control variant 44 || set "control_failed=1"
call :control bstr 45 || set "control_failed=1"
call :control sysalloc 46 || set "control_failed=1"
call :control sysfree 47 || set "control_failed=1"
if defined control_failed goto :skip_startup

>>..\result.txt echo Test: load 7za.exe with Rift86
..\rift86-run.exe ..\7zip\7za.exe >stdout.txt 2>stderr.txt
set "rc=%ERRORLEVEL%"
>>..\result.txt echo Runner exit code: %rc%
>>..\result.txt echo Standard output:
type stdout.txt >>..\result.txt
>>..\result.txt echo Standard error:
type stderr.txt >>..\result.txt
if "%rc%"=="0" goto :returned
if not "%rc%"=="1" goto :different
for %%F in (stdout.txt) do if not "%%~zF"=="0" goto :different
>expected.txt echo PE32 load: unresolved PE import: OLEAUT32.dll!#7
"%SystemRoot%\System32\fc.exe" /b expected.txt stderr.txt >nul 2>&1 || goto :different
>>..\result.txt echo BLOCKED: unresolved import OLEAUT32.dll!#7 before guest entry.
popd
popd
exit /b 0

:skip_startup
>>..\result.txt echo 7-Zip startup: skipped after control failure.
goto :unexpected
:returned
>>..\result.txt echo CHANGED: guest entry returned. Check the recorded output.
goto :unexpected
:different
>>..\result.txt echo CHANGED: startup result differs from the host baseline.
:unexpected
popd
popd
exit /b 1

:setup_failed
>>result.txt echo SETUP FAILED: cannot prepare the startup test.
popd
exit /b 1

:control
>>..\result.txt echo Test: run %1-control.exe with Rift86
..\rift86-run.exe ..\%1-control.exe >%1-stdout.txt 2>%1-stderr.txt
set "rc=%ERRORLEVEL%"
>>..\result.txt echo Control runner exit code: %rc%
>>..\result.txt echo Control standard output:
type %1-stdout.txt >>..\result.txt
>>..\result.txt echo Control standard error:
type %1-stderr.txt >>..\result.txt
if not "%rc%"=="0" goto :control_failed
for %%F in (%1-stderr.txt) do if not "%%~zF"=="0" goto :control_failed
>expected-%1.txt echo %2
"%SystemRoot%\System32\fc.exe" /b expected-%1.txt %1-stdout.txt >nul 2>&1 || goto :control_failed
>>..\result.txt echo PASS: %1 control returned %2.
exit /b 0

:control_failed
>>..\result.txt echo FAIL: %1 control differs from expected exit 0, stdout %2 and empty stderr.
exit /b 1
