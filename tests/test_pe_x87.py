"""Check x87 control and status using identical Rift86 and native i386 code."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import load_eax, va
from test_pe_cli import DATA_RAW, ENTRY_OFFSET, TEXT_RVA, fixture, return_value
from test_window_cli import guard


PASS = 51
STACK_PASS = 53
INTEGER_PASS = 58


def x87_fixture():
    def absolute(opcode, offset):
        return opcode + struct.pack("<I", va(offset))

    code = b"\xdb\xe3"  # FNINIT.
    code += absolute(b"\xd9\x3d", 4) + load_eax(4) + guard(0xa5a5037f, 1)
    code += absolute(b"\xd9\x2d", 0)   # FLDCW.
    code += b"\x31\xc9\x9c\x59"      # Save EFLAGS after setting ZF.
    code += b"\xdb\xe2\x9b"          # FNCLEX; FWAIT.
    code += absolute(b"\xd9\x3d", 4) + absolute(b"\xdd\x3d", 8)
    code += b"\x9c\x58\x31\xc8" + guard(0, 2)  # x87 controls preserve EFLAGS.
    code += load_eax(4) + guard(0xa5a5077f, 3)
    code += load_eax(8) + guard(0xa5a50000, 4)
    code += b"\xb8\xef\xcd\xab\x89\xdf\xe0" + guard(0x89ab0000, 5)
    code += b"\xdb\xe3" + absolute(b"\xd9\x3d", 4)
    code += load_eax(4) + guard(0xa5a5037f, 6)
    image = fixture(code + return_value(PASS))
    struct.pack_into("<III", image, DATA_RAW, 0x077f, 0xa5a5a5a5, 0xa5a5a5a5)
    return image


def stack_fixture():
    def absolute(opcode, offset):
        return opcode + struct.pack("<I", va(offset))

    code = b"\xdb\xe3\xd9\xee"  # FNINIT; FLDZ.
    code += absolute(b"\xdd\x15", 16)  # FST qword, retain ST(0).
    code += load_eax(16) + guard(0, 1) + load_eax(20) + guard(0, 2)
    code += b"\x31\xc0\xdf\xe0\x25\x00\x38\x00\x00" + guard(0x3800, 3)
    code += b"\xd9\xe8\xd9\xc1"  # FLD1; FLD ST(1), copying zero.
    code += absolute(b"\xd9\x1d", 24) + load_eax(24) + guard(0, 4)
    code += absolute(b"\xdd\x1d", 16) + load_eax(20) + guard(0x3ff00000, 5)
    code += b"\xdd\xd8"  # FSTP ST(0), discarding the original zero.
    code += absolute(b"\xdd\x05", 0) + absolute(b"\xd9\x1d", 24)  # From binary64 to binary32.
    code += load_eax(24) + guard(0x3f800000, 6)  # Half-ULP tie rounds to even.
    code += absolute(b"\xd9\x2d", 8)  # Round toward positive infinity.
    code += absolute(b"\xdd\x05", 0) + absolute(b"\xd9\x1d", 24)
    code += load_eax(24) + guard(0x3f800001, 7)
    code += absolute(b"\xd9\x05", 12) + absolute(b"\xdd\x1d", 16)  # Negative zero.
    code += load_eax(16) + guard(0, 8) + load_eax(20) + guard(0x80000000, 9)
    code += b"\x31\xc0\xdf\xe0\x25\x3f\x38\x00\x00" + guard(0x20, 10)  # TOP and #P.
    code += absolute(b"\xdd\x1d", 16) + load_eax(20) + guard(0xfff80000, 11)  # Masked underflow.
    code += b"\x31\xc0\xdf\xe0\x25\x41\x38\x00\x00" + guard(0x0841, 12)
    code += b"\xdb\xe3" + absolute(b"\xdd\x05", 32) + absolute(b"\xd9\x1d", 24)
    code += load_eax(24) + guard(0x00800000, 13)  # Round up to the smallest normal.
    code += b"\x31\xc0\xdf\xe0\x25\x3f\x00\x00\x00" + guard(0x20, 14)
    code += b"\xdb\xe3" + absolute(b"\xd9\x2d", 48)
    code += absolute(b"\xdd\x05", 40) + absolute(b"\xd9\x1d", 24)
    code += load_eax(24) + guard(0x00800000, 15)  # Unmasked underflow suppresses the store and pop.
    code += b"\x31\xc0\xdf\xe0\x25\xff\x38\x00\x00" + guard(0x3890, 16) + b"\xdb\xe3"
    image = fixture(code + return_value(STACK_PASS))
    struct.pack_into("<QII", image, DATA_RAW, 0x3ff0000010000000, 0x0b7f, 0x80000000)
    struct.pack_into("<QQH", image, DATA_RAW + 32, 0x380ffffff0000000, 0x36a0000000000000, 0x036f)
    return image


def integer_fixture():
    values = ((b'\xdf\x05', 0, -32768), (b'\xdb\x05', 4, 2147483647),
              (b'\xdf\x2d', 8, -(1 << 63)), (b'\xdf\x2d', 16, (1 << 53) + 1))
    code = b'\xdb\xe3'
    for i, (opcode, offset, value) in enumerate(values):
        code += opcode + struct.pack('<I', va(offset))
        code += b'\xdd\x1d' + struct.pack('<I', va(24))  # Store and pop as binary64.
        low, high = struct.unpack('<II', struct.pack('<d', value))
        code += load_eax(24) + guard(low, 2 * i + 1)
        code += load_eax(28) + guard(high, 2 * i + 2)
    image = fixture(code + return_value(INTEGER_PASS))
    struct.pack_into('<h2xiqq', image, DATA_RAW, *(value for _, _, value in values))
    return image


class X87Tests(unittest.TestCase):
    def run_image(self, image):
        with tempfile.TemporaryDirectory() as directory:
            guest = Path(directory, "x87-control.exe")
            guest.write_bytes(image)
            return subprocess.run([runner, "--process", str(guest)], capture_output=True, text=True, timeout=5)

    def test_control_and_status_words(self):
        run = self.run_image(x87_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, "", ""))

    def test_stack_and_real_stores(self):
        run = self.run_image(stack_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (STACK_PASS, "", ""))

    def test_signed_integer_loads(self):
        run = self.run_image(integer_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (INTEGER_PASS, "", ""))

    def test_wide_store_checks_the_full_range(self):
        address = 0x400000 + TEXT_RVA + ENTRY_OFFSET
        # The first four bytes lie before .text. The second four overlap it.
        destination = 0x400000 + TEXT_RVA - 4
        code = b"\xd9\xee\xdd\x1d" + struct.pack("<I", destination) + b"\xc3"
        run = self.run_image(fixture(code))
        self.assertEqual(run.returncode, 1, run.stderr)
        self.assertIn(f"guest memory fault at 0x{address + 2:08x}", run.stderr)
        self.assertIn(f"access 0x{destination:08x}", run.stderr)

    def test_store_rejects_overlapping_code(self):
        address = 0x400000 + TEXT_RVA + ENTRY_OFFSET
        run = self.run_image(fixture(b"\xd9\x3d" + struct.pack("<I", address) + b"\xc3"))
        self.assertEqual(run.returncode, 1, run.stderr)
        self.assertIn(f"guest memory fault at 0x{address:08x}", run.stderr)
        self.assertIn(f"access 0x{address:08x}", run.stderr)


if __name__ == "__main__":
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
