"""Build the three-application Surface RT trial around a tested launcher ZIP."""
import argparse
import io
import json
from pathlib import Path
import re
import tarfile
from zipfile import ZIP_DEFLATED, ZipFile

from package_launcher import managed_flags
from package_notepad2_test import FIRST, SAVED, assert_machine, sha, verify
from package_sevenzip_test import verified_bytes
from package_sumatra_test import sample_pdf, viewer_settings
from test_sevenzip_workflow import INPUTS

TESTS = Path(__file__).resolve().parent
ROOT = TESTS.parent
PDF_ARGUMENTS = '-appdata settings -lang en -page 1 -view "single page" -zoom 100 "Rift86-pages.pdf"'


def lines(text, encoding="utf-8"):
    return text.replace("\r\n", "\n").replace("\n", "\r\n").encode(encoding)


def base_files(path):
    with ZipFile(path) as base:
        manifest = dict(reversed(row.split("  ", 1)) for row in base.read("SHA256SUMS.txt").decode().splitlines())
        names = ("Rift86.exe", "Rift86.exe.config", "rift86-run.exe", "x86_emu.dll", "build-info.txt")
        files = {name: verify(base.read(name), manifest[name], name) for name in names}
    executable = files["Rift86.exe"]
    if managed_flags(executable) != 1 or b".NETFramework,Version=v4.8" not in executable:
        raise ValueError("Expected a .NET Framework 4.8 AnyCPU launcher")
    for name in ("rift86-run.exe", "x86_emu.dll"):
        assert_machine(files[name], 0x1C4, name)
    return files


def app7zip(directory, source_path):
    pins = json.loads((TESTS / "sevenzip_release.json").read_text(encoding="utf-8"))
    guest = verified_bytes(directory / "7za.exe", pins["guest_sha256"])
    assert_machine(guest, 0x14C, "7za.exe")
    source = verified_bytes(source_path, pins["source_sha256"])
    notice = verified_bytes(directory / "License.txt", pins["license_sha256"])
    with tarfile.open(fileobj=io.BytesIO(source), mode="r:xz") as archive:
        with archive.extractfile("DOC/copying.txt") as copying:
            lgpl = copying.read()
    return {
        "7zip/7za.exe": guest,
        "7zip/License.txt": notice,
        "7zip/COPYING.txt": lgpl,
        "7zip/" + pins["source_url"].rsplit("/", 1)[1]: source,
        "7zip/UPSTREAM.txt": lines(f"7-Zip {pins['version']} by Igor Pavlov\n"
                                    f"Original binary distribution: {pins['archive_url']}\n"
                                    f"Corresponding source included: {pins['source_url']}\n"),
        **{f"7zip/{name}": data for name, data in INPUTS.items()},
    }


def app_notepad2(guest_path):
    pins = json.loads((TESTS / "notepad2_release.json").read_text(encoding="utf-8"))
    guest = verified_bytes(guest_path, pins["guest_sha256"])
    assert_machine(guest, 0x14C, "Notepad2.exe")
    return {
        "Notepad2/Notepad2.exe": guest,
        "Notepad2/License.txt": verified_bytes(TESTS / "licenses/Notepad2-4.2.25-License.txt",
                                               pins["notepad2_license_sha256"]),
        "Notepad2/Scintilla-License.txt": verified_bytes(TESTS / "licenses/Scintilla-2.24-License.txt",
                                                         pins["scintilla_license_sha256"]),
        "Notepad2/UPSTREAM.txt": lines(f"Notepad2 {pins['version']} by Florian Balmer\n"
                                       f"Unmodified redistributed executable: {pins['guest_url']}\n"
                                       f"Upstream source: {pins['source_url']}\n"),
        "Notepad2/sample.txt": FIRST,
    }


