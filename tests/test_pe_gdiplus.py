"""Exercise startup, notification calls, and drawing through the PE32 ABI."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import dword, load_eax, push, store_eax, va
from test_pe_cfg import CONFIG_RAW, add_cfg
from test_pe_cli import DATA_RAW, DATA_RVA, ENTRY_OFFSET, OPTIONAL, PE, SECTIONS, TEXT_RAW, TEXT_RVA, fixture, return_value
from test_window_cli import guard

STARTUP_PASS, DRAW_PASS, PATH_PASS = 63, 64, 69
STARTUP = ('GdiplusStartup', 'GdiplusShutdown')
DRAWING = STARTUP + (
    'GdipCreateBitmapFromScan0', 'GdipGetImageGraphicsContext', 'GdipGetImageWidth',
    'GdipCreateSolidFill', 'GdipFillRectangle', 'GdipBitmapGetPixel', 'GdipDeleteBrush',
    'GdipDeleteGraphics', 'GdipDisposeImage',
)
PATHS = STARTUP + (
    'GdipCreateBitmapFromScan0', 'GdipGetImageGraphicsContext', 'GdipCreateSolidFill',
    'GdipBitmapGetPixel', 'GdipDeleteBrush', 'GdipDeleteGraphics', 'GdipDisposeImage',
    'GdipCreatePath', 'GdipAddPathRectangleI', 'GdipSetPathMarker', 'GdipGetPointCount',
    'GdipGetPathData', 'GdipCreatePath2', 'GdipDeletePath', 'GdipFillPath', 'GdipCreatePen1',
    'GdipDrawPath', 'GdipDeletePen', 'GdipCreatePathIter', 'GdipPathIterNextMarkerPath',
    'GdipDeletePathIter',
)
MEMORY = ('GdipAlloc', 'GdipFree')
INPUT, OUTPUT, TOKEN, HOOK = 0x000, 0x010, 0x018, 0x01c
BITMAP, GRAPHICS, BRUSH, RESULT = 0x020, 0x024, 0x028, 0x02c
PATH, COPY, PEN, ITER, PATH_DATA, POINTS, TYPES = 0x030, 0x034, 0x038, 0x03c, 0x040, 0x180, 0x1a0
IAT = 0x70
CFG_RVA = 0x3000
CFG_SLOT = 0x400000 + CFG_RVA
GUARD_CALL = b'\xff\x15' + dword(CFG_SLOT)


def startup_cfg(image):
    add_cfg(image)
    # Keep the callback outputs writable and put the guard slot in .rdata.
    struct.pack_into('<H', image, PE + 6, 3)
    struct.pack_into('<I', image, OPTIONAL + 56, 0x4000)
    struct.pack_into('<I', image, OPTIONAL + 8, 0x600)
    struct.pack_into('<I', image, SECTIONS + 40 + 36, 0xc0000040)
    struct.pack_into('<I', image, CONFIG_RAW + 72, CFG_SLOT)
    struct.pack_into('<8sIIIIIIHHI', image, SECTIONS + 80, b'.rdata', 4,
                     CFG_RVA, 0x200, len(image), 0, 0, 0, 0, 0x40000040)
    image.extend(dword(0x400000 + TEXT_RVA + 5).ljust(0x200, b'\0'))
    return image


def call(imports, name, *args):
    def argument(arg):
        if isinstance(arg, bytes):
            return arg
        return bytes((0x6a, arg)) if 0 <= arg < 128 else push(arg)

    return b''.join(map(argument, reversed(args))) + b'\xff\x15' + dword(va(IAT + 4 * imports.index(name)))


def gdiplus_image(code, imports, *, suppress=False, version=1, cfg=False):
    image = fixture()
    text_used = ENTRY_OFFSET + len(code)
    text_size = (text_used + 0x1ff) & ~0x1ff
    data_raw = TEXT_RAW + text_size
    assert text_size <= 0x1000 and (not cfg or data_raw == DATA_RAW)
    image = image[:TEXT_RAW] + bytearray(text_size)
    image[TEXT_RAW:TEXT_RAW + 6] = return_value(13)
    image[TEXT_RAW + ENTRY_OFFSET:TEXT_RAW + text_used] = code
    struct.pack_into('<I', image, OPTIONAL + 4, text_size)
    struct.pack_into('<I', image, SECTIONS + 8, text_used)
    struct.pack_into('<II', image, SECTIONS + 16, text_size, TEXT_RAW)
    size = 0x400
    image.extend(bytes(size))
    struct.pack_into('<I', image, OPTIONAL + 8, size)
    struct.pack_into('<I', image, SECTIONS + 40 + 8, size)
    struct.pack_into('<II', image, SECTIONS + 40 + 16, size, data_raw)
    data = memoryview(image)[data_raw:]
    # The startup control reserves .data+0x130 for its load configuration.
    lookup, dll, descriptor = (0xb0, 0xf0, 0x100) if cfg else (0xd0, 0x140, 0x158)
    assert IAT + 4 * (len(imports) + 1) <= lookup
    struct.pack_into('<IIII', data, INPUT, version, 0, suppress, 1)
    struct.pack_into('<III', data, PATH_DATA, 4, va(POINTS), va(TYPES))
    data[dll:dll + 12] = b'gdiplus.dll\0'
    struct.pack_into('<IIIII', data, descriptor, DATA_RVA + lookup, 0, 0, DATA_RVA + dll, DATA_RVA + IAT)
    offset = 0x200
    for i, name in enumerate(imports):
        symbol = b'\0\0' + name.encode('ascii') + b'\0'
        data[offset:offset + len(symbol)] = symbol
        for table in (lookup, IAT):
            struct.pack_into('<I', data, table + 4 * i, DATA_RVA + offset)
        offset += len(symbol)
    struct.pack_into('<II', image, OPTIONAL + 104, DATA_RVA + descriptor, 40)
    struct.pack_into('<II', image, OPTIONAL + 192, DATA_RVA + IAT, 4 * (len(imports) + 1))
    data.release()
    return startup_cfg(image) if cfg else image


def gdiplus_startup_fixture():
    leave = b'\x5e\xc3'
    code = b'\x56\x89\xe6'   # Save ESI and use it to check stdcall stack balance.
    code += call(STARTUP, 'GdiplusStartup', va(TOKEN), va(INPUT), va(OUTPUT)) + guard(0, 1, leave)
    code += load_eax(TOKEN) + guard(0, 2, leave, nonzero=True)
    code += b'\x8b\x0d' + dword(va(OUTPUT)) + GUARD_CALL + push(va(HOOK)) + b'\xff\xd1'
    code += guard(0, 3, leave) + load_eax(HOOK) + guard(0, 4, leave, nonzero=True)
    code += b'\x8b\x0d' + dword(va(OUTPUT + 4)) + GUARD_CALL + load_eax(HOOK) + b'\x50\xff\xd1'
    code += call(STARTUP, 'GdiplusShutdown', load_eax(TOKEN) + b'\x50')
    code += b'\x89\xe0\x29\xf0' + guard(0, 5, leave)
    return gdiplus_image(code + return_value(STARTUP_PASS)[:-1] + leave, STARTUP, suppress=True, cfg=True)


def gdiplus_drawing_fixture():
    bitmap, graphics, brush = (load_eax(at) + b'\x50' for at in (BITMAP, GRAPHICS, BRUSH))
    color = 0xffda2211
    calls = (
        ('GdiplusStartup', (va(TOKEN), va(INPUT), 0)),
        ('GdipCreateBitmapFromScan0', (4, 4, 0, 0x26200a, 0, va(BITMAP))),
        ('GdipGetImageWidth', (bitmap, va(RESULT))),
        ('GdipGetImageGraphicsContext', (bitmap, va(GRAPHICS))),
        ('GdipCreateSolidFill', (color, va(BRUSH))),
        ('GdipFillRectangle', (graphics, brush, 0x3f800000, 0x3f800000, 0x40000000, 0x40000000)),
        ('GdipDeleteGraphics', (graphics,)),
        ('GdipBitmapGetPixel', (bitmap, 2, 2, va(RESULT))),
        ('GdipDeleteBrush', (brush,)),
        ('GdipDisposeImage', (bitmap,)),
    )
    code = b''
    for i, (name, args) in enumerate(calls, 1):
        code += call(DRAWING, name, *args) + guard(0, i)
        if name == 'GdipGetImageWidth':
            code += load_eax(RESULT) + guard(4, 11)
        if name == 'GdipBitmapGetPixel':
            code += load_eax(RESULT) + guard(color, 12)
    code += call(DRAWING, 'GdiplusShutdown', load_eax(TOKEN) + b'\x50')
    return gdiplus_image(code + return_value(DRAW_PASS), DRAWING)


def gdiplus_path_fixture():
    bitmap, graphics, brush, path, copied, pen, iterator = (
        load_eax(at) + b'\x50' for at in (BITMAP, GRAPHICS, BRUSH, PATH, COPY, PEN, ITER)
    )
    color = 0xffda2211
    calls = (
        ('GdiplusStartup', (va(TOKEN), va(INPUT), 0), 0),
        ('GdipCreatePath', (0, va(PATH)), 0),
        ('GdipAddPathRectangleI', (path, 2, 2, 5, 5), 0),
        ('GdipSetPathMarker', (path,), 0),
        ('GdipGetPointCount', (path, va(RESULT)), 0),
        ('GdipGetPathData', (path, va(PATH_DATA)), 0),
        ('GdipCreatePath2', (va(POINTS), va(TYPES), 4, 0, va(COPY)), 0),
        ('GdipCreatePathIter', (va(ITER), copied), 0),
        ('GdipPathIterNextMarkerPath', (iterator, va(RESULT), path), 0),
        ('GdipDeletePathIter', (iterator,), 0),
        ('GdipCreateBitmapFromScan0', (9, 9, 0, 0x26200a, 0, va(BITMAP)), 0),
        ('GdipGetImageGraphicsContext', (bitmap, va(GRAPHICS)), 0),
        ('GdipCreateSolidFill', (color, va(BRUSH)), 0),
        ('GdipFillPath', (graphics, brush, path), 0),
        ('GdipCreatePen1', (0xff0044cc, 0x3f800000, 2, va(PEN)), 0),
        ('GdipDrawPath', (graphics, pen, copied), 0),
        ('GdipDeleteGraphics', (graphics,), 0),
        ('GdipBitmapGetPixel', (bitmap, 4, 4, va(RESULT)), 0),
        ('GdipDeletePen', (pen,), 0),
        ('GdipDeleteBrush', (brush,), 0),
        ('GdipDisposeImage', (bitmap,), 0),
        ('GdipDeletePath', (path,), 0),
        ('GdipDeletePath', (copied,), 0),
        ('GdipGetPointCount', (0, va(RESULT)), 2),
    )
    code = b''
    for i, (name, args, status) in enumerate(calls, 1):
        code += call(PATHS, name, *args) + guard(status, i)
        if i in (5, 9):
            code += load_eax(RESULT) + guard(4, 30 + i)
        if name == 'GdipBitmapGetPixel':
            code += load_eax(RESULT) + guard(color, 30)
    code += call(PATHS, 'GdiplusShutdown', load_eax(TOKEN) + b'\x50')
    return gdiplus_image(code + return_value(PATH_PASS), PATHS)


class GdiPlusTests(unittest.TestCase):
    def run_image(self, image):
        with tempfile.TemporaryDirectory() as directory:
            exe = Path(directory, 'gdiplus-control.exe')
            exe.write_bytes(image)
            return subprocess.run([runner, '--process', str(exe)], text=True, capture_output=True, timeout=5)

    def test_startup_notification_calls_and_shutdown(self):
        run = self.run_image(gdiplus_startup_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (STARTUP_PASS, '', ''))

    def test_invalid_version_and_output_address(self):
        code = call(STARTUP, 'GdiplusStartup', va(TOKEN), va(INPUT), 0) + guard(17, 1)
        run = self.run_image(gdiplus_image(code + return_value(STARTUP_PASS), STARTUP, version=0))
        self.assertEqual((run.returncode, run.stdout, run.stderr), (STARTUP_PASS, '', ''))
        code = call(STARTUP, 'GdiplusStartup', 0x300000, va(INPUT), 0)
        run = self.run_image(gdiplus_image(code + return_value(STARTUP_PASS), STARTUP))
        self.assertEqual(run.returncode, 1, run.stderr)
        self.assertIn('(access 0x00300000)', run.stderr)

    def test_guest_gdiplus_memory(self):
        code = call(MEMORY, 'GdipAlloc', 12) + guard(0, 1, nonzero=True) + store_eax(PATH)
        code += b'\xc7\x00' + dword(0x12345678) + b'\x8b\x00' + guard(0x12345678, 2)
        code += call(MEMORY, 'GdipFree', load_eax(PATH) + b'\x50') + return_value(PATH_PASS)
        run = self.run_image(gdiplus_image(code, MEMORY))
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PATH_PASS, '', ''))

    @unittest.skipUnless(sys.platform == 'win32', 'Windows provides the drawing backend')
    def test_drawing(self):
        run = self.run_image(gdiplus_drawing_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (DRAW_PASS, '', ''))

    @unittest.skipUnless(sys.platform == 'win32', 'Windows provides the drawing backend')
    def test_paths(self):
        run = self.run_image(gdiplus_path_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PATH_PASS, '', ''))


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
