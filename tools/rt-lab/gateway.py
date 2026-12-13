"""Stage reviewed Rift86 Actions artifacts for one Surface RT over an SMB share."""

import argparse
from contextlib import contextmanager
from datetime import datetime, timedelta, timezone
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import stat
import struct
import subprocess
import sys
import tempfile
import zipfile

REPO = "che5ya/Rift86"
WORKFLOW = "surface-rt-device.yml"
TEST = "return42"
CONTEXT = "Surface RT / return42"
FILES = {"rift86-run.exe": 0x1C4, "x86_emu.dll": 0x1C4, "return42.exe": 0x14C}
FIXTURE_SHA = "ccb68799e279a5eff7ea39204c0d48914b23a477a0aa83ed63589191920cd083"
MAX_ARTIFACT = 8 * 1024 * 1024
MAX_RESULT = 16 * 1024
JOB_ID = re.compile(r"[1-9][0-9]{0,18}-[1-9][0-9]{0,5}")
SHA = re.compile(r"[0-9a-f]{40}")
DIGEST = re.compile(r"[0-9a-f]{64}")
OUTCOMES = {"passed", "failed", "timeout", "blocked"}
REPORT_TEXT = ("stdout", "stderr", "device", "powershell", "language_mode", "detail", "finished_utc")
UTC_STAMP = re.compile(r"[0-9]{4}-[0-9]{2}-[0-9]{2}T[0-9]{2}:[0-9]{2}:[0-9]{2}Z")


class GatewayError(Exception):
    pass


def checked(pattern, value, label):
    if not isinstance(value, str) or not pattern.fullmatch(value):
        raise GatewayError(f"Invalid {label}.")
    return value


def stamp(moment):
    return moment.strftime("%Y-%m-%dT%H:%M:%SZ")


def gh_api(endpoint, *, fields=(), destination=None):
    command = ["gh", "api", "--hostname", "github.com", "--method", "POST" if fields else "GET", endpoint]
    for name, value in fields:
        command.extend(["-f", f"{name}={value}"])
    try:
        result = subprocess.run(command, stdout=destination or subprocess.PIPE,
                                stderr=subprocess.DEVNULL, check=True, timeout=90)
        if destination is None:
            return json.loads(result.stdout)
    except (OSError, subprocess.SubprocessError, ValueError) as error:
        raise GatewayError(f"GitHub request failed for {endpoint}.") from error
    return None


def write_json(path, value):
    with tempfile.NamedTemporaryFile("w", encoding="utf-8", dir=path.parent,
                                     prefix=".partial-", delete=False) as output:
        temp = Path(output.name)
        try:
            json.dump(value, output, ensure_ascii=True, indent=2)
            output.write("\n")
            output.flush()
            os.fchmod(output.fileno(), 0o640)
            os.fsync(output.fileno())
            temp.replace(path)
        finally:
            temp.unlink(missing_ok=True)


def read_result(path):
    # The SMB writer is independent of the gateway. Reject special files and bound reads.
    fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    with os.fdopen(fd, "rb") as stream:
        metadata = os.fstat(stream.fileno())
        if not stat.S_ISREG(metadata.st_mode) or metadata.st_size > MAX_RESULT:
            raise GatewayError("Invalid result file.")
        raw = stream.read(MAX_RESULT + 1)
    if len(raw) > MAX_RESULT:
        raise GatewayError("Result exceeds the size limit.")
    return json.loads(raw.decode("utf-8-sig"))


def job_order(record):
    return tuple(map(int, record["job"].split("-")))


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def pe_machine(data):
    if len(data) >= 64 and data[:2] == b"MZ":
        offset, = struct.unpack_from("<I", data, 0x3C)
        if offset + 26 <= len(data) and data[offset:offset + 4] == b"PE\0\0":
            if data[offset + 24:offset + 26] == b"\x0b\x01":
                return struct.unpack_from("<H", data, offset + 4)[0]
    raise GatewayError("Expected a PE32 file.")


def unpack(archive, destination):
    hashes = {}
    with zipfile.ZipFile(archive) as bundle:
        entries = bundle.infolist()
        if len(entries) != len(FILES) or set(bundle.namelist()) != FILES.keys():
            raise GatewayError("Unexpected artifact members.")
        for item in entries:
            if item.file_size <= 0 or item.file_size > MAX_ARTIFACT:
                raise GatewayError("Invalid artifact member size.")
            with bundle.open(item) as source:
                data = source.read(MAX_ARTIFACT + 1)
            if len(data) != item.file_size or pe_machine(data) != FILES[item.filename]:
                raise GatewayError(f"Invalid PE32 machine or length for {item.filename}.")
            hashes[item.filename] = sha256(data)
            (destination / item.filename).write_bytes(data)
    if hashes["return42.exe"] != FIXTURE_SHA:
        raise GatewayError("The return42 fixture differs from the reviewed original.")
    return hashes


