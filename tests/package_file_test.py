"""Bundle the ARM32 runner and the same i386 file guest used by the host tests."""
import hashlib
from pathlib import Path
import subprocess
import sys
from zipfile import ZipFile, ZIP_DEFLATED

from test_file_cli import PAYLOAD, file_fixture


def main():
    tests = Path(__file__).resolve().parent
    root = tests.parent
    build = root / "build"
    revision = subprocess.check_output(
        ["git", "describe", "--always", "--abbrev=40", "--dirty"], cwd=root, text=True
    ).strip()
    compiler = subprocess.check_output(sys.argv[1:] + ["--version"], text=True).splitlines()[0]
    files = {name: (build / name).read_bytes() for name in ("rift86-run.exe", "x86_emu.dll")}
    files["write-file.exe"] = bytes(file_fixture())
    files["expected.bin"] = PAYLOAD
    files["run-test.cmd"] = (tests / "device_file_test.cmd").read_text().replace("\n", "\r\n").encode("ascii")
    files["LICENSE"] = (root / "LICENSE").read_bytes()
    files["PROVENANCE.md"] = (root / "PROVENANCE.md").read_bytes()
    files["build-info.txt"] = f"Rift86 {revision}\r\nCompiler: {compiler}\r\nGuest: write-file.exe\r\n".encode()
    files["SHA256.txt"] = "".join(
        f"{hashlib.sha256(data).hexdigest()}  {name}\r\n" for name, data in files.items()
    ).encode("ascii")
    dest = build / "Rift86-SurfaceRT-file-test.zip"
    with ZipFile(dest, "w", ZIP_DEFLATED) as archive:
        for name, data in files.items():
            archive.writestr(name, data)
    print(dest)


if __name__ == "__main__":
    main()
