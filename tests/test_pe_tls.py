"""Original i386 PE fixtures for static TLS and stdcall process attachment."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_pe_cli import DATA_RAW, DATA_RVA, ENTRY_OFFSET, OPTIONAL, SECTIONS, TEXT_RVA, fixture, return_value

BASE = 0x400000
TLS_DIR = OPTIONAL + 96 + 9 * 8
TLS_RECORD = DATA_RAW + 0x40
CALLBACKS = DATA_RAW + 0x60
TEMPLATE = DATA_RAW + 0x80
CHECKPOINT = BASE + DATA_RVA + 0x90
TLS_INDEX = BASE + DATA_RVA + 0x200  # Writable section virtual tail (.bss).
TLS_POINTER = (
    b"\x64\xa1\x2c\x00\x00\x00"            # mov eax, fs:[0x2c]
    b"\x8b\x0d" + struct.pack("<I", TLS_INDEX)  # mov ecx, [_tls_index]
    + b"\x8b\x04\x88"                       # mov eax, [eax+ecx*4]
)
RET12 = b"\xc2\x0c\x00"


def require(equal):
    """Continue on equal or return an observable error from the entry."""
    return equal + b"\x74\x06" + return_value(13)


def callback_require(equal, error):
    failure = b"\xc7\x05" + struct.pack("<II", CHECKPOINT, error) + RET12
    return equal + bytes([0x74, len(failure)]) + failure


def callback_checks(value, code):
    return (
        b"\x83\x7c\x24\x08\x01\x74\x03" + RET12  # Skip Windows detach.
        + callback_require(b"\x81\x7c\x24\x04" + struct.pack("<I", BASE), code)
        + TLS_POINTER
        + callback_require(b"\x83\x38" + bytes([value]), code + 1)
        + callback_require(b"\x83\x78\x04\x00", code + 2)  # Zero-fill tail.
    )


def tls_fixture(*, bad_cleanup=False, zero_tail=False):
    template_va = BASE + DATA_RVA + TEMPLATE - DATA_RAW
    entry = (
        b"\xa1" + struct.pack("<I", CHECKPOINT)
        + b"\x85\xc0\x74\x01\xc3"
        + TLS_POINTER
        + require(b"\x83\x38\x2a")                # Both callbacks updated the initial 7.
        + require(b"\x83\x78\x04\x03")            # Callback and entry share the TLS block.
        + require(b"\x83\x3d" + struct.pack("<I", template_va) + b"\x07")
        + return_value(42)
    )
    first = callback_checks(7, 21) + b"\xc7\x00\x15\x00\x00\x00"
    first += b"\xc3" if bad_cleanup else RET12
    previous_failure = (b"\x83\x3d" + struct.pack("<I", CHECKPOINT) + b"\x00\x74\x03" + RET12)
    second = previous_failure + callback_checks(21, 31) + b"\xc7\x00\x2a\x00\x00\x00\xc7\x40\x04\x03\x00\x00\x00" + RET12
    first_va = BASE + TEXT_RVA + ENTRY_OFFSET + len(entry)
    data = fixture(entry + first + second)
    struct.pack_into("<II", data, TLS_DIR, DATA_RVA + TLS_RECORD - DATA_RAW, 24)
    raw_size = 4 if zero_tail else 8
    struct.pack_into("<6I", data, TLS_RECORD, template_va, template_va + raw_size, TLS_INDEX,
                     BASE + DATA_RVA + CALLBACKS - DATA_RAW, 8 - raw_size, 0)
    struct.pack_into("<3I", data, CALLBACKS, first_va, first_va + len(first), 0)
    struct.pack_into("<II", data, TEMPLATE, 7, 0)
    struct.pack_into("<I", data, DATA_RAW + 0x90, 0)
    return data


class PeTlsTests(unittest.TestCase):
    def run_file(self, data, *, process=True):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, "tls-control.exe")
            path.write_bytes(data)
            options = ["--trace"] + (["--process"] if process else [])
            return subprocess.run([runner, *options, str(path)], capture_output=True, text=True,
                                  timeout=5, check=False)

    def test_static_tls_initializers_and_entry_share_the_main_thread(self):
        for zero_tail in (False, True):
            with self.subTest(zero_tail=zero_tail):
                run = self.run_file(tls_fixture(zero_tail=zero_tail))
                self.assertEqual(run.returncode, 42, run.stderr)
                self.assertIn("stage=tls status=pass callbacks=2", run.stderr)
                self.assertLess(run.stderr.index("stage=tls status=pass"),
                                run.stderr.index("stage=entry status=begin"))

    def test_callbacks_must_restore_their_stdcall_stack(self):
        run = self.run_file(tls_fixture(bad_cleanup=True))
        self.assertEqual(run.returncode, 1, run.stderr)
        self.assertIn("stage=tls status=fail", run.stderr)
        self.assertIn("unbalanced stack", run.stderr)
        self.assertNotIn("stage=entry", run.stderr)

    def test_reject_invalid_tls_ranges(self):
        cases = [
            (TLS_DIR + 4, 20),                         # Short directory.
            (TLS_RECORD + 4, BASE + DATA_RVA + 0x700),  # Unmapped data.
            (TLS_RECORD + 8, BASE + TEXT_RVA),          # Index not writable.
            (TLS_RECORD + 8, TLS_INDEX + 1),            # Unaligned index.
            (TLS_RECORD + 12, BASE + DATA_RVA + 0x200), # BSS is not a callback list.
            (TLS_RECORD + 16, 0xffffffff),              # Excessive zero padding.
            (CALLBACKS, BASE + DATA_RVA),               # Callback is not code.
            (CALLBACKS + 8, 0x401010),                  # Missing terminator before invalid bytes.
            (SECTIONS + 40 + 36, 0x40000040),          # Index section is read-only.
        ]
        for offset, value in cases:
            with self.subTest(offset=offset, value=value):
                data = tls_fixture()
                struct.pack_into("<I", data, offset, value)
                run = self.run_file(data)
                self.assertEqual(run.returncode, 1, run.stderr)
                self.assertIn("PE32 load: invalid or unsupported PE TLS directory", run.stderr)
                self.assertNotIn("stage=entry", run.stderr)

    def test_tls_requires_process_startup(self):
        run = self.run_file(tls_fixture(), process=False)
        self.assertEqual(run.returncode, 1, run.stderr)
        self.assertIn("PE32 load: PE TLS directory requires process mode", run.stderr)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--write-fixture":
        Path(sys.argv[2]).write_bytes(tls_fixture())
    elif len(sys.argv) == 2:
        runner = str(Path(sys.argv[1]).resolve())
        unittest.main(argv=[sys.argv[0]])
    else:
        sys.exit(f"Usage: {sys.argv[0]} RUNNER | --write-fixture PATH")
