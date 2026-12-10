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
RESOURCE_DIR = OPTIONAL + 96 + 2 * 8
RESOURCE_OFFSET = 0x20
CERTIFICATE_DIR = OPTIONAL + 96 + 4 * 8
RELOC_DIR = OPTIONAL + 96 + 5 * 8
DEBUG_DIR = OPTIONAL + 96 + 6 * 8
RELOC_RVA, RELOC_RAW = 0x3000, 0x600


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



def resource_fixture(marker=42):
    """An RT_RCDATA resource, ID 1, language 0x0409, holding one DWORD."""
    root_rva = DATA_RVA + RESOURCE_OFFSET
    root_raw = DATA_RAW + RESOURCE_OFFSET
    leaf_offset, payload_offset = 72, 88
    # MOV EAX,[marker VA]; RET. No resource API is needed to read mapped data.
    code = b"\xa1" + struct.pack("<I", 0x400000 + root_rva + payload_offset) + b"\xc3"
    image = fixture(code)
    struct.pack_into("<8s", image, SECTIONS + 40, b".rsrc")
    struct.pack_into("<I", image, SECTIONS + 40 + 36, 0x40000040)  # Initialized, read-only.
    image[DATA_RAW:DATA_RAW + 0x200] = bytes(0x200)
    size = payload_offset + 4
    struct.pack_into("<II", image, RESOURCE_DIR, root_rva, size)
    for offset, item_id, target in [
        (0, 10, 0x80000000 | 24),  # Type -> name subdirectory
        (24, 1, 0x80000000 | 48),  # ID -> language subdirectory
        (48, 0x0409, leaf_offset),  # Language -> data entry
    ]:
        # IMAGE_RESOURCE_DIRECTORY (one ID entry), then its 8-byte entry.
        struct.pack_into("<IIHHHHII", image, root_raw + offset, 0, 0, 0, 0, 0, 1,
                         item_id, target)
    struct.pack_into("<IIII", image, root_raw + leaf_offset, root_rva + payload_offset, 4, 0, 0)
    struct.pack_into("<I", image, root_raw + payload_offset, marker)
    return image


def _add_relocations(image, blocks):
    # Append an ordinary third section and its base relocation directory.
    assert len(image) == RELOC_RAW and len(blocks) <= 0x200
    struct.pack_into("<H", image, PE + 6, 3)
    struct.pack_into("<H", image, PE + 22, 0x102)  # Clear IMAGE_FILE_RELOCS_STRIPPED.
    struct.pack_into("<I", image, OPTIONAL + 8, 0x400)
    struct.pack_into("<I", image, OPTIONAL + 56, 0x4000)
    struct.pack_into("<II", image, RELOC_DIR, RELOC_RVA, len(blocks))
    struct.pack_into("<8sIIIIIIHHI", image, SECTIONS + 80, b".reloc", len(blocks),
                     RELOC_RVA, 0x200, RELOC_RAW, 0, 0, 0, 0, 0x42000040)
    image.extend(blocks.ljust(0x200, b"\0"))
    return image


def relocation_fixture():
    """A preferred-base PE32 whose MOV loads 43 through a relocatable absolute VA."""
    marker = 0x80
    code = b"\xa1" + struct.pack("<I", 0x400000 + DATA_RVA + marker) + b"\xc3"
    image = fixture(code)
    struct.pack_into("<I", image, DATA_RAW + marker, 43)
    # HIGHLOW covers the absolute operand of MOV; ABSOLUTE pads the block.
    text = struct.pack("<IIHH", TEXT_RVA, 12, 0x3000 | (ENTRY_OFFSET + 1), 0)
    return _add_relocations(image, text)


