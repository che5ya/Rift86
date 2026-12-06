"""Call OLEAUT32 ordinal 10 (VariantCopy) from an original 32-bit Windows PE."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import IAT, LIBRARY, LOOKUP_TABLE, call_import, load_eax, push, va
from test_pe_cli import DATA_RAW, DATA_RVA, OPTIONAL, TEXT_RVA, fixture, return_value
from test_window_cli import guard

SOURCE, DEST = 0x100, 0x120
VT_EMPTY, VT_I4, VT_ILLEGAL = 0, 3, 0xffff
S_OK, DISP_E_BADVARTYPE = 0, 0x80020008
SUCCESS, VALUE = 44, 0xc1234567


def scalar(tag, value=0):
    # i386 VARIANT: VARTYPE, three reserved WORDs, 8-byte value union.
    return struct.pack("<4HI4x", tag, 0, 0, 0, value)


def oleaut_fixture(code, source, dest, *, dll="OLEAUT32.dll", symbol=10):
    """Build an i386 guest with one OLEAUT import and two 16-byte data slots."""
    image = fixture(code)
    section = bytearray(0x200)
    struct.pack_into("<IIIII", section, 0, DATA_RVA + LOOKUP_TABLE, 0, 0,
                     DATA_RVA + LIBRARY, DATA_RVA + IAT)
    struct.pack_into("<II", image, OPTIONAL + 96 + 8, DATA_RVA, 40)
    struct.pack_into("<II", image, OPTIONAL + 96 + 12 * 8, DATA_RVA + IAT, 8)
    library = dll.encode("ascii") + b"\0"
    section[LIBRARY:LIBRARY + len(library)] = library
    if isinstance(symbol, int):
        thunk = 0x80000000 | symbol
    else:
        name = 0x80
        hint_name = b"\0\0" + symbol.encode("ascii") + b"\0"
        section[name:name + len(hint_name)] = hint_name
        thunk = DATA_RVA + name
    for table in (LOOKUP_TABLE, IAT):
        struct.pack_into("<I", section, table, thunk)
    section[SOURCE:SOURCE + 16] = source
    section[DEST:DEST + 16] = dest
    image[DATA_RAW:DATA_RAW + len(section)] = section
    return image


def _call(src=va(SOURCE), dst=va(DEST)):
    # HRESULT __stdcall VariantCopy(dest, source). RET at the guest entry
    # can return to its caller only after the callee discards both arguments.
    return push(src) + push(dst) + call_import(0)


def _check_dword(offset, expected, failure):
    return load_eax(offset) + guard(expected, failure)


def variant_fixture():
    """Native-safe positive control: tests the HRESULT, type and full signed I4."""
    code = _call() + guard(S_OK, 1)
    code += _check_dword(DEST, VT_I4, 2) + _check_dword(DEST + 8, VALUE, 3)
    code += _check_dword(SOURCE, VT_I4, 4) + _check_dword(SOURCE + 8, VALUE, 5)
    return oleaut_fixture(code + return_value(SUCCESS), scalar(VT_I4, VALUE), scalar(VT_EMPTY))


class VariantTests(unittest.TestCase):
    def invoke(self, data):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, "variant-control.exe")
            path.write_bytes(data)
            return subprocess.run([runner, str(path)], cwd=directory, capture_output=True,
                                  text=True, check=False, timeout=5)

    def assert_pass(self, image):
        run = self.invoke(image)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, f"{SUCCESS}\n")
        self.assertEqual(run.stderr, "")

    def test_ordinal_copy(self):
        self.assert_pass(variant_fixture())

    def test_replace_i4_and_copy_empty(self):
        for tag, value in [(VT_I4, 0), (VT_EMPTY, 0), (19, 0xfedc1234), (11, 0xffff)]:
            with self.subTest(tag=tag):
                code = _call() + guard(S_OK, 1) + _check_dword(DEST, tag, 2)
                if tag != VT_EMPTY:
                    code += _check_dword(DEST + 8, value, 3)
                image = oleaut_fixture(code + return_value(SUCCESS), scalar(tag, value),
                               scalar(VT_I4, VALUE), symbol="VariantCopy")
                self.assert_pass(image)

    def test_self_copy(self):
        code = _call(src=va(DEST)) + guard(S_OK, 1)
        code += _check_dword(DEST, VT_I4, 2) + _check_dword(DEST + 8, VALUE, 3)
        self.assert_pass(oleaut_fixture(code + return_value(SUCCESS), scalar(VT_EMPTY), scalar(VT_I4, VALUE)))

    def test_illegal_vartype(self):
        for src, dst in [(VT_ILLEGAL, VT_I4), (VT_I4, VT_ILLEGAL)]:
            with self.subTest(src=src, dst=dst):
                code = _call() + guard(DISP_E_BADVARTYPE, 1)
                code += _check_dword(DEST, dst, 2) + _check_dword(DEST + 8, 17, 3)
                self.assert_pass(oleaut_fixture(code + return_value(SUCCESS), scalar(src, 9), scalar(dst, 17)))

    def test_unsupported_variant(self):
        # VT_DISPATCH requires a COM interface reference.
        for src, dst, operand in [(9, VT_I4, "source"), (VT_I4, 9, "destination")]:
            with self.subTest(operand=operand):
                run = self.invoke(oleaut_fixture(_call() + b"\xc3", scalar(src, 9), scalar(dst, 17)))
                self.assertGreater(run.returncode, 0)
                self.assertIn("variantcopy", run.stderr.lower())
                self.assertIn(operand, run.stderr.lower())
                self.assertIn("0x0009", run.stderr.lower())

    def test_ordinal_binding_scope(self):
        for dll, symbol, diagnostic in [
            ("OLEAUT32.dll", 11, "OLEAUT32.dll!#11"),
            ("KERNEL32.dll", 10, "KERNEL32.dll!#10"),
            ("OLEAUT32.dll", "#10", "OLEAUT32.dll!#10"),  # Literal name, not an ordinal thunk.
        ]:
            with self.subTest(dll=dll, symbol=symbol):
                image = oleaut_fixture(_call() + b"\xc3", scalar(VT_I4, VALUE), scalar(VT_EMPTY),
                               dll=dll, symbol=symbol)
                run = self.invoke(image)
                self.assertGreater(run.returncode, 0)
                self.assertEqual(run.stdout, "")
                self.assertIn("unresolved PE import: " + diagnostic, run.stderr)

    def test_code_cannot_be_destination(self):
        address = 0x400000 + TEXT_RVA + 8
        run = self.invoke(oleaut_fixture(_call(dst=address) + b"\xc3", scalar(VT_I4, VALUE), scalar(VT_EMPTY)))
        self.assertGreater(run.returncode, 0)
        self.assertIn("guest memory fault", run.stderr.lower())
        self.assertIn(f"0x{address:08x}", run.stderr.lower())

    def test_unmapped_variant(self):
        outside = 0x500000
        for src, dst in [(outside, va(DEST)), (va(SOURCE), outside)]:
            with self.subTest(src=src, dst=dst):
                run = self.invoke(oleaut_fixture(_call(src, dst) + b"\xc3", scalar(VT_I4, VALUE), scalar(VT_EMPTY)))
                self.assertGreater(run.returncode, 0)
                self.assertIn("guest memory fault", run.stderr.lower())
                self.assertIn("0x00500000", run.stderr.lower())


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--write-fixture":
        Path(sys.argv[2]).write_bytes(variant_fixture())
    elif len(sys.argv) == 2:
        runner = str(Path(sys.argv[1]).resolve())
        unittest.main(argv=[sys.argv[0]])
    else:
        sys.exit(f"usage: {sys.argv[0]} RUNNER | --write-fixture PATH")
