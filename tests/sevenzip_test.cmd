@echo off
setlocal EnableExtensions DisableDelayedExpansion
rem Windows PowerShell needs its own module paths when launched by PowerShell 7.
set "PSModulePath="
pushd "%~dp0" || exit /b 1
set "kit=%CD%"
set "runner=%kit%\rift86-run.exe"
set "guest=%kit%\7zip\7za.exe"
set "corpus=%kit%\corpus"
set "report=%kit%\result.txt"
set "mode=Rift86"
if "%~1"=="" goto :start
if /i not "%~1"=="--native-reference" goto :usage
if /i not "%PROCESSOR_ARCHITECTURE%"=="AMD64" if /i not "%PROCESSOR_ARCHITECTURE%"=="x86" goto :usage
set "mode=Native"
set "report=%kit%\native-result.txt"
:start
type build-info.txt >"%report%" || goto :setup_failed
ver >>"%report%"
>>"%report%" echo Architecture: %PROCESSOR_ARCHITECTURE%
>>"%report%" echo Route: %mode%
set "guestsha="
set "seedsha="
for /f "tokens=3" %%H in ('findstr /b /c:"Guest SHA-256:" build-info.txt') do set "guestsha=%%H"
for /f "tokens=3" %%H in ('findstr /b /c:"Reference SHA-256:" build-info.txt') do set "seedsha=%%H"
if not defined guestsha goto :setup_failed
if not defined seedsha goto :setup_failed
set "trial=archive-%RANDOM%-%RANDOM%"
set "work=%kit%\%trial%"
>>"%report%" echo Test directory: %trial%
mkdir "%work%" >>"%report%" 2>&1 || goto :setup_failed
mkdir "%work%\guest\nested" >>"%report%" 2>&1 || goto :setup_failed
cd /d "%work%\guest" || goto :setup_failed
set "textname="
for %%F in ("%corpus%\*.txt") do set "textname=%%~nxF"
if not defined textname goto :setup_failed
powershell.exe -NoProfile -NonInteractive -Command ^
  "if ($env:textname -cne ((-join [char[]](0xd55c,0xae00)) + '.txt')) { Write-Output 'Unexpected corpus filename'; exit 1 }; if ((Get-FileHash -Algorithm SHA256 -LiteralPath $env:guest).Hash -ne $env:guestsha) { Write-Output 'Unexpected 7za.exe SHA256'; exit 1 }" >>"%report%" 2>&1 || goto :setup_failed
copy /b "%corpus%\%textname%" "%textname%" >nul || goto :setup_failed
copy /b "%corpus%\nested\payload.bin" "nested\payload.bin" >nul || goto :setup_failed

if "%mode%"=="Native" goto :workflow
set "control_failed="
call :control resource 42 || set "control_failed=1"
call :control relocation 43 || set "control_failed=1"
call :control variant 44 || set "control_failed=1"
call :control bstr 45 || set "control_failed=1"
call :control sysalloc 46 || set "control_failed=1"
call :control sysfree 47 || set "control_failed=1"
call :control automation 48 || set "control_failed=1"
if defined control_failed goto :smoke_failed

:workflow
set "partial="
set "label="
call :process i || goto :create
findstr /l /c:"25.01" "%work%\i.stdout" >nul || goto :bad_info
findstr /l /c:"Formats:" "%work%\i.stdout" >nul || goto :bad_info
call :pass i
goto :create
:bad_info
call :blocked i "missing 7-Zip version or formats"

:create
call :process a -t7z -y -bd -mmt=1 -mx=1 corpus.7z "%textname%" nested || goto :no_archive
if not exist corpus.7z goto :bad_archive
powershell.exe -NoProfile -NonInteractive -Command "if ((@(Get-Content -LiteralPath 'corpus.7z' -Encoding Byte -TotalCount 6) -join ',') -eq '55,122,188,175,39,28') { exit 0 }; exit 1" || goto :bad_archive
for %%F in (corpus.7z) do >>"%report%" echo Archive: corpus.7z ^(%%~zF bytes, 7z signature^)
call :pass a
set "archive=corpus.7z"
call :read_archive
goto :readback
:bad_archive
call :blocked a "missing archive or invalid 7z signature"
:no_archive
for %%S in (l t x compare) do >>"%report%" echo [%%S] SKIPPED: archive creation failed

:readback
set "primary_partial=%partial%"
set "partial="
set "label=seed-"
mkdir "%work%\seed" || goto :setup_failed
cd /d "%work%\seed" || goto :setup_failed
copy /b "%kit%\reference.7z" reference.7z >nul || goto :setup_failed
powershell.exe -NoProfile -NonInteractive -Command "if ((Get-FileHash -Algorithm SHA256 -LiteralPath 'reference.7z').Hash -ne $env:seedsha) { exit 1 }" || goto :setup_failed
set "archive=reference.7z"
call :read_archive
if defined partial goto :seed_partial
>>"%report%" echo %mode% reference archive readback: PASS
goto :finish
:seed_partial
>>"%report%" echo %mode% reference archive readback: PARTIAL
goto :finish

:read_archive
call :process l -slt -sccUTF-8 "%archive%" || goto :test
set "listing=%work%\%label%l.stdout"
powershell.exe -NoProfile -NonInteractive -Command ^
  "$members=@(); $started=$false; foreach ($line in (Get-Content -Encoding UTF8 -LiteralPath $env:listing)) { if ($line -ceq '----------') { $started=$true }; if ($started -and $line -cmatch '^Path = (.+)$') { $members+=($Matches[1] -replace '\\','/') } }; if ($members.Count -eq 3 -and $members -ccontains $env:textname -and $members -ccontains 'nested' -and $members -ccontains 'nested/payload.bin') { exit 0 }; exit 1" || goto :bad_list
