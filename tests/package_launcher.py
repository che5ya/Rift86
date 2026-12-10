"""Stage original launcher fixtures and package the .NET desktop launcher for Surface RT."""
import argparse
import hashlib
from pathlib import Path
import struct
from zipfile import ZIP_DEFLATED, ZipFile

from package_notepad2_test import assert_machine
from test_file_cli import call_import, file_fixture, push, va
from test_process_lookup_cli import DEST, SOURCE, call, image

ROOT = Path(__file__).resolve().parent.parent


def fixture_files():
    sample = file_fixture()
    rejected = bytearray(sample)
    rejected[0:2] = b"XX"
    output = b"Rift86 live output\r\n"
    code = call(0, 0xFFFFFFF5)  # GetStdHandle(STD_OUTPUT_HANDLE).
    code += push(0) + push(va(DEST)) + push(len(output)) + push(va(SOURCE)) + b"\x50" + call_import(1)
    code += call(2, 5000)
    live = image(["GetStdHandle", "WriteFile", "Sleep"], code, [(SOURCE, output)])
    return {"works 한글.exe": sample, "rejected.exe": rejected, "live.exe": live}


def fixtures(folder):
    target = folder / "launcher-fixtures"
    target.mkdir(parents=True, exist_ok=True)
    for name, data in fixture_files().items():
        (target / name).write_bytes(data)


def managed_flags(data):
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    opt_size = struct.unpack_from("<H", data, pe + 20)[0]
    sections = struct.unpack_from("<H", data, pe + 6)[0]
    optional = pe + 24
    cli_rva = struct.unpack_from("<I", data, optional + 96 + 14 * 8)[0]
    for index in range(sections):
        offset = optional + opt_size + index * 40
        _, address, raw_size, pointer = struct.unpack_from("<4I", data, offset + 8)
        if address <= cli_rva < address + raw_size:
            return struct.unpack_from("<I", data, pointer + cli_rva - address + 16)[0]
    raise ValueError("No CLR header found in the launcher")


def package(launcher, runtime, target, revision):
    check_executable = launcher.with_name("Rift86.Launcher.Tests.exe")
    files = {
        "Rift86.exe": launcher.read_bytes(),
        "Rift86.exe.config": (ROOT / "launcher/App.config").read_bytes(),
        "build-info.txt": (f"Rift86 {revision}\r\n").encode("ascii"),
        "LICENSE": (ROOT / "LICENSE").read_bytes(),
        "PROVENANCE.md": (ROOT / "PROVENANCE.md").read_bytes(),
        "Rift86.Launcher.Tests.exe": check_executable.read_bytes(),
        "Rift86.Launcher.Tests.exe.config": (ROOT / "launcher/App.config").read_bytes(),
        "run-test.cmd": (ROOT / "tests/launcher_rt_check.cmd").read_text(encoding="ascii")
        .replace("\n", "\r\n").encode("ascii"),
    }
    executable = files["Rift86.exe"]
    if managed_flags(executable) != 1 or b".NETFramework,Version=v4.8" not in executable:
        raise ValueError("Expected a .NET Framework 4.8 AnyCPU executable without Prefer32Bit")
    if managed_flags(files["Rift86.Launcher.Tests.exe"]) != 1:
        raise ValueError("Expected an AnyCPU launcher test executable")
    for name in ("rift86-run.exe", "x86_emu.dll"):
        data = (runtime / name).read_bytes()
        assert_machine(data, 0x1C4, name)
        files[name] = data
    files.update({f"launcher-fixtures/{name}": data for name, data in fixture_files().items()})
    files["SHA256SUMS.txt"] = "".join(
        f"{hashlib.sha256(data).hexdigest()}  {name}\r\n" for name, data in files.items()
    ).encode("utf-8")
    with ZipFile(target, "w", ZIP_DEFLATED) as output:
        for name, data in files.items():
            output.writestr(name, data)
    print(target)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--fixtures", type=Path)
    parser.add_argument("--launcher", type=Path, default=ROOT / "build/launcher/Rift86.exe")
    parser.add_argument("--runtime", type=Path, default=ROOT / "build")
    parser.add_argument("--output", type=Path)
    parser.add_argument("--revision")
    args = parser.parse_args()
    if args.fixtures:
        fixtures(args.fixtures)
    elif args.output and args.revision:
        package(args.launcher, args.runtime, args.output, args.revision)
    else:
        parser.error("Specify --fixtures or both --output and --revision")


if __name__ == "__main__":
    main()
