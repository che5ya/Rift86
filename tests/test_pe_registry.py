"""Exercise registry read and handle contracts on i386 Windows and Rift86."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import dword, load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, ENTRY_OFFSET, OPTIONAL, fixture, return_value
from test_window_cli import guard

PASS = 56
IMPORTS = ('RegOpenKeyExW', 'RegQueryValueExW', 'RegCloseKey')
LOOKUP, IAT, DLL = 0x30, 0x50, 0x70
KEY, VALUE, MISSING = 0xd0, 0x140, 0x16c
HANDLE, SIZE, EXPECTED, TYPE, DATA = 0x18c, 0x190, 0x194, 0x198, 0x1a0


def call(name, *args):
    def argument(arg):
        if isinstance(arg, bytes):
            return arg
        return bytes((0x6a, arg)) if 0 <= arg < 128 else push(arg)

    return b''.join(map(argument, reversed(args))) + b'\xff\x15' + dword(va(IAT + 4 * IMPORTS.index(name)))


def registry_image(code):
    assert len(code) + ENTRY_OFFSET + 6 <= 0x200
    pe = fixture(code)
    data = bytearray(0x200)
    struct.pack_into('<IIIII', data, 0, DATA_RVA + LOOKUP, 0, 0, DATA_RVA + DLL, DATA_RVA + IAT)
    data[DLL:DLL + 13] = b'ADVAPI32.dll\0'
    offset = 0x80
    for i, name in enumerate(IMPORTS):
        entry = b'\0\0' + name.encode('ascii') + b'\0'
        for table in (LOOKUP, IAT):
            struct.pack_into('<I', data, table + 4 * i, DATA_RVA + offset)
        data[offset:offset + len(entry)] = entry
        offset += len(entry)
    for at, value in ((KEY, r'software\Microsoft\Windows NT\CurrentVersion'),
                      (VALUE, 'CurrentBuildNumber'), (MISSING, 'Rift86Absent')):
        text = (value + '\0').encode('utf-16-le')
        data[at:at + len(text)] = text
    struct.pack_into('<II', pe, OPTIONAL + 96 + 8, DATA_RVA, 40)
    struct.pack_into('<II', pe, OPTIONAL + 96 + 12 * 8, DATA_RVA + IAT, 4 * (len(IMPORTS) + 1))
    pe[DATA_RAW:DATA_RAW + len(data)] = data
    return pe


def registry_fixture():
    handle = load_eax(HANDLE) + b'\x50'
    code = call('RegOpenKeyExW', 0x80000002, va(KEY), 0, 0x20019, va(HANDLE)) + guard(0, 1)
    code += call('RegQueryValueExW', handle, va(VALUE), 0, va(TYPE), 0, va(SIZE)) + guard(0, 2)
    code += load_eax(TYPE) + guard(1, 3)  # REG_SZ
    code += load_eax(SIZE) + b'\x83\xf8\x02\x77\x06' + return_value(4) + store_eax(EXPECTED)
    code += b'\xb8\x02\x00\x00\x00' + store_eax(SIZE)
    code += call('RegQueryValueExW', handle, va(VALUE), 0, 0, va(DATA), va(SIZE)) + guard(234, 5)
    code += load_eax(SIZE) + b'\x3b\x05' + dword(va(EXPECTED)) + b'\x74\x06' + return_value(6)
    code += call('RegQueryValueExW', handle, va(VALUE), 0, va(TYPE), va(DATA), va(SIZE)) + guard(0, 7)
    code += load_eax(SIZE) + b'\x0f\xb7\x80' + dword(va(DATA) - 2) + guard(0, 8)
    code += call('RegQueryValueExW', handle, va(MISSING), 0, 0, 0, va(SIZE)) + guard(2, 9)
    code += call('RegCloseKey', handle) + guard(0, 10)
    return registry_image(code + return_value(PASS))


class RegistryTests(unittest.TestCase):
    def run_image(self, program):
        with tempfile.TemporaryDirectory() as folder:
            exe = Path(folder, 'registry-control.exe')
            exe.write_bytes(program)
            return subprocess.run([runner, '--process', str(exe)], cwd=folder, capture_output=True,
                                  text=True, timeout=5)

    def test_open_query_and_close(self):
        run = self.run_image(registry_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, '', ''))

    def test_invalid_output_pointer_faults(self):
        code = call('RegOpenKeyExW', 0x80000002, va(KEY), 0, 1, 0x300000) + return_value(PASS)
        run = self.run_image(registry_image(code))
        self.assertEqual(run.returncode, 1, run.stderr)
        self.assertIn('(access 0x00300000)', run.stderr)

    def test_user_install_key_and_closed_handles(self):
        handle = load_eax(HANDLE) + b'\x50'
        code = call('RegOpenKeyExW', 0x80000001, va(KEY), 0, 0x20019, va(HANDLE)) + guard(2, 1)
        code += call('RegOpenKeyExW', 0x80000002, va(KEY), 0, 0x20119, va(HANDLE)) + guard(0, 2)
        code += call('RegCloseKey', handle) + guard(0, 3)
        code += call('RegQueryValueExW', handle, va(VALUE), 0, 0, 0, va(SIZE)) + guard(6, 4)
        run = self.run_image(registry_image(code + return_value(PASS)))
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, '', ''))


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
