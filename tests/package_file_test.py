"""Build the Surface RT file test or its standalone Windows x86 reference."""
import hashlib
from pathlib import Path
import subprocess
import sys
from zipfile import ZipFile, ZIP_DEFLATED

from test_file_cli import PAYLOAD, call_import, file_fixture, file_program, push

# Recorded for the Surface RT run at d6399e0. Keep the comparison inputs identical.
RT_COMMIT = "d6399e0d42d8d0d7013eca9e3f387f5bf937aa63"
RT_GUEST_SHA256 = "772028ec3b2d0df061f0624e6ee6b41b8c666ce1f5c7e04ad2de48832c76746b"
RT_OUTPUT_SHA256 = "22c13b2bdb22ad71a89b9acc94f85d8ccf5fa3a230828abc51fdd0e807b5bd90"


def batch_file(path):
    return path.read_text(encoding="ascii").replace("\n", "\r\n").encode("ascii")


def windows_reference(tests, files):
    for name, digest in (("write-file.exe", RT_GUEST_SHA256), ("expected.bin", RT_OUTPUT_SHA256)):
        if hashlib.sha256(files[name]).hexdigest() != digest:
            raise ValueError(f"{name} differs from the Surface RT comparison input at {RT_COMMIT}")
    script = batch_file(tests / "windows_file_reference.cmd")
    files["run-reference.cmd"] = script.replace(b"@GUEST_SHA256@", RT_GUEST_SHA256.encode()).replace(
        b"@OUTPUT_SHA256@", RT_OUTPUT_SHA256.encode())
    files["build-info.txt"] = f"Windows x86 file reference for Rift86 {RT_COMMIT}\r\n".encode("ascii")
    return "Rift86-Windows-file-reference.zip"


def main():
    tests = Path(__file__).resolve().parent
    root = tests.parent
    build = root / "build"
    build.mkdir(exist_ok=True)
    files = {"write-file.exe": bytes(file_fixture()), "expected.bin": PAYLOAD,
             "LICENSE": (root / "LICENSE").read_bytes()}
    # Observe each return independently after the original guest creates its file.
    files["create-existing.exe"] = bytes(file_fixture(file_program(result="open")))
    files["write-existing.exe"] = bytes(file_fixture(file_program(result="write")))
    for name, handle in (("close-pseudo.exe", 0xffffffff), ("close-null.exe", 0)):
        files[name] = bytes(file_fixture(push(handle) + call_import(2) + b"\xc3"))
    if sys.argv[1:] == ["--windows-reference"]:
        filename = windows_reference(tests, files)
    else:
        revision = subprocess.check_output(
            ["git", "describe", "--always", "--abbrev=40", "--dirty"], cwd=root, text=True
        ).strip()
        compiler = subprocess.check_output(sys.argv[1:] + ["--version"], text=True).splitlines()[0]
        for name in ("rift86-run.exe", "x86_emu.dll"):
            files[name] = (build / name).read_bytes()
        files["run-test.cmd"] = batch_file(tests / "device_file_test.cmd")
        files["PROVENANCE.md"] = (root / "PROVENANCE.md").read_bytes()
        files["build-info.txt"] = f"Rift86 {revision}\r\nCompiler: {compiler}\r\nGuest: write-file.exe\r\n".encode()
        filename = "Rift86-SurfaceRT-file-test.zip"
    files["SHA256.txt"] = "".join(
        f"{hashlib.sha256(data).hexdigest()}  {name}\r\n" for name, data in files.items()
    ).encode("ascii")
    dest = build / filename
    with ZipFile(dest, "w", ZIP_DEFLATED) as archive:
        for name, data in files.items():
            archive.writestr(name, data)
    print(dest)


if __name__ == "__main__":
    main()
