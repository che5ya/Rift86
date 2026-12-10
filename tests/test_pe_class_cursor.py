"""Check shared class state and per-instance state across two PE32 edit controls."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import BASE, dword, load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, ENTRY_OFFSET, OPTIONAL, SECTIONS, TEXT_RAW, TEXT_RVA, fixture, return_value
from test_window_cli import RET16, guard, stack_arg

PASS = 71
IMPORTS = ('RegisterClassW', 'CreateWindowExW', 'LoadCursorW', 'GetClassLongW', 'SetClassLongW',
           'DefWindowProcW', 'DestroyWindow', 'SendMessageW', 'GetWindowLongW', 'SetWindowLongW')
MODIFY_PASS, STYLE_PASS = 75, 76
IAT, LOOKUP, DLL = 0x40, 0x80, 0xc0
PARENT, FIRST, SECOND, OLD, ARROW, IBEAM = 0x100, 0x104, 0x108, 0x10c, 0x110, 0x114
WNDCLASS, CLASS, EDIT_CLASS = 0x140, 0x170, 0x1a0
TITLE, OUTPUT = 0x1b0, 0x1d0
CURSOR_FIELD = 0xfffffff4


def call(name, *args):
    def argument(a):
        if isinstance(a, bytes):
            return a
        return bytes((0x6a, a)) if 0 <= a < 128 else push(a)
    return b''.join(map(argument, reversed(args))) + b'\xff\x15' + dword(va(IAT + 4 * IMPORTS.index(name)))


def saved(offset):
    return load_eax(offset) + b'\x50'


def equal_saved(offset, error):
    return b'\x3b\x05' + dword(va(offset)) + b'\x74\x06' + return_value(error)


def controls_entry():
    code = call('RegisterClassW', va(WNDCLASS)) + guard(0, 1, nonzero=True)
    code += call('CreateWindowExW', 0, va(CLASS), 0, 0x80000000, 0, 0, 220, 110, 0, 0, BASE, 0)
    code += guard(0, 2, nonzero=True) + store_eax(PARENT)
    for control, x in ((FIRST, 0), (SECOND, 80)):
        code += call('CreateWindowExW', 0, va(EDIT_CLASS), 0, 0x40000000, x, 0, 80, 20, saved(PARENT), 0, BASE, 0)
        code += guard(0, 3, nonzero=True) + store_eax(control)
    return code


def class_cursor_fixture():
    code = controls_entry()
    for resource, out in ((32512, ARROW), (32513, IBEAM)):
        code += call('LoadCursorW', 0, resource) + guard(0, 4, nonzero=True) + store_eax(out)
    code += call('GetClassLongW', saved(FIRST), CURSOR_FIELD) + store_eax(OLD)
    code += call('SetClassLongW', saved(FIRST), CURSOR_FIELD, saved(ARROW)) + equal_saved(OLD, 5)
    code += call('GetClassLongW', saved(SECOND), CURSOR_FIELD) + equal_saved(ARROW, 6)
    code += call('SetClassLongW', saved(SECOND), CURSOR_FIELD, saved(IBEAM)) + equal_saved(ARROW, 7)
    code += call('GetClassLongW', saved(FIRST), CURSOR_FIELD) + equal_saved(IBEAM, 8)
    code += call('SetClassLongW', saved(FIRST), CURSOR_FIELD, saved(OLD)) + equal_saved(IBEAM, 9)
    code += call('DefWindowProcW', saved(PARENT), 0x0c, 0, va(TITLE)) + guard(0, 11, nonzero=True)
    code += call('DefWindowProcW', saved(PARENT), 0x0e, 0, 0) + guard(2, 12)
    code += call('DefWindowProcW', saved(PARENT), 0x0d, 3, va(OUTPUT)) + guard(2, 13)
    code += load_eax(OUTPUT) + guard(int.from_bytes('창문'.encode('utf-16-le'), 'little'), 14)
    return control_fixture(code, PASS)


def edit_modify_fixture():
    code = controls_entry()
    code += call('SendMessageW', saved(FIRST), 0xb8, 0, 0) + guard(0, 16)
    code += call('SendMessageW', saved(FIRST), 0xb9, 1, 0)
    code += call('SendMessageW', saved(FIRST), 0xb8, 0, 0) + guard(0, 17, nonzero=True)
    code += call('SendMessageW', saved(SECOND), 0xb8, 0, 0) + guard(0, 18)
    code += call('SendMessageW', saved(FIRST), 0xb9, 0, 0)
    code += call('SendMessageW', saved(FIRST), 0xb8, 0, 0) + guard(0, 19)
    code += call('SendMessageW', saved(FIRST), 0xb9, 1, 0)
    code += call('SendMessageW', saved(FIRST), 0x0c, 0, va(TITLE)) + guard(0, 20, nonzero=True)
    code += call('SendMessageW', saved(FIRST), 0xb8, 0, 0) + guard(0, 21)
    return control_fixture(code, MODIFY_PASS)


def window_style_fixture(*, refuse_role_change=False):
    code = controls_entry()
    background = saved(SECOND)
    code += call('CreateWindowExW', 0, va(OUTPUT), 0, 0x40000006, 0, 40, 80, 20, saved(PARENT), 0, BASE, 0)
    code += guard(0, 22, nonzero=True) + store_eax(SECOND)
    for index, bit in ((0xfffffff0, 0x00000004), (0xffffffec, 0x00000200)):
        code += call('GetWindowLongW', background, index) + store_eax(OLD)
        code += b'\x35' + dword(bit) + store_eax(ARROW)
        code += call('SetWindowLongW', background, index, saved(ARROW)) + equal_saved(OLD, 23)
        code += call('GetWindowLongW', background, index) + equal_saved(ARROW, 24)
        code += call('SetWindowLongW', background, index, saved(OLD)) + equal_saved(ARROW, 25)
        code += call('GetWindowLongW', background, index) + equal_saved(OLD, 26)
    if refuse_role_change:
        index = 0xfffffff0
        code += call('GetWindowLongW', background, index) + store_eax(OLD)
        code += b'\x35' + dword(0x40000000) + store_eax(ARROW)
        code += call('SetWindowLongW', background, index, saved(ARROW)) + guard(0, 27)
        code += call('GetWindowLongW', background, index) + equal_saved(OLD, 28)
    return control_fixture(code, STYLE_PASS)


def control_fixture(code, exit_code):
    code += call('DestroyWindow', saved(PARENT)) + guard(0, 10, nonzero=True) + return_value(exit_code)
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
    struct.pack_into('<10I', data, WNDCLASS, 0, proc, 0, 0, BASE, 0, 0, 0, 0, va(CLASS))
    for off, name in ((CLASS, 'Rift86CursorTrial'), (EDIT_CLASS, 'Edit'), (TITLE, '창문'), (OUTPUT, 'Static')):
        encoded = (name + '\0').encode('utf-16-le')
        data[off:off + len(encoded)] = encoded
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


class ClassCursorTests(unittest.TestCase):
    def verify_fixture(self, pe, exit_code):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, 'edit-control.exe')
            path.write_bytes(pe)
            result = subprocess.run([runner, '--trace', '--process', str(path)],
                                    capture_output=True, text=True, timeout=10)
        self.assertEqual(result.returncode, exit_code, result.stderr)

    def test_class_cursor_is_shared(self):
        self.verify_fixture(class_cursor_fixture(), PASS)

    def test_modified_state_belongs_to_one_edit_control(self):
        self.verify_fixture(edit_modify_fixture(), MODIFY_PASS)

    def test_style_and_extended_style_return_the_previous_value(self):
        self.verify_fixture(window_style_fixture(), STYLE_PASS)

    def test_style_cannot_change_the_window_parent_role(self):
        self.verify_fixture(window_style_fixture(refuse_role_change=True), STYLE_PASS)


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
