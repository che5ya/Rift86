"""Build the Surface RT SumatraPDF workflow kit with a synthetic three-page PDF."""
import argparse
import hashlib
from pathlib import Path
import subprocess
from zipfile import ZIP_DEFLATED, ZipFile

from package_notepad2_test import assert_machine, assert_rt_imports
from test_pe_bitops import bitops_fixture
from test_pe_cfg import cfg_fixture
from test_pe_class_cursor import class_cursor_fixture, edit_modify_fixture, window_style_fixture
from test_pe_cmpxchg import cmpxchg_fixture
from test_pe_defer import defer_fixture
from test_pe_dib import dib_fixture
from test_pe_events import named_event_fixture, wait_event_fixture
from test_pe_file_meta import file_metadata_fixture, mapping_fixture, network_path_fixture
from test_pe_gdiplus import gdiplus_drawing_fixture, gdiplus_path_fixture, gdiplus_startup_fixture
from test_pe_gdi_pattern import pattern_fixture
from test_pe_heap import heap_fixture
from test_pe_menu import menu_fixture
from test_pe_post_message import post_message_fixture
from test_pe_tls import tls_fixture
from test_pe_threads import thread_fixture, thread_static_tls_fixture
from test_pe_timer import timer_fixture
from test_pe_temp import temp_fixture
from test_pe_registry import registry_fixture
from test_pe_scrollbar import scrollbar_fixture
from test_pe_snapshot import snapshot_fixture
from test_pe_system_time import calendar_fixture, version_fixture
from test_pe_window_assets import window_assets_fixture
from test_pe_window_metrics import window_metrics_fixture
from test_pe_toolbar import toolbar_fixture
from test_pe_x87 import (
    arithmetic_fixture, integer_fixture, log_fixture, round_fixture, sqrt_fixture, stack_fixture, stack_ops_fixture,
    x87_fixture,
)
from test_process_lookup_cli import (
    dynamic_tls_fixture, environment_lookup_fixture, file_type_fixture, full_path_fixture, library_search_fixture,
    locale_compare_fixture, locale_map_fixture, module_name_fixture, slist_fixture, string_type_fixture,
    system_directory_fixture, user_locale_fixture,
)
from test_window_cli import window_fixture


ROOT = Path(__file__).resolve().parent.parent
TESTS = ROOT / "tests"
BUILD = ROOT / "build"


def viewer_settings(*, desktop=False):
    name = "sumatra_desktop_settings.txt" if desktop else "sumatra_settings.txt"
    return (TESTS / "fixtures" / name).read_text(encoding="ascii").replace("\n", "\r\n").encode("ascii")


