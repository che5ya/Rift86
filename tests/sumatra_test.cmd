@echo off
setlocal EnableExtensions DisableDelayedExpansion
pushd "%~dp0" || exit /b 1
set "kit=%CD%"
set "report=%kit%\result.txt"
set "route=Rift86"
set "checks_failed="
if not "%~2"=="" goto :usage
if "%~1"=="" goto :start
if /i not "%~1"=="--native-reference" goto :usage
if /i not "%PROCESSOR_ARCHITECTURE%"=="AMD64" if /i not "%PROCESSOR_ARCHITECTURE%"=="x86" goto :usage
set "route=Native x86"
:start
type "%kit%\build-info.txt" >"%report%" || goto :leave
ver >>"%report%"
>>"%report%" echo Architecture: %PROCESSOR_ARCHITECTURE%
>>"%report%" echo Route: %route%
>>"%report%" echo Tabs: enabled
set "trial=sumatra-%RANDOM%-%RANDOM%"
>>"%report%" echo Test directory: %trial%
mkdir "%trial%" >>"%report%" 2>&1 || goto :setup
pushd "%trial%" || goto :setup
copy /y "%kit%\Rift86-pages.pdf" . >nul || goto :bad_trial
mkdir settings || goto :bad_trial
(
echo CheckForUpdates = false
echo RememberOpenedFiles = false
echo RememberStatePerDocument = false
echo RestoreSession = false
echo UseTabs = true
echo ShowToolbar = true
echo ShowStartPage = false
)>settings\SumatraPDF-settings.txt

if not "%route%"=="Rift86" goto :tls_native
"%kit%\rift86-run.exe" --trace --process nonexistent-rift86-control.exe <nul >missing.log 2>&1
set "control_rc=%ERRORLEVEL%"
type missing.log >>"%report%"
if "%control_rc%"=="1" (
    "%SystemRoot%\System32\findstr.exe" /x /l /c:"stage=load status=fail" missing.log >nul
    if not errorlevel 1 goto :missing_pass
)
>>"%report%" echo [missing-guest-control] FAIL
set "checks_failed=1"
goto :window
:missing_pass
>>"%report%" echo [missing-guest-control] PASS
:window
"%kit%\rift86-run.exe" --trace --process "%kit%\window-control.exe" <nul >>"%report%" 2>&1
if "%ERRORLEVEL%"=="42" goto :window_pass
>>"%report%" echo [window-control] FAIL
set "checks_failed=1"
goto :tls
:window_pass
>>"%report%" echo [window-control] PASS
:tls
"%kit%\rift86-run.exe" --trace --process "%kit%\tls-control.exe" <nul >>"%report%" 2>&1
goto :tls_result
:tls_native
"%kit%\tls-control.exe" <nul >>"%report%" 2>&1
:tls_result
set "control_rc=%ERRORLEVEL%"
if "%control_rc%"=="42" goto :tls_pass
>>"%report%" echo [tls-control] FAIL (exit=%control_rc%)
set "checks_failed=1"
goto :cfg
:tls_pass
>>"%report%" echo [tls-control] PASS (exit=42)

:cfg
if not "%route%"=="Rift86" goto :cfg_native
"%kit%\rift86-run.exe" --trace --process "%kit%\cfg-control.exe" <nul >>"%report%" 2>&1
goto :cfg_result
:cfg_native
"%kit%\cfg-control.exe" <nul >>"%report%" 2>&1
:cfg_result
set "control_rc=%ERRORLEVEL%"
if "%control_rc%"=="42" goto :cfg_pass
>>"%report%" echo [cfg-control] FAIL (exit=%control_rc%)
set "checks_failed=1"
goto :cfg_negative
:cfg_pass
>>"%report%" echo [cfg-control] PASS (exit=42)
:cfg_negative
if not "%route%"=="Rift86" goto :cmpxchg_native
"%kit%\rift86-run.exe" --trace --process "%kit%\cfg-reject.exe" <nul >cfg-reject.log 2>&1
set "control_rc=%ERRORLEVEL%"
type cfg-reject.log >>"%report%"
if "%control_rc%"=="1" (
    "%SystemRoot%\System32\findstr.exe" /l /c:"Guest execution: invalid CFG call target" cfg-reject.log >nul
    if not errorlevel 1 goto :cfg_negative_pass
)
>>"%report%" echo [cfg-invalid-target] FAIL
set "checks_failed=1"
goto :cmpxchg
:cfg_negative_pass
>>"%report%" echo [cfg-invalid-target] PASS

