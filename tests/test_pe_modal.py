"""Exercise PE32 dialog resource bounds and modal return values without a desktop."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import BASE, dword, push, va
from test_pe_cli import DATA_RVA, RESOURCE_DIR, TEXT_RAW, return_value
from test_pe_post_message import PROC_RVA, import_slots, window_message_image
from test_window_cli import guard

LIBRARIES = (("USER32.dll", ("DialogBoxParamW", "MessageBoxExW")), ("KERNEL32.dll", ("GetLastError",)))
SLOTS = import_slots(LIBRARIES)
DATA = TEXT_RAW + 0x600
TREE = 0x300


def call(name, *args):
    return b"".join(push(arg) for arg in reversed(args)) + b"\xff\x15" + dword(va(SLOTS[name]))


def sample_template():
    header = struct.pack("<HHIIIHhhhh", 1, 0xffff, 0, 0, 0x80c00000, 1, 0, 0, 80, 40)
    header += b"\0\0\0\0" + "Rift86\0".encode("utf-16-le")
    item = struct.pack("<IIIhhhhIHH", 0, 0, 0x50010000, 4, 4, 30, 12, 2, 0xffff, 0x80)
    item += "Cancel\0".encode("utf-16-le") + b"\0\0"
    return header + bytes(-len(header) % 4) + item


def dialog_fixture(template, *, expected=2, error=0, proc=BASE + PROC_RVA):
    code = call("DialogBoxParamW", 0, 1, 0, proc, 0x12345678) + guard(expected, 1)
    if error:
        code += call("GetLastError") + guard(error, 2)
    image = window_message_image(code + return_value(84), b"", b"\xc2\x10\0", LIBRARIES)
    root = DATA + TREE
    resource_rva = DATA_RVA + TREE
    struct.pack_into("<II", image, RESOURCE_DIR, resource_rva, 88 + len(template))
    for offset, item, target in ((0, 5, 0x80000018), (24, 1, 0x80000030), (48, 0x409, 72)):
        struct.pack_into("<IIHHHHII", image, root + offset, 0, 0, 0, 0, 0, 1, item, target)
    struct.pack_into("<IIII", image, root + 72, resource_rva + 88, len(template), 0, 0)
    image[root + 88:root + 88 + len(template)] = template
    return image


class ModalTests(unittest.TestCase):
    def run_image(self, image):
        with tempfile.TemporaryDirectory() as directory:
            guest = Path(directory, "modal.exe")
            guest.write_bytes(image)
            return subprocess.run([runner, "--process", str(guest)], capture_output=True, text=True, timeout=8)

    def test_invalid_dialog_template_and_callback(self):
        template = sample_template()
        for size in (17, 29, len(template) - 1):
            result = self.run_image(dialog_fixture(template[:size], expected=0xffffffff, error=13))
            self.assertEqual(result.returncode, 84, result.stderr)
        result = self.run_image(dialog_fixture(template, proc=va(TREE)))
        self.assertEqual(result.returncode, 1, result.stderr)
        self.assertIn("guest memory fault", result.stderr)

    @unittest.skipIf(sys.platform == "win32", "headless modal behaviour")
    def test_valid_template_and_message_box(self):
        result = self.run_image(dialog_fixture(sample_template()))
        self.assertEqual(result.returncode, 84, result.stderr)
        code = call("MessageBoxExW", 0, va(TREE), 0, 0x30, 0) + guard(1, 1) + return_value(85)
        image = window_message_image(code, b"", b"\xc3", LIBRARIES)
        text = "Rift86\0".encode("utf-16-le")
        image[DATA + TREE:DATA + TREE + len(text)] = text
        result = self.run_image(image)
        self.assertEqual(result.returncode, 85, result.stderr)


if __name__ == "__main__":
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
