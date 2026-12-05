@echo off
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0" || exit /b 1
type build-info.txt >result.txt
ver >>result.txt
set "trial_dir=run-%RANDOM%-%RANDOM%"
>>result.txt echo Test directory: %trial_dir%
mkdir "%trial_dir%" >>result.txt 2>&1 || goto :setup_failed
pushd "%trial_dir%" || goto :setup_failed

>>..\result.txt echo First run: create and write
call :trial write-file.exe 1 || goto :failed
>>..\result.txt echo Second run: same name already exists
call :trial write-file.exe 1 || goto :failed
call :trial create-existing.exe 4294967295 || goto :failed
call :trial write-existing.exe 0 || goto :failed
call :trial close-pseudo.exe 1 || goto :failed
call :trial close-null.exe 0 || goto :failed
popd
>>result.txt echo PASS
popd
exit /b 0

:trial
..\rift86-run.exe ..\%1 >guest.out 2>>..\result.txt
set "runner_rc=%ERRORLEVEL%"
>>..\result.txt echo Runner exit code: %runner_rc%
>>..\result.txt echo %1 guest output, expected %2:
type guest.out >>..\result.txt
if not "%runner_rc%"=="0" exit /b 1
>expected-return.txt echo %2
fc /b expected-return.txt guest.out >>..\result.txt 2>&1 || exit /b 1
fc /b ..\expected.bin rift86-output.bin >>..\result.txt 2>&1 || exit /b 1
exit /b 0

:failed
popd
:setup_failed
>>result.txt echo FAIL
popd
exit /b 1