:cmpxchg
"%kit%\rift86-run.exe" --trace --process "%kit%\cmpxchg-control.exe" <nul >>"%report%" 2>&1
goto :cmpxchg_result
:cmpxchg_native
"%kit%\cmpxchg-control.exe" <nul >>"%report%" 2>&1
:cmpxchg_result
set "control_rc=%ERRORLEVEL%"
if "%control_rc%"=="42" goto :cmpxchg_pass
>>"%report%" echo [cmpxchg-control] FAIL (exit=%control_rc%)
set "checks_failed=1"
goto :library_search
:cmpxchg_pass
>>"%report%" echo [cmpxchg-control] PASS (exit=42)

:library_search
if "%route%"=="Native x86" goto :library_search_native
"%kit%\rift86-run.exe" --trace --process "%kit%\library-search-control.exe" <nul >>"%report%" 2>&1
goto :library_search_result
:library_search_native
"%kit%\library-search-control.exe" <nul >>"%report%" 2>&1
:library_search_result
set "control_rc=%ERRORLEVEL%"
if "%control_rc%"=="49" goto :library_search_pass
>>"%report%" echo [library-search-control] FAIL (exit=%control_rc%)
set "checks_failed=1"
goto :dynamic_tls
:library_search_pass
>>"%report%" echo [library-search-control] PASS (exit=49)

:dynamic_tls
if "%route%"=="Native x86" goto :dynamic_tls_native
"%kit%\rift86-run.exe" --trace --process "%kit%\dynamic-tls-control.exe" <nul >>"%report%" 2>&1
goto :dynamic_tls_result
:dynamic_tls_native
"%kit%\dynamic-tls-control.exe" <nul >>"%report%" 2>&1
:dynamic_tls_result
set "control_rc=%ERRORLEVEL%"
if "%control_rc%"=="49" goto :dynamic_tls_pass
>>"%report%" echo [dynamic-tls-control] FAIL (exit=%control_rc%)
set "checks_failed=1"
goto :heap
:dynamic_tls_pass
>>"%report%" echo [dynamic-tls-control] PASS (exit=49)

:heap
if "%route%"=="Native x86" goto :heap_native
"%kit%\rift86-run.exe" --trace --process "%kit%\heap-control.exe" <nul >>"%report%" 2>&1
goto :heap_result
:heap_native
"%kit%\heap-control.exe" <nul >>"%report%" 2>&1
:heap_result
set "control_rc=%ERRORLEVEL%"
if "%control_rc%"=="50" goto :heap_pass
>>"%report%" echo [heap-control] FAIL (exit=%control_rc%)
set "checks_failed=1"
goto :file_type
:heap_pass
>>"%report%" echo [heap-control] PASS (exit=50)

:file_type
if "%route%"=="Native x86" goto :file_type_native
"%kit%\rift86-run.exe" --trace --process "%kit%\file-type-control.exe" <nul >>"%report%" 2>&1
goto :file_type_result
:file_type_native
"%kit%\file-type-control.exe" <nul >>"%report%" 2>&1
:file_type_result
set "control_rc=%ERRORLEVEL%"
if "%control_rc%"=="49" goto :file_type_pass
>>"%report%" echo [file-type-control] FAIL (exit=%control_rc%)
set "checks_failed=1"
goto :string_type
:file_type_pass
>>"%report%" echo [file-type-control] PASS (exit=49)

:string_type
if "%route%"=="Native x86" goto :string_type_native
"%kit%\rift86-run.exe" --trace --process "%kit%\string-type-control.exe" <nul >>"%report%" 2>&1
goto :string_type_result
:string_type_native
"%kit%\string-type-control.exe" <nul >>"%report%" 2>&1
:string_type_result
set "control_rc=%ERRORLEVEL%"
if "%control_rc%"=="49" goto :string_type_pass
>>"%report%" echo [string-type-control] FAIL (exit=%control_rc%)
set "checks_failed=1"
goto :locale_map
:string_type_pass
>>"%report%" echo [string-type-control] PASS (exit=49)

:locale_map
if "%route%"=="Native x86" goto :locale_map_native
"%kit%\rift86-run.exe" --trace --process "%kit%\locale-map-control.exe" <nul >>"%report%" 2>&1
goto :locale_map_result
:locale_map_native
"%kit%\locale-map-control.exe" <nul >>"%report%" 2>&1
:locale_map_result
set "control_rc=%ERRORLEVEL%"
if "%control_rc%"=="49" goto :locale_map_pass
>>"%report%" echo [locale-map-control] FAIL (exit=%control_rc%)
set "checks_failed=1"
goto :x87
:locale_map_pass
>>"%report%" echo [locale-map-control] PASS (exit=49)

:x87
if "%route%"=="Native x86" goto :x87_native
"%kit%\rift86-run.exe" --trace --process "%kit%\x87-control.exe" <nul >>"%report%" 2>&1
goto :x87_result
:x87_native
"%kit%\x87-control.exe" <nul >>"%report%" 2>&1
:x87_result
set "control_rc=%ERRORLEVEL%"
if "%control_rc%"=="51" goto :x87_pass
>>"%report%" echo [x87-control] FAIL (exit=%control_rc%)
set "checks_failed=1"
goto :module_name
:x87_pass
>>"%report%" echo [x87-control] PASS (exit=51)

