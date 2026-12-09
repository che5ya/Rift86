"""Exercise the PE32 menu tree and window attachment on native x86 and Rift86."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import BASE, dword, load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, ENTRY_OFFSET, OPTIONAL, SECTIONS, TEXT_RVA, fixture, return_value
from test_window_cli import RET16, guard, stack_arg

PASS = 68
IMPORTS = ('CreateMenu', 'CreatePopupMenu', 'AppendMenuW', 'GetMenuItemCount', 'GetMenuItemID',
           'GetSubMenu', 'SetMenuItemInfoW', 'GetMenuItemInfoW', 'CheckMenuItem', 'RemoveMenu',
           'RegisterClassW', 'CreateWindowExW', 'SetMenu', 'GetMenu', 'DestroyWindow', 'DestroyMenu')
IAT, LOOKUP, DLL = 0x40, 0x90, 0xe0
ROOT, POPUP, WINDOW, TEXT, NEW_TEXT, INFO, OUT = 0x100, 0x104, 0x108, 0x110, 0x130, 0x160, 0x1a0
WNDCLASS, CLASS = 0x1e0, 0x208


def call(name, *args):
    def argument(a):
        if isinstance(a, bytes):
            return a
        return bytes((0x6a, a)) if 0 <= a < 128 else push(a)
    return b''.join(map(argument, reversed(args))) + b'\xff\x15' + dword(va(IAT + 4 * IMPORTS.index(name)))


def equal_saved(offset, error):
    return b'\x3b\x05' + dword(va(offset)) + b'\x74\x06' + return_value(error)


def menu_image(code, proc=0):
    assert ENTRY_OFFSET + len(code) <= 0x400
    pe = fixture()
    data = bytearray(0x400)
    data[DLL:DLL + 11] = b'USER32.dll\0'
    struct.pack_into('<IIIII', data, 0, DATA_RVA + LOOKUP, 0, 0, DATA_RVA + DLL, DATA_RVA + IAT)
    offset = 0x240
    for i, name in enumerate(IMPORTS):
        entry = b'\0\0' + name.encode('ascii') + b'\0'
        data[offset:offset + len(entry)] = entry
        for table in (LOOKUP, IAT):
            struct.pack_into('<I', data, table + 4*i, DATA_RVA + offset)
        offset += len(entry)
    for off, value in ((TEXT, '&Open'), (NEW_TEXT, '문서'), (CLASS, 'Rift86MenuTrial')):
        encoded = (value + '\0').encode('utf-16-le')
        data[off:off + len(encoded)] = encoded
    struct.pack_into('<10I', data, WNDCLASS, 0, proc, 0, 0, BASE, 0, 0, 0, 0, va(CLASS))
    struct.pack_into('<12I', data, INFO, 48, 0x40, 0, 0, 0, 0, 0, 0, 0, va(NEW_TEXT), 2, 0)
    struct.pack_into('<12I', data, OUT, 48, 0x43, 0, 0, 0, 0, 0, 0, 0, va(OUT + 48), 8, 0)
    struct.pack_into('<II', pe, OPTIONAL + 104, DATA_RVA, 40)
    struct.pack_into('<II', pe, OPTIONAL + 192, DATA_RVA + IAT, 4 * (len(IMPORTS) + 1))
    for field in (4, 8):
        struct.pack_into('<I', pe, OPTIONAL + field, 0x400)
    for section in (SECTIONS, SECTIONS + 40):
        struct.pack_into('<I', pe, section + 8, ENTRY_OFFSET + len(code) if section == SECTIONS else len(data))
        struct.pack_into('<I', pe, section + 16, 0x400)
    struct.pack_into('<I', pe, SECTIONS + 40 + 20, DATA_RAW + 0x200)
    pe[DATA_RAW:] = bytes(0x200) + data
    start = 0x200 + ENTRY_OFFSET
    pe[start:start + len(code)] = code
    return pe


def menu_fixture():
    root, popup, window = (load_eax(off) + b'\x50' for off in (ROOT, POPUP, WINDOW))
    code = call('CreateMenu') + guard(0, 1, nonzero=True) + store_eax(ROOT)
    code += call('CreatePopupMenu') + guard(0, 2, nonzero=True) + store_eax(POPUP)
    code += call('AppendMenuW', popup, 0, 501, va(TEXT)) + guard(1, 3)
    code += call('AppendMenuW', root, 0x10, popup, va(TEXT)) + guard(1, 4)
    code += call('GetMenuItemCount', root) + guard(1, 5)
    code += call('GetSubMenu', root, 0) + equal_saved(POPUP, 6)
    code += call('GetMenuItemID', popup, 0) + guard(501, 7)
    code += call('SetMenuItemInfoW', root, 501, 0, va(INFO)) + guard(1, 8)
    code += call('CheckMenuItem', root, 501, 8) + guard(0, 9)
    code += call('GetMenuItemInfoW', popup, 0, 1, va(OUT)) + guard(1, 10)
    code += load_eax(OUT + 12) + guard(8, 11) + load_eax(OUT + 16) + guard(501, 12)
    code += load_eax(OUT + 40) + guard(2, 13) + load_eax(OUT + 48) + guard(0xc11cbb38, 14)
    code += call('RegisterClassW', va(WNDCLASS)) + guard(0, 15, nonzero=True)
    code += call('CreateWindowExW', 0, va(CLASS), 0, 0x80000000, 0, 0, 80, 60, 0, 0, BASE, 0)
    code += guard(0, 16, nonzero=True) + store_eax(WINDOW)
    code += call('SetMenu', window, root) + guard(1, 17)
    code += call('GetMenu', window) + equal_saved(ROOT, 18)
    code += call('SetMenu', window, 0) + guard(1, 19)
    code += call('GetMenu', window) + guard(0, 20)
    code += call('RemoveMenu', root, 0, 0x400) + guard(1, 21)
    code += call('GetMenuItemCount', root) + guard(0, 22)
    code += call('DestroyMenu', popup) + guard(1, 23)
    code += call('DestroyMenu', root) + guard(1, 24)
    code += call('DestroyWindow', window) + guard(1, 25) + return_value(PASS)
    proc = BASE + TEXT_RVA + ENTRY_OFFSET + len(code)
    code += stack_arg(1) + b'\x3d\x81\0\0\0\x0f\x94\xc0\x0f\xb6\xc0' + RET16
    return menu_image(code, proc)


class MenuTests(unittest.TestCase):
    def invoke(self, guest):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory, 'menu-control.exe')
            exe.write_bytes(guest)
            return subprocess.run([runner, '--process', str(exe)], capture_output=True, text=True, timeout=5)

    def test_menu_tree_and_window_attachment(self):
        run = self.invoke(menu_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, '', ''))

    def test_invalid_string_range(self):
        code = call('CreateMenu') + b'\xa3' + dword(va(ROOT))
        code += call('AppendMenuW', load_eax(ROOT) + b'\x50', 0, 501, 0x300000) + return_value(PASS)
        run = self.invoke(menu_image(code))
        self.assertEqual(run.returncode, 1, run.stderr)
        self.assertIn('(access 0x00300000)', run.stderr)


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
