"""Compare file metadata layouts and 64-bit positions on PE32."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import dword, load_eax, push, store_eax, va
from test_pe_cli import DATA_RAW, DATA_RVA, ENTRY_OFFSET, OPTIONAL, fixture, return_value
from test_window_cli import guard

PASS, NETWORK_PASS, MAPPING_PASS = 65, 78, 80
IMPORTS = ('GetFileAttributesExW', 'GetFileSizeEx', 'GetFileTime', 'SetFilePointerEx',
           'CreateFileW', 'CloseHandle', 'GetLastError')
LOOKUP, IAT, DLL = 0x30, 0x50, 0x70
PATH, ABSENT, ATTRIBUTES, HANDLE, RESULT = 0x130, 0x160, 0x190, 0x1b0, 0x1b8
NAME = 'Rift86-pages.pdf'


def call(name, *args):
    return imported_call(IMPORTS, name, *args)


def imported_call(imports, name, *args):
    def argument(arg):
        if isinstance(arg, bytes):
            return arg
        return bytes((0x6a, arg)) if 0 <= arg < 128 else push(arg)
    return b''.join(map(argument, reversed(args))) + b'\xff\x15' + dword(va(IAT + 4 * imports.index(name)))


def meta_image(code, imports=IMPORTS, dll=b'KERNEL32.dll'):
    assert ENTRY_OFFSET + len(code) + 6 <= 0x200
    image = fixture(code)
    data = bytearray(0x200)
    struct.pack_into('<IIIII', data, 0, DATA_RVA + LOOKUP, 0, 0, DATA_RVA + DLL, DATA_RVA + IAT)
    data[DLL:DLL + len(dll)] = dll
    offset = 0x80
    for i, name in enumerate(imports):
        symbol = b'\0\0' + name.encode('ascii') + b'\0'
        for table in (LOOKUP, IAT):
            struct.pack_into('<I', data, table + 4*i, DATA_RVA + offset)
        data[offset:offset + len(symbol)] = symbol
        offset += len(symbol)
    for pos, name in ((PATH, NAME), (ABSENT, 'rift86-absent.pdf')):
        encoded = (name + '\0').encode('utf-16-le')
        data[pos:pos + len(encoded)] = encoded
    struct.pack_into('<II', image, OPTIONAL + 104, DATA_RVA, 40)
    struct.pack_into('<II', image, OPTIONAL + 192, DATA_RVA + IAT, 4 * (len(imports) + 1))
    image[DATA_RAW:DATA_RAW + len(data)] = data
    return image


def network_path_fixture(*, invalid=False):
    code = b'\x8b\xc4' + store_eax(0x1c0)
    samples = ((0x110, r'R:\문서\a.pdf', False), (0x138, r'문서\a.pdf', False),
               (0x160, r'\\example\share\a.pdf', True), (0x190, '', False))
    for i, (pos, _, remote) in enumerate(samples, 1):
        pointer = 0x300000 if invalid else va(pos)
        code += push(pointer) + b'\xff\x15' + dword(va(IAT)) + guard(0, i, nonzero=remote)
    code += b'\x3b\x25' + dword(va(0x1c0)) + b'\x74\x06' + return_value(5) + return_value(NETWORK_PASS)
    image = meta_image(code, ('PathIsNetworkPathW',), b'SHLWAPI.dll')
    for pos, path, _ in samples:
        text = (path + '\0').encode('utf-16-le')
        image[DATA_RAW + pos:DATA_RAW + pos + len(text)] = text
    return image


def mapping_fixture():
    imports = ('CreateFileMappingW', 'MapViewOfFile', 'UnmapViewOfFile', 'CloseHandle')
    def invoke(name, *args):
        return imported_call(imports, name, *args)
    handle, whole, tail, stack = 0x1c0, 0x1c4, 0x1c8, 0x1cc
    def saved(offset):
        return load_eax(offset) + b'\x50'
    code = b'\x8b\xc4' + store_eax(stack)
    code += invoke('CreateFileMappingW', 0xffffffff, 0, 4, 0, 0x10004, 0)
    code += guard(0, 1, nonzero=True) + store_eax(handle)
    code += invoke('MapViewOfFile', saved(handle), 2, 0, 1, 4) + guard(0, 2)
    code += invoke('MapViewOfFile', saved(handle), 2, 0, 0, 0) + guard(0, 3, nonzero=True) + store_eax(whole)
    code += invoke('MapViewOfFile', saved(handle), 2, 0, 0x10000, 4)
    code += guard(0, 4, nonzero=True) + store_eax(tail)
    code += load_eax(tail) + b'\x8b\x00' + guard(0, 5)
    code += load_eax(tail) + b'\xc7\x00' + dword(0x12345678)
    code += invoke('CloseHandle', saved(handle)) + guard(0, 6, nonzero=True)
    code += load_eax(whole) + b'\x8b\x80' + dword(0x10000) + guard(0x12345678, 7)
    code += invoke('UnmapViewOfFile', saved(tail)) + guard(0, 8, nonzero=True)
    code += load_eax(whole) + b'\x8b\x80' + dword(0x10000) + guard(0x12345678, 9)
    code += invoke('UnmapViewOfFile', saved(whole)) + guard(0, 10, nonzero=True)
    code += invoke('UnmapViewOfFile', saved(whole)) + guard(0, 11)
    code += b'\x3b\x25' + dword(va(stack)) + b'\x74\x06' + return_value(12) + return_value(MAPPING_PASS)
    return meta_image(code, imports)


def file_metadata_fixture(size):
    handle = load_eax(HANDLE) + b'\x50'
    low, high = size & 0xffffffff, size >> 32
    end_low, end_high = (size - 1) & 0xffffffff, (size - 1) >> 32
    code = call('GetFileAttributesExW', va(PATH), 0, va(ATTRIBUTES)) + guard(1, 1)
    code += load_eax(ATTRIBUTES) + b'\x25\x10\0\0\0' + guard(0, 2)
    code += load_eax(ATTRIBUTES + 28) + guard(high, 3) + load_eax(ATTRIBUTES + 32) + guard(low, 4)
    code += call('GetFileAttributesExW', va(ABSENT), 0, va(ATTRIBUTES)) + guard(0, 5)
    code += call('GetLastError') + guard(2, 6)
    code += call('CreateFileW', va(PATH), 0x80000000, 1, 0, 3, 0x80, 0) + guard(0xffffffff, 7, nonzero=True)
    code += store_eax(HANDLE) + call('GetFileSizeEx', handle, va(RESULT)) + guard(1, 8)
    code += load_eax(RESULT) + guard(low, 9) + load_eax(RESULT + 4) + guard(high, 10)
    code += call('GetFileTime', handle, 0, 0, va(RESULT)) + guard(1, 11)
    for dest, source in ((RESULT, ATTRIBUTES + 20), (RESULT + 4, ATTRIBUTES + 24)):
        code += load_eax(dest) + b'\x3b\x05' + dword(va(source)) + b'\x74\x06' + return_value(12)
    code += call('SetFilePointerEx', handle, 0xffffffff, 0xffffffff, va(RESULT), 2) + guard(1, 13)
    code += load_eax(RESULT) + guard(end_low, 14) + load_eax(RESULT + 4) + guard(end_high, 15)
    code += call('CloseHandle', handle) + guard(1, 16)
    return meta_image(code + return_value(PASS))


class FileMetaTests(unittest.TestCase):
    def run_image(self, image, *, link=False, size=None):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            input_file = path / NAME
            if link:
                input_file.symlink_to(path / 'file-metadata.exe')
            elif size is not None:
                with input_file.open('wb') as output:
                    output.truncate(size)
            else:
                input_file.write_bytes(b'metadata')
            exe = path / 'file-metadata.exe'
            exe.write_bytes(image)
            return subprocess.run([runner, '--process', str(exe)], cwd=path, text=True,
                                  capture_output=True, timeout=5)

    def test_path_and_handle_metadata(self):
        run = self.run_image(file_metadata_fixture(8))
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, '', ''))

    def test_network_path_classification(self):
        run = self.run_image(network_path_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (NETWORK_PASS, '', ''))
        run = self.run_image(network_path_fixture(invalid=True))
        self.assertEqual(run.returncode, 1)
        self.assertIn('(access 0x00300000)', run.stderr)

    def test_page_file_mapping_lifetime(self):
        run = self.run_image(mapping_fixture())
        self.assertEqual((run.returncode, run.stdout, run.stderr), (MAPPING_PASS, '', ''))

    @unittest.skipIf(sys.platform == 'win32', 'Windows requires explicit sparse file setup')
    def test_size_and_position_above_4_gib(self):
        size = (1 << 32) + 8
        run = self.run_image(file_metadata_fixture(size), size=size)
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, '', ''))

    def test_invalid_attribute_span(self):
        code = call('GetFileAttributesExW', va(PATH), 0, 0x300000) + return_value(PASS)
        run = self.run_image(meta_image(code))
        self.assertEqual(run.returncode, 1, run.stderr)
        self.assertIn('(access 0x00300000)', run.stderr)

    @unittest.skipIf(sys.platform == 'win32', 'Creating symlinks can need elevation on Windows')
    def test_link_reports_access_denied(self):
        code = call('GetFileAttributesExW', va(PATH), 0, va(ATTRIBUTES)) + guard(0, 1)
        code += call('GetLastError') + guard(5, 2)
        run = self.run_image(meta_image(code + return_value(PASS)), link=True)
        self.assertEqual((run.returncode, run.stdout, run.stderr), (PASS, '', ''))


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
