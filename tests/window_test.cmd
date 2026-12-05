@echo off
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0" || exit /b 1
type build-info.txt >result.txt || goto :failed
ver >>result.txt
>>result.txt echo Architecture: %PROCESSOR_ARCHITECTURE%
if defined PROCESSOR_ARCHITEW6432 >>result.txt echo Native architecture: %PROCESSOR_ARCHITEW6432%
set "trial=window-run-%RANDOM%-%RANDOM%"
mkdir "%trial%" >>result.txt 2>&1 || goto :failed
pushd "%trial%" || goto :failed
if "@ROUTE@"=="native" goto :native

..\rift86-run.exe ..\window-callback.exe >guest.out 2>>..\result.txt
set "rc=%ERRORLEVEL%"
>>..\result.txt echo Runner exit code: %rc% (expected 0)
>>..\result.txt echo Guest output (expected @SUCCESS@):
type guest.out >>..\result.txt
if not "%rc%"=="0" goto :trial_failed
>expected.txt echo @SUCCESS@
"%SystemRoot%\System32\fc.exe" /b expected.txt guest.out >>..\result.txt 2>&1 || goto :trial_failed
goto :passed

:native
..\window-callback.exe >guest.out 2>>..\result.txt
set "rc=%ERRORLEVEL%"
>>..\result.txt echo Native exit code: %rc% (expected @SUCCESS@)
for %%F in (guest.out) do >>..\result.txt echo Standard output: %%~zF bytes (expected 0)
for %%F in (guest.out) do if not "%%~zF"=="0" goto :trial_failed
if not "%rc%"=="@SUCCESS@" goto :trial_failed

:passed
popd
>>result.txt echo PASS
popd
exit /b 0

:trial_failed
popd
:failed
>>result.txt echo FAIL
popd
exit /b 1
