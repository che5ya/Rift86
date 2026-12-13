@echo off
setlocal EnableExtensions DisableDelayedExpansion
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSROOT=%%i"
call "%VSROOT%\Common7\Tools\VsDevCmd.bat" -arch=x64 -host_arch=x64 || exit /b 1
set "CC=%ProgramFiles%\LLVM\bin\clang-cl.exe"
if not exist "%~dp0..\build\" mkdir "%~dp0..\build" || exit /b 1
pushd "%~dp0..\build" || exit /b 1
call :compile %1
set "rc=%ERRORLEVEL%"
popd
exit /b %rc%

:compile
"%CC%" --target=x86_64-pc-windows-msvc /nologo /std:c11 /O2 /MT /LD /DRIFT86_BUILD_DLL ..\src\win86_adapter.c ..\src\rift86.c ..\src\rift86_decode.c ..\src\rift86_data.c ..\src\rift86_alu.c ..\src\rift86_x87.c ..\src\rift86_x87_math.c ..\src\rift86_x87_log.c ..\src\rift86_x87_stack.c /link /OUT:x86_emu.dll /IMPLIB:x86_emu.lib || exit /b 1
"%CC%" --target=x86_64-pc-windows-msvc /nologo /std:c11 /O2 /MT ..\src\run_pe.c ..\src\runner_cli.c ..\src\runner_imports.c ..\src\process_clipboard.c ..\src\window_file_dialog.c ..\src\window_modal.c ..\src\window_modal_items.c ..\src\window_dialog_template.c ..\src\import_catalog.c ..\src\process.c ..\src\process_args.c ..\src\process_user.c ..\src\crt_bridge.c ..\src\msvcp60_bridge.c ..\src\msvcp60_string.c ..\src\crt_memory.c ..\src\crt_sort.c ..\src\crt_scan.c ..\src\crt_stdio.c ..\src\platform_bridge.c ..\src\platform_system.c ..\src\platform_environment.c ..\src\platform_file.c ..\src\platform_file_meta.c ..\src\platform_host.c ..\src\platform_disk.c ..\src\platform_mutate.c ..\src\platform_temp.c ..\src\process_system.c ..\src\process_token.c ..\src\process_registry.c ..\src\process_snapshot.c ..\src\process_event.c ..\src\process_thread.c ..\src\process_thread_api.c ..\src\thread_host.c ..\src\thread_memory.c ..\src\event_host.c ..\src\process_gui.c ..\src\process_gdiplus.c ..\src\window_gdiplus.c ..\src\window_gdiplus_paths.c ..\src\window_gdiplus_path_data.c ..\src\process_startup.c ..\src\process_shell.c ..\src\process_shell_string.c ..\src\process_shell_disk.c ..\src\process_lstring.c ..\src\process_locale.c ..\src\process_nls.c ..\src\process_format.c ..\src\process_ini.c ..\src\process_ini_file.c ..\src\process_monitor.c ..\src\process_icons.c ..\src\process_folder.c ..\src\process_text_unicode.c ..\src\process_local.c ..\src\platform_path.c ..\src\process_lookup.c ..\src\process_mapping.c ..\src\process_codepage.c ..\src\process_console.c ..\src\process_time.c ..\src\process_kernel.c ..\src\process_find.c ..\src\process_find_host.c ..\src\pe_resources.c ..\src\pe_config.c ..\src\pe_tls.c ..\src\pe32.c ..\src\process_resource.c ..\src\pe_imports.c ..\src\pe_reloc.c ..\src\file_bridge.c ..\src\file_host.c ..\src\window_bridge.c ..\src\window_menu.c ..\src\window_menu_items.c ..\src\window_menu_info.c ..\src\window_host.c ..\src\window_instance.c ..\src\window_input.c ..\src\window_default.c ..\src\window_controls.c ..\src\window_toolbar.c ..\src\window_toolbar_button.c ..\src\window_edit.c ..\src\window_tab.c ..\src\window_dialog_item.c ..\src\window_geometry.c ..\src\window_layout.c ..\src\window_queue.c ..\src\window_post.c ..\src\window_timer.c ..\src\window_gdi.c ..\src\window_gdi_paint.c ..\src\window_paint_dc.c ..\src\window_gdi_font.c ..\src\window_font_enum.c ..\src\window_gdi_images.c ..\src\window_gdi_icons.c ..\src\window_dib.c ..\src\variant_bridge.c ..\src\bstr_bridge.c x86_emu.lib user32.lib ole32.lib comctl32.lib comdlg32.lib gdi32.lib shlwapi.lib bcrypt.lib advapi32.lib /link /OUT:rift86-run.exe || exit /b 1
if /i "%~1"=="notepad2" (
  "%CC%" --target=x86_64-pc-windows-msvc /nologo /std:c11 /O2 /MT ..\tests\test_window_input.c ..\src\window_host.c /I..\src user32.lib comctl32.lib /link /OUT:test-window-input.exe || exit /b 1
  "%CC%" --target=x86_64-pc-windows-msvc /nologo /std:c11 /O2 /MT ..\tests\test_window_instances.c ..\src\window_bridge.c ..\src\window_menu.c ..\src\window_menu_items.c ..\src\window_menu_info.c ..\src\window_host.c ..\src\window_instance.c ..\src\window_input.c ..\src\window_default.c ..\src\window_controls.c ..\src\window_toolbar.c ..\src\window_toolbar_button.c ..\src\window_edit.c ..\src\window_tab.c ..\src\window_dialog_item.c ..\src\window_geometry.c ..\src\window_layout.c ..\src\window_queue.c ..\src\window_post.c ..\src\window_timer.c ..\src\window_gdi.c ..\src\window_gdi_paint.c ..\src\window_paint_dc.c ..\src\window_gdi_font.c ..\src\window_font_enum.c ..\src\window_gdi_images.c ..\src\window_gdi_icons.c ..\src\window_dib.c ..\src\process.c ..\src\process_mapping.c ..\src\process_icons.c ..\src\pe_resources.c ..\src\import_catalog.c /I..\src user32.lib gdi32.lib comctl32.lib /link /OUT:test-window-instances.exe || exit /b 1
  "%CC%" --target=x86_64-pc-windows-msvc /nologo /std:c11 /O2 /MT ..\tests\notepad2_driver.c user32.lib gdi32.lib /link /OUT:notepad2-driver.exe || exit /b 1
)
if /i "%~1"=="sumatra" (
  "%CC%" --target=x86_64-pc-windows-msvc /nologo /std:c11 /O2 /MT ..\tests\sumatra_driver.c ..\tests\sumatra_desktop.c user32.lib gdi32.lib oleacc.lib oleaut32.lib ole32.lib /link /OUT:sumatra-driver.exe || exit /b 1
)
for %%f in (rift86-run.exe x86_emu.dll) do (
  dumpbin /headers %%f | findstr /c:"machine (x64)" || exit /b 1
  dumpbin /dependents %%f || exit /b 1
)
exit /b 0
