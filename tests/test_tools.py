"""Offline regression tests for the portable updater and MCP bridge."""
import contextlib
import functools
import hashlib
import io
import json
import os
from pathlib import Path
import re
import stat
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch
import urllib.parse
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import kbe_mcp as mcp
import kbe_update as update
import make_manifest as manifest_tool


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


class RangeHandler(SimpleHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        relative = urllib.parse.unquote(self.path.split("?", 1)[0]).lstrip("/")
        path = Path(self.directory) / relative
        if not path.is_file():
            self.send_error(404)
            return
        data = path.read_bytes()
        range_header = self.headers.get("Range")
        self.server.requests.append((relative, range_header))
        if range_header:
            match = re.match(r"bytes=(\d+)-(\d+)$", range_header)
            if not match:
                self.send_error(416)
                return
            start = int(match.group(1))
            end = min(int(match.group(2)), len(data) - 1)
            if start > end:
                self.send_error(416)
                return
            body = data[start:end + 1]
            self.send_response(206)
            self.send_header("Content-Range", "bytes %d-%d/%d" %
                             (start, end, len(data)))
        else:
            body = data
            self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Content-Type", "application/octet-stream")
        self.end_headers()
        self.wfile.write(body)


def write_zip(path, root, files, symlinks=None):
    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as archive:
        for relative, data in sorted(files.items()):
            info = zipfile.ZipInfo(root + "/" + relative)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (stat.S_IFREG | (0o755 if relative.endswith(".sh") or relative.endswith("kbe") or relative.endswith("kbe.exe") else 0o644)) << 16
            archive.writestr(info, data)
        for relative, target in sorted((symlinks or {}).items()):
            info = zipfile.ZipInfo(root + "/" + relative)
            info.compress_type = zipfile.ZIP_STORED
            info.external_attr = (stat.S_IFLNK | 0o777) << 16
            archive.writestr(info, target.encode("utf-8"))


class ManifestAndDeltaTests(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        self.root = Path(work.name)
        self.server = ThreadingHTTPServer(
            ("127.0.0.1", 0),
            functools.partial(RangeHandler, directory=str(self.root)))
        self.server.requests = []
        thread = threading.Thread(target=self.server.serve_forever, daemon=True)
        thread.start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        self.addCleanup(lambda: setattr(update, "PROGRESS_FILE", None))

    def url(self, name):
        return "http://127.0.0.1:%d/%s" % (
            self.server.server_port, urllib.parse.quote(name))

    def test_manifest_records_files_modes_and_symlinks(self):
        zip_path = self.root / "KBE-Studio-0.7.5-linux-x86_64.zip"
        write_zip(
            zip_path,
            "KBE-Studio-0.7.5-linux-x86_64",
            {"kbe": b"exe", "run.sh": b"#!/bin/sh\n"},
            {} if sys.platform.startswith("win") else {"link": "kbe"})
        manifest = manifest_tool.build_manifest(zip_path)
        self.assertEqual(manifest["format"], "kbe-install-manifest")
        self.assertEqual(manifest["version"], "0.7.5")
        self.assertEqual(manifest["platform"], "linux-x86_64")
        self.assertEqual(manifest["asset"], zip_path.name)
        self.assertEqual(manifest["root"], "KBE-Studio-0.7.5-linux-x86_64")
        executable = manifest["files"]["kbe"]
        self.assertEqual(executable["type"], "file")
        self.assertEqual(executable["size"], 3)
        self.assertEqual(executable["sha256"],
                         hashlib.sha256(b"exe").hexdigest())
        self.assertTrue(executable["mode"] & 0o100)
        self.assertTrue(manifest["files"]["run.sh"]["mode"] & 0o100)
        if not sys.platform.startswith("win"):
            self.assertEqual(manifest["files"]["link"],
                             {"type": "symlink", "target": "kbe"})

    def test_incremental_remote_update_uses_ranges(self):
        target = update.platform_key()
        old_version = "0.7.4"
        new_version = "0.7.5"
        if target.startswith("windows-"):
            executable = "kbe.exe"
        elif target.startswith("macos-"):
            executable = "KBE Studio.app/Contents/MacOS/kbe"
        else:
            executable = "kbe"

        install = self.root / "install"
        install.mkdir()
        (install / executable).parent.mkdir(parents=True, exist_ok=True)
        (install / executable).write_bytes(b"old-binary")
        (install / "unchanged.bin").write_bytes(b"unchanged" * 20)
        (install / "old-only.txt").write_bytes(b"removed")
        (install / "notes.txt").write_bytes(b"user document")
        (install / "build-info.json").write_text(json.dumps({
            "version": old_version, "platform": target, "commit": "old",
        }), encoding="utf-8")
        (install / update.MANIFEST_FILENAME).write_text(json.dumps({
            "format": update.MANIFEST_FORMAT,
            "files": {"old-only.txt": {"type": "file"}},
        }), encoding="utf-8")

        base = "KBE-Studio-%s-%s" % (new_version, target)
        zip_path = self.root / (base + ".zip")
        write_zip(zip_path, base, {
            executable: b"new-binary",
            "build-info.json": json.dumps({
                "version": new_version, "platform": target, "commit": "new",
            }).encode(),
            "unchanged.bin": b"unchanged" * 20,
            "docs/new.txt": b"new document",
        })
        manifest_path, manifest_sha = manifest_tool.write_manifest(zip_path)
        zip_sha = Path(str(zip_path) + ".sha256")
        zip_sha.write_text(
            hashlib.sha256(zip_path.read_bytes()).hexdigest() + "  " + zip_path.name + "\n",
            encoding="utf-8")

        assets = [
            {"name": zip_path.name, "size": zip_path.stat().st_size,
             "browser_download_url": self.url(zip_path.name)},
            {"name": zip_sha.name, "size": zip_sha.stat().st_size,
             "browser_download_url": self.url(zip_sha.name)},
            {"name": manifest_path.name, "size": manifest_path.stat().st_size,
             "browser_download_url": self.url(manifest_path.name)},
            {"name": manifest_sha.name, "size": manifest_sha.stat().st_size,
             "browser_download_url": self.url(manifest_sha.name)},
        ]
        release = {"tag_name": "latest", "assets": assets, "body": ""}

        argv = ["kbe_update.py", "--install-dir", str(install),
                "--yes", "--no-restart"]
        with patch.object(update, "fetch_release", return_value=release), \
                patch.object(update, "app_is_running", return_value=False), \
                patch.object(update, "relaunch"), \
                patch.object(sys, "argv", argv), \
                contextlib.redirect_stdout(io.StringIO()), \
                contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(update.main(), 0)

        self.assertEqual((install / executable).read_bytes(), b"new-binary")
        self.assertFalse((install / "old-only.txt").exists())
        self.assertEqual((install / "unchanged.bin").read_bytes(),
                         b"unchanged" * 20)
        self.assertEqual((install / "docs/new.txt").read_bytes(),
                         b"new document")
        self.assertTrue((install / "notes.txt").is_file())
        installed_manifest = json.loads(
            (install / update.MANIFEST_FILENAME).read_text(encoding="utf-8"))
        self.assertEqual(installed_manifest["version"], new_version)
        zip_requests = [header for name, header in self.server.requests
                        if name.endswith(".zip")]
        self.assertTrue(zip_requests)
        self.assertTrue(all(header and header.startswith("bytes=")
                            for header in zip_requests),
                        "incremental update must use Range requests only")
        self.assertFalse(any(name.endswith(".zip") and header is None
                             for name, header in self.server.requests))


if __name__ == "__main__":
    unittest.main()
