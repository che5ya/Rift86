"""Compare IA-32 register-indexed bit strings with the native x86 runner."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import BASE, dword, load_eax, va
from test_pe_cli import DATA_RAW, fixture, return_value
from test_window_cli import guard

PASS = 72
LOW, MIDDLE, HIGH, WORDS = 0x30, 0x34, 0x38, 0x60


def carry(expected, failure):
    return bytes((0x72 if expected else 0x73, 6)) + return_value(failure)


def bitops_fixture():
    # The register offset advances to the next DWORD or walks backwards.
    code = b'\xbb' + dword(32) + b'\x0f\xab\x1d' + dword(va(MIDDLE)) + carry(True, 1)
    code += load_eax(MIDDLE) + guard(0, 2)
    code += b'\xba' + dword(0xffffffff) + b'\x0f\xb3\x15' + dword(va(MIDDLE)) + carry(True, 3)
    code += load_eax(LOW) + guard(0, 4)
    code += b'\xb9' + dword(33) + b'\xf0\x0f\xbb\x0d' + dword(va(MIDDLE)) + carry(False, 5)
    code += load_eax(HIGH) + guard(3, 6)
    code += b'\x0f\xa3\x0d' + dword(va(MIDDLE)) + carry(True, 7)
    # Register destinations wrap the bit number. AX writes preserve EAX's upper half.
    code += b'\xb8' + dword(0x12340000) + b'\xb9' + dword(19)
    code += b'\x66\x0f\xab\xc8' + carry(False, 8) + guard(0x12340008, 9)
    # Immediate offsets select a bit within the addressed word.
    code += b'\x66\x0f\xba\x2d' + dword(va(WORDS)) + b'\xff' + carry(False, 10)
    code += load_eax(WORDS) + guard(0xabcd8000, 11)
    # A 16-bit memory register index is signed and uses WORD displacements.
    code += b'\xb9' + dword(0x1234ffff) + b'\x66\x0f\xb3\x0d' + dword(va(WORDS + 2)) + carry(True, 12)
    code += load_eax(WORDS) + guard(0xabcd0000, 13)
    image = fixture(code + return_value(PASS))
    struct.pack_into('<III', image, DATA_RAW + LOW, 0x80000000, 0, 1)
    struct.pack_into('<I', image, DATA_RAW + WORDS, 0xabcd0000)
    return image


class BitTests(unittest.TestCase):
    def invoke(self, image):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory, 'bitops-control.exe')
            exe.write_bytes(image)
            return subprocess.run([runner, '--process', str(exe)], capture_output=True, text=True, timeout=5)

    def test_bit_strings_and_operand_widths(self):
        result = self.invoke(bitops_fixture())
        self.assertEqual(result.returncode, PASS, result.stderr)

    def test_out_of_range_word_faults(self):
        code = b'\xb9' + dword(0xffffffe0) + b'\x0f\xab\x0d' + dword(BASE)
        result = self.invoke(fixture(code + return_value(PASS)))
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn('(access 0x003ffffc)', result.stderr)

    def test_lock_rejects_register_destinations(self):
        result = self.invoke(fixture(b'\xf0\x0f\xab\xc8' + return_value(PASS)))
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn('unsupported instruction', result.stderr)


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
