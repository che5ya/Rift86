@echo off
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0" || exit /b 1
type build-info.txt >native-result.txt
ver >>native-result.txt
>>native-result.txt echo Processor architecture: %PROCESSOR_ARCHITECTURE%
if defined PROCESSOR_ARCHITEW6432 >>native-result.txt echo Native architecture: %PROCESSOR_ARCHITEW6432%
if /i "%PROCESSOR_ARCHITECTURE%"=="AMD64" goto :prepare
if /i "%PROCESSOR_ARCHITECTURE%"=="x86" if not defined PROCESSOR_ARCHITEW6432 goto :prepare
if /i "%PROCESSOR_ARCHITEW6432%"=="AMD64" goto :prepare
>>native-result.txt echo This reference requires x86 or x64 Windows.
goto :failed

:prepare
set "trial_dir=native-run-%RANDOM%-%RANDOM%"
mkdir "%trial_dir%" >>native-result.txt 2>&1 || goto :failed
pushd "%trial_dir%" || goto :failed
call :hash ..\write-file.exe @GUEST_SHA256@ || goto :trial_failed
call :hash ..\expected.bin @OUTPUT_SHA256@ || goto :trial_failed
>>..\native-result.txt echo First run: create and write
set "compare_failed="
call :trial write-file.exe 1 || set "compare_failed=1"
>>..\native-result.txt echo Second run: same file already exists
call :trial write-file.exe 1 || set "compare_failed=1"
call :trial create-existing.exe -1 || set "compare_failed=1"
call :trial write-existing.exe 0 || set "compare_failed=1"
call :trial close-pseudo.exe 1 || set "compare_failed=1"
call :trial close-null.exe 0 || set "compare_failed=1"
if defined compare_failed goto :trial_failed
popd
>>native-result.txt echo PASS
popd
exit /b 0

:hash
"%SystemRoot%\System32\certutil.exe" -hashfile "%~1" SHA256 >digest.txt 2>&1
if errorlevel 1 goto :hash_failed
type digest.txt >>..\native-result.txt
"%SystemRoot%\System32\findstr.exe" /i /x /c:"%~2" digest.txt >nul
exit /b %ERRORLEVEL%

:hash_failed
type digest.txt >>..\native-result.txt
exit /b 1

:trial
..\%1 >guest.out 2>>..\native-result.txt
set "native_rc=%ERRORLEVEL%"
>>..\native-result.txt echo %1 native process exit code: %native_rc% (expected %2)
for %%F in (guest.out) do >>..\native-result.txt echo Standard output: %%~zF bytes
for %%F in (guest.out) do if not "%%~zF"=="0" exit /b 1
"%SystemRoot%\System32\fc.exe" /b ..\expected.bin rift86-output.bin >>..\native-result.txt 2>&1 || exit /b 1
if not "%native_rc%"=="%2" exit /b 1
exit /b 0

:trial_failed
popd
:failed
>>native-result.txt echo FAIL
popd
exit /b 1
