"""PE32 process-mode probes for dynamic imports and the two NLS conversions."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import DATA_RAW, DATA_RVA, IAT, LIBRARY, LOOKUP_TABLE, call_import, dword, file_fixture, load_eax, push, store_eax, va
from test_pe_cli import OPTIONAL, SECTIONS, fixture, return_value
from test_window_cli import guard

CRT_STRING = "?$basic_string@DU?$char_traits@D@std@@V?$allocator@D@2@@std@@"
SOURCE, SYMBOL, DEST = 0x100, 0x130, 0x160
PASS = 49


def image(names, program, fields=()):
    code = program + return_value(PASS)
    pe = file_fixture(code)
    for table in (LOOKUP_TABLE, IAT):
        pe[DATA_RAW + table:DATA_RAW + table + 16] = bytes(16)
    offset = 0x70
    for i, name in enumerate(names):
        encoded = b"\0\0" + name.encode("ascii") + b"\0"
        for table in (LOOKUP_TABLE, IAT):
            struct.pack_into('<I', pe, DATA_RAW + table + 4*i, DATA_RVA + offset)
        pe[DATA_RAW + offset:DATA_RAW + offset + len(encoded)] = encoded
        offset += len(encoded)
    for start, data in fields:
        pe[DATA_RAW + start:DATA_RAW + start + len(data)] = data
    return pe


def call(slot, *args):
    return b''.join(push(x) for x in reversed(args)) + call_import(slot)


def library_search_fixture():
    # Use an ordinary load and LoadLibraryExW's system-only search. Check
    # both release calls and the missing DLL's Win32 error code.
    code = b''
    for flags in (0, 0x800, 0x1000):
        code += call(0, va(SOURCE), 0, flags) + guard(0, 1, nonzero=True)
        code += b'\x50' + call_import(1) + guard(0, 2, nonzero=True)
    code += call(0, va(SYMBOL), 0, 0x800) + guard(0, 3)
    code += call(2) + guard(126, 4)
    return image(['LoadLibraryExW', 'FreeLibrary', 'GetLastError'], code,
                 [(SOURCE, 'Kernel32.dll\0'.encode('utf-16-le')),
                  (SYMBOL, 'rift86-absent-runtime.dll\0'.encode('utf-16-le'))])


def dynamic_tls_fixture():
    code = call(0) + guard(0xffffffff, 1, nonzero=True) + store_eax(DEST)
    tls_index = load_eax(DEST) + b'\x50'
    code += tls_index + call_import(2) + guard(0, 2)
    code += push(0x12345678) + tls_index + call_import(1) + guard(0, 3, nonzero=True)
    code += tls_index + call_import(2) + guard(0x12345678, 4)
    return image(['TlsAlloc', 'TlsSetValue', 'TlsGetValue'], code)


def file_type_fixture():
    # The runner and the native guest get NUL as stdin from run-test.cmd.
    code = call(0, 0xfffffff6) + guard(0, 1, nonzero=True)
    code += b'\x50' + call_import(1) + guard(2, 2)  # FILE_TYPE_CHAR.
    code += call(1, 0) + guard(0, 3)                # FILE_TYPE_UNKNOWN.
    code += call(2) + guard(6, 4)                   # ERROR_INVALID_HANDLE.
    return image(['GetStdHandle', 'GetFileType', 'GetLastError'], code)


def environment_lookup_fixture():
    name = 'RIFT86_ABSENT_VAR_4286'
    narrow = SOURCE + 0x40
    # Check both Win32 imports on a missing variable, with output and size queries.
    code = b'\x89\x25' + dword(va(DEST + 4))  # MOV [saved_stack], ESP
    for slot, name_va, dest, units in ((0, va(SOURCE), va(DEST), 2), (1, va(narrow), 0, 0)):
        code += call(slot, name_va, dest, units) + guard(0, 1)
        code += call(2) + guard(203, 2)  # ERROR_ENVVAR_NOT_FOUND
        code += b'\x3b\x25' + dword(va(DEST + 4)) + b'\x74\x06' + return_value(3)
    return image(['GetEnvironmentVariableW', 'GetEnvironmentVariableA', 'GetLastError'], code,
                 [(SOURCE, (name + '\0').encode('utf-16-le')), (narrow, (name + '\0').encode('ascii'))])


def module_name_fixture():
    output = 0xe0  # 260 bytes from here fit inside the writable data section.
    code = call(0, 0, va(output), 260)
    code += b'\x83\xf8\x04\x77\x06' + return_value(1)  # Require a path longer than ".exe".
    code += b'\x8b\x80' + dword(va(output) - 3) + guard(0x00657865, 2)  # "exe\0".
    code += call(0, 0, va(output), 4) + guard(4, 3)
    code += call(1) + guard(122, 4)
    code += load_eax(output) + b'\x25' + dword(0xff000000) + guard(0, 5)
    return image(['GetModuleFileNameA', 'GetLastError'], code)


def slist_fixture():
    code = call(0, va(DEST))
    code += load_eax(DEST - 4) + guard(0x5a5a5a5a, 1)
    code += load_eax(DEST) + guard(0, 2) + load_eax(DEST + 4) + guard(0, 3)
    code += load_eax(DEST + 8) + guard(0x5a5a5a5a, 4)
    return image(['InitializeSListHead'], code, [(DEST - 4, b'\x5a' * 16)])


def user_locale_fixture():
    code = call(0) + guard(0, 1, nonzero=True)
    code += push(2) + b'\x50' + call_import(1) + guard(0, 2, nonzero=True)
    code += call(1, 0xffffffff, 2) + guard(0, 3)
    code += call(2) + b'\x25' + dword(0xffff) + guard(0, 4, nonzero=True)
    return image(['GetUserDefaultLCID', 'IsValidLocale', 'GetUserDefaultUILanguage'], code)


def locale_compare_fixture():
    text = ((SOURCE, 'Az한\0'.encode('utf-16-le')), (DEST, 'aZ한\0'.encode('utf-16-le')))
    args = (0x7f, 1, va(SOURCE), 0xffffffff, va(DEST), 0xffffffff)
    code = call(0, *args) + guard(2, 1)
    code += call(0, 0x7f, 1, va(SOURCE), 1, va(DEST), 2) + guard(1, 2)
    code += call(0, 0x7f, 0, va(DEST), 2, va(SOURCE), 1) + guard(3, 3)
    code += call(0, 0x7f, 0, 0, 0xffffffff, va(DEST), 1) + guard(0, 4)
    code += call(1) + guard(87, 5)
    return image(['CompareStringW', 'GetLastError'], code, text)


def system_directory_fixture():
    output, length = 0xe0, DEST
    code = call(0, 0, 0) + b'\x83\xf8\x03\x77\x06' + return_value(1)
    code += b'\x48' + store_eax(length)
    code += call(0, va(output), 64)
    code += b'\x3b\x05' + dword(va(length)) + b'\x74\x06' + return_value(2)
    code += b'\x8b\x04\x45' + dword(va(output) - 4) + guard(0x00320033, 3)
    code += load_eax(length) + b'\x0f\xb7\x04\x45' + dword(va(output)) + guard(0, 4)
    for name in ('Kernel32.dll', 'ntdll.dll'):
        suffix = ('\\' + name + '\0').encode('utf-16-le')
        suffix = suffix.ljust((len(suffix) + 3) & ~3, b'\0')
        code += load_eax(length) + b'\x8d\x14\x45' + dword(va(output))
        for offset in range(0, len(suffix), 4):
            code += b'\xc7\x42' + bytes((offset,)) + suffix[offset:offset + 4]
        code += call(1, va(output)) + guard(0, 5, nonzero=True)
        code += b'\x50' + call_import(2) + guard(0, 6, nonzero=True)
    return image(['GetSystemDirectoryW', 'LoadLibraryW', 'FreeLibrary'], code)


def full_path_fixture():
    path = 'missing/../한글.pdf\0'.encode('utf-16-le')
    length, part, output = 0x130, 0x134, 0x160
    code = call(0, va(SOURCE), 0, 0, 0) + guard(0, 1, nonzero=True)
    code += b'\x48' + store_eax(length)
    code += call(0, va(SOURCE), 260, va(output), va(part)) + guard(0, 2, nonzero=True)
    code += b'\x3b\x05' + dword(va(length)) + b'\x76\x06' + return_value(2)
    code += load_eax(part) + guard(0, 3, nonzero=True)
    code += b'\x8b\x00' + guard(0xae00d55c, 4)  # U+D55C U+AE00 at lpFilePart.
    code += load_eax(part) + b'\x8b\x40\x08' + guard(0x00660064, 5)  # "df".
    code += load_eax(part) + b'\x0f\xb7\x40\x0c' + guard(0, 6)
    data = image(['GetFullPathNameW'], code, [(SOURCE, path)])
    struct.pack_into('<I', data, SECTIONS + 40 + 8, 0x400)  # Room for a native MAX_PATH result.
    return data


def string_type_fixture():
    source, output = SOURCE + 1, DEST + 1  # Unaligned guest WCHAR and WORD arrays.
    text = 'Az7 한\0'.encode('utf-16-le')

    def word(offset):
        return b'\x0f\xb7\x05' + dword(va(output + offset))

    code = call(0, 1, va(source), 5, va(output)) + guard(0, 1, nonzero=True)
    for i, mask in enumerate((0x181, 0x102, 0x84, 0x48, 0x100)):
        code += word(i * 2) + b'\x25' + dword(mask) + guard(mask, i + 2)
    code += word(10) + guard(0xaaaa, 7)  # Explicit length excludes the NUL.
    code += call(0, 1, va(source), 0xfffffffe, va(output)) + guard(0, 8, nonzero=True)
    code += word(10) + b'\x25' + dword(0x20) + guard(0x20, 9)
    code += word(12) + guard(0xaaaa, 10)
    code += call(0, 1, va(source), 5, va(source)) + guard(0, 11)
    code += call(1) + guard(87, 12)
    return image(['GetStringTypeW', 'GetLastError'], code, [(source, text), (output, b'\xaa' * 14)])


def locale_map_fixture():
    source, output = SOURCE + 1, DEST + 1
    text = 'Az한\0'.encode('utf-16-le')
    lower, upper = (0x7f, 0x100, va(source)), (0x7f, 0x200, va(source))
    code = call(0, *lower, 0xffffffff, 0, 0) + guard(4, 1)
    code += call(0, *lower, 0xffffffff, va(output), 4) + guard(4, 2)
    code += load_eax(output) + guard(0x007a0061, 3)
    code += load_eax(output + 4) + guard(0x0000d55c, 4)
    code += call(0, *upper, 3, va(output), 3) + guard(3, 5)
    code += load_eax(output) + guard(0x005a0041, 6)
    code += load_eax(output + 8) + guard(0xaaaaaaaa, 7)
    code += call(0, *upper, 3, va(output), 1) + guard(0, 8)
    code += call(1) + guard(122, 9)
    return image(['LCMapStringW', 'GetLastError'], code, [(source, text), (output, b'\xaa' * 12)])


def cpp_string_fixture():
    text, obj = 0x1a0, 0x1c0
    code = push(va(text + 8)) + push(va(text)) + b'\xb9' + dword(va(obj))
    code += call_import(0) + guard(va(obj), 1)
    code += load_eax(obj + 8) + guard(6, 2)
    code += push(0) + push(va(text + 1)) + b'\xb9' + dword(va(obj))
    code += call_import(1) + guard(1, 3)
    code += b'\xb9' + dword(va(obj)) + call_import(2)
    names = ["??0" + CRT_STRING + "QAE@PBDABV?$allocator@D@1@@Z",
             "?find@" + CRT_STRING + "QBEIPBDI@Z", "??1" + CRT_STRING + "QAE@XZ"]
    data = image(names, code, [(text, b'banana\0\0'), (obj, bytes(16))])
    data[DATA_RAW + LIBRARY:DATA_RAW + LIBRARY + 12] = b'msvcp60.dll\0'
    return data


def qsort_fixture():
    comparator = b'\x8b\x44\x24\x04\x8b\x54\x24\x08\x8b\x00\x2b\x02\xc3'
    checks = b''.join(load_eax(SOURCE + i * 4) + guard(n, 10 + i)
                      for i, n in enumerate((1, 2, 3, 4)))
    entry = 0x401010 + len(call(0, 0, 4, 4, va(SOURCE))) + 3 + len(checks) + 2
    code = call(0, va(SOURCE), 4, 4, entry) + b'\x83\xc4\x10' + checks
    code += b'\xeb' + bytes([len(comparator)]) + comparator
    data = image(['qsort'], code, [(SOURCE, struct.pack('<4I', 4, 2, 3, 1))])
    data[DATA_RAW + LIBRARY:DATA_RAW + LIBRARY + 11] = b'msvcrt.dll\0'
    return data


class ProcessLookupTests(unittest.TestCase):
    def check(self, data, *, stdin=None):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, "lookup.exe")
            path.write_bytes(data)
            run = subprocess.run([runner, '--process', str(path)], cwd=directory,
                                 stdin=stdin, capture_output=True, timeout=5)
        self.assertEqual(run.returncode, PASS, run.stderr)
        self.assertEqual((run.stdout, run.stderr), (b'', b''))

    def test_process_instruction_budget_follows_the_pe_subsystem(self):
        code = b'\xb9' + dword(11_000_000) + b'\x49\x75\xfd' + return_value(PASS)
        data = fixture(code)
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory, 'budget.exe')
            for subsystem, override, expected in ((2, None, PASS), (3, None, 1), (2, 500, 1)):
                with self.subTest(subsystem=subsystem, override=override):
                    struct.pack_into('<H', data, OPTIONAL + 68, subsystem)
                    path.write_bytes(data)
                    options = [] if override is None else ['--max-steps', str(override)]
                    run = subprocess.run([runner, '--process', *options, str(path)], cwd=directory,
                                         capture_output=True, timeout=15)
                    self.assertEqual(run.returncode, expected, run.stderr)
                    if expected == 1:
                        self.assertIn(b'instruction limit reached', run.stderr)

    def test_callable_and_missing_exports(self):
        # Call the address returned for GetCurrentProcess; failure is not a
        # synthetic callable thunk, and GetLastError distinguishes its cause.
        code = call(0, va(SOURCE)) + guard(0, 1, nonzero=True)
        code += push(va(SYMBOL)) + b'\x50' + call_import(1) + guard(0, 2, nonzero=True)
        code += b'\xff\xd0' + guard(0xffffffff, 3)
        code += call(0, va(SOURCE)) + push(va(DEST)) + b'\x50' + call_import(1) + guard(0, 4)
        code += call(2) + guard(127, 5)
        self.check(image(['GetModuleHandleA', 'GetProcAddress', 'GetLastError'], code,
                         [(SOURCE, b'Kernel32.DLL\0'), (SYMBOL, b'GetCurrentProcess\0'),
                          (DEST, b'NotAnExport\0')]))

    def test_vc6_recursive_lock_and_thiscall_stack(self):
        code = b''
        for slot, obj in ((0, SOURCE), (0, DEST), (1, DEST), (1, SOURCE)):
            code += b'\xb9' + dword(va(obj)) + call_import(slot)  # MOV ECX, this
            if slot == 0:
                code += guard(va(obj), 1)
        data = image(['??0_Lockit@std@@QAE@XZ', '??1_Lockit@std@@QAE@XZ'], code)
        data[DATA_RAW + LIBRARY:DATA_RAW + LIBRARY + 12] = b'msvcp60.dll\0'
        self.check(data)

    def test_vc6_string_fields_and_thiscall_arguments(self):
        self.check(cpp_string_fixture())

    def test_qsort_uses_cdecl_comparator_and_checked_buffers(self):
        self.check(qsort_fixture())

    def test_swscanf_reads_multiple_integer_fields(self):
        src = '12,0x2a,-003\0'.encode('utf-16-le')
        fmt = '%i,%x,%d\0'.encode('utf-16-le')
        code = call(0, va(SOURCE), va(SYMBOL), va(DEST), va(DEST+4), va(DEST+8))
        code += b'\x83\xc4\x14' + guard(3, 1)
        for off, n in enumerate((12, 42, 0xfffffffd)):
            code += load_eax(DEST + 4*off) + guard(n, off+2)
        data = image(['swscanf'], code, [(SOURCE, src), (SYMBOL, fmt), (DEST, bytes(12))])
        data[DATA_RAW + LIBRARY:DATA_RAW + LIBRARY + 11] = b'msvcrt.dll\0'
        self.check(data)

    def test_load_and_release_known_module(self):
        # Each explicit load adds a reference, while the import stays available.
        code = call(0, va(SOURCE)) + guard(0, 1, nonzero=True)
        code += b'\x50' + call_import(1) + guard(1, 2)
        code += call(2, va(SOURCE)) + guard(0, 3, nonzero=True)
        code += call(0, va(SYMBOL)) + guard(0, 4)
        self.check(image(['LoadLibraryW', 'FreeLibrary', 'GetModuleHandleW'], code,
                         [(SOURCE, 'MSVCRT\0'.encode('utf-16-le')),
                          (SYMBOL, 'absent-runtime.dll\0'.encode('utf-16-le'))]))

    def test_library_search_modes_and_missing_module(self):
        self.check(library_search_fixture())

    def test_dynamic_tls_round_trip(self):
        self.check(dynamic_tls_fixture())

    def test_file_type_for_redirected_stdin_and_invalid_handle(self):
        self.check(file_type_fixture(), stdin=subprocess.DEVNULL)

    def test_environment_lookup_reports_an_absent_variable(self):
        self.check(environment_lookup_fixture())

    def test_ansi_module_path_and_truncation(self):
        self.check(module_name_fixture())

    def test_i386_slist_header_and_neighbors(self):
        self.check(slist_fixture())

    def test_user_locale_and_ui_language(self):
        self.check(user_locale_fixture())

    def test_unicode_locale_comparison(self):
        self.check(locale_compare_fixture())

    def test_system_directory_size_and_terminator(self):
        self.check(system_directory_fixture())

    def test_full_path_normalizes_unicode_and_returns_file_part(self):
        self.check(full_path_fixture())

    def test_full_path_rejects_paths_outside_mount(self):
        code = call(0, va(SOURCE), 0, 0, 0) + guard(0, 1) + call(1) + guard(123, 2)
        for path in (r'C:\windows\test.pdf', r'..\test.pdf'):
            with self.subTest(path=path):
                self.check(image(['GetFullPathNameW', 'GetLastError'], code,
                                 [(SOURCE, (path + '\0').encode('utf-16-le'))]))

    def test_string_type_utf16_length_and_output(self):
        self.check(string_type_fixture())

    def test_locale_map_queries_and_bounded_output(self):
        self.check(locale_map_fixture())

    def test_startup_command_line_and_environment_block(self):
        code = call(0) + guard(0, 1, nonzero=True) + store_eax(DEST)
        code += b'\x0f\xb6\x00' + guard(ord('"'), 2)
        code += call(0) + b'\x3b\x05' + dword(va(DEST)) + b'\x74\x06' + return_value(3)
        code += call(1) + guard(0, 4, nonzero=True) + store_eax(DEST)
        code += b'\x8b\x00' + guard(0, 5)
        free = load_eax(DEST) + b'\x50' + call_import(2)
        code += free + guard(0, 6, nonzero=True) + free + guard(0, 7)
        code += call(2, va(DEST)) + guard(0, 8)
        self.check(image(['GetCommandLineA', 'GetEnvironmentStringsW', 'FreeEnvironmentStringsW'], code))

    def test_library_search_rejects_unhandled_arguments_and_paths(self):
        code = b''
        for name, file, flags, error in ((SOURCE, 1, 0, 87), (SOURCE, 0, 2, 87),
                                        (SYMBOL, 0, 0x800, 126)):
            code += call(0, va(name), file, flags) + guard(0, 1)
            code += call(1) + guard(error, 2)
        self.check(image(['LoadLibraryExW', 'GetLastError'], code,
                         [(SOURCE, 'Kernel32.dll\0'.encode('utf-16-le')),
                          (SYMBOL, r'R:\kernel32.dll'.encode('utf-16-le') + b'\0\0')]))

    def test_system_directory_rejects_unknown_dll_and_escapes(self):
        code = call(0, va(SOURCE)) + guard(0, 1) + call(1) + guard(126, 2)
        for path in (r'R:\Windows\System32\absent.dll', r'R:\Windows\System32\..\kernel32.dll'):
            with self.subTest(path=path):
                self.check(image(['LoadLibraryW', 'GetLastError'], code,
                                 [(SOURCE, (path + '\0').encode('utf-16-le'))]))

    def test_conversion_round_trip_and_sizes(self):
        src = '한🙂\0'.encode('utf-8')
        code = call(0, 65001, 8, va(SOURCE), 0xffffffff, 0, 0) + guard(4, 1)
        code += call(0, 65001, 8, va(SOURCE), 0xffffffff, va(DEST), 4) + guard(4, 2)
        code += load_eax(DEST) + guard(0xd83dd55c, 3) + load_eax(DEST+4) + guard(0x0000de42, 4)
        code += call(1, 65001, 0x80, va(DEST), 4, va(SYMBOL), len(src), 0, 0) + guard(len(src), 5)
        for off in (0, 4):
            code += load_eax(SYMBOL+off) + guard(int.from_bytes(src[off:off+4], 'little'), 6)
        self.check(image(['MultiByteToWideChar', 'WideCharToMultiByte'], code, [(SOURCE, src)]))

    def test_error_preserves_destination(self):
        code = call(0, 65001, 8, va(SOURCE), 2, va(DEST), 8) + guard(0, 1)
        code += call(1) + guard(1113, 2) + load_eax(DEST) + guard(0x41414141, 3)
        code += call(0, 65001, 0, va(SYMBOL), 3, va(DEST), 1) + guard(0, 4)
        code += call(1) + guard(122, 5) + load_eax(DEST) + guard(0x41414141, 6)
        self.check(image(['MultiByteToWideChar', 'GetLastError'], code,
                         [(SOURCE, b'\xc0\xaf'), (SYMBOL, b'abc'), (DEST, b'AAAA')]))

    def test_codepage_and_default_character(self):
        code = call(0, 437, 0, va(SOURCE), 1, va(DEST), 1) + guard(1, 1)
        code += load_eax(DEST) + guard(0xe9, 2)
        code += call(1, 1252, 0x400, va(SYMBOL), 1, va(DEST+4), 1, 0, va(DEST+8)) + guard(1, 3)
        code += load_eax(DEST+4) + guard(0x3f, 4) + load_eax(DEST+8) + guard(1, 5)
        self.check(image(['MultiByteToWideChar', 'WideCharToMultiByte'], code,
                         [(SOURCE, b'\x82'), (SYMBOL, '한'.encode('utf-16-le')), (DEST, bytes(12))]))


if __name__ == '__main__':
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
