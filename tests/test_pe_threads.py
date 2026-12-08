"""Native i386 and Rift86 thread, TLS and event coordination probes."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import dword, load_eax, push, store_eax, va
from test_pe_cli import DATA_RVA, ENTRY_OFFSET, OPTIONAL, SECTIONS, TEXT_RAW, TEXT_RVA, fixture, return_value
from test_pe_tls import RET12, TLS_DIR, TLS_INDEX, TLS_POINTER
from test_window_cli import guard

PASS = 54
IMPORTS = ("CreateThread", "ResumeThread", "GetExitCodeThread", "ExitThread", "GetCurrentThreadId",
           "CreateEventW", "SetEvent", "WaitForSingleObject", "CloseHandle", "TlsAlloc", "TlsSetValue",
           "TlsGetValue", "GetLastError", "SetLastError")
LOOKUP, IAT, DLL, NAMES = 0x30, 0x70, 0xb0, 0xc0
HANDLE, EVENT, TLS, ID, CODE, STACK = range(0x1b0, 0x1c8, 4)
WORKER = 0x400000 + TEXT_RVA + 0x280


def call(name, *args):
    def argument(arg):
        if isinstance(arg, bytes):
            return arg
        return bytes((0x6a, arg)) if 0 <= arg < 128 else push(arg)

    iat = va(IAT + 4 * IMPORTS.index(name))
    return b"".join(map(argument, reversed(args))) + b"\xff\x15" + dword(iat)


def saved(offset):
    return load_eax(offset) + b"\x50"


def thread_image(main, worker):
    image = fixture()
    text = image[TEXT_RAW:TEXT_RAW + ENTRY_OFFSET] + main
    assert len(text) <= 0x280
    text = text.ljust(0x280, b"\xcc") + worker
    assert len(text) <= 0x400
    struct.pack_into("<I", image, OPTIONAL + 4, 0x400)
    struct.pack_into("<I", image, SECTIONS + 8, len(text))
    struct.pack_into("<I", image, SECTIONS + 16, 0x400)
    struct.pack_into("<I", image, SECTIONS + 40 + 20, 0x600)
    data = bytearray(0x200)
    struct.pack_into("<IIIII", data, 0, DATA_RVA + LOOKUP, 0, 0, DATA_RVA + DLL, DATA_RVA + IAT)
    data[DLL:DLL + 13] = b"KERNEL32.dll\0"
    offset = NAMES
    for i, name in enumerate(IMPORTS):
        entry = b"\0\0" + name.encode("ascii") + b"\0"
        for table in (LOOKUP, IAT):
            struct.pack_into("<I", data, table + 4 * i, DATA_RVA + offset)
        data[offset:offset + len(entry)] = entry
        offset += len(entry)
    assert offset <= HANDLE
    struct.pack_into("<II", image, OPTIONAL + 96 + 8, DATA_RVA, 40)
    struct.pack_into("<II", image, OPTIONAL + 96 + 12 * 8, DATA_RVA + IAT, 4 * (len(IMPORTS) + 1))
    return image[:TEXT_RAW] + text.ljust(0x400, b"\0") + data


def thread_fixture():
    handle, event, tls = map(saved, (HANDLE, EVENT, TLS))
    code = b"\x8b\xc4" + store_eax(STACK)
    code += call("TlsAlloc") + guard(0xffffffff, 1, nonzero=True) + store_eax(TLS)
    code += call("TlsSetValue", tls, 0x1234) + guard(0, 2, nonzero=True)
    code += call("CreateEventW", 0, 0, 0, 0) + guard(0, 3, nonzero=True) + store_eax(EVENT)
    code += call("CreateThread", 0, 0, WORKER, 0xaabbccdd, 4, va(ID))
    code += guard(0, 4, nonzero=True) + store_eax(HANDLE)
    code += call("GetExitCodeThread", handle, va(CODE)) + guard(0, 5, nonzero=True)
    code += load_eax(CODE) + guard(259, 6)
    code += call("WaitForSingleObject", handle, 0) + guard(258, 7)
    code += call("ResumeThread", handle) + guard(1, 8)
    code += call("SetLastError", 77)
    code += call("SetEvent", event) + guard(0, 9, nonzero=True)
    code += call("WaitForSingleObject", handle, 3000) + guard(0, 10)
    code += call("GetLastError") + guard(77, 11)
    code += call("GetExitCodeThread", handle, va(CODE)) + guard(0, 12, nonzero=True)
    code += load_eax(CODE) + guard(42, 13)
    code += call("TlsGetValue", tls) + guard(0x1234, 14)
    code += call("CloseHandle", handle) + guard(0, 15, nonzero=True)
    code += call("GetExitCodeThread", handle, va(CODE)) + guard(0, 16)
    code += call("GetLastError") + guard(6, 17)
    code += call("CloseHandle", event) + guard(0, 18, nonzero=True)
    code += b"\x3b\x25" + dword(va(STACK)) + b"\x74\x06" + return_value(19)
    code += return_value(PASS)

    worker_ret = b"\xc2\x04\x00"
    worker = b"\x8b\x44\x24\x04" + guard(0xaabbccdd, 101, worker_ret)
    worker += call("GetCurrentThreadId") + b"\x3b\x05" + dword(va(ID)) + b"\x74\x08"
    worker += b"\xb8" + dword(102) + worker_ret
    worker += call("TlsGetValue", tls) + guard(0, 103, worker_ret)
    worker += call("TlsSetValue", tls, 0xffff) + guard(0, 104, worker_ret, nonzero=True)
    worker += call("SetLastError", 99)
    worker += call("WaitForSingleObject", event, 3000) + guard(0, 105, worker_ret)
    worker += call("GetLastError") + guard(99, 106, worker_ret)
    worker += call("ExitThread", 42) + b"\xb8" + dword(107) + worker_ret
    return thread_image(code, worker)


def thread_static_tls_fixture():
    record, callbacks, template, observed = 0x1c8, 0x1e0, 0x1e8, 0x1ec
    cb_va = WORKER + 0x80
    handle = saved(HANDLE)
    code = TLS_POINTER + b"\x8b\x00" + guard(7, 1)
    code += TLS_POINTER + b"\xc7\x00" + dword(11)
    code += call("CreateThread", 0, 0, WORKER, 0, 0, 0) + guard(0, 2, nonzero=True) + store_eax(HANDLE)
    code += call("WaitForSingleObject", handle, 3000) + guard(0, 3)
    code += call("GetExitCodeThread", handle, va(CODE)) + guard(0, 4, nonzero=True)
    code += load_eax(CODE) + guard(42, 5) + load_eax(observed) + guard(2, 6)
    code += TLS_POINTER + b"\x8b\x00" + guard(11, 7)
    code += call("CloseHandle", handle) + guard(0, 8, nonzero=True) + return_value(PASS)

    worker = TLS_POINTER + b"\x8b\x00" + guard(22, 101, b"\xc2\x04\x00")
    worker += TLS_POINTER + b"\xc7\x00" + dword(33) + b"\xb8" + dword(42) + b"\xc2\x04\x00"
    attach = TLS_POINTER + b"\x83\x38\x07\x74\x03" + RET12
    attach += b"\x83\x78\x04\x00\x74\x03" + RET12
    attach += b"\xc7\x00" + dword(22) + b"\xff\x05" + dword(va(observed)) + RET12
    cb = b"\x83\x7c\x24\x08\x02\x75" + bytes([len(attach)]) + attach
    cb += b"\x83\x7c\x24\x08\x03\x74\x03" + RET12
    cb += TLS_POINTER + b"\x83\x38\x21\x74\x03" + RET12
    cb += b"\xff\x05" + dword(va(observed)) + RET12
    image = thread_image(code, worker.ljust(0x80, b"\xcc") + cb)
    struct.pack_into("<II", image, TLS_DIR, DATA_RVA + record, 24)
    struct.pack_into("<6I", image, 0x600 + record, va(template), va(template + 4), TLS_INDEX, va(callbacks), 4, 0)
    struct.pack_into("<III", image, 0x600 + callbacks, cb_va, 0, 7)
    return image


class ThreadTests(unittest.TestCase):
    def run_image(self, data):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, "thread-control.exe")
            path.write_bytes(data)
            return subprocess.run([runner, "--process", str(path)], capture_output=True, text=True, timeout=10)

    def test_thread_event_and_tls(self):
        run = self.run_image(thread_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, "", ""))

    def test_worker_static_tls_and_lifecycle_callbacks(self):
        run = self.run_image(thread_static_tls_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, "", ""))

    def test_invalid_thread_output(self):
        code = call("CreateThread", 0, 0, WORKER, 0, 0, 0x300000) + return_value(2)
        run = self.run_image(thread_image(code, return_value(0)))
        self.assertEqual(run.returncode, 1)
        self.assertIn("(access 0x00300000)", run.stderr)


if __name__ == "__main__":
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
