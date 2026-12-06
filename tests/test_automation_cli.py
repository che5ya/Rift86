"""Exercise the shared guest BSTR lifetime across ordinary i386 Automation calls."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, OPTIONAL, fixture, return_value
from test_variant_cli import scalar
from test_window_cli import IAT, LIBRARY, LOOKUP, PUSH_EAX, call, guard, mov

SUCCESS = 48
LEN, CLEAR, ALLOC, COPY = range(4)
SOURCE, DEST, TEXT = 0x120, 0x140, 0x160
BSTR = 8


def image_for(code, by_name=False):
    image = fixture(code)
    data = bytearray(0x200)
    struct.pack_into("<IIIII", data, 0, DATA_RVA + LOOKUP, 0, 0,
                     DATA_RVA + LIBRARY, DATA_RVA + IAT)
    struct.pack_into("<II", image, OPTIONAL + 96 + 8, DATA_RVA, 40)
    struct.pack_into("<II", image, OPTIONAL + 96 + 12 * 8, DATA_RVA + IAT, 20)
    data[LIBRARY:LIBRARY + 12] = b"OLEAUT32.dll"
    offset = 0x98
    for i, (ordinal, name) in enumerate([(7, "SysStringLen"), (9, "VariantClear"),
                                         (4, "SysAllocStringLen"), (10, "VariantCopy")]):
        thunk = 0x80000000 | ordinal
        if by_name:
            hint_name = b"\0\0" + name.encode("ascii") + b"\0"
            data[offset:offset + len(hint_name)] = hint_name
            thunk = DATA_RVA + offset
            offset += (len(hint_name) + 1) & ~1
        for table in (LOOKUP, IAT):
            struct.pack_into("<I", data, table + 4 * i, thunk)
    data[SOURCE:SOURCE + 16] = scalar(BSTR)
    data[DEST:DEST + 16] = scalar(3, 29)
    data[TEXT:TEXT + 6] = "a\0한".encode("utf-16le")
    image[DATA_RAW:DATA_RAW + len(data)] = data
    return image


def allocate(slot):
    return (push(3) + push(va(TEXT)) + call(ALLOC) + guard(0, 1, nonzero=True)
            + store_eax(slot + 8))


def clear(slot):
    return push(va(slot)) + call(CLEAR)


def copy_variant(dest, source):
    return push(va(source)) + push(va(dest)) + call(COPY)


def automation_fixture(by_name=False):
    code = push(0) + call(LEN) + guard(0, 2)
    code += clear(DEST) + guard(0, 3) + load_eax(DEST) + guard(0, 4)
    code += allocate(SOURCE) + copy_variant(DEST, SOURCE) + guard(0, 5)
    code += clear(SOURCE) + guard(0, 6) + load_eax(SOURCE) + guard(0, 7)
    code += load_eax(DEST) + guard(BSTR, 8)
    code += load_eax(DEST + 8) + PUSH_EAX + call(LEN) + guard(3, 9)
    code += load_eax(DEST + 8) + b"\x8b\x00" + guard(ord("a"), 10)
    code += load_eax(DEST + 8) + b"\x8b\x40\x04" + guard(ord("한"), 11)
    code += clear(DEST) + guard(0, 12)
    return image_for(code + return_value(SUCCESS), by_name)


class AutomationTests(unittest.TestCase):
    def invoke(self, data):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, "automation-control.exe")
            path.write_bytes(data)
            return subprocess.run([runner, str(path)], cwd=directory, capture_output=True,
                                  text=True, check=False, timeout=5)

    def test_owned_copy_clear_and_len(self):
        for by_name in (False, True):
            with self.subTest(by_name=by_name):
                run = self.invoke(automation_fixture(by_name))
                self.assertEqual((run.returncode, run.stdout, run.stderr), (0, f"{SUCCESS}\n", ""))

    def test_copy_replaces_allocated_bstr(self):
        code = allocate(SOURCE) + mov(BSTR) + store_eax(DEST) + allocate(DEST)
        code += copy_variant(DEST, SOURCE) + guard(0, 2) + clear(SOURCE) + guard(0, 3)
        code += load_eax(DEST + 8) + PUSH_EAX + call(LEN) + guard(3, 4) + clear(DEST)
        # Both variants have released their current strings. Filling the arena
        # also checks that the former destination allocation was released.
        code += push((65536 - 6) // 2) + push(0) + call(ALLOC) + guard(0, 5, nonzero=True)
        run = self.invoke(image_for(code + return_value(SUCCESS)))
        self.assertEqual((run.returncode, run.stdout, run.stderr), (0, f"{SUCCESS}\n", ""))

    def test_copy_allocation_failure_preserves_source(self):
        code = push(20000) + push(0) + call(ALLOC) + guard(0, 1, nonzero=True) + store_eax(SOURCE + 8)
        code += copy_variant(SOURCE, SOURCE) + guard(0, 2)
        code += copy_variant(DEST, SOURCE) + guard(0x8007000e, 3)
        code += load_eax(SOURCE + 8) + PUSH_EAX + call(LEN) + guard(20000, 4)
        code += clear(SOURCE) + guard(0, 5)
        run = self.invoke(image_for(code + return_value(SUCCESS)))
        self.assertEqual((run.returncode, run.stdout, run.stderr), (0, f"{SUCCESS}\n", ""))

    def test_checked_automation_addresses(self):
        for code, address in [(push(va(TEXT)) + call(LEN), va(TEXT)),
                              (push(0x500000) + call(CLEAR), 0x500000),
                              (mov(va(TEXT)) + store_eax(SOURCE + 8) + clear(SOURCE), va(TEXT))]:
            with self.subTest(address=address):
                run = self.invoke(image_for(code + b"\xc3"))
                self.assertNotEqual(run.returncode, 0)
                self.assertIn("guest memory fault", run.stderr)
                self.assertIn(f"(access 0x{address:08x})", run.stderr)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--write-fixture":
        Path(sys.argv[2]).write_bytes(automation_fixture())
    elif len(sys.argv) == 2:
        runner = str(Path(sys.argv[1]).resolve())
        unittest.main(argv=[sys.argv[0]])
    else:
        sys.exit(f"usage: {sys.argv[0]} RUNNER | --write-fixture PATH")
