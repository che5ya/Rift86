@echo off
setlocal EnableExtensions DisableDelayedExpansion
set "report=%~dp0sumatra-ui-check.txt"
pushd "%~dp0" || exit /b 1
type "build-info.txt" >"%report%"
ver >>"%report%"
>>"%report%" echo Architecture: %PROCESSOR_ARCHITECTURE%
set "trial=SumatraPDF-check-%RANDOM%-%RANDOM%"
mkdir "%trial%" || goto :failure
pushd "%trial%" || goto :failure
mkdir settings || goto :prepare_failed
copy /y "..\SumatraPDF-settings.txt" settings\SumatraPDF-settings.txt >nul || goto :prepare_failed
copy /y "..\SumatraPDF\Rift86-pages.pdf" . >nul || goto :prepare_failed
if exist "..\SumatraPDF\SumatraPDF.exe" copy /y "..\SumatraPDF\SumatraPDF.exe" . >nul
powershell.exe -NoLogo -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "%~dp0sumatra_release.ps1" >>"%report%" 2>&1
if errorlevel 1 goto :prepare_failed
"%~dp0sumatra-driver.exe" --rift86 "%~dp0rift86-run.exe" "%CD%\SumatraPDF.exe" <nul >>"%report%" 2>&1
set "status=%ERRORLEVEL%"
popd
goto :done

:prepare_failed
popd
:failure
>>"%report%" echo SumatraPDF check: setup failed
set "status=1"
:done
popd
echo Report: "%report%"
pause
exit /b %status%
