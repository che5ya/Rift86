"""Round-trip a leap-day UTC timestamp through the PE32 time bridges."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import load_eax, va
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


class CalendarTests(unittest.TestCase):
    def test_system_time_to_file_time(self):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory, 'calendar-control.exe')
            exe.write_bytes(calendar_fixture())
            run = subprocess.run([runner, '--process', str(exe)], text=True, capture_output=True, timeout=5)
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, '', ''))


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
