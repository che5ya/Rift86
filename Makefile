CC ?= cc
CFLAGS ?= -O2
CPPFLAGS ?=
NATIVE_CC ?= $(CC)

engine := src/rift86.c
test_headers := src/rift86.h tests/add_fixture.h

.PHONY: test test-native
test: build/test_engine
	./build/test_engine

build/test_engine: tests/test_engine.c $(engine) $(test_headers) | build
	$(CC) $(CPPFLAGS) $(CFLAGS) -std=c99 -Wall -Wextra -Isrc tests/test_engine.c $(engine) $(LDFLAGS) -o $@

# On Linux with native IA-32 execution. No 32-bit C library is required.
test-native: build/native_i386
	./build/native_i386
	@echo "PASS: native i386 and interpreter observations match for all addition cases"

build/native_i386: tests/native_i386.S tests/native_compare.c $(engine) $(test_headers) | build
	$(NATIVE_CC) -m32 -std=c99 -O2 -Wall -Wextra -ffreestanding -fno-stack-protector -fno-pie \
	  -nostdlib -static -no-pie -Isrc tests/native_i386.S tests/native_compare.c $(engine) -o $@

build:
	mkdir -p $@
