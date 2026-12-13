@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "settings=SumatraPDF-desktop-settings.txt"
set "mode=--desktop"
set "samples=1"
if /i "%~1"=="--performance" (
    set "settings=SumatraPDF-settings.txt"
    set "mode="
    set "samples=3"
    shift /1
)
if /i "%~1"=="--options" (
    set "mode=--options"
    shift /1
)
set "report=%~dp0sumatra-ui-check.txt"
pushd "%~dp0" || exit /b 1
type "build-info.txt" >"%report%"
ver >>"%report%"
>>"%report%" echo Architecture: %PROCESSOR_ARCHITECTURE%
pushd "%~dp0SumatraPDF" || goto :failure
powershell.exe -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "%~dp0sumatra_release.ps1" >>"%report%" 2>&1
set "status=%ERRORLEVEL%"
popd
if not "%status%"=="0" goto :failure
set "trial=SumatraPDF-check-%RANDOM%-%RANDOM%"
mkdir "%trial%" || goto :failure
set "passed=0"
for /L %%S in (1,1,%samples%) do (
    call :sample %%S
    if not errorlevel 1 set /a passed+=1
)
>>"%report%" echo Samples: passed=%passed% total=%samples%
set "status=0"
if not "%passed%"=="%samples%" set "status=2"
goto :done

:sample
>>"%report%" echo [sample-%~1] BEGIN
set "sample=%trial%\sample-%~1"
mkdir "%sample%" || goto :sample_failed
pushd "%sample%" || goto :sample_failed
mkdir settings || goto :prepare_failed
copy /y "%~dp0%settings%" settings\SumatraPDF-settings.txt >nul || goto :prepare_failed
copy /y "%~dp0SumatraPDF\Rift86-pages.pdf" . >nul || goto :prepare_failed
if defined mode copy /y "%~dp0SumatraPDF\Rift86-opened.pdf" . >nul || goto :prepare_failed
copy /y "%~dp0SumatraPDF\SumatraPDF.exe" . >nul || goto :prepare_failed
"%~dp0sumatra-driver.exe" %mode% --rift86 "%~dp0rift86-run.exe" "%CD%\SumatraPDF.exe" <nul >>"%report%" 2>&1
set "driver_status=%ERRORLEVEL%"
popd
>>"%report%" echo [sample-%~1] exit=%driver_status%
exit /b %driver_status%

:prepare_failed
popd
:sample_failed
>>"%report%" echo [sample-%~1] setup failed
exit /b 1

:failure
>>"%report%" echo SumatraPDF check: setup failed
set "status=1"
:done
popd
echo Report: "%report%"
if /i not "%~1"=="--no-pause" pause
exit /b %status%
