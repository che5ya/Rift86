"""Exercise the table-free PE32 CFG check ABI with original i386 fixtures."""

from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import IAT, call_import, push, va
from test_pe_cli import DATA_RAW, DATA_RVA, OPTIONAL, SECTIONS, TEXT_RVA, fixture, return_value
from test_process_lookup_cli import call, image
from test_variant_cli import oleaut_fixture
from test_window_cli import guard

BASE = 0x400000
CONFIG_RVA = DATA_RVA + 0x130
CONFIG_RAW = DATA_RAW + 0x130
SLOT_VA = BASE + DATA_RVA + 0x190
SLOT_RAW = DATA_RAW + 0x190
TARGET_VA = BASE + TEXT_RVA + 0x100
GUARD_CALL = b"\xff\x15" + struct.pack("<I", SLOT_VA)
UNRESOLVED_TOKEN = 0xfffffff2


def checked_call(target, use_iat=False):
    if use_iat:
        load = b"\x8b\x0d" + struct.pack("<I", BASE + DATA_RVA + IAT)
        args = b"\x6a\x00"  # SysStringLen(NULL).
        check_value = b"\x83\xf8\x00"
    else:
        load = b"\xb9" + struct.pack("<I", target)
        args = b""
        check_value = b"\x83\xf8\x2a"
    leave = b"\x5e\xc3"  # Restore the caller's ESI and return.
    check_caller = (
        b"\x56\x89\xe6"  # Keep ESP in nonvolatile ESI across both calls.
        + load + GUARD_CALL
        + args + b"\xff\xd1"  # Call the candidate still in ECX.
    )
    return (check_caller + check_value + guard_result(14, leave)
            + b"\x39\xf4" + guard_result(15, leave) + return_value(42)[:-1] + leave)


def guard_result(failure, leave):
    bad = return_value(failure)[:-1] + leave
    return bytes([0x74, len(bad)]) + bad


def cfg_fixture(target=TARGET_VA, *, use_iat=False, write_slot=False):
    code = checked_call(target, use_iat)
    if write_slot:
        code = b"\xc7\x05" + struct.pack("<II", SLOT_VA, TARGET_VA) + code
    code = code.ljust(0xf0, b"\x90") + return_value(42)[:-1] + b"\xf2\xc3"
    if use_iat:
        image = oleaut_fixture(code, bytes(16), bytes(16), symbol=7)
    else:
        image = fixture(code)
    return add_cfg(image)


def add_cfg(image):
    struct.pack_into("<I", image, SECTIONS + 40 + 36, 0x40000040)  # Read-only initialized data.
    image[CONFIG_RAW:CONFIG_RAW + 92] = bytes(92)
    struct.pack_into("<H", image, OPTIONAL + 70, 0x4000)  # IMAGE_DLLCHARACTERISTICS_GUARD_CF.
    struct.pack_into("<II", image, OPTIONAL + 96 + 10 * 8, CONFIG_RVA, 64)
    struct.pack_into("<I", image, CONFIG_RAW, 92)
    struct.pack_into("<I", image, CONFIG_RAW + 72, SLOT_VA)
    struct.pack_into("<I", image, CONFIG_RAW + 88, 0x100)
    # The linker-provided guard check initially points to an in-image RET.
    struct.pack_into("<I", image, SLOT_RAW, BASE + TEXT_RVA + 5)
    return image


class PeCfgTests(unittest.TestCase):
    def run_file(self, data, *, process=True):
        with tempfile.TemporaryDirectory() as directory:
            guest = Path(directory, "cfg-control.exe")
            guest.write_bytes(data)
            opts = ["--trace"] + (["--process"] if process else [])
            return subprocess.run([runner, *opts, str(guest)], capture_output=True, text=True, timeout=5)

    def test_guard_preserves_abi_for_image_and_bound_import(self):
        for use_iat in (False, True):
            with self.subTest(use_iat=use_iat):
                run = self.run_file(cfg_fixture(use_iat=use_iat))
                self.assertEqual(run.returncode, 42, run.stderr)
                self.assertIn("stage=entry status=pass guest_exit=42", run.stderr)

    def test_guard_accepts_an_export_returned_by_get_proc_address(self):
        source, symbol = 0x100, 0x115
        program = call(0, va(source)) + push(va(symbol)) + b"\x50" + call_import(1)
        program += b"\x89\xc1" + GUARD_CALL + b"\xff\xd1" + guard(0xffffffff, 16)
        dynamic = add_cfg(image(["GetModuleHandleA", "GetProcAddress"], program + return_value(42),
                                [(source, b"kernel32.dll\0"), (symbol, b"GetCurrentProcess\0")]))
        run = self.run_file(dynamic)
        self.assertEqual(run.returncode, 42, run.stderr)

    def test_guard_rejects_data_and_unregistered_import(self):
        for target in (BASE + DATA_RVA, UNRESOLVED_TOKEN):
            with self.subTest(target=target):
                run = self.run_file(cfg_fixture(target))
                self.assertEqual(run.returncode, 1, run.stderr)
                self.assertIn("Guest execution: invalid CFG call target", run.stderr)
                self.assertIn(f"(target 0x{target:08x})", run.stderr)

    def test_guard_slot_rejects_direct_guest_write(self):
        run = self.run_file(cfg_fixture(write_slot=True))
        self.assertEqual(run.returncode, 1, run.stderr)
        self.assertIn(f"(access 0x{SLOT_VA:08x})", run.stderr)

    def test_guard_rejects_bad_metadata(self):
        for offset, value in [
            (CONFIG_RAW + 72, 0),
            (CONFIG_RAW + 72, SLOT_VA + 1),
            (CONFIG_RAW + 72, BASE + DATA_RVA + IAT),
            (CONFIG_RAW + 76, SLOT_VA),
            (CONFIG_RAW + 88, 0x500),
            (SECTIONS + 40 + 36, 0xc0000040),
        ]:
            with self.subTest(offset=offset, value=value):
                image = cfg_fixture(use_iat=True)
                struct.pack_into("<I", image, offset, value)
                run = self.run_file(image)
                self.assertEqual(run.returncode, 1, run.stderr)
                self.assertIn("PE32 load: invalid or unsupported PE load configuration", run.stderr)
                self.assertNotIn("stage=entry", run.stderr)

    def test_sumatra_named_and_ordinal_imports_can_be_bound(self):
        for symbol in ("ImageList_Draw", 412):
            with self.subTest(symbol=symbol):
                pe = oleaut_fixture(return_value(42), bytes(16), bytes(16),
                                    dll="COMCTL32.dll", symbol=symbol)
                run = self.run_file(add_cfg(pe))
                self.assertEqual(run.returncode, 42, run.stderr)
                self.assertIn("stage=load status=pass imports=1", run.stderr)

    def test_guard_slot_cannot_overlap_the_iat(self):
        image = cfg_fixture(use_iat=True)
        struct.pack_into("<I", image, CONFIG_RAW + 72, BASE + DATA_RVA + IAT)
        struct.pack_into("<I", image, DATA_RAW + IAT, TARGET_VA)
        run = self.run_file(image)
        self.assertEqual(run.returncode, 1, run.stderr)
        self.assertIn("PE32 load: invalid or unsupported PE import table", run.stderr)
        self.assertNotIn("stage=entry", run.stderr)


if __name__ == "__main__":
    if len(sys.argv) == 2:
        runner = str(Path(sys.argv[1]).resolve())
        unittest.main(argv=[sys.argv[0]])
    else:
        sys.exit(f"Usage: {sys.argv[0]} RUNNER")
