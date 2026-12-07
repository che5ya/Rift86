"""Use the same i386 heap calls in native Windows and Rift86 process mode."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, OPTIONAL, fixture, return_value
from test_window_cli import guard


PASS = 50
IMPORTS = ("GetProcessHeap", "HeapAlloc", "HeapReAlloc", "HeapSize",
           "HeapFree", "HeapCreate", "HeapDestroy")
LOOKUP, IAT, DLL = 0x30, 0x50, 0x70
HEAP, BLOCK, STACK = 0x180, 0x184, 0x188


def call(name, *args):
    # Integer arguments are immediates. A byte sequence loads and pushes a saved value.
    pushes = b"".join(push(arg) if isinstance(arg, int) else arg for arg in reversed(args))
    return pushes + b"\xff\x15" + struct.pack("<I", va(IAT + 4 * IMPORTS.index(name)))


def heap_fixture():
    saved_heap, saved_block = load_eax(HEAP) + b"\x50", load_eax(BLOCK) + b"\x50"
    code = b"\x8b\xc4" + store_eax(STACK)  # Save ESP across the stdcall sequence.
    code += call("GetProcessHeap") + guard(0, 1, nonzero=True) + store_eax(HEAP)
    code += call("HeapAlloc", saved_heap, 8, 16) + guard(0, 2, nonzero=True) + store_eax(BLOCK)
    code += b"\x8b\x00" + guard(0, 3)  # HEAP_ZERO_MEMORY.
    code += load_eax(BLOCK) + b"\xc7\x00\x78\x56\x34\x12"
    code += call("HeapReAlloc", saved_heap, 8, saved_block, 48)
    code += guard(0, 4, nonzero=True) + store_eax(BLOCK)
    code += b"\x8b\x00" + guard(0x12345678, 5)
    code += load_eax(BLOCK) + b"\x8b\x40\x10" + guard(0, 6)
    code += call("HeapSize", saved_heap, 0, saved_block) + guard(48, 7)
    code += call("HeapAlloc", saved_heap, 0, 0xffffffff) + guard(0, 8)
    code += call("HeapFree", saved_heap, 0, saved_block) + guard(0, 9, nonzero=True)
    code += call("HeapCreate", 0, 0, 0) + guard(0, 10, nonzero=True) + store_eax(HEAP)
    code += call("HeapAlloc", saved_heap, 0, 32) + guard(0, 11, nonzero=True)
    code += call("HeapDestroy", saved_heap) + guard(0, 12, nonzero=True)
    code += b"\x3b\x25" + struct.pack("<I", va(STACK)) + b"\x74\x06" + return_value(13)
    image = fixture(code + return_value(PASS))
    data = bytearray(0x200)
    struct.pack_into("<IIIII", data, 0, DATA_RVA + LOOKUP, 0, 0, DATA_RVA + DLL, DATA_RVA + IAT)
    data[DLL:DLL + 13] = b"KERNEL32.dll\0"
    offset = 0x80
    for i, name in enumerate(IMPORTS):
        entry = b"\0\0" + name.encode("ascii") + b"\0"
        for table in (LOOKUP, IAT):
            struct.pack_into("<I", data, table + 4 * i, DATA_RVA + offset)
        data[offset:offset + len(entry)] = entry
        offset += len(entry)
    struct.pack_into("<II", image, OPTIONAL + 96 + 8, DATA_RVA, 40)
    struct.pack_into("<II", image, OPTIONAL + 96 + 12 * 8, DATA_RVA + IAT, 4 * (len(IMPORTS) + 1))
    image[DATA_RAW:DATA_RAW + len(data)] = data
    return image


class HeapCliTests(unittest.TestCase):
    def test_heap_apis_and_stack_balance(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, "heap-control.exe")
            path.write_bytes(heap_fixture())
            run = subprocess.run([runner, "--process", str(path)], capture_output=True, text=True, timeout=5)
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, "", ""))


if __name__ == "__main__":
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
