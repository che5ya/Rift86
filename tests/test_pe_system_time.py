"""Round-trip a leap-day UTC timestamp through the PE32 time bridges."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import call_import, dword, load_eax, push, store_eax, va
from test_process_lookup_cli import PASS, call, image
from test_window_cli import guard

SOURCE, BAD, TICKS, DEST = 0x130, 0x140, 0x154, 0x160


def calendar_fixture():
    fields = (2024, 2, 0xffff, 29, 12, 34, 56, 789)
    ticks = 133536836967890000  # 2024-02-29 12:34:56.789 UTC.
    code = call(0, va(SOURCE), va(TICKS)) + guard(1, 1)
    code += load_eax(TICKS) + guard(ticks & 0xffffffff, 2)
    code += load_eax(TICKS + 4) + guard(ticks >> 32, 3)
    code += call(1, va(TICKS), va(DEST)) + guard(1, 4)
    # SYSTEMTIME ignores wDayOfWeek on input and writes Thursday on output.
    expected = struct.pack('<8H', *fields[:2], 4, *fields[3:])
    for i in range(4):
        code += load_eax(DEST + 4*i) + guard(struct.unpack_from('<I', expected, 4*i)[0], i + 5)
    code += call(0, va(BAD), va(TICKS)) + guard(0, 9) + call(2) + guard(87, 10)
    invalid = (*fields[:3], 30, *fields[4:])
    return image(['SystemTimeToFileTime', 'FileTimeToSystemTime', 'GetLastError'], code,
                 [(SOURCE, struct.pack('<8H', *fields)), (BAD, struct.pack('<8H', *invalid))])


def version_fixture():
    version = 0xe0
    # VER_MAJORVERSION uses bits 3 through 5, with condition VER_GREATER_EQUAL.
    code = b'\xba' + dword(0x12345678)  # Poison EDX before the 64-bit result.
    code += call(0, 0, 0, 2, 3) + guard(3 << 3, 1)
    code += b'\x89\xd0' + guard(0, 2)  # MOV EAX,EDX
    # Pass the returned EDX:EAX as the next stdcall's 64-bit mask.
    code += call(0, 0, 0, 2, 3) + b'\x52\x50' + push(2) + push(va(version)) + call_import(1)
    code += guard(0, 3, nonzero=True)
    code += b'\xb8' + dword(99) + store_eax(version + 4)
    code += call(1, va(version), 2, 3 << 3, 0) + guard(0, 4)
    code += call(2) + guard(1150, 5)  # ERROR_OLD_WIN_VERSION
    info = struct.pack('<II', 284, 5) + bytes(276)
    return image(['VerSetConditionMask', 'VerifyVersionInfoW', 'GetLastError'], code, [(version, info)])


class CalendarTests(unittest.TestCase):
    def test_system_time_to_file_time(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory, 'calendar-control.exe')
            exe.write_bytes(calendar_fixture())
            run = subprocess.run([runner, '--process', str(exe)], text=True, capture_output=True, timeout=5)
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, '', ''))

    def test_verify_version_info(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory, 'version-control.exe')
            exe.write_bytes(version_fixture())
            run = subprocess.run([runner, '--process', str(exe)], text=True, capture_output=True, timeout=5)
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, '', ''))


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
