CC ?= cc
CFLAGS ?= -O2
CPPFLAGS ?=
NATIVE_CC ?= $(CC)
ARM_CC ?= armv7-w64-mingw32-clang
PYTHON ?= python3

engine := src/rift86.c src/rift86_decode.c src/rift86_data.c src/rift86_alu.c src/rift86_x87.c src/rift86_x87_math.c src/rift86_x87_log.c src/rift86_x87_stack.c
engine_headers := src/rift86.h src/rift86_internal.h src/rift86_x87.h src/rift86_x87_math.h
test_headers := $(engine_headers) tests/add_fixture.h

adapter_headers := src/win86_adapter.h src/x86emul.h $(engine_headers)
adapter_library := build/libx86_emu.so
pe_sources := src/pe_resources.c src/pe_config.c src/pe_tls.c src/import_catalog.c src/pe32.c src/pe_imports.c src/pe_reloc.c
pe_headers := src/pe_resources.h src/pe_config.h src/pe_tls.h src/notepad2_imports.inc src/sumatra_imports.inc src/import_catalog.h src/pe32.h src/pe_bytes.h src/pe_imports.h src/pe_reloc.h \
              src/file_imports.h src/window_imports.h src/oleaut_imports.h
process_sources := src/process.c src/process_args.c src/process_user.c src/crt_bridge.c src/msvcp60_bridge.c src/msvcp60_string.c \
                   src/crt_memory.c src/crt_sort.c src/crt_scan.c src/crt_stdio.c src/platform_bridge.c src/platform_system.c src/platform_environment.c \
                   src/platform_file.c src/platform_file_meta.c src/platform_host.c src/platform_path.c src/platform_disk.c src/platform_mutate.c src/platform_temp.c \
                   src/process_lookup.c src/process_mapping.c src/process_codepage.c src/process_system.c src/process_time.c src/process_console.c src/process_kernel.c \
                   src/process_find.c src/process_find_host.c src/process_token.c src/process_event.c src/event_host.c src/process_gui.c src/process_resource.c src/process_startup.c \
                   src/process_gdiplus.c src/window_gdiplus.c src/window_gdiplus_paths.c src/window_gdiplus_path_data.c \
                   src/process_shell.c src/process_shell_string.c src/process_shell_disk.c src/process_local.c src/process_clipboard.c \
                   src/process_format.c src/process_lstring.c src/process_locale.c src/process_nls.c src/process_ini.c src/process_ini_file.c \
                   src/process_monitor.c src/process_icons.c src/process_folder.c src/process_text_unicode.c \
                   src/process_thread.c src/process_thread_api.c src/thread_host.c src/thread_memory.c src/process_registry.c src/process_snapshot.c
runner_sources := src/runner_cli.c src/run_pe.c src/runner_imports.c $(process_sources) $(pe_sources) src/file_bridge.c src/file_host.c src/window_file_dialog.c src/window_modal.c src/window_modal_items.c src/window_dialog_template.c \
                  src/window_bridge.c src/window_menu.c src/window_menu_items.c src/window_menu_info.c src/window_host.c src/window_instance.c src/window_input.c src/window_default.c src/window_controls.c src/window_toolbar.c src/window_toolbar_button.c src/window_edit.c src/window_tab.c src/window_dialog_item.c src/window_geometry.c src/window_layout.c src/window_queue.c src/window_post.c src/window_timer.c src/window_gdi.c src/window_gdi_paint.c src/window_paint_dc.c src/window_gdi_font.c src/window_font_enum.c src/window_gdi_images.c src/window_gdi_icons.c src/window_dib.c src/variant_bridge.c src/bstr_bridge.c
process_headers := src/process.h src/process_user.h src/crt_bridge.h src/crt_internal.h src/msvcp60_string.h src/platform_bridge.h \
                   src/platform_internal.h src/platform_disk_internal.h src/process_system.h src/process_token.h src/process_kernel.h src/process_console.h src/process_gui.h src/process_resource.h src/process_startup.h src/process_shell.h src/process_shell_string.h src/process_shell_disk.h src/process_local.h src/process_format.h src/process_lstring.h src/process_locale.h src/process_ini.h src/process_ini_file.h src/process_icons.h src/process_monitor.h src/process_folder.h src/process_text_unicode.h src/process_find.h src/process_find_host.h \
                   src/platform_handles.h src/platform_host.h src/platform_path.h src/process_lookup.h src/process_mapping.h src/process_event.h src/event_host.h src/platform_apis.inc src/runner_cli.h src/runner_imports.h
