"""Compare the guest and native i386 temporary file contracts."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import dword, load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, ENTRY_OFFSET, OPTIONAL, fixture, return_value
from test_window_cli import guard

PASS = 55
IMPORTS = ('GetTempPathW', 'GetTempFileNameW', 'GetFileAttributesW', 'DeleteFileW', 'GetLastError')
LOOKUP, IAT, DLL = 0x30, 0x50, 0x70
PREFIX, LENGTH, DIRECTORY, FILENAME = 0xe0, 0xf0, 0x100, 0x190


def call(name, *args):
    pushes = b''.join(bytes((0x6a, a)) if 0 <= a < 128 else push(a) for a in reversed(args))
    return pushes + b'\xff\x15' + dword(va(IAT + 4 * IMPORTS.index(name)))


def temp_image(code, prefix='r6z'):
    assert len(code) + ENTRY_OFFSET + 6 <= 0x200
    pe = fixture(code)
    data = bytearray(0x200)
    struct.pack_into('<IIIII', data, 0, DATA_RVA + LOOKUP, 0, 0, DATA_RVA + DLL, DATA_RVA + IAT)
    data[DLL:DLL + 13] = b'KERNEL32.dll\0'
    offset = 0x80
    for i, name in enumerate(IMPORTS):
        entry = b'\0\0' + name.encode('ascii') + b'\0'
        for table in (LOOKUP, IAT):
            struct.pack_into('<I', data, table + i * 4, DATA_RVA + offset)
        data[offset:offset + len(entry)] = entry
        offset += len(entry)
    assert offset < PREFIX
    text = (prefix + '\0').encode('utf-16-le')
    data[PREFIX:PREFIX + len(text)] = text
    struct.pack_into('<II', pe, OPTIONAL + 96 + 8, DATA_RVA, 40)
    struct.pack_into('<II', pe, OPTIONAL + 96 + 12 * 8, DATA_RVA + IAT, 4 * (len(IMPORTS) + 1))
    pe[DATA_RAW:DATA_RAW + len(data)] = data
    return pe


def path_program():
    code = call('GetTempPathW', 0, 0) + guard(0, 1, nonzero=True)
    code += b'\x48' + store_eax(LENGTH)
    code += call('GetTempPathW', 260, va(DIRECTORY))
    code += b'\x3b\x05' + dword(va(LENGTH)) + b'\x74\x06' + return_value(2)
    # The returned length excludes the terminator. Last two WCHARs are '\\' and NUL.
    code += b'\x8b\x04\x45' + dword(va(DIRECTORY) - 2) + guard(0x005c, 3)
    return code


def temp_fixture():
    code = path_program()
    make_file = call('GetTempFileNameW', va(DIRECTORY), va(PREFIX), 0, va(FILENAME))
    attributes = call('GetFileAttributesW', va(FILENAME))
    remove = call('DeleteFileW', va(FILENAME))
    code += make_file + guard(0, 4, nonzero=True)
    code += attributes + guard(0xffffffff, 5, nonzero=True)
    code += remove + guard(0, 6, nonzero=True)
    code += attributes + guard(0xffffffff, 7) + call('GetLastError') + guard(2, 8)
    # A caller-supplied unique value requests a name without creating a file.
    code += call('GetTempFileNameW', va(DIRECTORY), va(PREFIX), 0x751e, va(FILENAME)) + guard(0x751e, 9)
    code += attributes + guard(0xffffffff, 10) + call('GetLastError') + guard(2, 11)
    return temp_image(code + return_value(PASS))


class TempTests(unittest.TestCase):
    def run_image(self, image, folder):
        exe = Path(folder, 'temp-control.exe')
        exe.write_bytes(image)
        return subprocess.run([runner, '--process', str(exe)], cwd=folder, capture_output=True,
                              text=True, timeout=5)

    def test_files_can_be_created_and_removed(self):
        with tempfile.TemporaryDirectory() as folder:
            run = self.run_image(temp_fixture(), folder)
            self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, '', ''))
            self.assertEqual([item.name for item in Path(folder).iterdir()], ['temp-control.exe'])

    def test_create_new_preserves_an_existing_candidate(self):
        with tempfile.TemporaryDirectory() as folder:
            existing = Path(folder, 'r6z0001.tmp')
            existing.write_bytes(b'keep this file')
            run = self.run_image(temp_fixture(), folder)
            self.assertEqual(run.returncode, PASS, run.stderr)
            self.assertEqual(existing.read_bytes(), b'keep this file')
            self.assertEqual(sorted(item.name for item in Path(folder).iterdir()), [existing.name, 'temp-control.exe'])

    def test_bad_output_cannot_create_a_file(self):
        code = path_program() + call('GetTempFileNameW', va(DIRECTORY), va(PREFIX), 0, 0x300000)
        with tempfile.TemporaryDirectory() as folder:
            run = self.run_image(temp_image(code + return_value(PASS)), folder)
            self.assertEqual(run.returncode, 1, run.stderr)
            self.assertIn('(access 0x00300000)', run.stderr)
            self.assertEqual([item.name for item in Path(folder).iterdir()], ['temp-control.exe'])


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
