"""Package the same i386 window procedure test for Surface RT and Windows."""
import argparse
import hashlib
from pathlib import Path
import subprocess
from zipfile import ZipFile, ZIP_DEFLATED

from test_window_cli import SUCCESS, window_fixture


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--device", nargs="+", metavar="ARM_CC")
    mode.add_argument("--windows-reference", action="store_true")
    args = parser.parse_args()

    tests = Path(__file__).resolve().parent
    root = tests.parent
    build = root / "build"
    build.mkdir(exist_ok=True)
    revision = subprocess.check_output(
        ["git", "describe", "--always", "--abbrev=40", "--dirty"], cwd=root, text=True
    ).strip()
    guest = bytes(window_fixture())
    guest_sha = hashlib.sha256(guest).hexdigest()
    info = [f"Rift86 {revision}", "Guest: window-callback.exe (i386)",
            f"Guest SHA-256: {guest_sha}"]
    files = {"window-callback.exe": guest, "LICENSE": (root / "LICENSE").read_bytes()}
    if args.device:
        compiler = subprocess.check_output([*args.device, "--version"], text=True).splitlines()[0]
        info.append(f"ARM32 compiler: {compiler}")
        for name in ("rift86-run.exe", "x86_emu.dll"):
            files[name] = (build / name).read_bytes()
        files["PROVENANCE.md"] = (root / "PROVENANCE.md").read_bytes()
        archive_name = "Rift86-SurfaceRT-window-test.zip"
        command = "run-test.cmd"
        route = "runner"
    else:
        archive_name = "Rift86-Windows-window-reference.zip"
        command = "run-reference.cmd"
        route = "native"

    script = (tests / "window_test.cmd").read_text(encoding="ascii")
    script = script.replace("@ROUTE@", route).replace("@SUCCESS@", str(SUCCESS))
    files[command] = script.replace("\n", "\r\n").encode("ascii")
    files["build-info.txt"] = ("\r\n".join(info) + "\r\n").encode()
    files["SHA256.txt"] = "".join(
        f"{hashlib.sha256(data).hexdigest()}  {name}\r\n" for name, data in files.items()
    ).encode("ascii")

    dest = build / archive_name
    with ZipFile(dest, "w", ZIP_DEFLATED) as archive:
        for name, data in files.items():
            archive.writestr(name, data)
    print(dest)


if __name__ == "__main__":
    main()