runner_headers := $(process_headers) $(pe_headers) src/process_nls.h src/file_bridge.h src/file_host.h src/window_bridge.h \
                  src/process_thread.h src/process_thread_internal.h src/thread_host.h src/thread_memory.h src/process_registry.h src/process_snapshot.h \
                  src/window_internal.h src/window_toolbar.h src/window_menu.h src/window_gdi.h src/window_gdi_internal.h src/window_host.h src/window_input_policy.h src/variant_bridge.h src/bstr_bridge.h \
                  src/process_gdiplus.h src/process_clipboard.h src/window_modal_internal.h src/window_dialog_template.h src/gdiplus_internal.h $(adapter_headers)

.PHONY: test test-native adapter adapter-arm runner runner-arm device-file-test windows-file-reference
.PHONY: device-window-test windows-window-reference device-sevenzip-test device-notepad2-test device-sumatra-test
test: build/test_engine build/test_win86_adapter build/test_callbacks build/rift86-run \
      build/test_pe_mapping build/test_bstr_free build/test_process_user build/test_crt_bridge build/test_platform_bridge \
      build/test_process_kernel build/test_process_console build/test_process_find build/test_process_time build/test_process_system build/test_process_token build/test_process_gui build/test_process_shell_disk \
      build/test_process_startup build/test_process_shell build/test_process_shell_string build/test_process_local \
      build/test_process_format build/test_process_lstring build/test_process_locale build/test_process_ini build/test_window_instances \
      build/test_process_icons build/test_process_monitor build/test_process_folder build/test_window_input
	./build/test_engine
	./build/test_win86_adapter
	./build/test_callbacks
	./build/test_bstr_free
	./build/test_process_user
	./build/test_crt_bridge
	./build/test_platform_bridge
	./build/test_process_kernel
	./build/test_process_console
	./build/test_process_find
	./build/test_process_time
	./build/test_process_system
	./build/test_process_token
	./build/test_process_gui
	./build/test_process_format
	./build/test_process_lstring
	./build/test_process_locale
	./build/test_process_ini
	./build/test_window_instances
	./build/test_window_input
	./build/test_process_icons
	./build/test_process_monitor
	./build/test_process_folder
	./build/test_process_startup
	./build/test_process_local
	./build/test_process_shell_disk
	./build/test_process_shell
	./build/test_process_shell_string
	$(PYTHON) -B tests/test_pe_cli.py build/rift86-run build/test_pe_mapping
	$(PYTHON) -B tests/test_pe_tls.py build/rift86-run
	$(PYTHON) -B tests/test_pe_cfg.py build/rift86-run
	$(PYTHON) -B tests/test_pe_cmpxchg.py build/rift86-run
	$(PYTHON) -B tests/test_pe_heap.py build/rift86-run
	$(PYTHON) -B tests/test_pe_events.py build/rift86-run
	$(PYTHON) -B tests/test_pe_threads.py build/rift86-run
	$(PYTHON) -B tests/test_pe_temp.py build/rift86-run
	$(PYTHON) -B tests/test_pe_registry.py build/rift86-run
	$(PYTHON) -B tests/test_pe_snapshot.py build/rift86-run
	$(PYTHON) -B tests/test_pe_x87.py build/rift86-run
	$(PYTHON) -B tests/test_pe_gdiplus.py build/rift86-run
	$(PYTHON) -B tests/test_pe_gdi_pattern.py build/rift86-run
	$(PYTHON) -B tests/test_pe_desktop_apis.py build/rift86-run
	$(PYTHON) -B tests/test_pe_modal.py build/rift86-run
	$(PYTHON) -B tests/test_pe_window_assets.py build/rift86-run
	$(PYTHON) -B tests/test_pe_scrollbar.py build/rift86-run
	$(PYTHON) -B tests/test_pe_menu.py build/rift86-run
	$(PYTHON) -B tests/test_pe_window_metrics.py build/rift86-run
	$(PYTHON) -B tests/test_pe_toolbar.py build/rift86-run
	$(PYTHON) -B tests/test_pe_class_cursor.py build/rift86-run
	$(PYTHON) -B tests/test_pe_bitops.py build/rift86-run
	$(PYTHON) -B tests/test_pe_defer.py build/rift86-run
	$(PYTHON) -B tests/test_pe_post_message.py build/rift86-run
	$(PYTHON) -B tests/test_pe_file_meta.py build/rift86-run
	$(PYTHON) -B tests/test_pe_dib.py build/rift86-run
	$(PYTHON) -B tests/test_pe_system_time.py build/rift86-run
	$(PYTHON) -B tests/test_pe_resources.py build/rift86-run
	$(PYTHON) -B tests/test_file_cli.py build/rift86-run
	$(PYTHON) -B tests/test_window_cli.py build/rift86-run
	$(PYTHON) -B tests/test_variant_cli.py build/rift86-run
	$(PYTHON) -B tests/test_bstr_cli.py build/rift86-run
	$(PYTHON) -B tests/test_sysfree_cli.py build/rift86-run
	$(PYTHON) -B tests/test_automation_cli.py build/rift86-run
	$(PYTHON) -B tests/test_process_lookup_cli.py build/rift86-run

