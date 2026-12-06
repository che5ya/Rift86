"""Exercise OLEAUT32!SysFreeString using live i386 BSTRs and a void stdcall."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_bstr_cli import SOURCE_BYTES, _alloc, _field
from test_file_cli import IAT, LOOKUP_TABLE, call_import, load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, OPTIONAL, return_value
from test_variant_cli import DEST, SOURCE, oleaut_fixture
from test_window_cli import PUSH_EAX, guard

SUCCESS = 47
A, B, KEEPER = DEST, DEST + 4, DEST + 8


def _image(code, *, by_name=False, alloc_ordinal=4):
    # Extend the single allocator import with SysFreeString and a null thunk.
    image = oleaut_fixture(code, SOURCE_BYTES, bytes(16), symbol=alloc_ordinal)
    struct.pack_into("<I", image, OPTIONAL + 96 + 12 * 8 + 4, 12)
    free_thunk = 0x80000006
    if by_name:
        name = 0xb0
        hint_name = b"\0\0SysFreeString\0"
        image[DATA_RAW + name:DATA_RAW + name + len(hint_name)] = hint_name
        free_thunk = DATA_RVA + name
    for table in (LOOKUP_TABLE, IAT):
        struct.pack_into("<I", image, DATA_RAW + table + 4, free_thunk)
    return image


def _keep(slot, length, source=0):
    return _alloc(length, source) + guard(0, 1, nonzero=True) + store_eax(slot)


def _free(slot):
    # The SysFreeString return type is void; no checks depend on EAX here.
    return load_eax(slot) + PUSH_EAX + call_import(1)


def _check_keeper():
    return (_field(KEEPER, -4) + guard(6, 2) +
            _field(KEEPER, 0) + guard(0xd55c, 3) +
            _field(KEEPER, 4) + guard(0xae00, 4))


def sysfree_fixture():
    """Native-safe control. Only allocated BSTRs and NULL are ever released."""
    code = push(0) + call_import(1)
    code += _keep(A, 20000) + _keep(KEEPER, 3, va(SOURCE)) + _free(A)
    code += _keep(B, 20000) + _field(B, -4) + guard(40000, 5) + _free(B)
    code += _check_keeper() + _free(KEEPER)
    return _image(code + return_value(SUCCESS))


class SysFreeTests(unittest.TestCase):
    def assert_pass(self, image):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, "sysfree-control.exe")
            path.write_bytes(image)
            run = subprocess.run([runner, str(path)], cwd=directory, capture_output=True,
                                 text=True, check=False, timeout=5)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, f"{SUCCESS}\n")
        self.assertEqual(run.stderr, "")

    def test_ordinal_free_and_reuse(self):
        self.assert_pass(sysfree_fixture())

    def test_named_release_of_empty_sysallocstring(self):
        # The first NUL is the second UTF-16 unit. SysAllocString(L"") yields
        # a live, zero-length BSTR that can also be passed to SysFreeString.
        code = push(va(SOURCE) + 2) + call_import(0) + guard(0, 1, nonzero=True) + store_eax(A)
        code += _field(A, -4) + guard(0, 2) + _free(A) + push(0) + call_import(1)
        self.assert_pass(_image(code + return_value(SUCCESS), by_name=True, alloc_ordinal=2))

    def test_recover_adjacent_space_and_full_capacity(self):
        # Prefix (4) + UTF-16 terminator (2) + data; all requested
        # extents here are multiples of 4. First fill the entire guest arena.
        arena = 64 * 1024
        first, keeper = 16 * 1024, 12
        second = arena - first - keeper

        def units(extent):
            return (extent - 6) // 2

        for order in ((A, B), (B, A)):
            with self.subTest(order=order):
                code = _keep(A, units(first)) + _keep(B, units(second)) + _keep(KEEPER, 3, va(SOURCE))
                code += _free(order[0]) + _free(order[1]) + _keep(A, units(first + second))
                code += _check_keeper() + _free(A) + _free(KEEPER)
                code += _keep(A, units(arena)) + _field(A, -4) + guard(arena - 6, 5) + _free(A)
                self.assert_pass(_image(code + return_value(SUCCESS)))


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--write-fixture":
        Path(sys.argv[2]).write_bytes(sysfree_fixture())
    elif len(sys.argv) == 2:
        runner = str(Path(sys.argv[1]).resolve())
        unittest.main(argv=[sys.argv[0]])
    else:
        sys.exit(f"usage: {sys.argv[0]} RUNNER | --write-fixture PATH")