def sample_pdf(colors=("1 0 0", "0 0.75 0", "0 0 1")):
    kids = " ".join(f"{4 + 2 * index} 0 R" for index in range(len(colors)))
    objects = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        f"<< /Type /Pages /Kids [{kids}] /Count {len(colors)} >>".encode("ascii"),
        b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
    ]
    for index, color in enumerate(colors, 1):
        stream = (
            f"{color} rg 46 88 38 28 re f\n"
            f"0 0 0 rg BT /F1 12 Tf 46 128 Td (Rift86 PDF page {index}) Tj ET\n"
        ).encode("ascii")
        page = (
            "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 240 200] "
            f"/Resources << /Font << /F1 3 0 R >> >> /Contents {len(objects) + 2} 0 R >>"
        )
        objects.extend((page.encode("ascii"),
                        f"<< /Length {len(stream)} >>\nstream\n".encode() + stream + b"endstream"))
    pdf = bytearray(b"%PDF-1.4\n%\xe2\xe3\xcf\xd3\n")
    offsets = []
    for index, item in enumerate(objects, 1):
        offsets.append(len(pdf))
        pdf.extend(f"{index} 0 obj\n".encode() + item + b"\nendobj\n")
    table = len(pdf)
    pdf.extend(f"xref\n0 {len(offsets) + 1}\n0000000000 65535 f \n".encode())
    for offset in offsets:
        pdf.extend(f"{offset:010d} 00000 n \n".encode())
    pdf.extend(f"trailer\n<< /Size {len(offsets) + 1} /Root 1 0 R >>\nstartxref\n{table}\n%%EOF\n".encode())
    return pdf


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    target = parser.add_mutually_exclusive_group(required=True)
    target.add_argument("--device", nargs="+", metavar="ARM_CC")
    target.add_argument("--windows-dir", type=Path)
    args = parser.parse_args()
    compiler = args.device
    machine = 0x01C4 if compiler else 0x8664
    info = subprocess.check_output(
        ["git", "describe", "--always", "--abbrev=40", "--dirty"], cwd=ROOT, text=True
    ).strip()
    report = [f"Rift86 {info}", "Guest: SumatraPDF 3.1.2 i386 portable", "Fixture: 3 pages, PDF 1.4"]
    if compiler:
        assert_rt_imports(BUILD / "rift86-run.exe", compiler)
        report.append(subprocess.check_output([*compiler, "--version"], text=True).splitlines()[0])
    files = {}
    for name in ("rift86-run.exe", "x86_emu.dll", "sumatra-driver.exe"):
        files[name] = (BUILD / name).read_bytes()
        assert_machine(files[name], machine, name)
    for name in ("LICENSE", "PROVENANCE.md"):
        files[name] = (ROOT / name).read_bytes()
    files["build-info.txt"] = ("\r\n".join(report) + "\r\n").encode("utf-8")
    files["Rift86-pages.pdf"] = sample_pdf()
    files["Rift86-opened.pdf"] = sample_pdf(("0 0 1",))
    files["SumatraPDF-settings.txt"] = viewer_settings()
    files["SumatraPDF-desktop-settings.txt"] = viewer_settings(desktop=True)
    files["window-control.exe"] = window_fixture()
    files["tls-control.exe"] = tls_fixture()
    files["cfg-control.exe"] = cfg_fixture()
    files["cfg-reject.exe"] = cfg_fixture(target=0)
    files["cmpxchg-control.exe"] = cmpxchg_fixture()
    files["library-search-control.exe"] = library_search_fixture()
    files["dynamic-tls-control.exe"] = dynamic_tls_fixture()
    files["heap-control.exe"] = heap_fixture()
    files["file-type-control.exe"] = file_type_fixture()
    files["string-type-control.exe"] = string_type_fixture()
    files["locale-map-control.exe"] = locale_map_fixture()
    files["x87-control.exe"] = x87_fixture()
    files["module-name-control.exe"] = module_name_fixture()
    files["slist-control.exe"] = slist_fixture()
    files["named-event-control.exe"] = named_event_fixture()
    files["event-wait-control.exe"] = wait_event_fixture()
    files["x87-stack-control.exe"] = stack_fixture()
    files["thread-control.exe"] = thread_fixture()
    files["thread-static-tls-control.exe"] = thread_static_tls_fixture()
    files["user-locale-control.exe"] = user_locale_fixture()
    files["locale-compare-control.exe"] = locale_compare_fixture()
    files["system-directory-control.exe"] = system_directory_fixture()
    files["temp-file-control.exe"] = temp_fixture()
    files["registry-read-control.exe"] = registry_fixture()
    files["full-path-control.exe"] = full_path_fixture()
    files["module-snapshot-control.exe"] = snapshot_fixture()
    files["x87-integer-control.exe"] = integer_fixture()
    files["x87-arithmetic-control.exe"] = arithmetic_fixture()
    files["x87-stack-ops-control.exe"] = stack_ops_fixture()
    files["x87-log-control.exe"] = log_fixture()
    files["x87-round-control.exe"] = round_fixture()
    files["gdiplus-startup-control.exe"] = gdiplus_startup_fixture()
    files["gdiplus-drawing-control.exe"] = gdiplus_drawing_fixture()
    files["file-metadata-control.exe"] = file_metadata_fixture(len(files["Rift86-pages.pdf"]))
    files["calendar-control.exe"] = calendar_fixture()
    files["version-control.exe"] = version_fixture()
    files["gdi-pattern-control.exe"] = pattern_fixture()
    files["window-assets-control.exe"] = window_assets_fixture()
    files["scrollbar-control.exe"] = scrollbar_fixture()
    files["menu-control.exe"] = menu_fixture()
    files["gdiplus-path-control.exe"] = gdiplus_path_fixture()
    files["window-metrics-control.exe"] = window_metrics_fixture()
    files["toolbar-control.exe"] = toolbar_fixture()
    files["class-cursor-control.exe"] = class_cursor_fixture()
    files["bitops-control.exe"] = bitops_fixture()
    files["x87-sqrt-control.exe"] = sqrt_fixture()
    files["defer-control.exe"] = defer_fixture()
    files["edit-modify-control.exe"] = edit_modify_fixture()
    files["window-style-control.exe"] = window_style_fixture()
    files["post-message-control.exe"] = post_message_fixture()
    files["network-path-control.exe"] = network_path_fixture()
    files["window-timer-control.exe"] = timer_fixture()
    files["mapping-control.exe"] = mapping_fixture()
    files["mapped-dib-control.exe"] = dib_fixture()
    files["environment-lookup-control.exe"] = environment_lookup_fixture()
    for source, name in (("sumatra_test.cmd", "run-test.cmd"), ("sumatra_release.ps1", "get-guest.ps1")):
        files[name] = (TESTS / source).read_text(encoding="ascii").replace("\n", "\r\n").encode("ascii")
    files["SHA256.txt"] = "".join(
        f"{hashlib.sha256(data).hexdigest()}  {name}\r\n" for name, data in files.items()
    ).encode("ascii")
    if args.windows_dir:
        args.windows_dir.mkdir(parents=True, exist_ok=False)
        for name, data in files.items():
            (args.windows_dir / name).write_bytes(data)
        return
    archive_path = BUILD / "Rift86-SurfaceRT-SumatraPDF.zip"
    with ZipFile(archive_path, "w", ZIP_DEFLATED) as archive:
        for name, data in files.items():
            archive.writestr(name, data)
    print(archive_path)


if __name__ == "__main__":
    main()