adapter: $(adapter_library)

runner: build/rift86-run

build/rift86-run: $(runner_sources) $(runner_headers) $(adapter_library) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc $(runner_sources) \
	  -Lbuild -lx86_emu -pthread -Wl,-rpath,'$$ORIGIN' $(LDFLAGS) -o $@

build/test_pe_mapping: tests/test_pe_mapping.c $(pe_sources) $(pe_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc tests/test_pe_mapping.c \
	  $(pe_sources) $(LDFLAGS) -o $@

build/test_window_input: tests/test_window_input.c src/window_host.c src/window_host.h src/window_input_policy.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc $(filter %.c,$^) $(LDFLAGS) -o $@

build/test_window_instances: tests/test_window_instances.c src/window_instance.c src/window_input.c src/window_default.c src/window_controls.c src/window_toolbar.c src/window_toolbar_button.c src/window_edit.c src/window_tab.c src/window_dialog_item.c src/window_geometry.c src/window_layout.c src/window_queue.c src/window_post.c src/window_timer.c src/window_host.c src/window_bridge.c src/window_menu.c src/window_menu_items.c src/window_menu_info.c src/window_gdi.c src/window_gdi_paint.c src/window_paint_dc.c src/window_gdi_font.c src/window_font_enum.c src/window_gdi_images.c src/window_gdi_icons.c src/window_dib.c src/process.c src/process_mapping.c src/process_icons.c src/pe_resources.c src/import_catalog.c $(runner_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc $(filter %.c,$^) $(LDFLAGS) -o $@

build/test_bstr_free: tests/test_bstr_free.c src/bstr_bridge.c src/bstr_bridge.h src/pe32.h src/pe_bytes.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc tests/test_bstr_free.c \
	  src/bstr_bridge.c $(LDFLAGS) -o $@

build/test_process_console: tests/test_process_console.c src/process_console.c src/process.c $(process_headers) $(adapter_library) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc $(filter %.c,$^) \
	  -Lbuild -lx86_emu -Wl,-rpath,'$$ORIGIN' $(LDFLAGS) -o $@

build/test_process_kernel: tests/test_process_kernel.c src/process_kernel.c
build/test_process_find: src/process_find.c src/process_find_host.c
build/test_process_folder: src/process_folder.c
build/test_process_ini: src/process_ini.c src/process_ini_file.c
build/test_process_locale: src/process_locale.c src/process_nls.c src/process_nls.h
build/test_process_shell_disk: src/process_shell_disk.c src/process_local.c
build/test_process_folder build/test_process_ini build/test_process_locale build/test_process_shell_disk build/test_process_system build/test_process_time build/test_process_find build/test_process_kernel build/test_platform_bridge: build/%: tests/%.c $(filter src/platform%.c,$(process_sources)) src/process_system.c src/process_time.c src/file_bridge.c \
                            src/file_host.c src/process.c src/process_args.c src/import_catalog.c $(process_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc $(filter %.c,$^) $(LDFLAGS) -o $@

build/test_process_token: tests/test_process_token.c src/process_token.c src/process.c src/import_catalog.c $(process_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc $(filter %.c,$^) $(LDFLAGS) -o $@

build/test_process_gui: tests/test_process_gui.c src/process_gui.c src/process.c src/import_catalog.c $(process_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc $(filter %.c,$^) $(LDFLAGS) -o $@

build/test_process_startup: tests/test_process_startup.c src/process_startup.c src/process.c src/platform_host.c $(process_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc $(filter %.c,$^) -pthread $(LDFLAGS) -o $@

build/test_process_monitor: tests/test_process_monitor.c src/process_monitor.c
build/test_process_icons: tests/test_process_icons.c src/process_icons.c src/pe_resources.c
build/test_process_shell: tests/test_process_shell.c src/process_shell.c src/process_shell_string.c
build/test_process_shell_string: tests/test_process_shell_string.c src/process_shell_string.c
build/test_process_local: tests/test_process_local.c src/process_local.c
build/test_process_format: tests/test_process_format.c src/process_format.c
build/test_process_lstring: tests/test_process_lstring.c src/process_lstring.c
build/test_process_monitor build/test_process_icons build/test_process_format build/test_process_lstring build/test_process_shell build/test_process_shell_string build/test_process_local: src/process.c $(process_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc $(filter %.c,$^) $(LDFLAGS) -o $@

build/test_process_user: tests/test_process_user.c src/process.c src/process_user.c src/process.h src/process_user.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc $(filter %.c,$^) $(LDFLAGS) -o $@

build/test_crt_bridge: tests/test_crt_bridge.c src/process.c src/process_args.c src/crt_bridge.c \
                       src/crt_memory.c src/crt_sort.c src/crt_scan.c src/crt_stdio.c src/process_codepage.c src/process.h src/crt_bridge.h $(adapter_library) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc $(filter %.c,$^) \
	  -Lbuild -lx86_emu -Wl,-rpath,'$$ORIGIN' $(LDFLAGS) -o $@

# PE32/ARMNT for Windows 8.1. LLVM-MinGW must be on PATH (or set ARM_CC).
adapter-arm: build/x86_emu.dll build/libx86_emu.dll.a

runner-arm: build/rift86-run.exe

device-file-test: runner-arm
	$(PYTHON) -B tests/package_file_test.py $(ARM_CC)

windows-file-reference: | build
	$(PYTHON) -B tests/package_file_test.py --windows-reference

device-window-test: runner-arm
	$(PYTHON) -B tests/package_window_test.py --device $(ARM_CC)

windows-window-reference: | build
	$(PYTHON) -B tests/package_window_test.py --windows-reference

device-notepad2-test: runner-arm build/notepad2-driver.exe
	$(PYTHON) -B tests/package_notepad2_test.py $(if $(NOTEPAD2_EXE),--upstream-exe "$(NOTEPAD2_EXE)",--upstream "$(NOTEPAD2_ARCHIVE)") --device $(ARM_CC)

build/notepad2-driver.exe: tests/notepad2_driver.c | build
	$(ARM_CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra $< -municode -luser32 -lgdi32 \
	  -Wl,--subsystem,console:6.03 -o $@

device-sumatra-test: runner-arm build/sumatra-driver.exe
	$(PYTHON) -B tests/package_sumatra_test.py --device $(ARM_CC)

build/sumatra-driver.exe: tests/sumatra_driver.c tests/sumatra_desktop.c tests/sumatra_desktop.h | build
	$(ARM_CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra $(filter %.c,$^) -municode -luser32 -lgdi32 -loleacc -loleaut32 -lole32 \
	  -Wl,--subsystem,console:6.03 -o $@

device-sevenzip-test: runner-arm
	$(PYTHON) -B tests/package_sevenzip_test.py --extra-dir "$(SEVENZIP_DIR)" \
	  --source "$(SEVENZIP_SOURCE)" --device $(ARM_CC)

build/rift86-run.exe: $(runner_sources) $(runner_headers) build/libx86_emu.dll.a | build
	$(ARM_CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra $(runner_sources) \
	  -Lbuild -lx86_emu -luser32 -lole32 -lcomctl32 -lcomdlg32 -lgdi32 -lshlwapi -lbcrypt -ladvapi32 -municode -Wl,--subsystem,console:6.03 -o $@

build/x86_emu.dll build/libx86_emu.dll.a &: src/win86_adapter.c $(engine) $(adapter_headers) | build
	$(ARM_CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -DRIFT86_BUILD_DLL \
	  -shared src/win86_adapter.c $(engine) -Wl,--subsystem,windows:6.03 \
	  -Wl,--out-implib,build/libx86_emu.dll.a -o build/x86_emu.dll

$(adapter_library): src/win86_adapter.c $(engine) $(adapter_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -fPIC -shared -Isrc \
	  src/win86_adapter.c $(engine) $(LDFLAGS) -Wl,-z,defs -o $@

build/test_win86_adapter build/test_callbacks: build/%: tests/%.c $(adapter_library) $(adapter_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc $< \
	  -Lbuild -lx86_emu -pthread -Wl,-rpath,'$$ORIGIN' $(LDFLAGS) -o $@

build/test_engine: tests/test_engine.c $(engine) $(test_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Isrc tests/test_engine.c $(engine) $(LDFLAGS) -o $@

# On Linux with native IA-32 execution. No 32-bit C library is required.
test-native: build/native_i386
	./build/native_i386
	@echo "PASS: native i386 and interpreter observations match for addition and stdcall"

build/native_i386: tests/native_i386.S tests/native_compare.c $(engine) $(test_headers) | build
	$(NATIVE_CC) -m32 -std=c99 -O2 -Wall -Wextra -ffreestanding -fno-stack-protector -fno-pie \
	  -nostdlib -static -no-pie -Isrc tests/native_i386.S tests/native_compare.c $(engine) -o $@

build:
	mkdir -p $@

.PHONY: test-sevenzip-workflow
test-sevenzip-workflow: runner
	$(PYTHON) -B tests/test_sevenzip_workflow.py --runner build/rift86-run --guest "$(SEVENZIP_DIR)/7za.exe"