def trial_files():
    scripts = {
        "start-usability-test.cmd": "launcher_usability_start.cmd",
        "collect-results.cmd": "launcher_usability_collect.cmd",
        "collect-existing-diagnostics.cmd": "launcher_usability_diagnostics.cmd",
        "launcher_usability_history.ps1": "launcher_usability_history.ps1",
        "launcher_usability_report.ps1": "launcher_usability_report.ps1",
        "sumatra_release.ps1": "sumatra_release.ps1",
    }
    files = {name: lines((TESTS / source).read_text(encoding="ascii"), "ascii") for name, source in scripts.items()}
    files.update({
        "SumatraPDF/Rift86-pages.pdf": sample_pdf(),
        "SumatraPDF/settings/SumatraPDF-settings.txt": viewer_settings(desktop=True),
        "SumatraPDF-arguments.txt": PDF_ARGUMENTS.encode("ascii"),
        "usability-inputs.json": lines(json.dumps({
            "archiveText": {"path": "7zip/extracted/한글.txt", "sha256": sha(INPUTS["한글.txt"])},
            "archiveNested": {"path": "7zip/extracted/nested/payload.bin", "sha256": sha(INPUTS["nested/payload.bin"])},
            "editorSaved": sha(SAVED),
            "editorSavedAscii": sha("첫 줄\r\nRift86 saved\r\n".encode("utf-8-sig")),
        }, indent=2) + "\n", "ascii"),
        "READ-ME.ko.txt": lines((TESTS / "launcher_usability.ko.txt").read_text(encoding="utf-8"), "utf-8-sig"),
        "READ-ME.en.txt": lines((TESTS / "launcher_usability.en.txt").read_text(encoding="utf-8")),
        "LICENSE": (ROOT / "LICENSE").read_bytes(),
        "PROVENANCE.md": (ROOT / "PROVENANCE.md").read_bytes(),
    })
    return files


def package(args):
    if not re.fullmatch(r"[0-9a-f]{40}", args.launcher_revision):
        raise ValueError("Supply the full commit of the tested launcher")
    files = base_files(args.launcher_zip)
    info = files["build-info.txt"].decode("ascii").rstrip()
    files["build-info.txt"] = lines(info + f"\nLauncher {args.launcher_revision}\n"
                                    "Manual trial: 7-Zip 25.01, Notepad2 4.2.25, SumatraPDF 3.1.2\n")
    files.update(app7zip(args.sevenzip_dir, args.sevenzip_source))
    files.update(app_notepad2(args.notepad2_exe))
    files.update(trial_files())
    if args.notepad2_driver:
        driver = args.notepad2_driver.read_bytes()
        assert_machine(driver, 0x1C4, "notepad2-driver.exe")
        files["notepad2-driver.exe"] = driver
        files["check-notepad2.cmd"] = lines((TESTS / "launcher_usability_notepad2.cmd").read_text(encoding="ascii"), "ascii")
    if args.sumatra_driver:
        driver = args.sumatra_driver.read_bytes()
        assert_machine(driver, 0x1C4, "sumatra-driver.exe")
        files["sumatra-driver.exe"] = driver
        files["SumatraPDF/Rift86-opened.pdf"] = sample_pdf(("0 0 1",))
        files["SumatraPDF-settings.txt"] = viewer_settings()
        files["SumatraPDF-desktop-settings.txt"] = viewer_settings(desktop=True)
        files["check-sumatra-ui.cmd"] = lines((TESTS / "launcher_usability_sumatra.cmd").read_text(encoding="ascii"), "ascii")
    files["SHA256SUMS.txt"] = lines("".join(f"{sha(data)}  {name}\n" for name, data in files.items()))
    with ZipFile(args.output, "w", ZIP_DEFLATED) as archive:
        for name, data in files.items():
            archive.writestr(name, data)
    print(args.output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--launcher-zip", type=Path, required=True)
    parser.add_argument("--launcher-revision", required=True)
    parser.add_argument("--sevenzip-dir", type=Path, required=True)
    parser.add_argument("--sevenzip-source", type=Path, required=True)
    parser.add_argument("--notepad2-exe", type=Path, required=True)
    parser.add_argument("--notepad2-driver", type=Path, help="include the ARM32 visual editing check")
    parser.add_argument("--sumatra-driver", type=Path, help="include the ARM32 PDF window and input check")
    parser.add_argument("--output", type=Path, required=True)
    package(parser.parse_args())


if __name__ == "__main__":
    main()
