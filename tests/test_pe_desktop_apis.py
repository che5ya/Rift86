"""Check PE32 desktop APIs. Pass --host-clipboard on a dedicated Windows desktop."""
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from test_file_cli import BASE, dword, load_eax, push, store_eax, va
from test_pe_cli import return_value
from test_pe_post_message import CLASS, WC, compare, import_slots, saved, window_message_image
from test_window_cli import RET16, guard, stack_arg

LAYOUT_PASS, CLIPBOARD_PASS = 82, 83
host_clipboard = "--host-clipboard" in sys.argv


def imported_call(slots, name, *args):
    return b"".join(arg if isinstance(arg, bytes) else push(arg) for arg in reversed(args)) + (
        b"\xff\x15" + dword(va(slots[name]))
    )


def layout_fixture():
    libraries = (("GDI32.dll", ("CreateCompatibleDC", "SetLayout", "DeleteDC")),)
    slots = import_slots(libraries)
    dc, stack = 0x300, 0x304
    code = b"\x8b\xc4" + store_eax(stack)
    code += imported_call(slots, "SetLayout", 0, 0) + guard(0xffffffff, 1)
    code += imported_call(slots, "CreateCompatibleDC", 0) + guard(0, 2, nonzero=True) + store_eax(dc)
    code += imported_call(slots, "SetLayout", saved(dc), 1) + guard(0, 3)
    code += imported_call(slots, "SetLayout", saved(dc), 0) + guard(1, 4)
    code += imported_call(slots, "DeleteDC", saved(dc)) + guard(1, 5)
    code += b"\x8b\xc4" + compare(stack, 6) + return_value(LAYOUT_PASS)
    return window_message_image(code, b"", b"\xc3", libraries)


def clipboard_fixture():
    libraries = (
        ("USER32.dll", ("RegisterClassW", "CreateWindowExW", "OpenClipboard", "CloseClipboard",
                       "EmptyClipboard", "IsClipboardFormatAvailable", "GetClipboardData", "SetClipboardData")),
        ("KERNEL32.dll", ("GlobalAlloc", "GlobalLock", "GlobalUnlock")),
    )
    slots = import_slots(libraries)
    hwnd, block, stack = 0x300, 0x304, 0x308
    text, fmt = 0x0041d55c, 13  # UTF-16LE "한A".

    def call(name, *args):
        return imported_call(slots, name, *args)

    code = b"\x8b\xc4" + store_eax(stack)
    code += call("RegisterClassW", va(WC)) + guard(0, 2, nonzero=True)
    code += call("CreateWindowExW", 0, va(CLASS), 0, 0x80000000, 0, 0, 8, 8, 0, 0, BASE, 0)
    code += guard(0, 3, nonzero=True) + store_eax(hwnd)
    code += call("OpenClipboard", saved(hwnd)) + guard(1, 4)
    code += call("EmptyClipboard") + guard(1, 5)
    code += call("GlobalAlloc", 0x42, 6) + guard(0, 6, nonzero=True) + store_eax(block)
    code += call("GlobalLock", saved(block)) + guard(0, 7, nonzero=True)
    code += b"\xc7\x00" + dword(text)
    code += call("GlobalUnlock", saved(block)) + guard(0, 8)
    code += call("SetClipboardData", fmt, saved(block)) + compare(block, 9)
    code += call("CloseClipboard") + guard(1, 10)
    code += call("GetClipboardData", fmt) + guard(0, 1)
    code += call("IsClipboardFormatAvailable", fmt) + guard(1, 11)
    code += call("OpenClipboard", saved(hwnd)) + guard(1, 12)
    code += call("GetClipboardData", fmt) + guard(0, 13, nonzero=True) + store_eax(block)
    code += call("GlobalLock", saved(block)) + guard(0, 14, nonzero=True)
    code += b"\x8b\x00" + guard(text, 15)
    code += call("GlobalUnlock", saved(block)) + guard(0, 16)
    code += call("EmptyClipboard") + guard(1, 17)
    code += call("CloseClipboard") + guard(1, 18)
    code += call("IsClipboardFormatAvailable", fmt) + guard(0, 19)
    code += b"\x8b\xc4" + compare(stack, 20) + return_value(CLIPBOARD_PASS)
    proc = stack_arg(1) + guard(0x81, 0, RET16) + b"\xb8" + dword(1) + RET16
    return window_message_image(code, b"", proc, libraries)


class DesktopApis(unittest.TestCase):
    def check_fixture(self, content, expected, *, native=False):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp, "desktop-apis.exe")
            exe.write_bytes(content)
            launch = [] if native else [runner, "--process"]
            run = subprocess.run([*launch, str(exe)], cwd=tmp, capture_output=True, text=True, timeout=15)
            self.assertEqual(run.returncode, expected, f"{run.stdout}\n{run.stderr}")

    def test_hdc_layout(self):
        self.check_fixture(layout_fixture(), LAYOUT_PASS)

    def test_unicode_clipboard(self):
        if sys.platform == "win32" and not host_clipboard:
            self.skipTest("requires permission to replace the Windows clipboard")
        self.check_fixture(clipboard_fixture(), CLIPBOARD_PASS)

    @unittest.skipUnless(sys.platform == "win32", "native Win32 reference")
    def test_native_hdc_layout(self):
        self.check_fixture(layout_fixture(), LAYOUT_PASS, native=True)

    @unittest.skipUnless(sys.platform == "win32" and host_clipboard, "dedicated Windows clipboard reference")
    def test_native_unicode_clipboard(self):
        self.check_fixture(clipboard_fixture(), CLIPBOARD_PASS, native=True)


if __name__ == "__main__":
    if host_clipboard:
        sys.argv.remove("--host-clipboard")
    runner = str(Path(sys.argv.pop(1)).resolve())
    unittest.main()
