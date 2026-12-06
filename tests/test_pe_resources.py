"""Run PE32 resource APIs against a small numeric resource tree with Korean UTF-16."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import DATA_RAW, LIBRARY, call_import, load_eax, push, va
from test_pe_cli import OPTIONAL, PE, RESOURCE_DIR, SECTIONS
from test_process_lookup_cli import DEST, PASS, call, image
from test_window_cli import guard

BASE, RVA, RAW, PAYLOAD = 0x400000, 0x3000, 0x600, 88


def pe(code, names, dll, kind, name, payload):
    guest = image(names, code)
    module = dll.encode() + b"\0"
    guest[DATA_RAW + LIBRARY:DATA_RAW + LIBRARY + len(module)] = module
    struct.pack_into("<H", guest, PE + 6, 3)
    struct.pack_into("<I", guest, OPTIONAL + 56, 0x4000)
    size = PAYLOAD + len(payload)
    struct.pack_into("<II", guest, RESOURCE_DIR, RVA, size)
    struct.pack_into("<8sIIIIIIHHI", guest, SECTIONS + 80, b".rsrc", size,
                     RVA, 0x200, RAW, 0, 0, 0, 0, 0x40000040)
    resource = bytearray(0x200)
    for off, identifier, target in [(0, kind, 0x80000018), (24, name, 0x80000030), (48, 0x0409, 72)]:
        struct.pack_into("<IIHHHHII", resource, off, 0, 0, 0, 0, 0, 1, identifier, target)
    struct.pack_into("<IIII", resource, 72, RVA + PAYLOAD, len(payload), 0, 0)
    resource[PAYLOAD:PAYLOAD + len(payload)] = payload
    return guest + resource


class ResourceApis(unittest.TestCase):
    def check(self, guest, expected=PASS):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory, 'resource.exe')
            exe.write_bytes(guest)
            run = subprocess.run([runner, '--process', str(exe)], cwd=directory, capture_output=True,
                                 timeout=5)
        self.assertEqual(run.returncode, expected, run.stderr)
        if expected == PASS:
            self.assertEqual((run.stdout, run.stderr), (b'', b''))
        return run.stderr

    @staticmethod
    def string(code):
        # Block #3, slot #1 holds 3 UTF-16 units: U+D55C, U+AE00, U+0021.
        block = b'\0\0\x03\x00' + '한글!'.encode('utf-16-le') + bytes(14 * 2)
        return pe(code, ['LoadStringW'], 'USER32.dll', 6, 3, block)

    def test_string_copy_truncation_and_guest_pointer(self):
        code = call(0, BASE, 33, va(DEST), 8) + guard(3, 1)
        code += load_eax(DEST) + guard(0xae00d55c, 2) + load_eax(DEST + 4) + guard(0x21, 3)
        code += call(0, BASE, 33, va(DEST), 2) + guard(1, 4) + load_eax(DEST) + guard(0xd55c, 5)
        code += call(0, BASE, 33, va(DEST), 0) + guard(3, 6)
        code += load_eax(DEST) + guard(BASE + RVA + PAYLOAD + 4, 7)
        code += call(0, BASE, 59, va(DEST), 8) + guard(0, 8)  # Absent block.
        self.check(self.string(code))

    def test_string_buffer_boundary_and_malformed_block(self):
        guest = self.string(call(0, BASE, 33, BASE + 0x1000, 8))
        self.assertIn(b'guest memory fault', self.check(guest, 1))
        code = call(0, BASE, 33, va(DEST), 8) + guard(0, 1)
        for offset, value in [(RAW + 20, 0x80001000), (RAW + 68, 0x80000000),
                              (RAW + 76, 4), (RAW + PAYLOAD + 2, 0xffff)]:
            with self.subTest(offset=offset):
                guest = self.string(code)
                struct.pack_into('<I', guest, offset, value)
                self.check(guest)

    def test_numeric_resource_find_load_lock(self):
        names = ['FindResourceW', 'LoadResource', 'LockResource']
        code = call(0, 0, 7, 10) + guard(BASE + RVA + 72, 1)
        code += b'\x50' + push(BASE) + call_import(1) + guard(BASE + RVA + PAYLOAD, 2)
        code += b'\x50' + call_import(2) + guard(BASE + RVA + PAYLOAD, 3)
        code += b'\x8b\x00' + guard(0x2468ace0, 4)
        code += call(2, va(DEST)) + guard(0, 5)  # Only handles issued by this module.
        self.check(pe(code, names, 'KERNEL32.dll', 10, 7, struct.pack('<I', 0x2468ace0)))

    def test_resource_size_and_decimal_id(self):
        names = ['FindResourceW', 'SizeofResource', 'GetLastError']
        code = call(0, BASE, va(DEST), 10) + guard(BASE + RVA + 72, 1)
        code += b'\x50' + push(BASE) + call_import(1) + guard(4, 2)
        code += call(0, BASE, 8, 10) + guard(0, 3) + call(2) + guard(1814, 4)
        guest = pe(code, names, 'KERNEL32.dll', 10, 7, b'1234')
        guest[DATA_RAW + DEST:DATA_RAW + DEST + 6] = '#7\0'.encode('utf-16-le')
        self.check(guest)

if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
