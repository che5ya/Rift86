"""Compare delivered WM_TIMER identifiers between PE32 Windows and Rift86."""
import struct

from test_file_cli import BASE, dword, load_eax, push, store_eax, va
from test_pe_cli import return_value
from test_pe_post_message import CLASS, MSG, OBSERVED, STACK, WC, WINDOW, compare, import_slots, saved, window_message_image
from test_window_cli import RET16, guard, stack_arg

PASS = 79
WM_TIMER = 0x113
TIMER_ID = 0xa3456789
LIBRARIES = (
    ('USER32.dll', ('RegisterClassW', 'CreateWindowExW', 'SetTimer', 'KillTimer',
                    'PeekMessageW', 'DispatchMessageW', 'DestroyWindow')),
    ('KERNEL32.dll', ('Sleep',)),
)
IMPORTS = import_slots(LIBRARIES)


def call(name, *args):
    def arg(value):
        if isinstance(value, bytes):
            return value
        return bytes((0x6a, value)) if 0 <= value < 128 else push(value)
    return b''.join(map(arg, reversed(args))) + b'\xff\x15' + dword(va(IMPORTS[name]))


def wait_for_tick(hwnd):
    poll_count = MSG + 28
    code = b'\xb8' + dword(200) + store_eax(poll_count)
    poll = call('PeekMessageW', va(MSG), hwnd, WM_TIMER, WM_TIMER, 1) + b'\x85\xc0'
    retry = call('Sleep', 10) + b'\xff\x0d' + dword(va(poll_count))
    code += poll + b'\x75' + bytes((len(retry) + 8,))
    code += retry + b'\x75' + struct.pack('b', -(len(poll) + len(retry) + 4)) + return_value(7)
    return code


def timer_fixture():
    hwnd = saved(WINDOW)
    code = b'\x8b\xc4' + store_eax(STACK)
    code += call('RegisterClassW', va(WC)) + guard(0, 1, nonzero=True)
    code += call('CreateWindowExW', 0, va(CLASS), 0, 0, 0, 0, 0, 0, 0xfffffffd, 0, BASE, 0)
    code += guard(0, 2, nonzero=True) + store_eax(WINDOW)
    code += call('KillTimer', hwnd, TIMER_ID) + guard(0, 3)
    code += call('SetTimer', hwnd, TIMER_ID, 10000, 0) + guard(0, 4, nonzero=True)
    code += call('SetTimer', hwnd, TIMER_ID, 20, 0) + guard(0, 5, nonzero=True)
    code += wait_for_tick(hwnd)
    code += load_eax(MSG) + compare(WINDOW, 8) + load_eax(MSG + 4) + guard(WM_TIMER, 9)
    code += load_eax(MSG + 8) + guard(TIMER_ID, 10) + load_eax(MSG + 12) + guard(0, 11)
    code += call('DispatchMessageW', va(MSG))
    code += load_eax(OBSERVED) + guard(TIMER_ID, 12)
    code += call('KillTimer', hwnd, TIMER_ID) + guard(0, 13, nonzero=True)
    code += call('KillTimer', hwnd, TIMER_ID) + guard(0, 14)
    code += call('DestroyWindow', hwnd) + guard(0, 15, nonzero=True)
    code += b'\x8b\xc4' + compare(STACK, 16) + return_value(PASS)
    fired = stack_arg(2) + store_eax(OBSERVED) + b'\x31\xc0' + RET16
    proc = stack_arg(1) + b'\x3d' + dword(WM_TIMER) + b'\x75' + bytes((len(fired),)) + fired
    proc += b'\x3d' + dword(0x81) + b'\x0f\x94\xc0\x0f\xb6\xc0' + RET16
    return window_message_image(code, b'', proc, LIBRARIES)
