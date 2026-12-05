"""Create an original import-free IA-32 PE using the Microsoft PE/COFF layout.

The .text section lives at RVA 0x1000 and file offset 0x200. Its first
function returns 13; the actual entry point 16 bytes later returns 42.
"""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest


PE = 0x80
OPTIONAL = PE + 24
SECTIONS = OPTIONAL + 224
TEXT_RVA, DATA_RVA = 0x1000, 0x2000
TEXT_RAW, DATA_RAW = 0x200, 0x400
ENTRY_OFFSET = 16


def return_value(value):
    return b"\xb8" + struct.pack("<I", value) + b"\xc3"  # MOV EAX, imm32; RET


def fixture(code=return_value(42)):
    data = bytearray(0x600)
    data[:2] = b"MZ"
    struct.pack_into("<I", data, 0x3c, PE)
    struct.pack_into("<4sHHIIIHH", data, PE, b"PE\0\0", 0x14c, 2, 0, 0, 0, 224, 0x103)
    struct.pack_into("<HBBIIIIII", data, OPTIONAL, 0x10b, 0, 0, 0x200, 0x200, 0,
                     TEXT_RVA + ENTRY_OFFSET, TEXT_RVA, DATA_RVA)
    struct.pack_into("<III", data, OPTIONAL + 28, 0x400000, 0x1000, 0x200)
    # OS/subsystem version 6.2, SizeOfImage, SizeOfHeaders, console subsystem.
    struct.pack_into("<HH", data, OPTIONAL + 40, 6, 2)
    struct.pack_into("<HH", data, OPTIONAL + 48, 6, 2)
    struct.pack_into("<II", data, OPTIONAL + 56, 0x3000, 0x200)
    struct.pack_into("<H", data, OPTIONAL + 68, 3)
    struct.pack_into("<IIIIII", data, OPTIONAL + 72, 0x10000, 0x1000, 0x10000, 0x1000, 0, 16)

    def section(index, name, virtual_size, rva, raw_offset, flags):
        struct.pack_into("<8sIIIIIIHHI", data, SECTIONS + index * 40, name, virtual_size,
                         rva, 0x200, raw_offset, 0, 0, 0, 0, flags)

    section(0, b".text", ENTRY_OFFSET + len(code), TEXT_RVA, TEXT_RAW, 0x60000020)
    section(1, b".data", 0x230, DATA_RVA, DATA_RAW, 0xc0000040)
    data[TEXT_RAW:TEXT_RAW + 6] = return_value(13)
    entry = TEXT_RAW + ENTRY_OFFSET
    data[entry:entry + len(code)] = code
    data[entry + len(code):entry + len(code) + 6] = return_value(99)  # Raw padding.
    data[DATA_RAW:DATA_RAW + 0x200] = b"\xab" * 0x200
    return data


class PeCliTests(unittest.TestCase):
    def run_file(self, data, *, program=None):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, "entry fixture.exe")
            path.write_bytes(data)
            return subprocess.run([program or runner, str(path)], capture_output=True, text=True,
                                  timeout=5, check=False)

    def test_mapped_image_layout(self):
        run = self.run_file(fixture(), program=mapping_helper)
        self.assertEqual(run.returncode, 0, run.stderr)

    def test_entry_at_its_declared_rva(self):
        for value in (42, 0, 0xffffffff):
            with self.subTest(value=value):
                run = self.run_file(fixture(return_value(value)))
                self.assertEqual(run.returncode, 0, run.stderr)
                self.assertEqual(run.stdout, f"{value}\n")

    def assert_rejected(self, data, diagnostic):
        run = self.run_file(data)
        self.assertGreater(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, "")
        self.assertTrue(run.stderr.startswith(diagnostic), run.stderr)
        return run.stderr

    def test_short_files(self):
        data = fixture()
        for size in (16, SECTIONS + 39, DATA_RAW + 10):
            with self.subTest(size=size):
                self.assert_rejected(data[:size], "PE32 load:")

    def test_unsupported_images(self):
        for fmt, offset, values in [
            ("<H", PE + 4, (0x8664,)),                 # AMD64
            ("<H", OPTIONAL, (0x20b,)),                 # PE32+
            ("<II", OPTIONAL + 96 + 8, (DATA_RVA, 20)),  # Import table
        ]:
            with self.subTest(offset=offset):
                data = fixture()
                struct.pack_into(fmt, data, offset, *values)
                self.assert_rejected(data, "PE32 load:")

    def test_resource_directory_stops_load_before_entry(self):
        # First unsupported directory in 7-Zip 25.01 x86 7za.exe. Isolate
        # directory #2 with a valid, empty IMAGE_RESOURCE_DIRECTORY root.
        data = fixture()
        struct.pack_into("<II", data, OPTIONAL + 96 + 2 * 8, DATA_RVA, 16)
        data[DATA_RAW:DATA_RAW + 16] = bytes(16)
        self.assert_rejected(data, "PE32 load: unsupported nonempty PE data directory")

    def test_entry_and_section_ranges(self):
        for offset, value in [
            (OPTIONAL + 16, DATA_RVA),             # Entry in writable data.
            (OPTIONAL + 16, TEXT_RVA + ENTRY_OFFSET + 6),  # First raw padding byte.
            (OPTIONAL + 16, 0x4000),               # Outside image.
            (SECTIONS + 20, 0x600),                # Raw section starts at EOF.
            (SECTIONS + 40 + 12, TEXT_RVA),         # Sections overlap in memory.
            (SECTIONS + 40 + 12, 0x3000),          # Virtual section outside image.
        ]:
            with self.subTest(offset=offset, value=value):
                data = fixture()
                struct.pack_into("<I", data, offset, value)
                self.assert_rejected(data, "PE32 load:")

    def test_instruction_fetch_stops_at_virtual_text_end(self):
        # Padding in the file follows the B8 opcode, but isn't in .text in memory.
        diagnostic = self.assert_rejected(fixture(b"\xb8"), "Guest execution:")
        self.assertIn("0x00401010", diagnostic.lower())
        self.assertIn("b8", diagnostic.lower())


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--write-fixture":
        Path(sys.argv[2]).write_bytes(fixture())
    elif len(sys.argv) == 3:
        runner = str(Path(sys.argv[1]).resolve())
        mapping_helper = str(Path(sys.argv[2]).resolve())
        unittest.main(argv=[sys.argv[0]])
    else:
        sys.exit(f"usage: {sys.argv[0]} RUNNER MAPPING_HELPER | --write-fixture PATH")
