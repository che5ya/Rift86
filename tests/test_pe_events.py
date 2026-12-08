"""Exercise the same i386 event calls in native Windows and Rift86."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, ENTRY_OFFSET, OPTIONAL, fixture, return_value
from test_window_cli import guard

PASS = 52
LOOKUP, IAT, DLL = 0x30, 0x60, 0x90
HANDLE, SECOND, STACK, WIDE, ANSI = 0x1a0, 0x1a4, 0x1a8, 0x1b0, 0x1e0
IMPORTS = ("CreateEventW", "CreateEventA", "OpenEventW", "SetEvent", "ResetEvent", "CloseHandle",
           "WaitForSingleObject", "WaitForSingleObjectEx", "WaitForMultipleObjects",
           "WaitForMultipleObjectsEx", "GetLastError")


def call(name, *args):
    def argument(arg):
        if isinstance(arg, bytes):
            return arg
        return bytes((0x6a, arg)) if 0 <= arg < 128 else push(arg)

    pushes = b"".join(map(argument, reversed(args)))
    iat = va(IAT + 4 * IMPORTS.index(name))
    return pushes + b"\xff\x15" + struct.pack("<I", iat)


def saved(offset):
    return load_eax(offset) + b"\x50"


def event_image(code):
    code += return_value(PASS)
    assert len(code) + ENTRY_OFFSET + 6 <= 0x200
    pe = fixture(code)
    data = bytearray(0x200)
    struct.pack_into("<IIIII", data, 0, DATA_RVA + LOOKUP, 0, 0, DATA_RVA + DLL, DATA_RVA + IAT)
    data[DLL:DLL + 13] = b"KERNEL32.dll\0"
    offset = 0xa0
    for i, name in enumerate(IMPORTS):
        entry = b"\0\0" + name.encode("ascii") + b"\0"
        for table in (LOOKUP, IAT):
            struct.pack_into("<I", data, table + 4 * i, DATA_RVA + offset)
        data[offset:offset + len(entry)] = entry
        offset += len(entry)
    assert offset <= HANDLE
    name = "R86Trial-1ef4036c\0"
    data[WIDE:WIDE + 2 * len(name)] = name.encode("utf-16-le")
    data[ANSI:ANSI + len(name)] = name.encode("ascii")
    struct.pack_into("<II", pe, OPTIONAL + 96 + 8, DATA_RVA, 40)
    struct.pack_into("<II", pe, OPTIONAL + 96 + 12 * 8, DATA_RVA + IAT, 4 * (len(IMPORTS) + 1))
    pe[DATA_RAW:DATA_RAW + len(data)] = data
    return pe


def named_event_fixture():
    event, other = saved(HANDLE), saved(SECOND)
    code = b"\x8b\xc4" + store_eax(STACK)
    code += call("CreateEventW", 0, 1, 0, va(WIDE))
    no_event = call("GetLastError") + b"\xc3"
    code += b"\x85\xc0\x75" + bytes([len(no_event)]) + no_event + store_eax(HANDLE)
    code += call("CreateEventA", 0, 0, 1, va(ANSI)) + guard(0, 2, nonzero=True)
    code += store_eax(SECOND) + call("GetLastError") + guard(183, 3)
    code += call("WaitForSingleObject", other, 1) + guard(258, 4)
    code += call("SetEvent", event) + guard(0, 5, nonzero=True)
    code += call("WaitForSingleObject", other, 0) + guard(0, 6)
    code += call("CloseHandle", other) + guard(0, 7, nonzero=True)
    code += call("OpenEventW", 0x100000, 0, va(WIDE)) + guard(0, 8, nonzero=True) + store_eax(SECOND)
    code += call("SetEvent", other) + guard(0, 9) + call("GetLastError") + guard(5, 10)
    code += call("WaitForSingleObjectEx", other, 0, 1) + guard(0, 11)
    code += call("ResetEvent", event) + guard(0, 12, nonzero=True)
    code += call("WaitForSingleObject", other, 0) + guard(258, 13)
    code += call("CloseHandle", other) + guard(0, 14, nonzero=True)
    code += call("CloseHandle", event) + guard(0, 15, nonzero=True)
    code += call("OpenEventW", 0x100000, 0, va(WIDE)) + guard(0, 16) + call("GetLastError") + guard(2, 17)
    code += b"\x3b\x25" + struct.pack("<I", va(STACK)) + b"\x74\x06" + return_value(18)
    return event_image(code)


def wait_event_fixture():
    first, second = saved(HANDLE), saved(SECOND)
    code = call("CreateEventA", 0, 0, 1, 0) + guard(0, 1, nonzero=True) + store_eax(HANDLE)
    code += call("CreateEventW", 0, 0, 0, 0) + guard(0, 2, nonzero=True) + store_eax(SECOND)
    code += call("WaitForMultipleObjects", 2, va(HANDLE), 1, 0) + guard(258, 3)
    code += call("WaitForMultipleObjectsEx", 2, va(HANDLE), 0, 0, 1) + guard(0, 4)
    code += call("WaitForSingleObject", first, 0) + guard(258, 5)
    code += call("SetEvent", second) + guard(0, 6, nonzero=True)
    code += call("WaitForMultipleObjects", 2, va(HANDLE), 0, 0) + guard(1, 7)
    for handle in (first, second):
        code += call("SetEvent", handle) + guard(0, 8, nonzero=True)
    code += call("WaitForMultipleObjectsEx", 2, va(HANDLE), 1, 0, 0) + guard(0, 9)
    for handle in (first, second):
        code += call("WaitForSingleObject", handle, 0) + guard(258, 10)
    code += call("CloseHandle", first) + guard(0, 11, nonzero=True)
    code += call("WaitForSingleObject", first, 0) + guard(0xffffffff, 12)
    code += call("GetLastError") + guard(6, 13)
    code += call("WaitForMultipleObjects", 0, va(HANDLE), 0, 0) + guard(0xffffffff, 14)
    code += call("GetLastError") + guard(87, 15)
    return event_image(code)


class EventTests(unittest.TestCase):
    def run_image(self, data):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, "events.exe")
            path.write_bytes(data)
            return subprocess.run([runner, "--process", str(path)], capture_output=True,
                                  text=True, timeout=5)

    def test_reference_controls(self):
        for build in (named_event_fixture, wait_event_fixture):
            with self.subTest(control=build.__name__):
                run = self.run_image(build())
                self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, "", ""))

    def test_unmapped_inputs(self):
        for code in (call("CreateEventW", 0, 0, 0, 0x300000),
                     call("CreateEventA", 0x300000, 0, 0, 0),
                     call("WaitForMultipleObjects", 2, 0x300000, 1, 0)):
            run = self.run_image(event_image(code))
            self.assertEqual(run.returncode, 1, run.stderr)
            self.assertIn("guest memory fault", run.stderr)
            self.assertIn("0x00300000", run.stderr)


if __name__ == "__main__":
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
