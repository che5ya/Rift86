"""Exercise message-only PE32 windows and posted UI work across threads."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import BASE, dword, load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, ENTRY_OFFSET, OPTIONAL, SECTIONS, TEXT_RAW, TEXT_RVA, fixture, return_value
from test_window_cli import RET16, guard, stack_arg

PASS = 77
LIBRARIES = (
    ('USER32.dll', ('RegisterClassW', 'CreateWindowExW', 'PostMessageW', 'GetMessageW',
                    'PeekMessageW', 'DispatchMessageW', 'DestroyWindow', 'DefWindowProcW')),
    ('KERNEL32.dll', ('CreateThread', 'WaitForSingleObject', 'CloseHandle', 'GetCurrentThreadId')),
)
IAT = 0x90
def import_slots(libraries):
    return {name: IAT + dll * 0x24 + i * 4
            for dll, (_, names) in enumerate(libraries) for i, name in enumerate(names)}


IMPORTS = import_slots(LIBRARIES)
WINDOW, OTHER, HANDLE, MSG, PROC_THREAD, MAIN_THREAD, OBSERVED, STACK = (
    0x1d0, 0x1d4, 0x1d8, 0x1e0, 0x200, 0x204, 0x208, 0x20c)
CLASS, WC, PAYLOAD = 0x230, 0x270, 0x2b0
WORKER_RVA, PROC_RVA = TEXT_RVA + 0x400, TEXT_RVA + 0x500
TASK, OTHER_TASK = 0x401, 0x402
RET4 = b'\xc2\x04\0'


def call(name, *args):
    def arg(value):
        if isinstance(value, bytes):
            return value
        return bytes((0x6a, value)) if 0 <= value < 128 else push(value)
    return b''.join(map(arg, reversed(args))) + b'\xff\x15' + dword(va(IMPORTS[name]))


def saved(off):
    return load_eax(off) + b'\x50'


def compare(off, error):
    return b'\x3b\x05' + dword(va(off)) + b'\x74\x06' + return_value(error)


def message_code():
    code = b'\x8b\xc4' + store_eax(STACK)
    code += call('RegisterClassW', va(WC)) + guard(0, 1, nonzero=True)
    for target in (WINDOW, OTHER):
        code += call('CreateWindowExW', 0, va(CLASS), 0, 0, 0, 0, 0, 0, 0xfffffffd, 0, BASE, 0)
        code += guard(0, 2, nonzero=True) + store_eax(target)
    hwnd, other = saved(WINDOW), saved(OTHER)
    code += call('GetCurrentThreadId') + store_eax(MAIN_THREAD)
    code += call('PostMessageW', other, OTHER_TASK, 0, 0) + guard(0, 3, nonzero=True)
    code += call('PostMessageW', hwnd, OTHER_TASK, 0, 0) + guard(0, 4, nonzero=True)
    code += call('PeekMessageW', va(MSG), hwnd, TASK, TASK, 1) + guard(0, 5)
    code += call('CreateThread', 0, 0, BASE + WORKER_RVA, 0, 0, 0)
    code += guard(0, 6, nonzero=True) + store_eax(HANDLE)
    code += call('GetMessageW', va(MSG), hwnd, TASK, TASK) + guard(1, 7)
    code += load_eax(MSG) + compare(WINDOW, 8) + load_eax(MSG + 4) + guard(TASK, 9)
    code += load_eax(MSG + 8) + guard(11, 10) + load_eax(MSG + 12) + guard(va(PAYLOAD), 11)
    code += call('DispatchMessageW', va(MSG)) + guard(123, 12)
    code += load_eax(OBSERVED) + guard(53, 13) + load_eax(PROC_THREAD) + compare(MAIN_THREAD, 14)
    for flags, present in ((0, True), (1, True), (1, False)):
        code += call('PeekMessageW', va(MSG), hwnd, OTHER_TASK, OTHER_TASK, flags)
        code += guard(0, 16 + flags, nonzero=present)
    code += call('PeekMessageW', va(MSG), other, OTHER_TASK, OTHER_TASK, 1) + guard(0, 18, nonzero=True)
    code += call('WaitForSingleObject', saved(HANDLE), 3000) + guard(0, 19)
    code += call('CloseHandle', saved(HANDLE)) + guard(0, 20, nonzero=True)
    code += call('DestroyWindow', hwnd) + guard(0, 21, nonzero=True)
    code += call('PostMessageW', hwnd, TASK, 0, 0) + guard(0, 22)
    code += call('DestroyWindow', other) + guard(0, 23, nonzero=True)
    code += b'\x8b\xc4' + compare(STACK, 24) + return_value(PASS)
    return code


def post_message_fixture(*, invalid_tail=False):
    main = message_code()
    worker = call('PostMessageW', saved(WINDOW), TASK, 11, va(PAYLOAD)) + guard(0, 33, RET4, nonzero=True)
    worker += b'\x31\xc0' + RET4
    task = stack_arg(3) + b'\x8b\x00\x03\x44\x24\x0c' + store_eax(OBSERVED)
    task += call('GetCurrentThreadId') + store_eax(PROC_THREAD) + b'\xb8' + dword(123) + RET16
    proc = stack_arg(1) + b'\x3d' + dword(TASK) + b'\x75' + bytes([len(task)]) + task
    # The negative route jumps to a zero-argument API from a four-argument WNDPROC.
    default = 'GetCurrentThreadId' if invalid_tail else 'DefWindowProcW'
    proc += b'\xff\x25' + dword(va(IMPORTS[default]))
    return window_message_image(main, worker, proc, LIBRARIES)


def window_message_image(main, worker, proc, libraries):
    pe = fixture()
    code = pe[TEXT_RAW:TEXT_RAW + ENTRY_OFFSET] + main
    assert len(code) <= WORKER_RVA - TEXT_RVA
    code = code.ljust(WORKER_RVA - TEXT_RVA, b'\xcc') + worker
    code = code.ljust(PROC_RVA - TEXT_RVA, b'\xcc') + proc
    data = bytearray(0x400)
    offset = 0x100
    for i, (dll, names) in enumerate(libraries):
        lookup, iat, library = 0x40 + i*0x24, IAT + i*0x24, 0xe0 + i*0x10
        assert len(names) < 9
        raw = dll.encode('ascii') + b'\0'
        data[library:library + len(raw)] = raw
        struct.pack_into('<IIIII', data, i*20, DATA_RVA + lookup, 0, 0, DATA_RVA + library, DATA_RVA + iat)
        for j, name in enumerate(names):
            raw = b'\0\0' + name.encode('ascii') + b'\0'
            data[offset:offset + len(raw)] = raw
            for table in (lookup, iat):
                struct.pack_into('<I', data, table + 4*j, DATA_RVA + offset)
            offset += len(raw)
    assert offset <= WINDOW
    label = 'Rift86PostedTask\0'.encode('utf-16-le')
    data[CLASS:CLASS + len(label)] = label
    struct.pack_into('<10I', data, WC, 0, BASE + PROC_RVA, 0, 0, BASE, 0, 0, 0, 0, va(CLASS))
    struct.pack_into('<I', data, PAYLOAD, 42)
    struct.pack_into('<II', pe, OPTIONAL + 104, DATA_RVA, 20 * (len(libraries) + 1))
    struct.pack_into('<II', pe, OPTIONAL + 192, DATA_RVA + IAT, iat - IAT + 4 * (len(names) + 1))
    struct.pack_into('<II', pe, OPTIONAL + 4, 0x600, len(data))
    struct.pack_into('<I', pe, SECTIONS + 8, len(code))
    struct.pack_into('<I', pe, SECTIONS + 16, 0x600)
    struct.pack_into('<I', pe, SECTIONS + 48, len(data))
    struct.pack_into('<II', pe, SECTIONS + 56, len(data), TEXT_RAW + 0x600)
    return pe[:TEXT_RAW] + code.ljust(0x600, b'\0') + data


class PostMessageTests(unittest.TestCase):
    def invoke(self, **kwargs):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, 'post-message-control.exe')
            path.write_bytes(post_message_fixture(**kwargs))
            return subprocess.run([runner, '--trace', '--process', str(path)],
                                  capture_output=True, text=True, timeout=10)

    def test_worker_posts_to_ui_and_peek_honors_filters(self):
        result = self.invoke()
        self.assertEqual(result.returncode, PASS, result.stderr)

    def test_import_tail_jump_with_wrong_stack_is_rejected(self):
        result = self.invoke(invalid_tail=True)
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn('unbalanced stack', result.stderr)


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
