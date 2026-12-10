"""Check deferred layout for two siblings against the native x86 user32."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import BASE, dword, load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, ENTRY_OFFSET, OPTIONAL, SECTIONS, TEXT_RAW, TEXT_RVA, fixture, return_value
from test_window_cli import RET16, guard, stack_arg

PASS = 74
IMPORTS = ('RegisterClassW', 'CreateWindowExW', 'BeginDeferWindowPos', 'DeferWindowPos',
           'EndDeferWindowPos', 'GetClientRect', 'GetWindowRect', 'DestroyWindow')
IAT, LOOKUP, DLL = 0x40, 0x80, 0xc0
PARENT, FIRST, SECOND, DEFER, RECT, WC, CLS = 0x100, 0x104, 0x108, 0x10c, 0x110, 0x140, 0x180
FIRST_X, SECOND_X = 0x120, 0x124


def call(name, *args):
    def argument(a):
        if isinstance(a, bytes):
            return a
        return bytes((0x6a, a)) if 0 <= a < 128 else push(a)
    return b''.join(map(argument, reversed(args))) + b'\xff\x15' + dword(va(IAT + 4 * IMPORTS.index(name)))


def saved(offset):
    return load_eax(offset) + b'\x50'


def rectangle(window, width, height, error):
    return (call('GetClientRect', saved(window), va(RECT)) + guard(0, error, nonzero=True)
            + load_eax(RECT + 8) + guard(width, error) + load_eax(RECT + 12) + guard(height, error))


def defer_fixture(*, invalid=False):
    code = call('RegisterClassW', va(WC)) + guard(0, 1, nonzero=True)
    code += call('CreateWindowExW', 0, va(CLS), 0, 0x80000000, 10, 10, 220, 120, 0, 0, BASE, 0)
    code += guard(0, 2, nonzero=True) + store_eax(PARENT)
    for i, window in enumerate((FIRST, SECOND), 1):
        code += call('CreateWindowExW', 0, va(CLS), 0, 0x40000000, 10 * i, 0, 20, 30, saved(PARENT), i, BASE, 0)
        code += guard(0, 3, nonzero=True) + store_eax(window)
    for window, coordinate in ((FIRST, FIRST_X), (SECOND, SECOND_X)):
        code += call('GetWindowRect', saved(window), va(RECT)) + guard(0, 13, nonzero=True)
        code += load_eax(RECT) + store_eax(coordinate)
    code += call('BeginDeferWindowPos', 1) + guard(0, 4, nonzero=True) + store_eax(DEFER)
    code += call('DeferWindowPos', saved(DEFER), saved(FIRST), 0, 5, 7, 91, 42, 0x14)
    code += guard(0, 5, nonzero=True) + store_eax(DEFER)
    if invalid:
        code += call('DeferWindowPos', saved(DEFER), saved(PARENT), 0, 0, 0, 60, 40, 0x14) + guard(0, 9)
        code += call('EndDeferWindowPos', saved(DEFER)) + guard(0, 10)
        code += rectangle(FIRST, 20, 30, 11)
    else:
        code += call('DeferWindowPos', saved(DEFER), saved(SECOND), 0, 4, 7, 60, 80, 0x16)
        code += guard(0, 6, nonzero=True) + store_eax(DEFER)
        code += rectangle(FIRST, 20, 30, 7) + rectangle(SECOND, 20, 30, 8)
        code += call('EndDeferWindowPos', saved(DEFER)) + guard(0, 9, nonzero=True)
        code += rectangle(FIRST, 91, 42, 10) + rectangle(SECOND, 60, 80, 11)
        for window, coordinate, delta in ((FIRST, FIRST_X, 0xfffffffb), (SECOND, SECOND_X, 0)):
            code += call('GetWindowRect', saved(window), va(RECT)) + guard(0, 14, nonzero=True)
            code += load_eax(RECT) + b'\x2b\x05' + dword(va(coordinate)) + guard(delta, 15)
    code += call('DestroyWindow', saved(PARENT)) + guard(0, 12, nonzero=True) + return_value(PASS)
    proc = BASE + TEXT_RVA + ENTRY_OFFSET + len(code)
    code += stack_arg(1) + b'\x3d\x81\0\0\0\x0f\x94\xc0\x0f\xb6\xc0' + RET16
    assert ENTRY_OFFSET + len(code) <= 0x400
    pe = fixture()
    data = bytearray(0x400)
    data[DLL:DLL + 11] = b'USER32.dll\0'
    struct.pack_into('<IIIII', data, 0, DATA_RVA + LOOKUP, 0, 0, DATA_RVA + DLL, DATA_RVA + IAT)
    offset = 0x200
    for i, name in enumerate(IMPORTS):
        entry = b'\0\0' + name.encode('ascii') + b'\0'
        data[offset:offset + len(entry)] = entry
        for table in (LOOKUP, IAT):
            struct.pack_into('<I', data, table + 4*i, DATA_RVA + offset)
        offset += len(entry)
    struct.pack_into('<10I', data, WC, 0, proc, 0, 0, BASE, 0, 0, 0, 0, va(CLS))
    name = 'Rift86DeferTrial\0'.encode('utf-16-le')
    data[CLS:CLS + len(name)] = name
    struct.pack_into('<II', pe, OPTIONAL + 104, DATA_RVA, 40)
    struct.pack_into('<II', pe, OPTIONAL + 192, DATA_RVA + IAT, 4 * (len(IMPORTS) + 1))
    struct.pack_into('<II', pe, OPTIONAL + 4, 0x400, len(data))
    struct.pack_into('<I', pe, SECTIONS + 8, ENTRY_OFFSET + len(code))
    struct.pack_into('<I', pe, SECTIONS + 16, 0x400)
    struct.pack_into('<I', pe, SECTIONS + 40 + 8, len(data))
    struct.pack_into('<II', pe, SECTIONS + 40 + 16, len(data), TEXT_RAW + 0x400)
    pe[DATA_RAW:] = bytes(0x200) + data
    start = TEXT_RAW + ENTRY_OFFSET
    pe[start:start + len(code)] = code
    return pe


class DeferTests(unittest.TestCase):
    def invoke(self, **kwargs):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, 'defer-control.exe')
            path.write_bytes(defer_fixture(**kwargs))
            return subprocess.run([runner, '--trace', '--process', str(path)],
                                  capture_output=True, text=True, timeout=10)

    def test_defer_until_end(self):
        result = self.invoke()
        self.assertEqual(result.returncode, PASS, result.stderr)

    def test_mixed_parents_abort_the_batch(self):
        result = self.invoke(invalid=True)
        self.assertEqual(result.returncode, PASS, result.stderr)


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