:module_name
if "%route%"=="Native x86" goto :module_name_native
"%kit%\rift86-run.exe" --trace --process "%kit%\module-name-control.exe" <nul >>"%report%" 2>&1
goto :module_name_result
:module_name_native
"%kit%\module-name-control.exe" <nul >>"%report%" 2>&1
:module_name_result
set "control_rc=%ERRORLEVEL%"
if "%control_rc%"=="49" goto :module_name_pass
>>"%report%" echo [module-name-control] FAIL (exit=%control_rc%)
set "checks_failed=1"
goto :slist
:module_name_pass
>>"%report%" echo [module-name-control] PASS (exit=49)

:slist
if "%route%"=="Native x86" goto :slist_native
"%kit%\rift86-run.exe" --trace --process "%kit%\slist-control.exe" <nul >>"%report%" 2>&1
goto :slist_result
:slist_native
"%kit%\slist-control.exe" <nul >>"%report%" 2>&1
:slist_result
set "control_rc=%ERRORLEVEL%"
if "%control_rc%"=="49" goto :slist_pass
>>"%report%" echo [slist-control] FAIL (exit=%control_rc%)
set "checks_failed=1"
goto :events
:slist_pass
>>"%report%" echo [slist-control] PASS (exit=49)

:events
for %%c in (named-event-control event-wait-control) do call :control %%c 52
call :control x87-stack-control 53
for %%c in (thread-control thread-static-tls-control) do call :control %%c 54
for %%c in (user-locale-control locale-compare-control system-directory-control) do call :control %%c 49
call :control temp-file-control 55
call :control registry-read-control 56
call :control full-path-control 49
call :control module-snapshot-control 57
call :control x87-integer-control 58
call :control x87-arithmetic-control 59
call :control x87-stack-ops-control 60
call :control x87-log-control 61
call :control x87-round-control 62
call :control gdiplus-startup-control 63
call :control gdiplus-drawing-control 64
call :control file-metadata-control 65
call :control calendar-control 49
call :control version-control 49
call :control gdi-pattern-control 66
call :control window-assets-control 49
call :control scrollbar-control 67
call :control menu-control 68
call :control gdiplus-path-control 69
call :control window-metrics-control 49
call :control toolbar-control 70
call :control class-cursor-control 71
call :control bitops-control 72
call :control x87-sqrt-control 73
call :control defer-control 74
call :control edit-modify-control 75
call :control window-style-control 76
call :control post-message-control 77
call :control network-path-control 78
call :control window-timer-control 79
call :control mapping-control 80
call :control mapped-dib-control 81

:obtain
"%SystemRoot%\System32\WindowsPowerShell\v1.0\powershell.exe" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File "%kit%\get-guest.ps1" >>"%report%" 2>&1
if errorlevel 1 goto :no_guest
if not "%route%"=="Rift86" goto :native
"%kit%\sumatra-driver.exe" --rift86 "%kit%\rift86-run.exe" "%CD%\SumatraPDF.exe" <nul >>"%report%" 2>&1
goto :driver_done
:native
"%kit%\sumatra-driver.exe" --native "%CD%\SumatraPDF.exe" <nul >>"%report%" 2>&1
:driver_done
set "rc=%ERRORLEVEL%"
>>"%report%" echo Driver exit: %rc%
if not "%rc%"=="0" goto :trial_done
if defined checks_failed set "rc=1"
goto :trial_done
:no_guest
>>"%report%" echo [open] SKIPPED (guest setup failed)
>>"%report%" echo SumatraPDF viewer: BLOCKED
set "rc=2"
goto :trial_done
:bad_trial
>>"%report%" echo Setup failed while preparing the trial directory.
set "rc=1"
:trial_done
popd
echo See result.txt for the test results.
popd
exit /b %rc%
:setup
>>"%report%" echo Setup failed while creating the trial directory.
:leave
popd
exit /b 1
:usage
popd
echo Usage: run-test.cmd [--native-reference]
exit /b 1

:control
if "%route%"=="Native x86" goto :control_native
"%kit%\rift86-run.exe" --trace --process "%kit%\%~1.exe" <nul >>"%report%" 2>&1
goto :control_result
:control_native
"%kit%\%~1.exe" <nul >>"%report%" 2>&1
:control_result
set "control_rc=%ERRORLEVEL%"
if "%control_rc%"=="%~2" goto :control_pass
>>"%report%" echo [%~1] FAIL (exit=%control_rc%)
set "checks_failed=1"
exit /b 0
:control_pass
>>"%report%" echo [%~1] PASS (exit=%control_rc%)
exit /b 0
