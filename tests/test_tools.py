"""Offline regression tests for the portable updater and MCP bridge."""
import contextlib
import hashlib
import io
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import kbe_mcp as mcp
import kbe_update as update


class LocalUpdateTests(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        root = Path(work.name)
        self.install = root / "install"
        self.install.mkdir()
        self.exe = "kbe.exe" if sys.platform.startswith("win") else "kbe"
        if sys.platform == "darwin":
            self.exe = "KBE Studio.app/Contents/MacOS/kbe"
        (self.install / self.exe).parent.mkdir(parents=True, exist_ok=True)
        (self.install / self.exe).write_bytes(b"old")
        (self.install / "build-info.json").write_text(json.dumps({
            "version": "0.7.4", "platform": update.platform_key()
        }))
        self.archive = root / "update.zip"
        self.package()

    def package(self, version="0.7.5", platform=None, binary=None):
        with zipfile.ZipFile(self.archive, "w") as archive:
            archive.writestr("new/" + (binary or self.exe), b"new")
            archive.writestr("new/build-info.json", json.dumps({
                "version": version, "platform": platform or update.platform_key()
            }))

    def invoke(self, *args):
        argv = ["kbe_update.py", "--install-dir", str(self.install),
                "--from-zip", str(self.archive), "--no-restart", *args]
        with patch.object(sys, "argv", argv), patch.object(update, "app_is_running", return_value=False), \
                contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            try:
                return update.main()
            except SystemExit as exc:
                return exc.code

    def unchanged(self):
        self.assertEqual((self.install / self.exe).read_bytes(), b"old")

    def test_check_newer(self):
        result = self.invoke("--check", "--yes")
        self.unchanged()
        self.assertEqual(result, update.UPDATE_AVAILABLE)

    def test_check_current(self):
        self.package(version="0.7.4")
        result = self.invoke("--check")
        self.unchanged()
        self.assertEqual(result, 0)

    def test_no_implicit_install(self):
        with patch.object(sys, "stdin", io.StringIO()):
            result = self.invoke()
        self.unchanged()
        self.assertEqual(result, 1)

    def test_reject_other_platform(self):
        self.package(platform="other-arch")
        self.assertEqual(self.invoke("--yes"), 1)
        self.unchanged()

    def test_reject_other_binary(self):
        self.package(binary="kbe" if self.exe == "kbe.exe" else "kbe.exe")
        self.assertEqual(self.invoke("--yes"), 1)
        self.unchanged()

    def test_missing_checksum(self):
        self.assertEqual(self.invoke("--yes", "--require-checksum"), 1)
        self.unchanged()

    def test_bad_checksum(self):
        Path(str(self.archive) + ".sha256").write_text("0" * 64)
        self.assertEqual(self.invoke("--yes"), 1)
        self.unchanged()

    def test_verified_install_and_backup(self):
        digest = hashlib.sha256(self.archive.read_bytes()).hexdigest()
        Path(str(self.archive) + ".sha256").write_text(digest + "  update.zip\n")
        self.assertEqual(self.invoke("--yes", "--require-checksum", "--keep-backup"), 0)
        self.assertEqual((self.install / self.exe).read_bytes(), b"new")
        backup, = self.install.parent.glob("install.backup-*")
        self.assertEqual((backup / self.exe).read_bytes(), b"old")

    def test_dry_run(self):
        self.assertEqual(self.invoke("--dry-run"), 0)
        self.unchanged()

    def test_explicit_offline_rollback(self):
        self.package(version="0.5.99")
        self.assertEqual(self.invoke("--yes"), 0)
        self.assertEqual((self.install / self.exe).read_bytes(), b"new")


class GraphTests(unittest.TestCase):
    def setUp(self):
        with patch.dict(os.environ, {"KBE_URL": "", "KBE_READ_ONLY": ""}):
            self.client = mcp.KbeClient()
        self.state = {"objects": [
            {"uid": "a", "kind": "node"},
            {"uid": "b", "kind": "node", "parent": "c"},
            {"uid": "c", "kind": "contour"},
            {"uid": "p3", "kind": "pair", "begin": "p2", "end": "b"},
            {"uid": "p2", "kind": "pair", "begin": "b", "end": "p1"},
            {"uid": "p1", "kind": "pair", "begin": "bus", "end": "b"},
            {"uid": "bus", "kind": "bus", "owner": "a"}
        ]}
        self.client._request = self.request

    def request(self, path, body=None):
        self.assertEqual(path, "/state")
        if body:
            self.state = json.loads(body)
        return {"revision": 1, "state": json.dumps(self.state)}

    def test_transitive_delete(self):
        result = self.client.delete_object("a")
        self.assertEqual(set(result["removed"]), {"a", "bus", "p1", "p2", "p3"})
        self.assertEqual(set(self.client.by_uid(self.state)), {"b", "c"})

    def test_contour_delete(self):
        self.client.delete_object("c")
        self.assertNotIn("parent", self.client.by_uid(self.state)["b"])

    def test_patch_new_uid_twice(self):
        self.client.apply_patch([{"uid": "d", "kind": "node"}, {"uid": "d", "x": 1}])
        nodes = [obj for obj in self.state["objects"] if obj["uid"] == "d"]
        self.assertEqual(nodes, [{"uid": "d", "kind": "node", "x": 1}])

    def test_read_only(self):
        self.client.read_only = True
        with self.assertRaises(mcp.KbeError):
            self.client.delete_object("a")


if __name__ == "__main__":
    unittest.main()
