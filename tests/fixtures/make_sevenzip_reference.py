"""Rebuild sevenzip-2501-reference.7z on Linux with 7za from official 25.01 sources."""
import argparse
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from test_sevenzip_workflow import INPUTS


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sevenza", type=Path, help="native Linux 7za executable")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    tool = args.sevenza.resolve()
    version = subprocess.check_output([str(tool), "i"], encoding="utf-8")
    if "25.01" not in version.splitlines()[1]:
        parser.error("expected 7-Zip 25.01")
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / "nested").mkdir()
        for name, data in INPUTS.items():
            (root / name).write_bytes(data)
        for path in root.rglob("*"):
            path.chmod(0o755 if path.is_dir() else 0o644)
            os.utime(path, (946684800, 946684800))  # 2000-01-01 UTC
        archive = root / "reference.7z"
        subprocess.run([tool, "a", "-t7z", "-y", "-bd", "-mmt=1", "-mx=1", archive.name,
                        "한글.txt", "nested"], cwd=root, check=True,
                       env={**os.environ, "LC_ALL": "C.UTF-8", "TZ": "UTC"})
        data = archive.read_bytes()
    args.output.write_bytes(data)
    print(hashlib.sha256(data).hexdigest(), args.output)


if __name__ == "__main__":
    main()
