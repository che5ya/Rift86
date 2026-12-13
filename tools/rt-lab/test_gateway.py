import io
import json
from pathlib import Path
import struct
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import cloud_relay
import gateway

BRANCH = "device-test/test"
REVISION = "a" * 40
JOB = "1234-1"
RUN = {
    "id": 1234, "run_attempt": 1, "head_branch": BRANCH, "head_sha": REVISION,
    "head_repository": {"full_name": gateway.REPO}, "event": "push",
    "status": "completed", "conclusion": "success",
    "path": f".github/workflows/{gateway.WORKFLOW}@refs/heads/{BRANCH}",
}


def pe(machine):
    data = bytearray(128)
    data[:2] = b"MZ"
    struct.pack_into("<I", data, 0x3C, 64)
    data[64:68] = b"PE\0\0"
    struct.pack_into("<H", data, 68, machine)
    struct.pack_into("<H", data, 88, 0x10B)
    return bytes(data)


def bundle(replace=None, extra=None):
    archive = io.BytesIO()
    with zipfile.ZipFile(archive, "w") as file:
        for name, machine in gateway.FILES.items():
            file.writestr(name, pe(machine if name != replace else 0x8664))
        if extra:
            file.writestr(extra, b"unapproved")
    return archive.getvalue()


class GatewayTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.lab = gateway.Gateway(Path(temporary.name) / "lab", BRANCH)
        self.lab.initialize()
        fixture = patch.object(gateway, "FIXTURE_SHA", gateway.sha256(pe(0x14C)))
        fixture.start()
        self.addCleanup(fixture.stop)
        self.archive = bundle()
        self.digest = gateway.sha256(self.archive)
        self.posts = []

    def api(self, path, *, fields=(), destination=None):
        if fields:
            self.posts.append((path, dict(fields)))
            return {"id": 1}
        if path.endswith("/zip"):
            destination.write(self.archive)
            return None
        if "/artifacts?" in path:
            return {"artifacts": [{
                "id": 66, "name": f"rift86-rt-{JOB}", "expired": False,
                "digest": f"sha256:{self.digest}", "size_in_bytes": len(self.archive),
            }]}
        return RUN

    def stage(self):
        with patch.object(gateway, "gh_api", side_effect=self.api):
            return self.lab.stage("1234")

    def approve(self):
        return self.lab.approve(JOB, REVISION, self.digest)

    def put_result(self, **changes):
        result = {
            "schema": 1, "job": JOB, "test": "return42", "revision": REVISION,
            "artifact_sha256": self.digest, "status": "passed", "architecture": "ARM",
            "windows_version": "6.3", "windows_build": "9600", "powershell": "4.0",
            "device": "Surface RT", "finished_utc": "2026-12-13T00:00:00Z",
            "stdout": "42\r\n", "stderr": "", "exit_code": 0,
            "language_mode": "ConstrainedLanguage", "detail": "Printed 42",
        }
        result.update(changes)
        (self.lab.results / f"{JOB}.json").write_text(json.dumps(result))
        return result

    def test_external_smb_paths_keep_private_data_in_the_gateway_root(self):
        base = self.lab.root.parent
        paths = [base / name for name in ("Rift86Queue", "Rift86Results", "Rift86Reports")]
        self.lab = gateway.Gateway(base / "private", BRANCH,
                                   queue=paths[0], results=paths[1], reports=paths[2])
        self.lab.initialize()
        self.stage()
        self.approve()
        self.put_result()
        self.lab.collect(JOB)
        self.assertTrue((paths[0] / JOB / "job.json").is_file())
        self.assertTrue((paths[2] / "latest-device.json").is_file())
        self.assertTrue((base / "private" / "collected" / f"{JOB}.json").is_file())
        with self.assertRaisesRegex(gateway.GatewayError, "must be separate"):
            gateway.Gateway(base / "private", BRANCH, queue=paths[0], results=paths[0] / "results")

    def test_staging_matching_approval_and_collection(self):
        staged = self.stage()
        self.assertEqual(staged["revision"], REVISION)
        self.assertFalse((self.lab.queue / JOB).exists())
        with self.assertRaisesRegex(gateway.GatewayError, "Approval must match"):
            self.lab.approve(JOB, REVISION, "b" * 64)
        self.assertEqual(self.approve(), self.approve())
        expected = self.put_result()
        self.assertEqual(self.lab.collect(JOB), expected)
        self.assertFalse(self.posts)
        with patch.object(gateway, "gh_api", side_effect=self.api):
            self.assertEqual(self.lab.collect(JOB, True), expected)
            self.assertEqual(self.lab.collect(JOB, True), expected)
        self.assertEqual(len(self.posts), 1)
        self.assertEqual(self.posts[0][0], f"repos/{gateway.REPO}/statuses/{REVISION}")
        self.assertEqual(self.posts[0][1]["state"], "success")
        self.assertEqual(json.loads((self.lab.reports / "latest-device.json").read_text()), expected)

    def test_run_requires_branch_repository_workflow_success_and_supported_triggers(self):
        for mismatch in ({"head_repository": {"full_name": "other/Rift86"}},
                         {"head_branch": "main"}, {"conclusion": "failure"},
                         {"event": "pull_request"}, {"path": ".github/workflows/other.yml"}):
            with self.subTest(mismatch=mismatch), self.assertRaises(gateway.GatewayError):
                self.lab.verify_run({**RUN, **mismatch})

    def test_rejects_mismatched_artifact_digest_wrong_machine_and_extra_members(self):
        original = self.archive
        self.archive += b"tampered"
        with self.assertRaisesRegex(gateway.GatewayError, "digest or byte count"):
            self.stage()
        for self.archive in (bundle(replace="x86_emu.dll"), bundle(extra="../file.ps1")):
            self.digest = gateway.sha256(self.archive)
            with self.assertRaises(gateway.GatewayError):
                self.stage()
        self.archive = original
        self.assertEqual(list(self.lab.staged.iterdir()), [])
        self.assertEqual(list(self.lab.queue.iterdir()), [])

    def test_tampered_staged_files_and_forged_or_symlinked_results_are_rejected(self):
        self.stage()
        binary = self.lab.staged / JOB / "rift86-run.exe"
        binary.write_bytes(b"tampered")
        with self.assertRaisesRegex(gateway.GatewayError, "changed"):
            self.approve()
        self.assertEqual(list(self.lab.queue.iterdir()), [])
        binary.write_bytes(pe(0x1C4))
        self.approve()
        for mismatch in ({"status": "passed", "exit_code": 1}, {"stdout": "43"},
                         {"revision": "b" * 40}, {"architecture": "AMD64"}):
            self.put_result(**mismatch)
            with self.assertRaises(gateway.GatewayError):
                self.lab.collect(JOB)
        result = self.lab.results / f"{JOB}.json"
        result.unlink()
        result.symlink_to(binary)
        with self.assertRaises(OSError):
            self.lab.collect(JOB)
        self.assertEqual(list(self.lab.collected.iterdir()), [])


class CloudRelayTest(unittest.TestCase):
    def test_filters_fields_from_official_cli_list(self):
        sample = {"tasks": [{"id": "task_1", "status": "completed", "title": "private"}]}
        with patch.object(cloud_relay, "codex", return_value=(json.dumps(sample), "")) as command:
            report = cloud_relay.export_list("test-env", None)
        command.assert_called_once_with("cloud", "list", "--env", "test-env", "--limit", "10", "--json")
        self.assertEqual(report["tasks"], [{"id": "task_1", "status": "completed"}])

    def test_requires_chatgpt_authentication(self):
        with patch.object(cloud_relay, "codex", return_value=("Logged in using an API key", "")):
            with self.assertRaises(gateway.GatewayError):
                cloud_relay.require_chatgpt_login()


if __name__ == "__main__":
    unittest.main()
