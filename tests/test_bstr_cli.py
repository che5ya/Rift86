"""Exercise BSTR allocation through i386 PE imports and guest pointer reads."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import BASE, call_import, load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, OPTIONAL, SECTIONS, return_value
from test_variant_cli import DEST, SOURCE, oleaut_fixture
from test_window_cli import guard, mov

SUCCESS = 45
PTR = DEST
# Three requested UTF-16 units: Han, embedded U+0000, Geul. The fourth unit
# is nonzero and must be ignored in favor of the allocator's terminator.
SOURCE_BYTES = struct.pack("<8H", 0xd55c, 0, 0xae00, 0x58, 0, 0, 0, 0)


def _alloc(length, source=va(SOURCE)):
    # BSTR __stdcall SysAllocStringLen(source, length_in_UTF16_units).
    return push(length) + push(source) + call_import(0)


def _field(slot, displacement):
    # Reload the BSTR value and read a complete DWORD in its allocated range.
    read = b"\x8b\x00" if displacement == 0 else b"\x8b\x40" + struct.pack("b", displacement)
    return load_eax(slot) + read


def _bstr_image(code, symbol=4):
    # OLEAUT32 single-slot import and two 16-byte scratch regions, shared with
    # the VariantCopy fixture. Guest strings are encoded explicitly as UTF-16LE.
    return oleaut_fixture(code, SOURCE_BYTES, bytes(16), symbol=symbol)


def bstr_fixture():
    """Native-safe positive control: success exits only after observing the BSTR."""
    code = _alloc(3) + guard(0, 1, nonzero=True) + store_eax(PTR)
    code += mov(0) + store_eax(SOURCE)  # Mutating the source must not change the copy.
    code += _field(PTR, -4) + guard(6, 2)  # Byte length, excludes the trailing NUL.
    code += _field(PTR, 0) + guard(0x0000d55c, 3)
    code += _field(PTR, 4) + guard(0x0000ae00, 4)  # Third unit + allocator's NUL.
    return _bstr_image(code + return_value(SUCCESS))


# U+0100 starts with a zero byte in UTF-16LE; it is not a terminator. The
# U+AE00 following the first zero code unit must not become part of the BSTR.
TERMINATED = struct.pack("<8H", 0x0100, 0xd55c, 0x0041, 0, 0xae00, 0, 0, 0)
SYSALLOC_SUCCESS = 46


def _sysalloc(source):
    return push(source) + call_import(0)  # BSTR __stdcall SysAllocString(source).


def sysalloc_fixture():
    """Native-safe ordinal 2 control for NULL, empty and terminated UTF-16."""
    code = _sysalloc(0) + guard(0, 1)
    code += _sysalloc(va(SOURCE) + 6) + guard(0, 2, nonzero=True) + store_eax(PTR)
    code += _field(PTR, -4) + guard(0, 3)

    code += _sysalloc(va(SOURCE)) + guard(0, 4, nonzero=True) + store_eax(PTR)
    code += mov(0) + store_eax(SOURCE)
    code += _field(PTR, -4) + guard(6, 5)
    code += _field(PTR, 0) + guard(0xd55c0100, 6)
    code += _field(PTR, 4) + guard(0x00000041, 7)  # Third unit plus terminator.
    return oleaut_fixture(code + return_value(SYSALLOC_SUCCESS), TERMINATED, bytes(16), symbol=2)


class BstrTests(unittest.TestCase):
    def invoke(self, image):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, "bstr-control.exe")
            path.write_bytes(image)
            return subprocess.run([runner, str(path)], cwd=directory, capture_output=True,
                                  text=True, check=False, timeout=5)

    def assert_pass(self, image, expected=SUCCESS):
        run = self.invoke(image)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, f"{expected}\n")
        self.assertEqual(run.stderr, "")

    def test_ordinal_copy_and_termination(self):
        self.assert_pass(bstr_fixture())

    def test_sysalloc_null_empty_and_copy(self):
        self.assert_pass(sysalloc_fixture(), SYSALLOC_SUCCESS)

    def test_sysalloc_unaligned_source_by_name(self):
        # A complete UTF-16 string at an odd byte offset. Ignore trailing bytes.
        source = b"x" + struct.pack("<2H", 0xc548, 0) + b"y" * 11
        code = _sysalloc(va(SOURCE) + 1) + guard(0, 1, nonzero=True) + store_eax(PTR)
        code += _field(PTR, -4) + guard(2, 2) + _field(PTR, 0) + guard(0xc548, 3)
        image = oleaut_fixture(code + return_value(SYSALLOC_SUCCESS), source, bytes(16),
                               symbol="SysAllocString")
        self.assert_pass(image, SYSALLOC_SUCCESS)

    def test_sysalloc_at_end_of_guest_memory(self):
        # This test image has a 0x3000-byte image, 64 KiB heap, and 64 KiB stack.
        # A live return address of 0xffffffff occupies the last four bytes.
        end = BASE + 0x3000 + 0x10000 + 0x10000
        for start, fault in [(end - 1, end - 1), (end - 2, end)]:
            with self.subTest(start=start):
                image = oleaut_fixture(_sysalloc(start) + b"\xc3", TERMINATED, bytes(16), symbol=2)
                run = self.invoke(image)
                self.assertGreater(run.returncode, 0)
                self.assertIn("guest memory fault", run.stderr.lower())
                self.assertIn(f"0x{fault:08x}", run.stderr.lower())

    def test_sysalloc_heap_capacity(self):
        # A 64 KiB arena fits a four-byte prefix, 32765 units, and the NUL.
        # Skip the first unit after the failure to request exactly that capacity.
        limit = (0x10000 - 6) // 2
        src = va(0x200)
        code = _sysalloc(src) + guard(0, 1)
        code += _sysalloc(src + 2) + guard(0, 2, nonzero=True) + store_eax(PTR)
        code += _field(PTR, -4) + guard(2 * limit, 3)
        image = oleaut_fixture(code + return_value(SYSALLOC_SUCCESS), TERMINATED, bytes(16), symbol=2)

        # Append the terminated string to the .data section in the input PE.
        string = b"A\x00" * (limit + 1) + b"\0\0"
        size = 0x200 + len(string)
        raw_size = (size + 0x1ff) & ~0x1ff
        image.extend(string)
        image.extend(bytes(DATA_RAW + raw_size - len(image)))
        struct.pack_into("<I", image, SECTIONS + 40 + 8, size)
        struct.pack_into("<I", image, SECTIONS + 40 + 16, raw_size)
        struct.pack_into("<I", image, OPTIONAL + 8, raw_size)
        struct.pack_into("<I", image, OPTIONAL + 56, (DATA_RVA + size + 0xfff) & ~0xfff)
        self.assert_pass(image, SYSALLOC_SUCCESS)

    def test_empty_and_null_source(self):
        for length, src in [(0, va(SOURCE)), (0, 0), (3, 0)]:
            with self.subTest(length=length, src=src):
                code = _alloc(length, src) + guard(0, 1, nonzero=True) + store_eax(PTR)
                code += _field(PTR, -4) + guard(length * 2, 2)
                self.assert_pass(_bstr_image(code + return_value(SUCCESS), symbol="SysAllocStringLen"))

    def test_two_independent_allocations(self):
        code = _alloc(3) + guard(0, 1, nonzero=True) + store_eax(PTR)
        code += mov(0x61) + store_eax(SOURCE)
        code += _alloc(1) + guard(0, 2, nonzero=True) + store_eax(PTR + 4)
        code += _field(PTR, -4) + guard(6, 3) + _field(PTR, 0) + guard(0xd55c, 4)
        code += _field(PTR + 4, -4) + guard(2, 5) + _field(PTR + 4, 0) + guard(0x61, 6)
        self.assert_pass(_bstr_image(code + return_value(SUCCESS)))

    def test_heap_capacity_and_call_stack(self):
        # Fill the 64-KiB guest arena with ordinary bounded requests. The
        # first BSTR and the live call stack must survive exhaustion.
        code = _alloc(3) + guard(0, 1, nonzero=True) + store_eax(PTR)
        code += _alloc(32000, 0) + guard(0, 2, nonzero=True)
        code += _alloc(1024, 0) + guard(0, 3)
        code += _field(PTR, 4) + guard(0xae00, 4)
        code += _alloc(1) + guard(0, 5, nonzero=True)
        self.assert_pass(_bstr_image(code + return_value(SUCCESS)))

    def test_oversize_request_preserves_allocator(self):
        # Rift86 guest limit, no source read. Only the bounded guest runner
        # executes this case; native runs use the exported bstr_fixture().
        code = _alloc(0x80000000, 0) + guard(0, 1)
        code += _alloc(3) + guard(0, 2, nonzero=True) + store_eax(PTR)
        code += _field(PTR, -4) + guard(6, 3)
        self.assert_pass(_bstr_image(code + return_value(SUCCESS)))

    def test_unmapped_source(self):
        outside = 0x500000
        run = self.invoke(_bstr_image(_alloc(3, outside) + b"\xc3"))
        self.assertGreater(run.returncode, 0)
        self.assertIn("guest memory fault", run.stderr.lower())
        self.assertIn(f"0x{outside:08x}", run.stderr.lower())


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--write-fixture":
        Path(sys.argv[2]).write_bytes(bstr_fixture())
    elif len(sys.argv) == 2:
        runner = str(Path(sys.argv[1]).resolve())
        unittest.main(argv=[sys.argv[0]])
    else:
        sys.exit(f"usage: {sys.argv[0]} RUNNER | --write-fixture PATH")