class PeCliTests(unittest.TestCase):
    def run_file(self, data, *, program=None, process=False, trace=False, steps=None):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, "entry fixture.exe")
            path.write_bytes(data)
            options = ["--process"] if process else []
            if trace:
                options.append("--trace")
            if steps is not None:
                options.extend(("--max-steps", str(steps)))
            return subprocess.run([program or runner, *options, str(path)], capture_output=True, text=True,
                                  timeout=5, check=False)

    def test_process_instruction_limit_override(self):
        image = fixture(b"\x90" * 10 + return_value(42))
        interrupted = self.run_file(image, process=True, steps=5)
        self.assertEqual(interrupted.returncode, 1)
        self.assertIn("instruction limit reached", interrupted.stderr)
        self.assertEqual(self.run_file(image, process=True, steps=50).returncode, 42)
        for invalid in (0, -1, "99x", "4294967296"):
            run = self.run_file(image, process=True, steps=invalid)
            self.assertEqual(run.returncode, 1)
            self.assertIn("Usage:", run.stderr)

    def test_mapped_image_layout(self):
        run = self.run_file(fixture(), program=mapping_helper)
        self.assertEqual(run.returncode, 0, run.stderr)

    def test_high_preferred_base_preserves_stack_when_no_heap_fits(self):
        data = fixture()
        # With low alignment, section virtual and file offsets must agree.
        struct.pack_into("<III", data, OPTIONAL + 28, 0xfffe0000, 16, 16)
        struct.pack_into("<I", data, OPTIONAL + 16, TEXT_RAW + ENTRY_OFFSET)
        struct.pack_into("<I", data, SECTIONS + 12, TEXT_RAW)
        struct.pack_into("<I", data, SECTIONS + 40 + 12, DATA_RAW)
        # Image and the original 64 KiB stack end at the first import token.
        struct.pack_into("<I", data, OPTIONAL + 56, 0xfff0)
        run = self.run_file(data)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, "42\n")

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

    def test_certificate_table_is_file_backed_metadata(self):
        data = fixture()
        start = len(data)
        record = struct.pack("<IHH", 11, 0x200, 2) + b"abc" + bytes(5)
        data.extend(record + record)
        struct.pack_into("<II", data, CERTIFICATE_DIR, start, len(record) * 2)
        run = self.run_file(data)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, "42\n")
        for offset, value in [
            (CERTIFICATE_DIR, DATA_RAW),
            (CERTIFICATE_DIR, start + 1),
            (CERTIFICATE_DIR + 4, 40),
            (start, 4),
            (start + len(record), 0xffffffff),
        ]:
            with self.subTest(offset=offset, value=value):
                invalid = bytearray(data)
                struct.pack_into("<I", invalid, offset, value)
                self.assert_rejected(invalid, "PE32 load: invalid PE certificate table")

    def test_debug_table_is_bounded_image_metadata(self):
        data = fixture()
        debug_rva = DATA_RVA + 0x20
        struct.pack_into("<II", data, DEBUG_DIR, debug_rva, 56)
        # Two IMAGE_DEBUG_DIRECTORY records with no payload.
        data[DATA_RAW + 0x20:DATA_RAW + 0x20 + 56] = bytes(56)
        run = self.run_file(data)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, "42\n")
        for rva, size in [(0, 56), (debug_rva, 0), (debug_rva + 1, 56),
                          (debug_rva, 57), (DATA_RVA + 0x1f0, 28)]:
            with self.subTest(rva=rva, size=size):
                struct.pack_into("<II", data, DEBUG_DIR, rva, size)
                self.assert_rejected(data, "PE32 load: invalid PE debug directory")

    def test_reads_mapped_resource(self):
        for marker in (42, 0x40506070):
            with self.subTest(marker=marker):
                image = resource_fixture(marker)
                # Make the resource's final byte exactly the section's final mapped byte.
                struct.pack_into("<I", image, SECTIONS + 40 + 8, RESOURCE_OFFSET + 92)
                run = self.run_file(image)
                self.assertEqual(run.returncode, 0, run.stderr)
                self.assertEqual(run.stdout, f"{marker}\n")

    def test_resource_range_and_root_size(self):
        root_rva = DATA_RVA + RESOURCE_OFFSET
        bad_directories = [
            (root_rva, 0), (0, 92),       # Only one half of the directory pair is zero.
            (root_rva, 15),              # Short fixed header.
            (root_rva, 23),              # Header advertises an 8-byte entry.
            (DATA_RVA + 0x1e0, 0x40),    # End in virtual zero-fill.
            (DATA_RVA + 0x200, 16),      # Entire header in virtual zero-fill.
            (0x3000, 16),                # Unmapped.
        ]
        for rva, size in bad_directories:
            with self.subTest(rva=rva, size=size):
                data = resource_fixture()
                struct.pack_into("<II", data, RESOURCE_DIR, rva, size)
                self.assert_rejected(data, "PE32 load: invalid PE resource directory")

    def test_resource_in_raw_padding(self):
        image = resource_fixture()
        struct.pack_into("<I", image, SECTIONS + 40 + 8, RESOURCE_OFFSET + 91)
        self.assert_rejected(image, "PE32 load: invalid PE resource directory")

    def test_preferred_base_relocations(self):
        data = relocation_fixture()
        for block_count in (1, 2):
            with self.subTest(block_count=block_count):
                if block_count == 2:
                    # The second HIGHLOW straddles a page boundary, as several
                    # entries in 7za.exe do. All four bytes are in .data.
                    struct.pack_into("<I", data, SECTIONS + 40 + 8, 0x1003)
                    struct.pack_into("<I", data, SECTIONS + 80 + 12, 0x4000)
                    struct.pack_into("<I", data, OPTIONAL + 56, 0x5000)
                    struct.pack_into("<I", data, RELOC_DIR, 0x4000)
                    struct.pack_into("<IIHH", data, RELOC_RAW + 12, DATA_RVA, 12, 0x3fff, 0)
                    struct.pack_into("<I", data, RELOC_DIR + 4, 24)
                    struct.pack_into("<I", data, SECTIONS + 80 + 8, 24)
                run = self.run_file(data)
                self.assertEqual(run.returncode, 0, run.stderr)
                self.assertEqual(run.stdout, "43\n")

    def test_relocation_word_at_adjacent_sections(self):
        data = relocation_fixture()
        # The four bytes at RVA 0x1ffd include the last three bytes of .text
        # and the first byte of .data. Both endpoints remain mapped below.
        struct.pack_into("<I", data, SECTIONS + 8, 0x1000)
        struct.pack_into("<H", data, RELOC_RAW + 8, 0x3ffd)
        run = self.run_file(data)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, "43\n")

        # Shrink .text by one byte. The word now crosses an internal gap.
        struct.pack_into("<I", data, SECTIONS + 8, 0x0fff)
        self.assert_rejected(data, "PE32 load: invalid PE base relocation directory")

    def test_final_relocation_block_without_padding(self):
        data = relocation_fixture()
        # Final block has a header and one HIGHLOW; no following block to align.
        struct.pack_into("<I", data, RELOC_RAW + 4, 10)
        struct.pack_into("<I", data, RELOC_DIR + 4, 10)
        struct.pack_into("<I", data, SECTIONS + 80 + 8, 10)
        run = self.run_file(data)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, "43\n")

    def test_bad_relocation_layout(self):
        malformed = [
            ("<II", RELOC_DIR, (RELOC_RVA, 0)),     # Only RVA set.
            ("<II", RELOC_DIR, (0, 12)),            # Only size set.
            ("<I", RELOC_DIR + 4, (7,)),            # Incomplete block header.
            ("<I", RELOC_DIR + 4, (13,)),           # Past initialized section bytes.
            ("<I", RELOC_RAW + 4, (0,)),            # Empty SizeOfBlock.
            ("<I", RELOC_RAW + 4, (9,)),            # Partial entry.
            ("<I", RELOC_RAW + 4, (16,)),           # Block runs past directory.
            ("<I", RELOC_RAW, (TEXT_RVA + 1,)),     # Page RVA must be aligned.
            ("<H", RELOC_RAW + 8, (0x3014,)),       # Four-byte target crosses .text end.
            ("<H", PE + 22, (0x103,)),              # Image declares relocations stripped.
        ]
        for fmt, offset, values in malformed:
            with self.subTest(offset=offset, values=values):
                data = relocation_fixture()
                struct.pack_into(fmt, data, offset, *values)
                self.assert_rejected(data, "PE32 load: invalid PE base relocation directory")

    def test_unsupported_relocation_type(self):
        data = relocation_fixture()
        struct.pack_into("<H", data, RELOC_RAW + 8, (1 << 12) | (ENTRY_OFFSET + 1))
        self.assert_rejected(data, "PE32 load: unsupported i386 base relocation type")

    def test_legacy_load_config_cookie_and_safe_handlers(self):
        # VC9 writes 64 in DataDirectory and 72 in IMAGE_LOAD_CONFIG_DIRECTORY32.Size.
        # Its last two fields point to a sorted table of safe exception-handler RVAs.
        cookie, handlers = DATA_RVA + 0x100, DATA_RVA + 0xc0
        image = fixture(b"\xa1" + struct.pack("<I", 0x400000 + cookie) + b"\xc3")
        config = DATA_RAW + 0x20
        image[config:config + 72] = bytes(72)
        struct.pack_into("<II", image, OPTIONAL + 96 + 10 * 8, DATA_RVA + 0x20, 64)
        struct.pack_into("<I", image, config, 72)
        struct.pack_into("<III", image, config + 60, 0x400000 + cookie, 0x400000 + handlers, 2)
        struct.pack_into("<II", image, DATA_RAW + 0xc0, TEXT_RVA, TEXT_RVA + ENTRY_OFFSET)
        struct.pack_into("<I", image, DATA_RAW + 0x100, 0xbb40e64e)
        run = self.run_file(image)
        self.assertEqual(run.returncode, 0, run.stderr)
        seed = int(run.stdout)
        self.assertGreater(seed >> 16, 0)
        self.assertNotEqual(seed, 0xbb40e64e)
        struct.pack_into("<I", image, DATA_RAW + 0x100, 0x40506070)
        run = self.run_file(image)
        self.assertEqual(run.stdout, f"{0x40506070}\n", run.stderr)
        for offset, value in [
            (config, 128),                     # Unknown extended load configuration.
            (config + 40, 1),                  # Non-default heap/affinity flags.
            (config + 60, 0x400000 + TEXT_RVA),  # Cookie in protected code.
            (config + 64, 0x400000 + DATA_RVA + 0x1fc),  # Handler list truncated.
            (DATA_RAW + 0xc4, TEXT_RVA),       # Unsorted or duplicate handlers.
            (DATA_RAW + 0xc4, DATA_RVA),       # Handler RVA outside executable bytes.
        ]:
            with self.subTest(offset=offset, value=value):
                malformed = bytearray(image)
                struct.pack_into("<I", malformed, offset, value)
                self.assert_rejected(malformed, "PE32 load: invalid or unsupported PE load configuration")

    def test_vc14_legacy_load_config_with_uninstrumented_guard_slot(self):
        image = fixture()
        config, slot = DATA_RAW + 0x20, DATA_RAW + 0x100
        image[config:config + 92] = bytes(92)
        struct.pack_into("<II", image, OPTIONAL + 96 + 10 * 8, DATA_RVA + 0x20, 64)
        struct.pack_into("<I", image, config, 92)
        struct.pack_into("<I", image, config + 72, 0x400000 + DATA_RVA + 0x100)
        struct.pack_into("<I", image, slot, 0x400000 + TEXT_RVA + ENTRY_OFFSET)
        run = self.run_file(image)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, "42\n")
        for offset, value in [
            (config + 72, 0x400000 + DATA_RVA + 0x200),
            (config + 80, 0x400000 + DATA_RVA + 0x100),
            (config + 88, 0x100),  # Guard CF instrumentation.
            (slot, 0x400000 + DATA_RVA),
        ]:
            with self.subTest(offset=offset):
                invalid = bytearray(image)
                struct.pack_into("<I", invalid, offset, value)
                self.assert_rejected(invalid, "PE32 load: invalid or unsupported PE load configuration")

    def test_process_import_ordinals_and_literal_names(self):
        from test_variant_cli import oleaut_fixture
        for dll, ordinal in [("COMCTL32.dll", 8), ("SHELL32.dll", 180)]:
            for symbol in (ordinal, f"#{ordinal}", 65534):
                with self.subTest(dll=dll, symbol=symbol):
                    guest = oleaut_fixture(return_value(42), bytes(16), bytes(16), dll=dll,
                                           symbol=symbol)
                    run = self.run_file(guest, process=True)
                    if symbol == ordinal:
                        self.assertEqual(run.returncode, 42, run.stderr)
                    else:
                        label = symbol if isinstance(symbol, str) else f"#{symbol}"
                        self.assertEqual(run.returncode, 1, run.stderr)
                        self.assertIn(f"unresolved PE import: {dll}!{label}", run.stderr)

    def test_executable_section_iat_prefix(self):
        from test_file_cli import DATA_RAW, IAT, IMPORT_TABLE, file_fixture, push
        # CloseHandle(-1) via the dedicated .text IAT prefix preceding entry.
        data = file_fixture(push(0xffffffff) + b"\xff\x15" + struct.pack("<I", 0x401008) + b"\xc3")
        data[TEXT_RAW:TEXT_RAW + 16] = data[DATA_RAW + IAT:DATA_RAW + IAT + 16]
        struct.pack_into("<I", data, DATA_RAW + IMPORT_TABLE + 16, TEXT_RVA)
        struct.pack_into("<II", data, OPTIONAL + 96 + 12 * 8, TEXT_RVA, 16)
        run = self.run_file(data)
        self.assertEqual((run.returncode, run.stdout), (0, "1\n"), run.stderr)
        for start, size in [(TEXT_RVA, 20), (TEXT_RVA + 4, 12), (0, 0)]:
            with self.subTest(start=start, size=size):
                struct.pack_into("<II", data, OPTIONAL + 96 + 12 * 8, start, size)
                self.assert_rejected(data, "PE32 load: invalid or unsupported PE import table")

    def test_resource_checked_before_relocations(self):
        # The HIGHLOW entry applies to the absolute MOV operand in both fixtures.
        relocations = relocation_fixture()[RELOC_RAW:RELOC_RAW + 12]
        data = _add_relocations(resource_fixture(), relocations)
        run = self.run_file(data)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, "42\n")

        # Truncate the relocation block too: the earlier resource error wins.
        struct.pack_into("<I", data, RELOC_DIR + 4, 7)
        for named, numbered in [(5, 5), (0xffff, 1)]:
            with self.subTest(named=named, numbered=numbered):
                struct.pack_into("<HH", data, DATA_RAW + RESOURCE_OFFSET + 12, named, numbered)
                self.assert_rejected(data, "PE32 load: invalid PE resource directory")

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

    def test_bnd_prefix_on_near_return(self):
        code = return_value(42)[:-1] + b"\xf2\xc3"
        run = self.run_file(fixture(code))
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, "42\n")
        self.assert_rejected(fixture(b"\xf2" + return_value(42)), "Guest execution: unsupported instruction")
        self.assert_rejected(fixture(b"\xf2\xc2\x0c"), "Guest execution: truncated instruction")

    def test_bnd_prefix_on_near_branches(self):
        # With ZF set, BND JNE falls through to BND JMP. With ZF clear, it
        # skips a distinct failure return. Offsets include the whole prefix.
        code = b"\x31\xc0\xf2\x75\x03\xf2\xeb\x06" + return_value(1)
        code += b"\x83\xf8\x01\xf2\x75\x06" + return_value(2) + return_value(42)
        run = self.run_file(fixture(code))
        self.assertEqual((run.returncode, run.stdout), (0, "42\n"), run.stderr)
        self.assert_rejected(fixture(b"\xf3\x75\x00\xc3"), "Guest execution: unsupported instruction")

    def test_instruction_fetch_stops_at_virtual_text_end(self):
        # Padding in the file follows the B8 opcode, but isn't in .text in memory.
        diagnostic = self.assert_rejected(fixture(b"\xb8"), "Guest execution:")
        self.assertIn("0x00401010", diagnostic.lower())
        self.assertIn("b8", diagnostic.lower())

    def test_trace_includes_code_beyond_the_decoder_stop(self):
        for code in (b"\x0f\x0b\xb8\x2a", b"\x0f\x0b" + bytes(range(1, 17))):
            with self.subTest(code=code.hex()):
                run = self.run_file(fixture(code), trace=True)
                self.assertEqual(run.returncode, 1, run.stderr)
                self.assertIn("Guest execution: unsupported instruction at 0x00401010 0f 0b\n", run.stderr)
                expected = "Guest code at 0x00401010: " + code[:15].hex(" ")
                self.assertIn(expected, run.stderr.splitlines())


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--write-fixture":
        Path(sys.argv[2]).write_bytes(fixture())
    elif len(sys.argv) == 3:
        runner = str(Path(sys.argv[1]).resolve())
        mapping_helper = str(Path(sys.argv[2]).resolve())
        unittest.main(argv=[sys.argv[0]])
    else:
        sys.exit(f"usage: {sys.argv[0]} RUNNER MAPPING_HELPER | --write-fixture PATH")
