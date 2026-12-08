"""Exercise the locked instructions used by SumatraPDF's startup code."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_pe_cli import DATA_RAW, DATA_RVA, ENTRY_OFFSET, TEXT_RVA, fixture, return_value


def cmpxchg_fixture():
    address = 0x400000 + DATA_RVA
    code = bytearray(b"\x53")  # Preserve the Win32 caller's EBX.
    branches = []

    def dword(instruction, value):
        code.extend(instruction + struct.pack("<I", value))

    def expect_equal(instruction, value):
        dword(instruction, value)
        branches.append(len(code) + 2)
        code.extend(b"\x0f\x85\0\0\0\0")  # JNE fail

    dword(b"\xbb", address)  # MOV EBX, data
    dword(b"\xb9", 0x55667788)  # MOV ECX, replacement
    for initial, expected, flags in ((1, 0x55667788, 0x44), (0x80000000, 1, 0x814)):
        code.extend(b"\xc7\x03\x01\0\0\0")  # MOV DWORD PTR [EBX], 1
        dword(b"\xb8", initial)
        code.extend(b"\xf0\x0f\xb1\x0b")  # LOCK CMPXCHG [EBX], ECX
        code.extend(b"\x9c\x5a\x81\xe2\xd5\x08\0\0")  # Save arithmetic flags in EDX.
        expect_equal(b"\x81\xfa", flags)
        expect_equal(b"\x3d", 1)  # EAX is the previous value in both cases.
        expect_equal(b"\x81\x3b", expected)
        expect_equal(b"\x81\xf9", 0x55667788)

    dword(b"\xb8", address)  # MOV EAX, data
    dword(b"\xc7\x00", 0x7fffffff)
    for modrm, expected, flags in ((0x00, 0x80000000, 0x895), (0x08, 0x7fffffff, 0x815)):
        code.extend(b"\x83\x38\xff")  # CMP DWORD PTR [EAX], -1 sets CF.
        code.extend(bytes((0xf0, 0xff, modrm)))  # LOCK INC/DEC DWORD PTR [EAX].
        code.extend(b"\x9c\x5a\x81\xe2\xd5\x08\0\0")
        expect_equal(b"\x81\xfa", flags)
        expect_equal(b"\x81\x38", expected)

    dword(b"\xbb", 1)
    code.extend(b"\xf0\x0f\xc1\x18")  # LOCK XADD DWORD PTR [EAX], EBX.
    code.extend(b"\x9c\x5a\x81\xe2\xd5\x08\0\0")
    expect_equal(b"\x81\xfa", 0x894)
    expect_equal(b"\x81\xfb", 0x7fffffff)
    expect_equal(b"\x81\x38", 0x80000000)

    dword(b"\xbb", address)
    dword(b"\xc7\x00", 3)
    code.extend(b"\xf0\x0f\xc1\x1b")  # EBX is also the base of the destination.
    expect_equal(b"\x81\xfb", 3)
    expect_equal(b"\x81\x38", address + 3)

    dword(b"\xb8", 17)
    code.extend(b"\x0f\xc1\xc0")  # XADD EAX, EAX must leave the sum.
    expect_equal(b"\x3d", 34)
    dword(b"\xb8", 0xabcd2001)
    code.extend(b"\x0f\xc0\xe0")  # XADD AL, AH.
    expect_equal(b"\x3d", 0xabcd0121)

    code.extend(b"\x5b" + return_value(42))
    for displacement in branches:
        struct.pack_into("<i", code, displacement, len(code) - displacement - 4)
    code.extend(b"\x5b" + return_value(1))
    image = fixture(code)
    struct.pack_into("<I", image, DATA_RAW, 0)
    return image


class CmpxchgTests(unittest.TestCase):
    def run_guest(self, image):
        with tempfile.TemporaryDirectory() as directory:
            guest = Path(directory, "cmpxchg.exe")
            guest.write_bytes(image)
            return subprocess.run([runner, str(guest)], capture_output=True, text=True, timeout=5)

    def test_locked_operations_and_flags(self):
        run = self.run_guest(cmpxchg_fixture())
        self.assertEqual((run.returncode, run.stdout), (0, "42\n"), run.stderr)

    def test_mismatch_still_requires_a_writable_destination(self):
        address = 0x400000 + TEXT_RVA + ENTRY_OFFSET
        code = b"\xbb" + struct.pack("<I", address) + b"\x31\xc0\xf0\x0f\xb1\x0b\xc3"
        run = self.run_guest(fixture(code))
        self.assertEqual(run.returncode, 1, run.stderr)
        self.assertIn("guest memory fault", run.stderr)
        self.assertIn(f"access 0x{address:08x}", run.stderr)

    def test_partial_register_destinations(self):
        # CMPXCHG CL, CH and CMPXCHG CX, DX. Both fail the comparison and
        # copy the original destination to AL or AX, preserving upper EAX.
        setup = b"\xb8\x00\x33\x22\x11\xb9\x78\x56\x34\x12"
        for opcode, expected in ((b"\x0f\xb0\xe9", 0x11223378),
                                 (b"\x66\x0f\xb1\xd1", 0x11225678)):
            with self.subTest(opcode=opcode.hex()):
                run = self.run_guest(fixture(setup + opcode + b"\xc3"))
                self.assertEqual((run.returncode, run.stdout), (0, f"{expected}\n"), run.stderr)

    def test_lock_rejects_register_destinations_and_non_rmw_opcodes(self):
        for opcode in (b"\x0f\xb1\xc8", b"\x0f\xc1\xc0", b"\xff\xc0", b"\xff\xc8", b"\x89\x0b", b"\x90"):
            with self.subTest(opcode=opcode.hex()):
                run = self.run_guest(fixture(b"\xf0" + opcode + b"\xc3"))
                self.assertEqual(run.returncode, 1, run.stderr)
                self.assertIn("unsupported instruction", run.stderr)


if __name__ == "__main__":
    runner = str(Path(sys.argv[1]).resolve())
    unittest.main(argv=[sys.argv[0]])
