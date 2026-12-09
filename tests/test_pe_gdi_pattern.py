"""Check packed PE32 bitmaps, pattern brushes and GDI drawing."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import dword, load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, ENTRY_OFFSET, OPTIONAL, SECTIONS, fixture, return_value
from test_window_cli import guard

PASS = 66
IMPORTS = ('CreateBitmap', 'CreatePatternBrush', 'GetObjectW', 'DeleteObject', 'CreateCompatibleDC',
           'SelectObject', 'SetBrushOrgEx', 'PatBlt', 'GetPixel', 'DeleteDC')
IAT, LOOKUP, DLL = 0x40, 0x80, 0xc0
BITMAP, DESC, BRUSH, DC, OLD, POINT, SAVED, BITS = 0xd0, 0xd4, 0xec, 0xf0, 0xf4, 0xf8, 0x100, 0x104


def call(name, *args):
    def argument(arg):
        if isinstance(arg, bytes):
            return arg
        return bytes((0x6a, arg)) if 0 <= arg < 128 else push(arg)
    return b''.join(map(argument, reversed(args))) + b'\xff\x15' + dword(va(IAT + 4 * IMPORTS.index(name)))


def pattern_image(code, *, pixels=False):
    assert ENTRY_OFFSET + len(code) <= 0x400
    pe = fixture()
    data = bytearray(0x400)
    data[DLL:DLL + 10] = b'GDI32.dll\0'
    struct.pack_into('<IIIII', data, 0, DATA_RVA + LOOKUP, 0, 0, DATA_RVA + DLL, DATA_RVA + IAT)
    offset = 0x180
    for i, name in enumerate(IMPORTS):
        if name == 'GetPixel' and not pixels:
            break
        entry = b'\0\0' + name.encode('ascii') + b'\0'
        data[offset:offset + len(entry)] = entry
        for table in (LOOKUP, IAT):
            struct.pack_into('<I', data, table + 4 * i, DATA_RVA + offset)
        offset += len(entry)
    data[BITS:BITS + 16] = b'\xaa\0\x55\0' * 4
    struct.pack_into('<II', pe, OPTIONAL + 104, DATA_RVA, 40)
    struct.pack_into('<II', pe, OPTIONAL + 192, DATA_RVA + IAT, 4 * (len(IMPORTS) + 1))
    struct.pack_into('<I', pe, OPTIONAL + 8, len(data))
    for field in (8, 16):
        struct.pack_into('<I', pe, SECTIONS + 40 + field, len(data))
    struct.pack_into('<I', pe, SECTIONS + 8, ENTRY_OFFSET + len(code))
    struct.pack_into('<I', pe, SECTIONS + 16, 0x400)
    struct.pack_into('<I', pe, SECTIONS + 40 + 20, DATA_RAW + 0x200)
    struct.pack_into('<I', pe, OPTIONAL + 4, 0x400)
    pe[DATA_RAW:] = bytes(0x200) + data
    start = 0x200 + ENTRY_OFFSET
    pe[start:start + len(code)] = code
    return pe


def pattern_fixture(*, pixels=True):
    bitmap, brush, dc, old = (load_eax(i) + b'\x50' for i in (BITMAP, BRUSH, DC, OLD))
    code = call('CreateBitmap', 8, 8, 1, 1, va(BITS)) + guard(0, 1, nonzero=True) + store_eax(BITMAP)
    code += call('GetObjectW', bitmap, 24, va(DESC)) + guard(24, 2)
    for field, value in ((4, 8), (8, 8), (12, 2), (16, 0x10001), (20, 0)):
        code += load_eax(DESC + field) + guard(value, 3)
    code += call('CreatePatternBrush', bitmap) + guard(0, 4, nonzero=True) + store_eax(BRUSH)
    code += call('DeleteObject', bitmap) + guard(1, 5)
    if pixels:
        code += call('CreateCompatibleDC', 0) + guard(0, 6, nonzero=True) + store_eax(DC)
        code += call('CreateBitmap', 8, 8, 1, 1, 0) + guard(0, 7, nonzero=True) + store_eax(BITMAP)
        code += call('SelectObject', dc, bitmap) + guard(0, 8, nonzero=True)
        code += call('SelectObject', dc, brush) + guard(0, 9, nonzero=True) + store_eax(OLD)
        code += call('SetBrushOrgEx', dc, 0, 0, va(POINT)) + guard(1, 10)
        code += call('PatBlt', dc, 0, 0, 8, 8, 0xf00021) + guard(1, 11)  # PATCOPY.
        code += call('GetPixel', dc, 0, 0) + guard(0xffffffff, 12, nonzero=True) + store_eax(SAVED)
        code += call('GetPixel', dc, 1, 0) + guard(0xffffffff, 13, nonzero=True)
        code += b'\x3b\x05' + dword(va(SAVED)) + b'\x75\x06' + return_value(14)
        code += call('SelectObject', dc, old) + guard(0, 15, nonzero=True)
        code += call('DeleteDC', dc) + guard(1, 16) + call('DeleteObject', bitmap) + guard(1, 17)
    code += call('DeleteObject', brush) + guard(1, 18)
    return pattern_image(code + return_value(PASS), pixels=pixels)


class PatternTests(unittest.TestCase):
    def run_image(self, program):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory, 'gdi-pattern-control.exe')
            exe.write_bytes(program)
            return subprocess.run([runner, '--process', str(exe)], text=True, capture_output=True, timeout=5)

    def test_pattern_lifetime_and_bitmap_layout(self):
        run = self.run_image(pattern_fixture(pixels=sys.platform == 'win32'))
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, '', ''))

    def test_invalid_bitmap_span(self):
        code = call('CreateBitmap', 8, 8, 1, 1, 0x300000) + return_value(PASS)
        run = self.run_image(pattern_image(code))
        self.assertEqual(run.returncode, 1, run.stderr)
        self.assertIn('(access 0x00300000)', run.stderr)


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
