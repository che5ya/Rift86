@echo off
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0" || exit /b 1
type build-info.txt >result.txt || goto :setup_failed
ver >>result.txt
>>result.txt echo Architecture: %PROCESSOR_ARCHITECTURE%
>>result.txt echo Test: load 7za.exe with Rift86
set "trial=startup-%RANDOM%-%RANDOM%"
>>result.txt echo Test directory: %trial%
mkdir "%trial%" >>result.txt 2>&1 || goto :setup_failed
pushd "%trial%" || goto :setup_failed
..\rift86-run.exe ..\7zip\7za.exe >stdout.txt 2>stderr.txt
set "rc=%ERRORLEVEL%"
>>..\result.txt echo Runner exit code: %rc%
>>..\result.txt echo Standard output:
type stdout.txt >>..\result.txt
>>..\result.txt echo Standard error:
type stderr.txt >>..\result.txt
>>..\result.txt echo Archive workflow: untested
if "%rc%"=="0" goto :returned
if not "%rc%"=="1" goto :different
for %%F in (stdout.txt) do if not "%%~zF"=="0" goto :different
>expected.txt echo PE32 load: unsupported nonempty PE data directory
"%SystemRoot%\System32\fc.exe" /b expected.txt stderr.txt >nul 2>&1 || goto :different
>>..\result.txt echo BLOCKED: expected PE loader diagnostic before guest entry.
popd
popd
exit /b 0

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
