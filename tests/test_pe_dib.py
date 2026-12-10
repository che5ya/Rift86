"""Check a mapped PE32 DIB, section lifetime and GDI transfer."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import dword, load_eax, push, store_eax, va
from test_pe_cli import TEXT_RAW, return_value
from test_pe_post_message import import_slots, saved, window_message_image
from test_window_cli import guard

PASS = 81
LIBRARIES = (
    ('KERNEL32.dll', ('CreateFileMappingW', 'MapViewOfFile', 'UnmapViewOfFile', 'CloseHandle')),
    ('GDI32.dll', ('CreateDIBSection', 'CreateCompatibleDC', 'SelectObject', 'BitBlt',
                  'StretchBlt', 'GetPixel', 'DeleteObject', 'DeleteDC')),
)
IMPORTS = import_slots(LIBRARIES)
SECTION, VIEW, BITS, DIB, DEST, DEST_BITS, SRC_DC, DST_DC = range(0x300, 0x320, 4)
SRC_OLD, DST_OLD, INFO = 0x320, 0x324, 0x350


def call(name, *args):
    def arg(value):
        if isinstance(value, bytes):
            return value
        return bytes((0x6a, value)) if 0 <= value < 128 else push(value)
    return b''.join(map(arg, reversed(args))) + b'\xff\x15' + dword(va(IMPORTS[name]))


def surface(dc, bitmap, old, error):
    code = call('CreateCompatibleDC', 0) + guard(0, error, nonzero=True) + store_eax(dc)
    return code + call('SelectObject', saved(dc), saved(bitmap)) + store_eax(old)


def pixel_transfer():
    code = call('CreateDIBSection', 0, va(INFO), 0, va(DEST_BITS), 0, 0)
    code += guard(0, 11, nonzero=True) + store_eax(DEST)
    code += surface(SRC_DC, DIB, SRC_OLD, 12) + surface(DST_DC, DEST, DST_OLD, 13)
    code += load_eax(BITS) + b'\xc7\x00' + dword(0x00cc2211)
    code += call('BitBlt', saved(DST_DC), 0, 0, 2, 2, saved(SRC_DC), 0, 0, 0xcc0020) + guard(1, 14)
    code += call('GetPixel', saved(DST_DC), 0, 0) + guard(0x001122cc, 21)
    code += load_eax(DEST_BITS) + b'\x8b\x00' + guard(0x00cc2211, 15)
    code += load_eax(BITS) + b'\xc7\x00' + dword(0x004466aa)
    code += call('StretchBlt', saved(DST_DC), 0, 0, 2, 2, saved(SRC_DC), 0, 0, 2, 2, 0xcc0020)
    code += guard(1, 16) + call('GetPixel', saved(DST_DC), 0, 0) + guard(0x00aa6644, 17)
    for dc, old in ((SRC_DC, SRC_OLD), (DST_DC, DST_OLD)):
        code += call('SelectObject', saved(dc), saved(old)) + guard(0, 18, nonzero=True)
        code += call('DeleteDC', saved(dc)) + guard(1, 19)
    return code + call('DeleteObject', saved(DEST)) + guard(1, 20)


def dib_fixture(*, pixels=True, invalid=False):
    code = call('CreateFileMappingW', 0xffffffff, 0, 4, 0, 32, 0)
    code += guard(0, 1, nonzero=True) + store_eax(SECTION)
    code += call('MapViewOfFile', saved(SECTION), 2, 0, 0, 0)
    code += guard(0, 2, nonzero=True) + store_eax(VIEW)
    code += call('CreateDIBSection', 0, va(INFO), 0, va(BITS), saved(SECTION), 4)
    if invalid:
        code += guard(0, 3) + return_value(PASS)
    else:
        code += guard(0, 3, nonzero=True) + store_eax(DIB)
        code += load_eax(BITS) + guard(0, 4, nonzero=True) + b'\xc7\x00' + dword(0x00123456)
        code += load_eax(VIEW) + b'\x8b\x40\x04' + guard(0x00123456, 5)
        code += call('CloseHandle', saved(SECTION)) + guard(1, 6)
        code += call('UnmapViewOfFile', saved(VIEW)) + guard(1, 7)
        code += load_eax(BITS) + b'\x8b\x00' + guard(0x00123456, 8)
        if pixels:
            code += pixel_transfer()
        code += call('DeleteObject', saved(DIB)) + guard(1, 9) + return_value(PASS)
    image = window_message_image(code, b'', b'\xc3', LIBRARIES)
    struct.pack_into('<IiiHHIIiiII', image, TEXT_RAW + 0x600 + INFO,
                     40, 2, -0x80000000 if invalid else -2, 1, 32, 0, 16, 0, 0, 0, 0)
    return image


class DibTests(unittest.TestCase):
    def check_fixture(self, **kwargs):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, 'dib-control.exe')
            path.write_bytes(dib_fixture(**kwargs))
            result = subprocess.run([runner, '--trace', '--process', str(path)],
                                    capture_output=True, text=True, timeout=10)
        self.assertEqual(result.returncode, PASS, result.stderr)

    def test_section_outlives_handle_and_view(self):
        self.check_fixture(pixels=sys.platform == 'win32')

    def test_reject_invalid_dimensions(self):
        self.check_fixture(invalid=True)


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
