"""A self-checking i386 executable with a hidden window and nested WNDPROC.

All imported calls use stdcall (push right to left); the WNDPROC ends in
RET 16. STATE counts outer entry, inner completion and outer completion.
"""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import BASE, dword, load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, OPTIONAL, TEXT_RVA, ENTRY_OFFSET, fixture

SUCCESS = 42
LOOKUP, IAT, LIBRARY = 0x40, 0x60, 0x80
WNDCLASS, CLASS_NAME, STATE, RECEIVED_HWND = 0x120, 0x150, 0x190, 0x194
REGISTER, CREATE, SEND, DESTROY, UNREGISTER = range(5)
NAMES = ("RegisterClassW", "CreateWindowExW", "SendMessageW", "DestroyWindow", "UnregisterClassW")
OUTER, INNER = 0x8001, 0x8002
OUTER_W, OUTER_L = 0x1234, 0x5678
INNER_W, INNER_L = 0x8765, 0x4321
INNER_RESULT, OUTER_RESULT = 71, 72
RET = b"\xc3"
RET16 = b"\xc2\x10\x00"
PUSH_EAX = b"\x50"


def mov(value):
    return b"\xb8" + dword(value)


def stack_arg(index):
    return b"\x8b\x44\x24" + bytes([4 * (index + 1)])  # MOV EAX,[ESP+disp8]


def call(api):
    return b"\xff\x15" + dword(va(IAT + 4 * api))


def push_args(*args):
    return b"".join(push(value) for value in reversed(args))


def cmp_eax(value):
    return b"\x3d" + dword(value)


def guard(value, failure_value, ret=RET, *, nonzero=False):
    # Continue on EAX == value (or EAX != 0 for BOOL/HWND/ATOM). Otherwise return.
    failed = mov(failure_value) + ret
    branch = b"\x75" if nonzero else b"\x74"
    return cmp_eax(value) + branch + bytes([len(failed)]) + failed


def entry():
    code = push(va(WNDCLASS)) + call(REGISTER) + guard(0, 1, nonzero=True)
    code += push_args(0, va(CLASS_NAME), 0, 0x80000000, 0, 0, 0, 0, 0, 0, BASE, 0)
    code += call(CREATE) + guard(0, 2, nonzero=True)
    # Keep the HWND from CreateWindowExW in EAX while pushing the other args.
    code += push_args(OUTER, OUTER_W, OUTER_L) + PUSH_EAX + call(SEND)
    code += guard(OUTER_RESULT, 3)
    code += load_eax(STATE) + guard(3, 4)
    # Destroy the HWND supplied by the nested guest callback.
    code += load_eax(RECEIVED_HWND) + PUSH_EAX + call(DESTROY) + guard(0, 5, nonzero=True)
    code += push_args(va(CLASS_NAME), BASE) + call(UNREGISTER) + guard(0, 6, nonzero=True)
    return code + mov(SUCCESS) + RET


def wndproc(*, inner_ret=RET16, inner_w=INNER_W):
    # WM_NCCREATE returns TRUE during native Windows creation. Other non-app
    # messages, including WM_CREATE, return zero.
    create = mov(1) + RET16
    code = stack_arg(1) + cmp_eax(0x81) + b"\x75" + bytes([len(create)]) + create

    inner = load_eax(STATE) + guard(1, 0, RET16)
    inner += stack_arg(2) + guard(INNER_W, 0, RET16)
    inner += stack_arg(3) + guard(INNER_L, 0, RET16)
    inner += stack_arg(0) + store_eax(RECEIVED_HWND)
    inner += mov(2) + store_eax(STATE) + mov(INNER_RESULT) + inner_ret
    assert len(inner) < 128
    code += cmp_eax(INNER) + b"\x75" + bytes([len(inner)]) + inner

    code += guard(OUTER, 0, RET16)
    code += load_eax(STATE) + guard(0, 0, RET16)
    code += stack_arg(2) + guard(OUTER_W, 0, RET16)
    code += mov(1) + store_eax(STATE)
    # Read the HWND before creating the nested call frame, then send to it.
    code += stack_arg(0) + push_args(INNER, inner_w, INNER_L) + PUSH_EAX + call(SEND)
    code += guard(INNER_RESULT, 0, RET16)
    # The nested callback must have run and restored the outer arguments.
    code += load_eax(STATE) + guard(2, 0, RET16)
    code += stack_arg(3) + guard(OUTER_L, 0, RET16)
    return code + mov(3) + store_eax(STATE) + mov(OUTER_RESULT) + RET16


