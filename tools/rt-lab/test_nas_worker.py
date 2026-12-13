import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import gateway
import nas_worker


class NasCredentialTest(unittest.TestCase):
    def test_requires_an_owner_only_credential_and_clears_cached_access_on_removal(self):
        with tempfile.TemporaryDirectory() as directory, patch.dict(os.environ, {}, clear=True):
            token_path = Path(directory) / "credential"
            with patch.object(nas_worker, "TOKEN_FILE", token_path):
                self.assertFalse(nas_worker.load_token())
                fixture = "sample_test_credential_123"
                token_path.write_text(fixture)
                token_path.chmod(0o644)
                with self.assertRaises(gateway.GatewayError):
                    nas_worker.load_token()
                token_path.chmod(0o600)
                self.assertTrue(nas_worker.load_token())
                self.assertEqual(os.environ["GH_TOKEN"], fixture)
                token_path.unlink()
                self.assertFalse(nas_worker.load_token())
                self.assertNotIn("GH_TOKEN", os.environ)

    def test_resolves_only_the_isolated_worker_identity(self):
        with tempfile.TemporaryDirectory() as directory:
            identity = Path(directory) / "gid"
            identity.write_text("65538\n")
            identity.chmod(0o644)
            with patch.object(nas_worker, "IDENTITY", identity), patch.object(nas_worker.os, "fstat") as info:
                info.return_value.st_mode = 0o100644
                info.return_value.st_uid = 0
                self.assertEqual(nas_worker.gateway_gid(), 65538)
                info.return_value.st_mode = 0o100664
                with self.assertRaises(gateway.GatewayError):
                    nas_worker.gateway_gid()

    def test_refuses_noninteractive_credential_entry(self):
        with patch.object(nas_worker.sys.stdin, "isatty", return_value=False):
            with self.assertRaises(gateway.GatewayError):
                nas_worker.configure_token()


if __name__ == "__main__":
    unittest.main()
