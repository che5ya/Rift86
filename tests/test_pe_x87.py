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


class X87Tests(unittest.TestCase):
    def run_image(self, image):
        with tempfile.TemporaryDirectory() as directory:
            guest = Path(directory, "x87-control.exe")
            guest.write_bytes(image)
            return subprocess.run([runner, "--process", str(guest)], capture_output=True, text=True, timeout=5)

    def test_control_and_status_words(self):
        run = self.run_image(x87_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, "", ""))

    def test_store_rejects_overlapping_code(self):
        address = 0x400000 + TEXT_RVA + ENTRY_OFFSET
        run = self.run_image(fixture(b"\xd9\x3d" + struct.pack("<I", address) + b"\xc3"))
        self.assertEqual(run.returncode, 1, run.stderr)
        self.assertIn(f"guest memory fault at 0x{address:08x}", run.stderr)
        self.assertIn(f"access 0x{address:08x}", run.stderr)


if __name__ == "__main__":
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
