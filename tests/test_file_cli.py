"""Build and run a 32-bit PE that creates a file using three Win32 imports."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_pe_cli import DATA_RAW, DATA_RVA, OPTIONAL, fixture

BASE = 0x400000
IMPORT_TABLE, LOOKUP_TABLE, IAT, LIBRARY = 0, 0x40, 0x50, 0x60
IMPORT_NAMES = (("CreateFileW", 0x80), ("WriteFile", 0xa0), ("CloseHandle", 0xc0))
FILENAME, BUFFER, HANDLE, WRITTEN, WRITE_OK = 0xe0, 0x130, 0x150, 0x154, 0x158
OUTPUT_NAME = "rift86-output.bin"
PAYLOAD = b"Rift86\x00write\r\n\xff"


def va(data_offset):
    return BASE + DATA_RVA + data_offset


def dword(n):
    return struct.pack("<I", n)


def push(n):
    return b"\x68" + dword(n)  # PUSH imm32


def load_eax(data_offset):
    return b"\xa1" + dword(va(data_offset))  # MOV EAX,[abs32]


def store_eax(data_offset):
    return b"\xa3" + dword(va(data_offset))  # MOV [abs32],EAX


def call_import(index):
    return b"\xff\x15" + dword(va(IAT + index * 4))  # CALL [IAT slot]


def file_program(*, result="close", buffer=va(BUFFER), count_ptr=va(WRITTEN)):
    # WINAPI/stdcall arguments are pushed from right to left.
    create_args = (va(FILENAME), 0x40000000, 0, 0, 1, 0x80, 0)
    code = b"".join(push(arg) for arg in reversed(create_args)) + call_import(0)
    if result == "open":
        return code + b"\xc3"
    code += store_eax(HANDLE)
    # WriteFile(EAX, buffer, sizeof payload, count_ptr, NULL).
    code += push(0) + push(count_ptr) + push(len(PAYLOAD)) + push(buffer)
    code += b"\x50" + call_import(1) + store_eax(WRITE_OK)
    code += load_eax(HANDLE) + b"\x50" + call_import(2)
    if result == "double_close":
        code += load_eax(HANDLE) + b"\x50" + call_import(2)
    elif result == "count":
        code += load_eax(WRITTEN)
    elif result == "write":
        code += load_eax(WRITE_OK)
    elif result != "close":
        raise ValueError(result)
    return code + b"\xc3"


def file_fixture(code=None, *, filename=OUTPUT_NAME):
    image = fixture(file_program() if code is None else code)
    section = bytearray(0x200)
    # IMAGE_IMPORT_DESCRIPTOR: original lookup RVA, timestamp, forwarder,
    # library name RVA, first thunk RVA. The next descriptor is all zero.
    struct.pack_into("<IIIII", section, IMPORT_TABLE, DATA_RVA + LOOKUP_TABLE,
                     0, 0, DATA_RVA + LIBRARY, DATA_RVA + IAT)
    struct.pack_into("<II", image, OPTIONAL + 96 + 8, DATA_RVA + IMPORT_TABLE, 40)
    struct.pack_into("<II", image, OPTIONAL + 96 + 12 * 8, DATA_RVA + IAT, 16)
    section[LIBRARY:LIBRARY + 13] = b"KERNEL32.dll\0"
    for i, (name, offset) in enumerate(IMPORT_NAMES):
        entry = b"\0\0" + name.encode("ascii") + b"\0"  # Hint, ASCII name
        section[offset:offset + len(entry)] = entry
        for table in (LOOKUP_TABLE, IAT):
            struct.pack_into("<I", section, table + 4 * i, DATA_RVA + offset)
    name = (filename + "\0").encode("utf-16-le")
    if len(name) > BUFFER - FILENAME:
        raise ValueError("fixture filename exceeds its reserved bytes")
    section[FILENAME:FILENAME + len(name)] = name
    section[BUFFER:BUFFER + len(PAYLOAD)] = PAYLOAD
    # A successful write must overwrite the initial value.
    section[WRITTEN:WRITTEN + 4] = dword(0xffffffff)
    image[DATA_RAW:DATA_RAW + len(section)] = section
    return image


class Win32FileTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.cwd = Path(temp.name)
        self.exe = self.cwd / "write-file.exe"
        self.output = self.cwd / OUTPUT_NAME

    def invoke(self, image):
        self.exe.write_bytes(image)
        return subprocess.run([runner, str(self.exe)], cwd=self.cwd, capture_output=True,
                              text=True, timeout=5, check=False)

    def assert_eax(self, image, expected):
        run = self.invoke(image)
        self.assertEqual(run.returncode, 0, run.stderr)
        self.assertEqual(run.stdout, f"{expected}\n")

    def test_writes_and_closes_file(self):
        self.assert_eax(file_fixture(), 1)
        self.assertEqual(self.output.read_bytes(), PAYLOAD)

    def test_write_count(self):
        self.assert_eax(file_fixture(file_program(result="count")), len(PAYLOAD))
        self.assertEqual(self.output.read_bytes(), PAYLOAD)

    def test_import_lookup_from_first_thunk(self):
        # OriginalFirstThunk and the optional IAT directory may both be zero.
        image = file_fixture(file_program(result="write"))
        struct.pack_into("<I", image, DATA_RAW + IMPORT_TABLE, 0)
        struct.pack_into("<II", image, OPTIONAL + 96 + 12 * 8, 0, 0)
        self.assert_eax(image, 1)
        self.assertEqual(self.output.read_bytes(), PAYLOAD)

    def test_create_new_preserves_existing_file(self):
        original = b"preserve this content"
        self.output.write_bytes(original)
        self.assert_eax(file_fixture(file_program(result="open")), 0xffffffff)
        self.assert_eax(file_fixture(file_program(result="write")), 0)
        self.assert_eax(file_fixture(file_program(result="close")), 1)
        self.assertEqual(self.output.read_bytes(), original)

    def test_close_pseudo_handle_and_unknown_handle(self):
        for handle, expected in ((0xffffffff, 1), (0x12345678, 0)):
            with self.subTest(handle=handle):
                code = push(handle) + call_import(2) + b"\xc3"
                self.assert_eax(file_fixture(code), expected)

    def test_close_invalidates_handle(self):
        self.assert_eax(file_fixture(file_program(result="double_close")), 0)
        self.assertEqual(self.output.read_bytes(), PAYLOAD)

    def test_rejects_nonleaf_and_reserved_names(self):
        (self.cwd / "nested").mkdir()
        for name in ("nested/file.bin", "NUL.bin"):
            with self.subTest(name=name):
                self.assert_eax(file_fixture(file_program(result="open"), filename=name), 0xffffffff)
                self.assertFalse((self.cwd / name).exists())

    def test_wide_filename(self):
        name = "파일.bin"
        self.assert_eax(file_fixture(filename=name), 1)
        self.assertEqual((self.cwd / name).read_bytes(), PAYLOAD)

    def test_bad_handle_zeroes_write_count(self):
        self.output.write_bytes(b"protected")
        self.assert_eax(file_fixture(file_program(result="count")), 0)
        self.assertEqual(self.output.read_bytes(), b"protected")

    def test_rejects_unmapped_io_arguments_before_write(self):
        outside = 0x500000
        for argument in ("buffer", "count_ptr"):
            with self.subTest(argument=argument):
                run = self.invoke(file_fixture(file_program(**{argument: outside})))
                self.assertGreater(run.returncode, 0, run.stderr)
                self.assertIn("guest memory fault", run.stderr.lower())
                self.assertIn("00500000", run.stderr.lower())
                self.assertEqual(self.output.read_bytes(), b"")
                self.output.unlink()

    def test_unknown_imports(self):
        for offset, replacement, dll, symbol in [
            (DATA_RAW + IMPORT_NAMES[1][1] + 2, b"OtherFile", "KERNEL32.dll", "OtherFile"),
            (DATA_RAW + LIBRARY, b"OTHER.dll\0", "OTHER.dll", "CreateFileW"),
            (DATA_RAW + LOOKUP_TABLE, dword(0x8000002a), "KERNEL32.dll", "#42"),
        ]:
            with self.subTest(dll=dll, symbol=symbol):
                image = file_fixture()
                image[offset:offset + len(replacement)] = replacement
                run = self.invoke(image)
                self.assertGreater(run.returncode, 0)
                self.assertIn(dll.lower(), run.stderr.lower())
                self.assertIn(symbol, run.stderr)
                self.assertFalse(self.output.exists())

    def test_incomplete_import_tables(self):
        for offset, value in [
            (OPTIONAL + 96 + 8 + 4, 20),        # No terminating import descriptor.
            (OPTIONAL + 96 + 12 * 8 + 4, 12),  # IAT omits its terminating thunk.
            (DATA_RAW + LOOKUP_TABLE, DATA_RVA + 0x200),  # Name in zero-fill tail.
        ]:
            with self.subTest(offset=offset):
                image = file_fixture()
                struct.pack_into("<I", image, offset, value)
                run = self.invoke(image)
                self.assertGreater(run.returncode, 0)
                self.assertTrue(run.stderr.startswith("PE32 load:"), run.stderr)
                self.assertFalse(self.output.exists())


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--write-fixture":
        Path(sys.argv[2]).write_bytes(file_fixture())
    elif len(sys.argv) == 2:
        runner = str(Path(sys.argv[1]).resolve())
        unittest.main(argv=[sys.argv[0]])
    else:
        sys.exit(f"usage: {sys.argv[0]} RUNNER | --write-fixture PATH")
