"""Bundle the ARM32 runner, x86 control programs and the pinned 7-Zip guest."""
import argparse
import hashlib
import io
import json
from pathlib import Path
import subprocess
import tarfile
from zipfile import ZIP_DEFLATED, ZipFile

from test_automation_cli import automation_fixture
from test_bstr_cli import bstr_fixture, sysalloc_fixture
from test_pe_cli import relocation_fixture, resource_fixture
from test_sevenzip_workflow import INPUTS
from test_sysfree_cli import sysfree_fixture
from test_variant_cli import variant_fixture


# The same fixture generators feed the native Windows reference and the RT package.
CONTROLS = (
    ("resource", resource_fixture, 42, "RT_RCDATA"),
    ("relocation", relocation_fixture, 43, "HIGHLOW"),
    ("variant", variant_fixture, 44, "VariantCopy"),
    ("bstr", bstr_fixture, 45, "SysAllocStringLen"),
    ("sysalloc", sysalloc_fixture, 46, "SysAllocString"),
    ("sysfree", sysfree_fixture, 47, "SysFreeString"),
    ("automation", automation_fixture, 48, "SysStringLen, VariantCopy and VariantClear"),
)


def verified_bytes(path, expected):
    data = path.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    if digest != expected:
        raise ValueError(f"{path}: expected SHA-256 {expected}, got {digest}")
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--extra-dir", type=Path, required=True,
                        help="directory containing the original Extra archive's root 7za.exe and License.txt")
    parser.add_argument("--source", type=Path, required=True, help="official matching source tar.xz")
    parser.add_argument("--device", nargs="+", metavar="ARM_CC", required=True)
    args = parser.parse_args()

    tests = Path(__file__).resolve().parent
    root = tests.parent
    build = root / "build"
    pins = json.loads((tests / "sevenzip_release.json").read_text(encoding="utf-8"))
    guest = verified_bytes(args.extra_dir / "7za.exe", pins["guest_sha256"])
    notice = verified_bytes(args.extra_dir / "License.txt", pins["license_sha256"])
    source = verified_bytes(args.source, pins["source_sha256"])
    with tarfile.open(fileobj=io.BytesIO(source), mode="r:xz") as upstream:
        with upstream.extractfile("DOC/copying.txt") as copying:
            lgpl = copying.read()
    source_name = pins["source_url"].rsplit("/", 1)[1]
    upstream_info = [
        f"7-Zip Extra {pins['version']} by Igor Pavlov",
        "The original root 7za.exe is the 32-bit Windows test application.",
        f"Binary distribution: {pins['archive_url']}",
        f"Binary distribution SHA-256: {pins['archive_sha256']}",
        f"Corresponding source: {pins['source_url']}",
        f"Source included here: {source_name}",
        "License.txt contains the upstream copyright and license notices for 7za.exe.",
        "COPYING.txt contains the GNU LGPL v2.1 from DOC/copying.txt in the source archive.",
    ]
    revision = subprocess.check_output(
        ["git", "describe", "--always", "--abbrev=40", "--dirty"], cwd=root, text=True
    ).strip()
    compiler = subprocess.check_output([*args.device, "--version"], text=True).splitlines()[0]
    files = {name: (build / name).read_bytes() for name in ("rift86-run.exe", "x86_emu.dll")}
    info = [
        f"Rift86 {revision}",
        f"ARM32 compiler: {compiler}",
        f"Guest: 7-Zip Extra {pins['version']} 7za.exe (i386)",
        f"Guest SHA-256: {pins['guest_sha256']}",
    ]
    files["reference.7z"] = verified_bytes(tests / "fixtures" / "sevenzip-2501-reference.7z",
                                           pins["reference_archive_sha256"])
    info.append(f"Reference SHA-256: {pins['reference_archive_sha256']}")
    for name, data in files.items():
        info.append(f"{name} SHA-256: {hashlib.sha256(data).hexdigest()}")
    for name, generator, expected, description in CONTROLS:
        filename = f"{name}-control.exe"
        data = bytes(generator())
        files[filename] = data
        info.append(f"Control: {filename} (i386, {description}, marker {expected})")
        info.append(f"{filename} SHA-256: {hashlib.sha256(data).hexdigest()}")
    for name, data in INPUTS.items():
        files[f"corpus/{name}"] = data
    files.update({
        "7zip/7za.exe": guest,
        "7zip/License.txt": notice,
        "7zip/COPYING.txt": lgpl,
        "7zip/" + source_name: source,
        "7zip/UPSTREAM.txt": ("\r\n".join(upstream_info) + "\r\n").encode(),
        "LICENSE": (root / "LICENSE").read_bytes(),
        "PROVENANCE.md": (root / "PROVENANCE.md").read_bytes(),
        "build-info.txt": ("\r\n".join(info) + "\r\n").encode(),
        "run-test.cmd": (tests / "sevenzip_test.cmd").read_text(encoding="ascii").replace("\n", "\r\n").encode("ascii"),
    })
    files["SHA256.txt"] = "".join(
        f"{hashlib.sha256(data).hexdigest()}  {name}\r\n" for name, data in files.items()
    ).encode("utf-8")
    dest = build / "Rift86-SurfaceRT-7zip-workflow.zip"
    with ZipFile(dest, "w", ZIP_DEFLATED) as archive:
        for name, data in files.items():
            archive.writestr(name, data)
    print(dest)


if __name__ == "__main__":
    main()