def window_fixture(*, inner_ret=RET16, inner_w=INNER_W):
    main = entry()
    callback = BASE + TEXT_RVA + ENTRY_OFFSET + len(main)
    code = main + wndproc(inner_ret=inner_ret, inner_w=inner_w)
    assert ENTRY_OFFSET + len(code) + 6 <= 0x200  # All code fits .text.
    image = fixture(code)
    section = bytearray(0x200)
    # IMAGE_IMPORT_DESCRIPTOR followed by a zero descriptor. Each table ends
    # with a null thunk; each hint/name is two-byte aligned.
    struct.pack_into("<IIIII", section, 0, DATA_RVA + LOOKUP, 0, 0, DATA_RVA + LIBRARY, DATA_RVA + IAT)
    struct.pack_into("<II", image, OPTIONAL + 96 + 8, DATA_RVA, 40)
    struct.pack_into("<II", image, OPTIONAL + 96 + 12 * 8, DATA_RVA + IAT, 4 * (len(NAMES) + 1))
    section[LIBRARY:LIBRARY + 11] = b"USER32.dll\0"
    pos = 0xa0
    for i, name in enumerate(NAMES):
        hint_name = b"\0\0" + name.encode("ascii") + b"\0"
        section[pos:pos + len(hint_name)] = hint_name
        for table in (LOOKUP, IAT):
            struct.pack_into("<I", section, table + 4 * i, DATA_RVA + pos)
        pos += (len(hint_name) + 1) & ~1
    assert pos <= WNDCLASS

    # 32-bit WNDCLASSW with procedure, module instance and class name.
    struct.pack_into("<10I", section, WNDCLASS, 0, callback, 0, 0, BASE, 0, 0, 0, 0, va(CLASS_NAME))
    name = "Rift86NestedTest\0".encode("utf-16-le")
    section[CLASS_NAME:CLASS_NAME + len(name)] = name
    image[DATA_RAW:DATA_RAW + len(section)] = section
    return image


class WindowTests(unittest.TestCase):
    def invoke(self, image, *options):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp, "window-callback.exe")
            exe.write_bytes(image)
            return subprocess.run([runner, *options, str(exe)], cwd=tmp, capture_output=True,
                                  text=True, check=False, timeout=10)

    def test_process_creation_and_nested_callback(self):
        run = self.invoke(window_fixture(), "--trace", "--process")
        self.assertEqual(run.returncode, SUCCESS, run.stderr)
        self.assertIn("stage=entry status=pass guest_exit=42", run.stderr)
        self.assertEqual(run.stdout, "")

    def test_nested_callback(self):
        run = self.invoke(window_fixture())
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, f"{SUCCESS}\n")

    def test_inner_argument_mismatch(self):
        run = self.invoke(window_fixture(inner_w=INNER_W + 1))
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, "3\n")  # Unexpected outer LRESULT.

    def test_nonexecutable_callback_target(self):
        image = window_fixture()
        data_address = va(WNDCLASS)
        struct.pack_into("<I", image, DATA_RAW + WNDCLASS + 4, data_address)
        run = self.invoke(image)
        self.assertGreater(run.returncode, 0, run.stderr)
        self.assertIn("guest memory fault", run.stderr.lower())
        self.assertIn(f"0x{data_address:08x}", run.stderr.lower())

    def test_unbalanced_callback(self):
        run = self.invoke(window_fixture(inner_ret=RET))
        self.assertGreater(run.returncode, 0, run.stderr)
        self.assertIn("unbalanced", run.stderr.lower())


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--write-fixture":
        Path(sys.argv[2]).write_bytes(window_fixture())
    elif len(sys.argv) == 2:
        runner = str(Path(sys.argv[1]).resolve())
        unittest.main(argv=[sys.argv[0]])
    else:
        sys.exit(f"usage: {sys.argv[0]} RUNNER | --write-fixture PATH")
