"""PE32 process-mode probes for dynamic imports and the two NLS conversions."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import DATA_RAW, DATA_RVA, IAT, LOOKUP_TABLE, call_import, file_fixture, load_eax, push, va
from test_pe_cli import return_value
from test_window_cli import guard

SOURCE, SYMBOL, DEST = 0x100, 0x130, 0x160
PASS = 49


def image(names, program, fields=()):
    code = program + return_value(PASS)
    pe = file_fixture(code)
    for table in (LOOKUP_TABLE, IAT):
        pe[DATA_RAW + table:DATA_RAW + table + 16] = bytes(16)
    offset = 0x70
    for i, name in enumerate(names):
        encoded = b"\0\0" + name.encode("ascii") + b"\0"
        for table in (LOOKUP_TABLE, IAT):
            struct.pack_into('<I', pe, DATA_RAW + table + 4*i, DATA_RVA + offset)
        pe[DATA_RAW + offset:DATA_RAW + offset + len(encoded)] = encoded
        offset += len(encoded)
    for start, data in fields:
        pe[DATA_RAW + start:DATA_RAW + start + len(data)] = data
    return pe


def call(slot, *args):
    return b''.join(push(x) for x in reversed(args)) + call_import(slot)


class ProcessLookupTests(unittest.TestCase):
    def check(self, data):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, "lookup.exe")
            path.write_bytes(data)
            run = subprocess.run([runner, '--process', str(path)], cwd=directory,
                                 capture_output=True, timeout=5)
        self.assertEqual(run.returncode, PASS, run.stderr)
        self.assertEqual((run.stdout, run.stderr), (b'', b''))

    def test_callable_and_missing_exports(self):
        # Call the address returned for GetCurrentProcess; failure is not a
        # synthetic callable thunk, and GetLastError distinguishes its cause.
        code = call(0, va(SOURCE)) + guard(0, 1, nonzero=True)
        code += push(va(SYMBOL)) + b'\x50' + call_import(1) + guard(0, 2, nonzero=True)
        code += b'\xff\xd0' + guard(0xffffffff, 3)
        code += call(0, va(SOURCE)) + push(va(DEST)) + b'\x50' + call_import(1) + guard(0, 4)
        code += call(2) + guard(127, 5)
        self.check(image(['GetModuleHandleA', 'GetProcAddress', 'GetLastError'], code,
                         [(SOURCE, b'Kernel32.DLL\0'), (SYMBOL, b'GetCurrentProcess\0'),
                          (DEST, b'NotAnExport\0')]))

    def test_load_and_release_known_module(self):
        # Each explicit load adds a reference, while the import stays available.
        code = call(0, va(SOURCE)) + guard(0, 1, nonzero=True)
        code += b'\x50' + call_import(1) + guard(1, 2)
        code += call(2, va(SOURCE)) + guard(0, 3, nonzero=True)
        code += call(0, va(SYMBOL)) + guard(0, 4)
        self.check(image(['LoadLibraryW', 'FreeLibrary', 'GetModuleHandleW'], code,
                         [(SOURCE, 'MSVCRT\0'.encode('utf-16-le')),
                          (SYMBOL, 'absent-runtime.dll\0'.encode('utf-16-le'))]))

    def test_conversion_round_trip_and_sizes(self):
        src = '한🙂\0'.encode('utf-8')
        code = call(0, 65001, 8, va(SOURCE), 0xffffffff, 0, 0) + guard(4, 1)
        code += call(0, 65001, 8, va(SOURCE), 0xffffffff, va(DEST), 4) + guard(4, 2)
        code += load_eax(DEST) + guard(0xd83dd55c, 3) + load_eax(DEST+4) + guard(0x0000de42, 4)
        code += call(1, 65001, 0x80, va(DEST), 4, va(SYMBOL), len(src), 0, 0) + guard(len(src), 5)
        for off in (0, 4):
            code += load_eax(SYMBOL+off) + guard(int.from_bytes(src[off:off+4], 'little'), 6)
        self.check(image(['MultiByteToWideChar', 'WideCharToMultiByte'], code, [(SOURCE, src)]))

    def test_error_preserves_destination(self):
        code = call(0, 65001, 8, va(SOURCE), 2, va(DEST), 8) + guard(0, 1)
        code += call(1) + guard(1113, 2) + load_eax(DEST) + guard(0x41414141, 3)
        code += call(0, 65001, 0, va(SYMBOL), 3, va(DEST), 1) + guard(0, 4)
        code += call(1) + guard(122, 5) + load_eax(DEST) + guard(0x41414141, 6)
        self.check(image(['MultiByteToWideChar', 'GetLastError'], code,
                         [(SOURCE, b'\xc0\xaf'), (SYMBOL, b'abc'), (DEST, b'AAAA')]))

    def test_codepage_and_default_character(self):
        code = call(0, 437, 0, va(SOURCE), 1, va(DEST), 1) + guard(1, 1)
        code += load_eax(DEST) + guard(0xe9, 2)
        code += call(1, 1252, 0x400, va(SYMBOL), 1, va(DEST+4), 1, 0, va(DEST+8)) + guard(1, 3)
        code += load_eax(DEST+4) + guard(0x3f, 4) + load_eax(DEST+8) + guard(1, 5)
        self.check(image(['MultiByteToWideChar', 'WideCharToMultiByte'], code,
                         [(SOURCE, b'\x82'), (SYMBOL, '한'.encode('utf-16-le')), (DEST, bytes(12))]))


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
