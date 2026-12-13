"""Exercise PE32 toolbar button labels, state and placement in a rebar."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import BASE, dword, load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, ENTRY_OFFSET, OPTIONAL, SECTIONS, TEXT_RAW, TEXT_RVA, fixture, return_value
from test_window_cli import RET16, guard, stack_arg

PASS = 70
LIBRARIES = (('USER32.dll', ('RegisterClassW', 'CreateWindowExW', 'SendMessageW', 'DestroyWindow')),
             ('COMCTL32.dll', ('InitCommonControlsEx',)))
IAT, LOOKUP, DLL = 0x60, 0x40, 0x80
PARENT, TOOLBAR, REBAR, EDIT, ICC = 0x110, 0x114, 0x118, 0x11c, 0x120
WNDCLASS, CLASS, TOOL_CLASS, BAR_CLASS = 0x140, 0x170, 0x1a0, 0x1c0
BUTTON, LABEL, NEW_LABEL, INFO, OUT, RECT, BAND, BAR_INFO = (
    0x1e0, 0x210, 0x220, 0x240, 0x260, 0x280, 0x290, 0x2d0
)
EDIT_CLASS = 0x2e0
IMPORTS = {symbol: IAT + library * 0x14 + i * 4
           for library, (_, names) in enumerate(LIBRARIES) for i, symbol in enumerate(names)}


def call(name, *args):
    def argument(a):
        if isinstance(a, bytes):
            return a
        return bytes((0x6a, a)) if 0 <= a < 128 else push(a)
    return b''.join(map(argument, reversed(args))) + b'\xff\x15' + dword(va(IMPORTS[name]))


def send(window, msg, wp=0, lp=0):
    return call('SendMessageW', load_eax(window) + b'\x50', msg, wp, lp)


def store(offset, value):
    return b'\xc7\x05' + dword(va(offset)) + dword(value)


def toolbar_image(code, *, invalid=False):
    proc = BASE + TEXT_RVA + ENTRY_OFFSET + len(code)
    code += stack_arg(1) + b'\x3d\x81\0\0\0\x0f\x94\xc0\x0f\xb6\xc0' + RET16
    assert ENTRY_OFFSET + len(code) <= 0x600
    pe = fixture()
    data = bytearray(0x400)
    offset = 0xa0
    for i, (dll, names) in enumerate(LIBRARIES):
        library = DLL + 0x10 * i
        encoded = dll.encode('ascii') + b'\0'
        data[library:library + len(encoded)] = encoded
        lookup, iat = LOOKUP + i * 0x14, IAT + i * 0x14
        struct.pack_into('<IIIII', data, i * 20, DATA_RVA + lookup, 0, 0, DATA_RVA + library, DATA_RVA + iat)
        for j, name in enumerate(names):
            entry = b'\0\0' + name.encode('ascii') + b'\0'
            data[offset:offset + len(entry)] = entry
            for table in (lookup, iat):
                struct.pack_into('<I', data, table + j * 4, DATA_RVA + offset)
            offset += len(entry)
    struct.pack_into('<2I', data, ICC, 8, 0x404)
    struct.pack_into('<10I', data, WNDCLASS, 0, proc, 0, 0, BASE, 0, 0, 0, 0, va(CLASS))
    for off, s in ((CLASS, 'Rift86ToolbarTrial'), (TOOL_CLASS, 'ToolbarWindow32'), (BAR_CLASS, 'ReBarWindow32'),
                   (EDIT_CLASS, 'Edit'), (LABEL, '열기'), (NEW_LABEL, '문서')):
        encoded = (s + '\0').encode('utf-16-le')
        data[off:off + len(encoded)] = encoded
    struct.pack_into('<10I', data, BUTTON, 0xfffffffe, 502, 4, 37, 0x300000 if invalid else va(LABEL),
                     20, 503, 0x100, 0, 0xffffffff)
    struct.pack_into('<4IBBH3I', data, INFO, 32, 0x80000002, 0, 0, 0, 0, 0, 0, va(NEW_LABEL), 0)
    # PE32 REBARBANDINFOW has iImage at +28 even when RBBIM_IMAGE is clear.
    struct.pack_into('<12I', data, BAND, 56, 0x31, 2, 0, 0, 0, 0, 0xffffffff, 0, 20, 24, 0)
    struct.pack_into('<I', data, BAR_INFO, 12)
    struct.pack_into('<II', pe, OPTIONAL + 104, DATA_RVA, 60)
    struct.pack_into('<II', pe, OPTIONAL + 192, DATA_RVA + IAT, 0x1c)
    struct.pack_into('<II', pe, OPTIONAL + 4, 0x600, len(data))
    struct.pack_into('<I', pe, SECTIONS + 8, ENTRY_OFFSET + len(code))
    struct.pack_into('<I', pe, SECTIONS + 16, 0x600)
    struct.pack_into('<III', pe, SECTIONS + 40 + 8, len(data), DATA_RVA, len(data))
    struct.pack_into('<I', pe, SECTIONS + 40 + 20, TEXT_RAW + 0x600)
    pe[DATA_RAW:] = bytes(0x400) + data
    start = TEXT_RAW + ENTRY_OFFSET
    pe[start:start + len(code)] = code
    return pe


def toolbar_fixture(*, invalid=False):
    code = call('InitCommonControlsEx', va(ICC)) + guard(1, 1)
    code += call('RegisterClassW', va(WNDCLASS)) + guard(0, 2, nonzero=True)
    code += call('CreateWindowExW', 0, va(CLASS), 0, 0x80000000, 0, 0, 180, 80, 0, 0, BASE, 0)
    code += guard(0, 3, nonzero=True) + store_eax(PARENT)
    parent = load_eax(PARENT) + b'\x50'
    code += call('CreateWindowExW', 0, va(TOOL_CLASS), 0, 0x40000000, 0, 0, 150, 26, parent, 101, BASE, 0)
    code += guard(0, 4, nonzero=True) + store_eax(TOOLBAR)
    code += send(TOOLBAR, 0x41e, 20)
    code += send(TOOLBAR, 0x444, 2, va(BUTTON)) + guard(1, 5)
    if invalid:
        return toolbar_image(code + return_value(PASS), invalid=True)
    code += store(LABEL, 0)  # The control owns the copied string after the call.
    code += send(TOOLBAR, 0x44b, 502, va(OUT)) + guard(2, 6)
    code += load_eax(OUT) + guard(int.from_bytes('열기'.encode('utf-16-le'), 'little'), 7)
    code += send(TOOLBAR, 0x440, 0, va(INFO)) + guard(1, 8)
    code += send(TOOLBAR, 0x44b, 502, va(OUT)) + guard(2, 9)
    code += load_eax(OUT) + guard(int.from_bytes('문서'.encode('utf-16-le'), 'little'), 10)
    code += send(TOOLBAR, 0x44b, 999, va(OUT)) + guard(0xffffffff, 11)
    code += store(INFO + 4, 0x40) + store(INFO + 16, 34 << 16)
    code += send(TOOLBAR, 0x440, 503, va(INFO)) + guard(1, 12)
    code += store(INFO + 16, 0) + send(TOOLBAR, 0x43f, 503, va(INFO)) + guard(1, 13)
    code += load_eax(INFO + 16) + b'\xc1\xe8\x10' + guard(34, 14)
    code += send(TOOLBAR, 0x433, 502, va(RECT)) + guard(1, 15)
    code += send(TOOLBAR, 0x404, 502, 1) + guard(1, 16)
    code += send(TOOLBAR, 0x40c, 502) + guard(0, 17, nonzero=True)
    code += call('CreateWindowExW', 0, va(BAR_CLASS), 0, 0x40000000, 0, 0, 150, 26, parent, 102, BASE, 0)
    code += guard(0, 18, nonzero=True) + store_eax(REBAR)
    code += send(REBAR, 0x404, 0, va(BAR_INFO)) + guard(1, 19)
    code += load_eax(TOOLBAR) + store_eax(BAND + 32)
    code += send(REBAR, 0x40a, 0xffffffff, va(BAND)) + guard(1, 20)
    code += send(REBAR, 0x40c) + guard(1, 21)
    code += call('CreateWindowExW', 0, va(EDIT_CLASS), 0, 0x40000000, 0, 1, 70, 20,
                 load_eax(TOOLBAR) + b'\x50', 103, BASE, 0)
    code += guard(0, 22, nonzero=True) + store_eax(EDIT)
    code += send(EDIT, 0x30) + send(EDIT, 0x0c, 0, va(NEW_LABEL)) + guard(1, 23)
    code += send(EDIT, 0x0d, 3, va(OUT)) + guard(2, 24)
    code += load_eax(OUT) + guard(int.from_bytes('문서'.encode('utf-16-le'), 'little'), 25)
    code += send(EDIT, 0xb1, 0, 2) + send(EDIT, 0xb0, va(OUT), va(OUT+4)) + guard(0x20000, 26)
    code += call('DestroyWindow', parent) + guard(1, 27)
    return toolbar_image(code + return_value(PASS))


class ToolbarTests(unittest.TestCase):
    def invoke(self, **kwargs):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, 'toolbar-control.exe')
            path.write_bytes(toolbar_fixture(**kwargs))
            return subprocess.run([runner, '--trace', '--process', str(path)],
                                  capture_output=True, text=True, timeout=10)

    def test_toolbar_workflow(self):
        result = self.invoke()
        self.assertEqual(result.returncode, PASS, result.stderr)

    def test_bad_label_address(self):
        result = self.invoke(invalid=True)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn('(access 0x00300000)', result.stderr)


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
