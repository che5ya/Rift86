"""Stage the pinned Notepad2 GUI trial for Windows CI or a Surface RT device."""
import argparse
import hashlib
import io
import json
from pathlib import Path, PurePosixPath
import re
import struct
import subprocess
from zipfile import ZIP_DEFLATED, ZipFile

from test_process_lookup_cli import cpp_string_fixture, qsort_fixture
from test_window_cli import window_fixture

TESTS = Path(__file__).resolve().parent
ROOT = TESTS.parent
FIRST = "첫 줄\r\n둘째 줄\r\n".encode("utf-8-sig")
SAVED = "첫 줄\r\n수정한 줄\r\n".encode("utf-8-sig")


def sha(data):
    return hashlib.sha256(data).hexdigest()


def verify(data, digest, name):
    actual = sha(data)
    if actual != digest:
        raise ValueError(f"{name} SHA-256 {actual} differs from {digest}")
    return data


def assert_machine(data, machine, name):
    if len(data) < 64 or data[:2] != b"MZ":
        raise ValueError(f"{name} has no DOS header")
    offset, = struct.unpack_from("<I", data, 60)
    if (offset + 6 > len(data) or data[offset:offset + 4] != b"PE\0\0" or
            struct.unpack_from("<H", data, offset + 4)[0] != machine):
        raise ValueError(f"{name} does not have the expected PE machine 0x{machine:04x}")


def assert_rt_imports(runner, compiler):
    # Windows RT 8.1 can expose the COMCTL32 subclass helpers by ordinal only.
    readobj = subprocess.check_output([*compiler, "-print-prog-name=llvm-readobj"],
                                      text=True).strip()
    report = subprocess.check_output([readobj, "--coff-imports", str(runner)], text=True)
    imports = set(re.findall(r"^\s*Symbol: (\w+)", report, re.MULTILINE))
    subclass = {"SetWindowSubclass", "GetWindowSubclass", "RemoveWindowSubclass", "DefSubclassProc"}
    if fixed := sorted(imports & subclass):
        raise ValueError(f"{runner.name} requires named COMCTL32 subclass imports: {', '.join(fixed)}")


