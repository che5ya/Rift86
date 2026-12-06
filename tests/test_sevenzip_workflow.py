"""Run the pinned i386 7-Zip archive workflow through Rift86 from a fresh directory."""
import argparse
import hashlib
import json
import os
import platform
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile


TESTS = Path(__file__).resolve().parent
# Match the independent native Windows test in sevenzip_reference.ps1.
INPUTS = {"한글.txt": b"Rift86 archive reference\r\n", "nested/payload.bin": bytes(range(256))}
PATHS = {"nested", *INPUTS}
MAGIC = b"7z\xbc\xaf\x27\x1c"


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def check_listing(output):
    # -slt prints the archive's header first and its members below the separator.
    lines = output.splitlines()
    if "----------" not in lines:
        return "missing member listing"
    members = [line[7:].replace("\\", "/") for line in lines[lines.index("----------") + 1:]
               if line.startswith("Path = ")]
    if sorted(members) != sorted(PATHS):
        return f"unexpected member paths {members!r}"
    return None


def check_archive(path):
    if not path.is_file() or path.is_symlink():
        return "archive file missing"
    with path.open("rb") as stream:
        if stream.read(len(MAGIC)) != MAGIC:
            return "missing 7z signature"
    return None


def check_tree(root, log):
    entries = {path.relative_to(root).as_posix(): path for path in root.rglob("*")}
    if set(entries) != PATHS:
        return f"unexpected extracted paths {sorted(entries)!r}"
    if any(path.is_symlink() for path in entries.values()) or not entries["nested"].is_dir():
        return "unexpected extracted file type"
    for name, expected in INPUTS.items():
        path = entries[name]
        if not path.is_file() or path.stat().st_size != len(expected):
            return f"wrong file type or size for {name}"
        digest = sha256(path.read_bytes())
        log(f"  {name} SHA-256={digest}")
        if digest != sha256(expected):
            return f"content mismatch for {name}"
    return None


def command(prefix, args, stage, work, log_dir, log, traced, timeout, validate=None):
    cmd = [*prefix, *args]
    out = log_dir / f"{stage}-stdout.txt"
    err = log_dir / f"{stage}-stderr.txt"
    log(f"[{stage}] cwd={work} command={shlex.join(cmd)}")
    reason = None
    rc = None
    with out.open("wb") as stdout, err.open("wb") as stderr:
        try:
            rc = subprocess.run(cmd, cwd=work, stdin=subprocess.DEVNULL, stdout=stdout,
                                stderr=stderr, timeout=timeout, check=False).returncode
        except subprocess.TimeoutExpired:
            reason = f"timeout after {timeout} seconds"
        except OSError as exc:
            reason = str(exc)
    with err.open(encoding="utf-8", errors="replace") as stream:
        trace = set()
        for line in stream:
            line = line.rstrip("\r\n")
            log(f"  stderr: {line}")
            trace.add(tuple(line.split()[:2]))
    if traced and ("stage=load", "status=fail") in trace:
        log("  entry NOT RUN (load failed)")
        reason = "PE load failed"
    elif traced and ("stage=entry", "status=fail") in trace:
        reason = "guest execution failed"
    if not reason and rc != 0:
        reason = "command failed"
    if not reason and traced:
        for milestone in ("load", "entry"):
            if (f"stage={milestone}", "status=pass") not in trace:
                reason = f"missing successful {milestone} trace"
                break
    if not reason and validate:
        reason = validate(out.read_text(encoding="utf-8", errors="replace"))
    log(f"[{stage}] {'FAIL' if reason else 'PASS'} exit={rc} stdout={out.name} stderr={err.name}"
        + (f" ({reason})" if reason else ""))
    return reason is None


def workflow(prefix, directory, log, traced, timeout):
    directory.mkdir()
    work = directory / "work"
    restored = work / "restored"
    (work / "nested").mkdir(parents=True)
    restored.mkdir()
    for name, content in INPUTS.items():
        (work / name).write_bytes(content)
    for name in PATHS:
        os.utime(work / name, (946684800, 946684800))  # 2000-01-01 UTC.

    def run(stage, args, validate=None):
        return command(prefix, args, stage, work, directory, log, traced, timeout, validate)

    archive = work / "corpus.7z"
    passed = [run("i", ["i"], lambda out: None if all(
        field in out for field in ("7-Zip", "25.01", "Formats:", "Codecs:"))
        else "missing 7-Zip 25.01 format information")]
    created = run("a", ["a", "-t7z", "-y", "-bd", "-mmt=1", "-mx=1", "corpus.7z", "한글.txt", "nested"],
                  lambda _: check_archive(archive))
    if not created:
        for stage in ("l", "t", "x", "compare"):
            log(f"[{stage}] NOT RUN (archive creation failed)")
        return False

    return readback("corpus.7z", restored, run, log) and all(passed)


