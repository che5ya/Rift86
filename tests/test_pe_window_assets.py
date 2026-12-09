"""Load a cursor and bitmap from the calling guest's own PE32 resources."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_pe_cli import OPTIONAL, PE, RESOURCE_DIR, SECTIONS
from test_process_lookup_cli import PASS, call, image
from test_file_cli import DATA_RAW, LIBRARY
from test_window_cli import guard

BASE, RAW, RVA = 0x400000, 0x600, 0x3000


def window_assets_fixture():
    # The numeric cursor group refers to the cursor image with its hotspot.
    palette = b'\0\0\0\0\xff\xff\xff\0'
    cursor = struct.pack('<HHIiiHH24x', 2, 3, 40, 8, 16, 1, 1) + palette + b'\x90\0\0\0' * 8 + bytes(32)
    bitmap = struct.pack('<IiiHH24x', 40, 2, 2, 1, 24) + b'\xff\0\0\0\xff\0\0\0' * 2
    group = struct.pack('<HHHHHHHIH', 0, 2, 1, 8, 16, 1, 1, len(cursor), 7)

    code = call(0, BASE, 100) + guard(0, 1, nonzero=True)
    code += call(0, BASE, 101) + guard(0, 2)
    code += call(1, BASE, 200) + guard(0, 3, nonzero=True)
    code += call(1, BASE, 201) + guard(0, 4)

    pe = image(['LoadCursorW', 'LoadBitmapW'], code)
    pe[DATA_RAW + LIBRARY:DATA_RAW + LIBRARY + 11] = b'USER32.dll\0'
    struct.pack_into('<H', pe, PE + 6, 3)
    struct.pack_into('<I', pe, OPTIONAL + 56, 0x4000)
    resource = bytearray(0x200)
    struct.pack_into('<H', resource, 14, 3)
    offset = 232
    for i, (kind, name, data) in enumerate(((1, 7, cursor), (2, 200, bitmap), (12, 100, group))):
        names, langs, record = 40 + 24*i, 112 + 24*i, 184 + 16*i
        struct.pack_into('<II', resource, 16 + 8*i, kind, 0x80000000 | names)
        struct.pack_into('<IIHHHHII', resource, names, 0, 0, 0, 0, 0, 1, name, 0x80000000 | langs)
        struct.pack_into('<IIHHHHII', resource, langs, 0, 0, 0, 0, 0, 1, 0x0409, record)
        struct.pack_into('<IIII', resource, record, RVA + offset, len(data), 0, 0)
        resource[offset:offset + len(data)] = data
        offset = (offset + len(data) + 3) & ~3
    assert offset <= len(resource)
    struct.pack_into('<II', pe, RESOURCE_DIR, RVA, offset)
    struct.pack_into('<8sIIIIIIHHI', pe, SECTIONS + 80, b'.rsrc', offset, RVA, len(resource), RAW, 0, 0, 0, 0, 0x40000040)
    return pe + resource


class WindowAssetTests(unittest.TestCase):
    def invoke(self, guest):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, 'assets.exe')
            path.write_bytes(guest)
            return subprocess.run([runner, '--process', str(path)], capture_output=True, text=True, timeout=5)

    def test_numeric_assets_and_missing_ids(self):
        run = self.invoke(window_assets_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, '', ''))

    def test_cursor_hotspot_outside_its_bitmap_rejected(self):
        pe = window_assets_fixture()
        struct.pack_into('<H', pe, RAW + 232, 8)
        self.assertEqual(self.invoke(pe).returncode, 1)


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
