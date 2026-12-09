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
ARITHMETIC_PASS = 59
STACK_OPS_PASS = 60
LOG_PASS = 61
ROUND_PASS = 62
SQRT_PASS = 73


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


def arithmetic_fixture():
    def operand(opcode, offset):
        return opcode + struct.pack('<I', va(offset))

    def stored(high, error, low=0):
        return operand(b'\xdd\x1d', 48) + load_eax(48) + guard(low, error) + load_eax(52) + guard(high, error)

    code = b'\xdb\xe3\xd9\xe8\xd9\xe0'  # FNINIT; FLD1; FCHS.
    code += operand(b'\xdd\x05', 0) + b'\xde\xc1'  # 3.5 + (-1), FADDP ST(1), ST(0).
    code += operand(b'\xd8\x0d', 32)  # FMUL m32 (4.0).
    code += operand(b'\xdc\x2d', 8)  # FSUBR m64 (20.0 - 10.0).
    code += operand(b'\xd8\x35', 32) + b'\xd9\xe1'  # FDIV m32; FABS.
    code += stored(0x40040000, 1)  # 2.5.
    code += b'\xd9\xe8' + operand(b'\xdd\x05', 16) + b'\xde\xf1'  # FDIVRP ST(1), ST(0): 9 / 1.
    code += stored(0x40220000, 2)
    code += b'\xd9\xe8' + operand(b'\xdc\x35', 24)  # 1 / +0.
    code += b'\x31\xc0\xdf\xe0\x25\x3f\x38\0\0' + guard(0x3804, 3)
    code += stored(0x7ff00000, 4)
    code += b'\xdb\xe3' + operand(b'\xd9\x2d', 40)  # PC=24, round toward +infinity.
    code += b'\xd9\xe8' + operand(b'\xd8\x05', 36)  # 1 + 2^-24.
    code += b'\x31\xc0\xdf\xe0\x25\x3f\x3a\0\0' + guard(0x3a20, 5)
    code += stored(0x3ff00000, 6, low=0x20000000)
    code += b'\xdb\xe3' + operand(b'\xdd\x05', 56) + operand(b'\xdc\x05', 64)
    code += b'\x31\xc0\xdf\xe0\x25\x3f\0\0\0' + guard(1, 7)  # SNaN raises #I.
    code += stored(0x7ff80000, 8, low=7)  # The other operand's QNaN is propagated.
    code += b'\xdb\xe3'  # Restore the default environment before returning.
    image = fixture(code + return_value(ARITHMETIC_PASS))
    struct.pack_into('<ddddffH', image, DATA_RAW, 3.5, 20.0, 9.0, 0.0, 4.0, 2 ** -24, 0x087f)
    struct.pack_into('<QQ', image, DATA_RAW + 56, 0x7ff8000000000007, 0x7ff000000000000b)
    return image


def stack_ops_fixture():
    def operand(opcode, offset):
        return opcode + struct.pack('<I', va(offset))

    code = b'\xdb\xe3\xd9\xe8' + operand(b'\xdd\x05', 0)
    code += b'\xd9\xc9\xdb\xf1'  # FXCH ST(1); FCOMI ST(0), ST(1).
    code += b'\x9c\x58\x25\xd5\x08\0\0' + guard(1, 1)  # CF, and clear the other defined flags.
    code += operand(b'\xdb\x1d', 24) + load_eax(24) + guard(1, 2)
    code += operand(b'\xdf\x3d', 24) + load_eax(24) + guard(2, 3) + load_eax(28) + guard(0, 4)
    code += operand(b'\xd9\x2d', 32) + operand(b'\xdd\x05', 8)  # RC=-infinity, -2.5.
    code += operand(b'\xdf\x1d', 36) + load_eax(36) + guard(0xababfffd, 5)
    code += b'\xdb\xe3\xd9\xee\xd9\xe8\xde\xd9'  # FCOMPP, ST(0) is greater.
    code += b'\x31\xc0\xdf\xe0\x25\x01\x7d\0\0' + guard(0, 6)
    code += b'\xd9\xee' + operand(b'\xdd\x05', 16) + b'\xda\xe9'  # FUCOMPP with QNaN.
    code += b'\x31\xc0\xdf\xe0\x25\x01\x7d\0\0' + guard(0x4500, 7)
    code += operand(b'\xdd\x05', 16) + operand(b'\xdf\x1d', 36)
    code += load_eax(36) + guard(0xabab8000, 8)  # Masked FISTP invalid writes integer indefinite.
    code += b'\xdb\xe3' + operand(b'\xd9\x2d', 40) + operand(b'\xdd\x05', 16)
    code += operand(b'\xdb\x1d', 24) + load_eax(24) + guard(2, 9)  # Unmasked invalid leaves memory intact.
    code += b'\x31\xc0\xdf\xe0\x25\x81\xb8\0\0' + guard(0xb881, 10)  # No pop on invalid.
    image = fixture(code + b'\xdb\xe3' + return_value(STACK_OPS_PASS))
    struct.pack_into('<ddQ', image, DATA_RAW, 2.5, -2.5, 0x7ff8000000000001)
    struct.pack_into('<H', image, DATA_RAW + 32, 0x077f)
    struct.pack_into('<H', image, DATA_RAW + 40, 0x037e)
    return image