def readback(archive_name, restored, run, log):
    listed = run("l", ["l", "-slt", "-sccUTF-8", archive_name], check_listing)
    tested = run("t", ["t", "-bd", archive_name],
                 lambda out: None if "Everything is Ok" in out else "missing integrity result")
    if not run("x", ["x", "-y", "-bd", "-orestored", archive_name]):
        log("[compare] NOT RUN (extraction failed)")
        return False
    problem = check_tree(restored, log)
    log(f"[compare] FAIL ({problem})" if problem else "[compare] PASS (paths and SHA-256 match)")
    return listed and tested and problem is None


def reference_readback(prefix, fixture, trial, log, traced, timeout):
    directory = trial / "reference-readback"
    work = directory / "work"
    work.mkdir(parents=True)
    shutil.copyfile(fixture, work / "reference.7z")

    def run(stage, args, validate=None):
        return command(prefix, args, stage, work, directory, log, traced, timeout, validate)

    return readback("reference.7z", work / "restored", run, log)


def cross_check(reference, archive, trial, log, timeout):
    directory = trial / "cross-check"
    directory.mkdir()
    restored = directory / "restored"
    restored.mkdir()
    if not command([str(reference)], ["x", "-y", "-bd", "-orestored", str(archive)],
                   "x", directory, directory, log, False, timeout):
        return False
    problem = check_tree(restored, log)
    log(f"[compare] FAIL ({problem})" if problem else "[compare] PASS (guest archive, native extraction)")
    return problem is None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--guest", required=True, type=Path, help="official 7-Zip Extra 25.01 root 7za.exe")
    parser.add_argument("--runner", type=Path, default=TESTS.parent / "build/rift86-run")
    parser.add_argument("--output", type=Path, default=TESTS.parent / "build/sevenzip-workflow",
                        help="parent directory for a new trial containing result.txt and raw streams")
    parser.add_argument("--reference", type=Path, help="optional native Linux 7-Zip 25.01 executable")
    parser.add_argument("--timeout", type=int, default=60, help="seconds per command")
    args = parser.parse_args()
    if args.timeout <= 0:
        parser.error("--timeout must be positive")
    guest = args.guest.resolve()
    runner = args.runner.resolve()
    if not runner.is_file():
        parser.error(f"Rift86 runner not found: {runner}")
    pins = json.loads((TESTS / "sevenzip_release.json").read_text(encoding="utf-8"))
    fixture = TESTS / "fixtures/sevenzip-2501-reference.7z"
    if sha256(fixture.read_bytes()) != pins["reference_archive_sha256"]:
        parser.error("reference archive SHA-256 mismatch")
    if not guest.is_file():
        parser.error(f"guest executable not found: {guest}")
    if args.reference and not args.reference.is_file():
        parser.error(f"reference executable not found: {args.reference}")
    digest = sha256(guest.read_bytes())
    if digest != pins["guest_sha256"]:
        parser.error(f"7za.exe SHA-256 mismatch: {digest}")
    args.output.mkdir(parents=True, exist_ok=True)
    trial = Path(tempfile.mkdtemp(prefix="trial-", dir=args.output.resolve()))
    result = trial / "result.txt"
    with result.open("w", encoding="utf-8") as stream:
        def log(line):
            print(line, flush=True)
            print(line, file=stream, flush=True)

        log(f"Result: {result}")
        log(f"Host: {platform.system()} {platform.release()} {platform.machine()}")
        if shutil.which("git"):
            revision = subprocess.run(["git", "describe", "--always", "--dirty"], cwd=TESTS.parent,
                                      capture_output=True, text=True, check=False)
            if revision.returncode == 0:
                log(f"Rift86 source revision: {revision.stdout.strip()}")
        log(f"Runner: {runner} SHA-256={sha256(runner.read_bytes())}")
        for name, data in INPUTS.items():
            log(f"Input: {name} SHA-256={sha256(data)}")
        log(f"7-Zip {pins['version']} i386 {guest} SHA-256={digest}")
        prefix = [str(runner), "--trace", "--process", str(guest)]
        log("Rift86 guest workflow")
        ok = workflow(prefix, trial / "rift86", log, True, args.timeout)
        log(f"Rift86 archive workflow: {'PASS' if ok else 'FAIL'}")
        log(f"Independent reference archive readback: {fixture.name} SHA-256={pins['reference_archive_sha256']}")
        read_ok = reference_readback(prefix, fixture, trial, log, True, args.timeout)
        log(f"Rift86 reference archive readback: {'PASS' if read_ok else 'FAIL'}")
        ok = ok and read_ok
        if args.reference:
            reference = args.reference.resolve()
            log(f"Independent native Linux reference: {reference} SHA-256={sha256(reference.read_bytes())}")
            ref_ok = workflow([str(reference)], trial / "reference", log, False, args.timeout)
            log(f"Native reference workflow: {'PASS' if ref_ok else 'FAIL'}")
            archive = trial / "rift86/work/corpus.7z"
            if check_archive(archive) is None:
                log("Independent extraction of the Rift86-created archive")
                ref_ok = cross_check(reference, archive, trial, log, args.timeout) and ref_ok
            else:
                log("[cross-check] NOT RUN (no guest archive)")
            ok = ok and ref_ok
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