class Gateway:
    def __init__(self, root, branch, *, queue=None, results=None, reports=None):
        self.root = root
        self.branch = branch
        self.staged = root / "staged"
        self.queue = queue or root / "queue"
        self.results = results or root / "results"
        self.collected = root / "collected"
        self.reports = reports or root / "reports"
        locations = [path.resolve() for path in (
            self.staged, self.collected, self.queue, self.results, self.reports,
        )]
        for index, folder in enumerate(locations):
            for other in locations[index + 1:]:
                if folder == other or folder in other.parents or other in folder.parents:
                    raise GatewayError("The staging, collection and SMB directories must be separate.")
        if any(folder == root.resolve() or folder in root.resolve().parents for folder in locations):
            raise GatewayError("The gateway root must sit outside each shared directory.")

    def initialize(self):
        self.root.mkdir(mode=0o750, parents=True, exist_ok=True)
        for path in (self.staged, self.collected):
            path.mkdir(mode=0o700, exist_ok=True)
        for path in (self.queue, self.results, self.reports):
            path.mkdir(mode=0o750, exist_ok=True)

    @contextmanager
    def lock(self):
        with (self.root / ".gateway.lock").open("ab") as lock:
            fcntl.flock(lock.fileno(), fcntl.LOCK_EX)
            yield

    def verify_run(self, run):
        if (
            run.get("head_branch") != self.branch
            or (run.get("head_repository") or {}).get("full_name") != REPO
            or run.get("event") not in {"push", "workflow_dispatch"}
            or str(run.get("path", "")).split("@", 1)[0] != f".github/workflows/{WORKFLOW}"
            or run.get("status") != "completed"
            or run.get("conclusion") != "success"
        ):
            raise GatewayError("Run must be successful, from the configured branch and device workflow.")
        checked(SHA, run.get("head_sha"), "commit SHA")
        return checked(JOB_ID, f"{run.get('id')}-{run.get('run_attempt')}", "run and attempt")

    def stage(self, run_id):
        run_id = checked(re.compile(r"[1-9][0-9]{0,18}"), run_id, "run ID")
        endpoint = f"repos/{REPO}/actions/runs/{run_id}"
        run = gh_api(endpoint)
        if str(run.get("id")) != run_id:
            raise GatewayError("GitHub returned a different run ID.")
        job_id = self.verify_run(run)
        target = self.staged / job_id
        if target.is_dir():
            return json.loads((target / "job.json").read_text())
        artifacts = gh_api(f"{endpoint}/artifacts?per_page=100")["artifacts"]
        matches = [item for item in artifacts if item.get("name") == f"rift86-rt-{job_id}"]
        if len(matches) != 1 or matches[0].get("expired") is not False:
            raise GatewayError("One live artifact for this run attempt is required.")
        artifact = matches[0]
        expected = checked(re.compile(r"sha256:[0-9a-f]{64}"), artifact.get("digest"),
                           "GitHub artifact digest")[7:]
        if not 0 < artifact["size_in_bytes"] <= MAX_ARTIFACT:
            raise GatewayError("Invalid artifact size.")
        artifact_id = checked(re.compile(r"[1-9][0-9]{0,18}"), str(artifact["id"]), "artifact ID")
        with tempfile.TemporaryDirectory(dir=self.staged) as scratch:
            folder = Path(scratch)
            archive = folder / "download.zip"
            with archive.open("wb") as output:
                gh_api(f"repos/{REPO}/actions/artifacts/{artifact_id}/zip", destination=output)
            with archive.open("rb") as stream:
                data = stream.read(MAX_ARTIFACT + 1)
            if len(data) != artifact["size_in_bytes"] or sha256(data) != expected:
                raise GatewayError("GitHub artifact digest or byte count did not match the download.")
            payload = folder / "payload"
            payload.mkdir()
            job = {
                "schema": 1, "job": job_id, "test": TEST, "repo": REPO, "branch": self.branch,
                "revision": run["head_sha"], "artifact_sha256": expected, "files": unpack(archive, payload),
            }
            write_json(payload / "job.json", job)
            payload.rename(target)
        return job

    def approve(self, job_id, revision, digest):
        source = self.staged / checked(JOB_ID, job_id, "job ID")
        target = self.queue / job_id
        job = json.loads((source / "job.json").read_text())
        if (job["revision"], job["artifact_sha256"], job["branch"]) != (revision, digest, self.branch):
            raise GatewayError("Approval must match the staged commit, digest and configured branch.")
        if target.exists():
            return json.loads((target / "job.json").read_text())
        job["expires_epoch"] = int((datetime.now(timezone.utc) + timedelta(hours=48)).timestamp())
        with tempfile.TemporaryDirectory(prefix=".pending-", dir=self.queue) as scratch:
            bundle = Path(scratch) / "bundle"
            bundle.mkdir(mode=0o750)
            for name, expected in job["files"].items():
                data = (source / name).read_bytes()
                if sha256(data) != expected:
                    raise GatewayError(f"Staged file changed after verification: {name}.")
                (bundle / name).write_bytes(data)
                (bundle / name).chmod(0o640)
            write_json(bundle / "job.json", job)
            bundle.rename(target)
        return job

    def collect(self, job_id, publish=False):
        checked(JOB_ID, job_id, "job ID")
        job = json.loads((self.queue / job_id / "job.json").read_text())
        record_path = self.collected / f"{job_id}.json"
        cached = record_path.exists()
        report = json.loads(record_path.read_text()) if cached else read_result(self.results / f"{job_id}.json")
        for field in ("schema", "job", "test", "revision", "artifact_sha256"):
            if report.get(field) != job[field]:
                raise GatewayError(f"Result does not match approval field {field}.")
        checked(UTC_STAMP, report.get("finished_utc"), "completion time")
        outcome = report.get("status")
        if (
            not isinstance(outcome, str) or outcome not in OUTCOMES or report.get("architecture") != "ARM"
            or report.get("windows_version") != "6.3" or report.get("windows_build") != "9600"
            or any(not isinstance(report.get(key), str) or len(report[key]) > 1000
                   for key in REPORT_TEXT)
            or (outcome == "passed" and (report.get("exit_code"), report["stdout"].strip(), report["stderr"])
                != (0, "42", ""))
        ):
            raise GatewayError("Invalid Surface RT result.")
        report_fields = (*REPORT_TEXT, "schema", "job", "test", "revision", "artifact_sha256",
                         "status", "architecture", "windows_version", "windows_build", "exit_code")
        report = {key: report[key] for key in report_fields}
        if not cached:
            write_json(record_path, report)
        latest = self.reports / "latest-device.json"
        previous = json.loads(latest.read_text()) if latest.exists() else None
        if previous is None or (report["finished_utc"], job_order(report)) >= (
            previous["finished_utc"], job_order(previous)
        ):
            write_json(latest, report)
        published = self.collected / f"{job_id}.published"
        if publish and not published.exists():
            # Avoid overwriting a newer attempt for the same commit with an older result.
            for path in self.collected.glob("*.published"):
                other = json.loads(path.read_text())
                if other["revision"] == job["revision"] and job_order(other) > job_order(report):
                    return report
            gh_api(f"repos/{REPO}/statuses/{job['revision']}", fields=(
                ("state", {"passed": "success", "failed": "failure",
                           "timeout": "failure", "blocked": "error"}[outcome]),
                ("context", CONTEXT),
                ("description", f"{outcome} on Windows RT 8.1 ARM32 (run {job_id})"),
                ("target_url", f"https://github.com/{REPO}/actions/runs/{job_id.split('-')[0]}"),
            ))
            write_json(published, report)
        return report

    def sync(self, publish):
        response = gh_api(f"repos/{REPO}/actions/workflows/{WORKFLOW}/runs?status=success&per_page=50")
        pending, results, errors = [], [], []
        # A result still needs to be collected if its Actions artifact has expired.
        for path in sorted(self.results.glob("*.json")):
            if JOB_ID.fullmatch(path.stem) and (self.queue / path.stem).is_dir():
                try:
                    results.append(self.collect(path.stem, publish))
                except (OSError, ValueError, KeyError, TypeError, AttributeError, GatewayError) as error:
                    errors.append(f"{path.stem}: {error}")
        for run in response["workflow_runs"]:
            if run.get("head_branch") != self.branch:
                continue
            try:
                job_id = self.verify_run(run)
                if (self.queue / job_id).exists():
                    continue
                pending.append(self.stage(str(run["id"])))
            except (OSError, ValueError, GatewayError, zipfile.BadZipFile) as error:
                errors.append(f"{run['id']}: {error}")
            if len(pending) >= 5:
                break
        return {"pending_approval": pending, "results": results, "errors": errors}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, required=True)
    parser.add_argument("--branch", required=True, help="exact Git branch trusted for staging")
    parser.add_argument("--queue-dir", type=Path, help="existing DSM approved bundles share")
    parser.add_argument("--results-dir", type=Path, help="existing DSM device results share")
    parser.add_argument("--reports-dir", type=Path, help="existing DSM read-only viewer share")
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("init")
    commands.add_parser("stage").add_argument("run_id")
    approve = commands.add_parser("approve")
    approve.add_argument("job_id")
    approve.add_argument("--revision", required=True)
    approve.add_argument("--sha256", required=True)
    collect = commands.add_parser("collect")
    collect.add_argument("job_id")
    for command in (collect, commands.add_parser("sync")):
        command.add_argument("--publish", action="store_true", help="post a GitHub commit status")
    args = parser.parse_args()
    os.umask(0o027)
    try:
        gateway = Gateway(args.root, args.branch, queue=args.queue_dir, results=args.results_dir,
                          reports=args.reports_dir)
        if args.command == "init":
            gateway.initialize()
            return 0
        with gateway.lock():
            if args.command == "stage":
                result = gateway.stage(args.run_id)
            elif args.command == "approve":
                result = gateway.approve(args.job_id, args.revision, args.sha256)
            elif args.command == "collect":
                result = gateway.collect(args.job_id, args.publish)
            else:
                result = gateway.sync(args.publish)
        print(json.dumps(result, ensure_ascii=True, indent=2))
        return 1 if result.get("errors") else 0
    except (OSError, ValueError, KeyError, TypeError, GatewayError, zipfile.BadZipFile) as error:
        print(f"Rift86 gateway: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