def log_fixture():
    def operand(opcode, offset):
        return opcode + struct.pack('<I', va(offset))

    def status(value, error):
        return b'\x31\xc0\xdf\xe0\x25\xff\x38\0\0' + guard(value, error)

    def stored(upper, lower, error):
        return operand(b'\xdd\x1d', 32) + load_eax(32) + guard(lower, error) + load_eax(36) + guard(upper, error)

    # SumatraPDF's sequence: push log10(2), exchange the operands, then compute log10(10).
    code = b'\xdb\xe3' + operand(b'\xdd\x05', 0) + b'\xd9\xec\xd9\xc9\xd9\xf1'
    code += status(0x3820, 1) + stored(0x3ff00000, 0, 2)
    code += b'\xdb\xe3' + operand(b'\xd9\x2d', 24)  # PC=24, nearest.
    code += operand(b'\xdd\x05', 8) * 2 + b'\xd9\xf1'
    code += status(0x3820, 3) + operand(b'\xdb\x3d', 40)  # FSTP m80 preserves all 64 bits.
    # Accept one ULP of variation in native implementations of FYL2X.
    code += load_eax(40) + b'\x2d' + struct.pack('<I', 0xf9c1cb6e)
    code += b'\x83\xf8\x02\x76\x06' + return_value(4) + load_eax(44) + guard(0xe0a02756, 4)
    code += load_eax(48) + guard(0xabab3ffe, 4)
    code += b'\xdb\xe3\xd9\xe8\xd9\xee\xd9\xf1' + status(0x3804, 5) + stored(0xfff00000, 0, 6)
    code += b'\xdb\xe3' + operand(b'\xd9\x2d', 26)  # Unmask invalid operation.
    code += b'\xd9\xe8' + operand(b'\xdd\x05', 16) + b'\xd9\xf1' + status(0x3081, 7)
    code += b'\xdb\xe3' + operand(b'\xd9\x2d', 28) + b'\xd9\xec'  # Round constant down without #P.
    code += status(0x3800, 8) + operand(b'\xdb\x3d', 40) + load_eax(40) + guard(0xfbcff798, 9)
    image = fixture(code + b'\xdb\xe3' + return_value(LOG_PASS))
    struct.pack_into('<dddHHH', image, DATA_RAW, 10.0, 1.5, -1.0, 0x007f, 0x037e, 0x077f)
    return image


def round_fixture():
    def operand(opcode, offset):
        return opcode + struct.pack('<I', va(offset))

    code = b'\xdb\xe3'
    rounds = ((0, 0, 0x40000000, 0x3820), (2, 8, 0xc0080000, 0x3a20),
              (4, 8, 0xc0000000, 0x3820), (6, 16, 0x80000000, 0x3820),
              (0, 24, 0x7ff00000, 0x3800))
    for i, (mode, x, high, flags) in enumerate(rounds, 1):
        code += operand(b'\xd9\x2d', 32 + mode) + operand(b'\xdd\x05', x) + b'\xd9\xfc'
        code += b'\x31\xc0\xdf\xe0\x25\xff\x3a\0\0' + guard(flags, 2 * i - 1)
        code += operand(b'\xdd\x1d', 40) + load_eax(44) + guard(high, 2 * i)
        code += b'\xdb\xe3'
    image = fixture(code + return_value(ROUND_PASS))
    struct.pack_into('<ddddHHHH', image, DATA_RAW, 2.5, -2.5, -0.5, float('inf'), 0x037f, 0x077f, 0x0b7f, 0x0f7f)
    return image


def sqrt_fixture():
    def operand(opcode, offset):
        return opcode + struct.pack('<I', va(offset))

    def status(expected, failure):
        return b'\x31\xc0\xdf\xe0\x25\xff\x3a\0\0' + guard(expected, failure)

    code = b'\xdb\xe3' + operand(b'\xdd\x05', 0) + b'\xd9\xfa'  # FSQRT(9).
    code += status(0x3800, 1) + operand(b'\xdd\x1d', 40) + load_eax(44) + guard(0x40080000, 2)
    code += operand(b'\xdd\x05', 8) + b'\xd9\xfa' + status(0x3820, 3)
    code += operand(b'\xdb\x3d', 40) + load_eax(40) + guard(0xf9de6484, 4)
    code += load_eax(44) + guard(0xb504f333, 5) + load_eax(48) + guard(0xabab3fff, 6)
    code += b'\xdb\xe3' + operand(b'\xd9\x2d', 32) + operand(b'\xdd\x05', 8) + b'\xd9\xfa'
    code += status(0x3a20, 7) + operand(b'\xd9\x1d', 40) + load_eax(40) + guard(0x3fb504f4, 8)
    code += b'\xdb\xe3\xd9\xee\xd9\xe0\xd9\xfa' + operand(b'\xdd\x1d', 40)
    code += load_eax(44) + guard(0x80000000, 9)
    code += operand(b'\xdd\x05', 16) + b'\xd9\xfa' + status(0x3801, 10)
    code += operand(b'\xdd\x1d', 40) + load_eax(44) + guard(0xfff80000, 11)
    code += b'\xdb\xe3' + operand(b'\xd9\x2d', 34) + operand(b'\xdd\x05', 16) + b'\xd9\xfa'
    code += status(0x3881, 12) + b'\xdb\xe3'
    image = fixture(code + return_value(SQRT_PASS))
    struct.pack_into('<ddd', image, DATA_RAW, 9.0, 2.0, -1.0)
    struct.pack_into('<HH', image, DATA_RAW + 32, 0x087f, 0x037e)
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

    def test_arithmetic_directions_pop_and_rounding(self):
        run = self.run_image(arithmetic_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (ARITHMETIC_PASS, "", ""))

    def test_stack_exchange_comparisons_and_integer_stores(self):
        run = self.run_image(stack_ops_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (STACK_OPS_PASS, "", ""))

    def test_constants_and_logarithms(self):
        run = self.run_image(log_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (LOG_PASS, "", ""))

    def test_round_to_integral_extended_value(self):
        run = self.run_image(round_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (ROUND_PASS, "", ""))

    def test_square_root_and_guest_precision(self):
        run = self.run_image(sqrt_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (SQRT_PASS, "", ""))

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
