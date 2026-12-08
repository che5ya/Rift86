"""Compare i386 Toolhelp module and extended memory metadata with Windows."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import dword, load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, ENTRY_OFFSET, OPTIONAL, SECTIONS, fixture, return_value
from test_window_cli import guard

PASS = 57
IMPORTS = ('CreateToolhelp32Snapshot', 'Module32FirstW', 'Module32NextW', 'CloseHandle',
           'GetLastError', 'GlobalMemoryStatusEx')
LOOKUP, IAT, DLL = 0x30, 0x50, 0x70
HANDLE, MEMORY, MODULE = 0x170, 0x180, 0x210


def call(name, *args):
    def argument(arg):
        if isinstance(arg, bytes):
            return arg
        return bytes((0x6a, arg)) if 0 <= arg < 128 else push(arg)

    return b''.join(map(argument, reversed(args))) + b'\xff\x15' + dword(va(IAT + 4 * IMPORTS.index(name)))


def store(offset, value):
    return b'\xc7\x05' + dword(va(offset)) + dword(value)


def snapshot_image(code):
    assert len(code) + ENTRY_OFFSET + 6 <= 0x200
    pe = fixture(code)
    data = bytearray(0x200)
    struct.pack_into('<I', pe, SECTIONS + 40 + 8, 0x800)  # Writable zero-fill tail for MODULEENTRY32W.
    struct.pack_into('<IIIII', data, 0, DATA_RVA + LOOKUP, 0, 0, DATA_RVA + DLL, DATA_RVA + IAT)
    data[DLL:DLL + 13] = b'KERNEL32.dll\0'
    offset = 0x80
    for i, name in enumerate(IMPORTS):
        entry = b'\0\0' + name.encode('ascii') + b'\0'
        for table in (LOOKUP, IAT):
            struct.pack_into('<I', data, table + 4 * i, DATA_RVA + offset)
        data[offset:offset + len(entry)] = entry
        offset += len(entry)
    assert offset < HANDLE
    struct.pack_into('<II', pe, OPTIONAL + 96 + 8, DATA_RVA, 40)
    struct.pack_into('<II', pe, OPTIONAL + 96 + 12 * 8, DATA_RVA + IAT, 4 * (len(IMPORTS) + 1))
    pe[DATA_RAW:DATA_RAW + len(data)] = data
    return pe


def snapshot_fixture(*, virtual_only=False):
    handle = load_eax(HANDLE) + b'\x50'
    first = call('Module32FirstW', handle, va(MODULE))
    code = call('CreateToolhelp32Snapshot', 8, 0) + guard(0xffffffff, 1, nonzero=True) + store_eax(HANDLE)
    code += store(MODULE, 1064) + first + guard(0, 2, nonzero=True)
    code += load_eax(MODULE + 20) + guard(0x00400000, 3) + load_eax(MODULE + 28) + guard(0x00400000, 4)
    code += load_eax(MODULE + 24) + guard(0, 5, nonzero=True)
    code += load_eax(MODULE + 32) + guard(0x006f006d, 6)  # "mo" from module-snapshot-control.exe.
    if virtual_only:
        code += call('Module32NextW', handle, va(MODULE)) + guard(0, 7) + call('GetLastError') + guard(18, 8)
        code += first + guard(0, 9, nonzero=True)
    code += call('CloseHandle', handle) + guard(0, 10, nonzero=True)
    if virtual_only:
        code += first + guard(0, 11) + call('GetLastError') + guard(6, 12)
    code += store(MEMORY, 64) + call('GlobalMemoryStatusEx', va(MEMORY)) + guard(0, 13, nonzero=True)
    code += load_eax(MEMORY + 8) + b'\x0b\x05' + dword(va(MEMORY + 12)) + guard(0, 14, nonzero=True)
    return snapshot_image(code + return_value(PASS))


class SnapshotTests(unittest.TestCase):
    def test_module_metadata_memory_and_handle_lifecycle(self):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder, 'module-snapshot-control.exe')
            exe.write_bytes(snapshot_fixture(virtual_only=True))
            run = subprocess.run([runner, '--process', str(exe)], capture_output=True, text=True, timeout=5)
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, '', ''))


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
