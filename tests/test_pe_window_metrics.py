"""Exercise the guest layout of NONCLIENTMETRICSW on Windows and Linux."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import DATA_RAW, LIBRARY, dword, load_eax, va
from test_pe_cli import SECTIONS
from test_process_lookup_cli import PASS, call, image
from test_window_cli import guard

METRICS = 0x200
MESSAGE_FONT = METRICS + 408
PAD_BOUNDARY = METRICS + 500
CANARY = 0x51a7c0de


def store(offset, value):
    return b'\xc7\x05' + dword(va(offset)) + dword(value)


def window_metrics_fixture():
    code = store(METRICS, 504) + call(0, 0x29, 504, va(METRICS), 0) + guard(1, 1)
    code += load_eax(METRICS) + guard(504, 2)
    code += load_eax(MESSAGE_FONT) + guard(0, 3, nonzero=True)
    code += load_eax(MESSAGE_FONT + 28) + guard(0, 4, nonzero=True)
    # Bad size must fail, and the old layout must leave the padding DWORD alone.
    code += store(METRICS, 499) + call(0, 0x29, 499, va(METRICS), 0) + guard(0, 5)
    code += store(METRICS, 500) + store(PAD_BOUNDARY, CANARY)
    code += call(0, 0x29, 500, va(METRICS), 0) + guard(1, 6)
    code += load_eax(PAD_BOUNDARY) + guard(CANARY, 7)
    guest = image(['SystemParametersInfoW'], code)
    guest[DATA_RAW + LIBRARY:DATA_RAW + LIBRARY + 11] = b'USER32.dll\0'
    struct.pack_into('<I', guest, SECTIONS + 40 + 8, PAD_BOUNDARY + 4)
    return guest


class WindowMetricsTests(unittest.TestCase):
    def test_both_nonclient_metrics_layouts(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, 'window-metrics.exe')
            path.write_bytes(window_metrics_fixture())
            run = subprocess.run([runner, '--process', str(path)], capture_output=True, text=True, timeout=5)
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, '', ''))


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
