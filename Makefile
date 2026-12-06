CC ?= cc
CFLAGS ?= -O2
CPPFLAGS ?=
NATIVE_CC ?= $(CC)
ARM_CC ?= armv7-w64-mingw32-clang
PYTHON ?= python3

engine := src/rift86.c src/rift86_decode.c
test_headers := src/rift86.h src/rift86_internal.h tests/add_fixture.h

adapter_headers := src/win86_adapter.h src/x86emul.h src/rift86.h src/rift86_internal.h
adapter_library := build/libx86_emu.so
pe_sources := src/pe32.c src/pe_imports.c src/pe_reloc.c
pe_headers := src/pe32.h src/pe_bytes.h src/pe_imports.h src/pe_reloc.h \
              src/file_imports.h src/window_imports.h src/oleaut_imports.h
runner_sources := src/run_pe.c $(pe_sources) src/file_bridge.c src/file_host.c \
                  src/window_bridge.c src/window_host.c src/variant_bridge.c src/bstr_bridge.c
runner_headers := $(pe_headers) src/file_bridge.h src/file_host.h src/window_bridge.h \
                  src/window_host.h src/variant_bridge.h src/bstr_bridge.h $(adapter_headers)

.PHONY: test test-native adapter adapter-arm runner runner-arm device-file-test windows-file-reference
.PHONY: device-window-test windows-window-reference device-sevenzip-test
test: build/test_engine build/test_win86_adapter build/test_callbacks build/rift86-run \
      build/test_pe_mapping build/test_bstr_free
	./build/test_engine
	./build/test_win86_adapter
	./build/test_callbacks
	./build/test_bstr_free
	$(PYTHON) tests/test_pe_cli.py build/rift86-run build/test_pe_mapping
	$(PYTHON) -B tests/test_file_cli.py build/rift86-run
	$(PYTHON) -B tests/test_window_cli.py build/rift86-run
	$(PYTHON) -B tests/test_variant_cli.py build/rift86-run
	$(PYTHON) -B tests/test_bstr_cli.py build/rift86-run
	$(PYTHON) -B tests/test_sysfree_cli.py build/rift86-run

adapter: $(adapter_library)

runner: build/rift86-run

build/rift86-run: $(runner_sources) $(runner_headers) $(adapter_library) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc $(runner_sources) \
	  -Lbuild -lx86_emu -Wl,-rpath,'$$ORIGIN' $(LDFLAGS) -o $@

build/test_pe_mapping: tests/test_pe_mapping.c $(pe_sources) $(pe_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc tests/test_pe_mapping.c \
	  $(pe_sources) $(LDFLAGS) -o $@

build/test_bstr_free: tests/test_bstr_free.c src/bstr_bridge.c src/bstr_bridge.h src/pe32.h src/pe_bytes.h | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc tests/test_bstr_free.c \
	  src/bstr_bridge.c $(LDFLAGS) -o $@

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

device-sevenzip-test: runner-arm
	$(PYTHON) -B tests/package_sevenzip_test.py --extra-dir "$(SEVENZIP_DIR)" \
	  --source "$(SEVENZIP_SOURCE)" --device $(ARM_CC)

build/rift86-run.exe: $(runner_sources) $(runner_headers) build/libx86_emu.dll.a | build
	$(ARM_CC) $(CPPFLAGS) $(CFLAGS) -std=c11 -Wall -Wextra -Isrc $(runner_sources) \
	  -Lbuild -lx86_emu -luser32 -Wl,--subsystem,console:6.03 -o $@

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
