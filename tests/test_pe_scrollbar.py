"""Compare window scrollbar visibility and position on native x86 and Rift86."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import BASE, dword, load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, ENTRY_OFFSET, OPTIONAL, TEXT_RVA, fixture, return_value
from test_window_cli import RET16, guard, stack_arg

PASS = 67
IMPORTS = ('RegisterClassW', 'CreateWindowExW', 'ShowScrollBar', 'GetWindowLongW',
           'SetScrollInfo', 'GetScrollPos', 'DestroyWindow')
LOOKUP, IAT, LIBRARY = 0x30, 0x50, 0x70
WNDCLASS, CLASS, WINDOW, SCROLL = 0x130, 0x160, 0x190, 0x194


def call(name, *args):
    def arg(value):
        if isinstance(value, bytes):
            return value
        return bytes((0x6a, value)) if 0 <= value < 128 else push(value)
    return b''.join(map(arg, reversed(args))) + b'\xff\x15' + dword(va(IAT + 4 * IMPORTS.index(name)))


def scrollbar_fixture():
    hwnd = load_eax(WINDOW) + b'\x50'
    code = call('RegisterClassW', va(WNDCLASS)) + guard(0, 1, nonzero=True)
    code += call('CreateWindowExW', 0, va(CLASS), 0, 0x00ff0000, 0, 0, 200, 150, 0, 0, BASE, 0)
    code += guard(0, 2, nonzero=True) + store_eax(WINDOW)
    style = call('GetWindowLongW', hwnd, 0xfffffff0) + b'\x25\0\0\x30\0'
    code += call('ShowScrollBar', hwnd, 3, 0) + guard(1, 3) + style + guard(0, 4)
    code += call('ShowScrollBar', hwnd, 1, 1) + guard(1, 5) + style + guard(0x200000, 6)
    code += call('SetScrollInfo', hwnd, 1, va(SCROLL), 0) + guard(17, 7)
    code += call('GetScrollPos', hwnd, 1) + guard(17, 8)
    code += call('DestroyWindow', hwnd) + guard(1, 9) + return_value(PASS)
    callback = BASE + TEXT_RVA + ENTRY_OFFSET + len(code)
    code += stack_arg(1) + b'\x3d\x81\0\0\0\x0f\x94\xc0\x0f\xb6\xc0' + RET16
    assert ENTRY_OFFSET + len(code) + 6 <= 0x200
    pe = fixture(code)
    data = bytearray(0x200)
    data[LIBRARY:LIBRARY + 11] = b'USER32.dll\0'
    struct.pack_into('<IIIII', data, 0, DATA_RVA + LOOKUP, 0, 0, DATA_RVA + LIBRARY, DATA_RVA + IAT)
    offset = 0x80
    for i, name in enumerate(IMPORTS):
        entry = b'\0\0' + name.encode('ascii') + b'\0'
        data[offset:offset + len(entry)] = entry
        for table in (LOOKUP, IAT):
            struct.pack_into('<I', data, table + 4*i, DATA_RVA + offset)
        offset += len(entry)
    assert offset <= WNDCLASS
    struct.pack_into('<10I', data, WNDCLASS, 0, callback, 0, 0, BASE, 0, 0, 0, 0, va(CLASS))
    label = 'Rift86ScrollTrial\0'.encode('utf-16-le')
    data[CLASS:CLASS + len(label)] = label
    struct.pack_into('<7I', data, SCROLL, 28, 7, 0, 100, 10, 17, 0)
    struct.pack_into('<II', pe, OPTIONAL + 104, DATA_RVA, 40)
    struct.pack_into('<II', pe, OPTIONAL + 192, DATA_RVA + IAT, 4 * (len(IMPORTS) + 1))
    pe[DATA_RAW:] = data
    return pe


class ScrollbarTests(unittest.TestCase):
    def test_scrollbar_visibility_and_position(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory, 'scrollbar.exe')
            exe.write_bytes(scrollbar_fixture())
            run = subprocess.run([runner, '--process', str(exe)], capture_output=True, text=True, timeout=5)
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, '', ''))


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
