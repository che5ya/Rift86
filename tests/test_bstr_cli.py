"""Exercise SysAllocStringLen through an i386 PE import and guest pointer reads."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import call_import, load_eax, push, store_eax, va
from test_pe_cli import return_value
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


class BstrTests(unittest.TestCase):
    def invoke(self, image):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, "bstr-control.exe")
            path.write_bytes(image)
            return subprocess.run([runner, str(path)], cwd=directory, capture_output=True,
                                  text=True, check=False, timeout=5)

    def assert_pass(self, image):
        run = self.invoke(image)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, f"{SUCCESS}\n")
        self.assertEqual(run.stderr, "")

    def test_ordinal_copy_and_termination(self):
        self.assert_pass(bstr_fixture())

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