def upstream_files(archive, pins):
    raw = verify(archive.read_bytes(), pins["archive_sha256"], archive.name)
    files = {}
    with ZipFile(io.BytesIO(raw)) as source:
        def unique_member(basename):
            matches = [entry.filename for entry in source.infolist() if not entry.is_dir() and
                       PurePosixPath(entry.filename).name.casefold() == basename.casefold()]
            if len(matches) != 1:
                raise ValueError(f"Expected exactly one {basename} inside the pinned archive, found {matches}")
            return matches[0]

        guest_name = unique_member(pins["guest_member"])
        license_name = unique_member(pins["license_member"])
        guest = source.read(guest_name)
        assert_machine(guest, 0x14c, "Notepad2.exe")
        # The pinned archive authenticates all members of the original release.
        for member, key in ((guest_name, "guest_sha256"), (license_name, "license_sha256")):
            if key in pins:
                verify(source.read(member), pins[key], member)
        for entry in source.infolist():
            if entry.is_dir():
                continue
            member = PurePosixPath(entry.filename)
            if member.is_absolute() or ".." in member.parts or "\\" in entry.filename or ":" in entry.filename:
                raise ValueError(f"Unexpected upstream ZIP member {entry.filename!r}")
            # Ship the complete original distribution, including its notices.
            target = "Notepad2.exe" if entry.filename == guest_name else member.as_posix()
            files["notepad2/" + target] = source.read(entry)
    return files, license_name


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    app = parser.add_mutually_exclusive_group(required=True)
    app.add_argument("--upstream", type=Path, help="original pinned i386 Notepad2 archive")
    app.add_argument("--upstream-exe", type=Path, help="pinned Notepad2 4.2.25 i386 executable from its redistributor")
    route = parser.add_mutually_exclusive_group(required=True)
    route.add_argument("--device", nargs="+", metavar="ARM_CC", help="build a portable Surface RT ZIP")
    route.add_argument("--windows-dir", type=Path, help="stage the Windows x64 CI trial in a new directory")
    args = parser.parse_args()
    pins = json.loads((TESTS / "notepad2_release.json").read_text(encoding="utf-8"))
    if args.upstream:
        files, license_name = upstream_files(args.upstream, pins)
        guest_origin = "Publisher ZIP: " + pins["archive_url"]
    else:
        guest = verify(args.upstream_exe.read_bytes(), pins["guest_sha256"], args.upstream_exe.name)
        assert_machine(guest, 0x14c, args.upstream_exe.name)
        license_name = "License.txt"
        author_notice = TESTS / "licenses" / "Notepad2-4.2.25-License.txt"
        files = {"notepad2/Notepad2.exe": guest,
                 "notepad2/" + license_name: verify(author_notice.read_bytes(), pins["notepad2_license_sha256"],
                                                     author_notice.name)}
        guest_origin = "Redistributed executable: " + pins["guest_url"]
    scintilla = TESTS / "licenses" / "Scintilla-2.24-License.txt"
    files["notepad2/Scintilla-License.txt"] = verify(scintilla.read_bytes(),
                                                    pins["scintilla_license_sha256"], scintilla.name)
    build = ROOT / "build"
    machine = 0x1c4 if args.device else 0x8664
    for name in ("rift86-run.exe", "x86_emu.dll", "notepad2-driver.exe"):
        data = (build / name).read_bytes()
        assert_machine(data, machine, name)
        files[name] = data
    comp = (subprocess.check_output([*args.device, "--version"], text=True).splitlines()[0]
            if args.device else "Windows x64 CI")
    if args.device:
        assert_rt_imports(build / "rift86-run.exe", args.device)
    rev = subprocess.check_output(["git", "describe", "--always", "--abbrev=40", "--dirty"], cwd=ROOT,
                                  text=True).strip()
    files["fixtures/window-control.exe"] = window_fixture()
    files["fixtures/crt-sort.exe"] = qsort_fixture()
    files["fixtures/cpp-string.exe"] = cpp_string_fixture()
    files["fixtures/original.txt"] = FIRST
    files["fixtures/expected.txt"] = SAVED
    files["LICENSE"] = (ROOT / "LICENSE").read_bytes()
    files["PROVENANCE.md"] = (ROOT / "PROVENANCE.md").read_bytes()
    raw_cmd = (TESTS / "notepad2_test.cmd").read_text(encoding="ascii")
    files["run-test.cmd"] = raw_cmd.replace("\n", "\r\n").encode("ascii")
    lines = [f"Rift86 {rev}", f"Host build: {comp}", f"Guest: Notepad2 {pins['version']} i386",
             f"Guest SHA-256: {sha(files['notepad2/Notepad2.exe'])}", f"Upstream archive: {pins['archive_url']}",
             f"Archive SHA-256: {pins['archive_sha256']}", guest_origin, f"Upstream source: {pins['source_url']}",
             f"Upstream notice: notepad2/{license_name}",
             f"Original document SHA-256: {sha(FIRST)}", f"Expected saved document SHA-256: {sha(SAVED)}"]
    files["build-info.txt"] = ("\r\n".join(lines) + "\r\n").encode("utf-8")
    files["SHA256.txt"] = "".join(f"{sha(data)}  {path}\r\n" for path, data in files.items()).encode("utf-8")

    if args.windows_dir:
        args.windows_dir.mkdir(parents=True, exist_ok=False)
        for name, data in files.items():
            target = args.windows_dir / name
            target.parent.mkdir(parents=True, exist_ok=True)
            target.write_bytes(data)
        print(args.windows_dir)
    else:
        target = build / "Rift86-SurfaceRT-Notepad2.zip"
        with ZipFile(target, "w", compression=ZIP_DEFLATED) as archive:
            for name, data in files.items():
                archive.writestr(name, data)
        print(target)


if __name__ == "__main__":
    main()