call :pass l
goto :test
:bad_list
call :blocked l "archive member paths differ"

:test
call :process t -bd "%archive%" || goto :extract
findstr /l /c:"Everything is Ok" "%work%\%label%t.stdout" >nul || goto :bad_test
call :pass t
goto :extract
:bad_test
call :blocked t "missing archive integrity result"

:extract
call :process x -y -bd -orestored "%archive%" || goto :no_extract
call :pass x
if not exist "restored\%textname%" goto :bad_compare
if not exist "restored\nested\payload.bin" goto :bad_compare
set "entries=0"
for /f "delims=" %%F in ('dir /a /s /b restored') do set /a entries+=1 >nul
if not "%entries%"=="3" goto :bad_compare
dir /a:l /s /b restored >"%work%\reparse.txt" 2>nul
for %%F in ("%work%\reparse.txt") do if not "%%~zF"=="0" goto :bad_compare
for %%F in ("restored\*.txt") do if not "%%~nxF"=="%textname%" goto :bad_compare
for /d %%F in (restored\*) do if not "%%~nxF"=="nested" goto :bad_compare
for %%F in (restored\nested\*) do if not "%%~nxF"=="payload.bin" goto :bad_compare
"%SystemRoot%\System32\fc.exe" /b "%corpus%\%textname%" "restored\%textname%" >nul || goto :bad_compare
"%SystemRoot%\System32\fc.exe" /b "%corpus%\nested\payload.bin" "restored\nested\payload.bin" >nul || goto :bad_compare
powershell.exe -NoProfile -NonInteractive -Command ^
  "$ErrorActionPreference='Stop'; foreach ($name in @($env:textname,'nested/payload.bin')) { $expected=(Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path $env:corpus $name)).Hash; $actual=(Get-FileHash -Algorithm SHA256 -LiteralPath (Join-Path 'restored' $name)).Hash; Write-Output ('SHA-256 ' + $actual + ' ' + $name); if ($expected -ne $actual) { exit 1 } }" >>"%report%" 2>&1 || goto :bad_compare
>>"%report%" echo Restored U+D55C U+AE00.txt and nested/payload.bin match the source paths, bytes and SHA-256 hashes.
call :pass compare
exit /b 0
:bad_compare
call :blocked compare "extracted paths or bytes differ"
exit /b 0
:no_extract
>>"%report%" echo [%label%compare] SKIPPED: extraction failed
exit /b 0

:finish
if defined primary_partial goto :primary_partial
>>"%report%" echo %mode% created archive chain: PASS
if defined partial goto :partial
>>"%report%" echo %mode% archive workflow: PASS
popd
exit /b 0
:primary_partial
>>"%report%" echo %mode% created archive chain: PARTIAL
:partial
>>"%report%" echo %mode% archive workflow: PARTIAL
popd
exit /b 2
:smoke_failed
>>"%report%" echo Smoke control failed. Archive stages skipped.
goto :failed
:setup_failed
>>"%report%" echo Setup failed.
:failed
>>"%report%" echo %mode% archive workflow: FAIL
popd
exit /b 1
:usage
echo Usage: run-test.cmd [--native-reference on x86 or x64 Windows]
popd
exit /b 1

:process
>>"%report%" echo [%label%%1] 7za.exe %*
if "%mode%"=="Native" goto :native
"%runner%" --trace --process "%guest%" %* <nul >"%work%\%label%%1.stdout" 2>"%work%\%label%%1.stderr"
set "rc=%ERRORLEVEL%"
goto :captured
:native
"%guest%" %* <nul >"%work%\%label%%1.stdout" 2>"%work%\%label%%1.stderr"
set "rc=%ERRORLEVEL%"
:captured
>>"%report%" echo [%label%%1] exit=%rc% stdout=%trial%\%label%%1.stdout stderr=%trial%\%label%%1.stderr
>>"%report%" echo [%label%%1] stdout
type "%work%\%label%%1.stdout" >>"%report%"
>>"%report%" echo [%label%%1] stderr
type "%work%\%label%%1.stderr" >>"%report%"
if not "%rc%"=="0" goto :process_failure
if "%mode%"=="Native" exit /b 0
findstr /b /l /c:"stage=load status=pass" "%work%\%label%%1.stderr" >nul || goto :missing_trace
findstr /b /l /c:"stage=entry status=pass" "%work%\%label%%1.stderr" >nul || goto :missing_trace
exit /b 0
:process_failure
call :blocked %1 "nonzero process exit"
exit /b 1
:missing_trace
call :blocked %1 "missing successful load or entry trace"
exit /b 1

:pass
>>"%report%" echo [%label%%1] PASS
exit /b 0
:blocked
set "partial=1"
>>"%report%" echo [%label%%1] BLOCKED: %~2
exit /b 0

:control
"%runner%" "%kit%\%1-control.exe" <nul >"%work%\%1.stdout" 2>"%work%\%1.stderr"
set "rc=%ERRORLEVEL%"
>>"%report%" echo Control %1 exit=%rc%, expected 0 with stdout %2
type "%work%\%1.stdout" >>"%report%"
type "%work%\%1.stderr" >>"%report%"
if not "%rc%"=="0" goto :control_failed
for %%F in ("%work%\%1.stderr") do if not "%%~zF"=="0" goto :control_failed
>"%work%\expected.txt" echo %2
"%SystemRoot%\System32\fc.exe" /b "%work%\expected.txt" "%work%\%1.stdout" >nul 2>&1 || goto :control_failed
>>"%report%" echo PASS: %1 control returned %2.
exit /b 0
:control_failed
>>"%report%" echo FAIL: %1 control
exit /b 1
