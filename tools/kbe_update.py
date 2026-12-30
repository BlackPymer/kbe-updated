#!/usr/bin/env python3
"""KBE Studio auto-updater.

The portable Linux/Windows archives ship this script next to the application.
It checks the rolling GitHub release, compares the build version, downloads
the matching portable ZIP (with its SHA256 checksum when published) and swaps
the installation directory.  When the release publishes a per-file manifest,
only changed files are fetched from the ZIP with HTTP Range requests; otherwise
(or on any Range/manifest problem) it transparently falls back to the full ZIP.

No third-party Python packages are required.  Python 3.8+ is enough.

Typical usage (from the unpacked KBE Studio folder):

    ./update.sh --check          # only report whether a newer build exists
    ./update.sh                  # ask, download and install the latest build
    update.cmd --yes             # Windows: install without a prompt
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import platform
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
import zipfile
import zlib
from pathlib import Path

REPOSITORY = "BlackPymer/kbe-updated"
USER_AGENT = "KBE-Studio-Updater/1.0"
UPDATE_AVAILABLE = 10
PRODUCT_PREFIX = "KBE-Studio-"
PROGRESS_FILE = None


def eprint(*args: object) -> None:
    print(*args, file=sys.stderr)


def report_progress(state: str, detail: str = "") -> None:
    if PROGRESS_FILE is None:
        return
    try:
        text = state + ((" " + detail) if detail else "")
        Path(PROGRESS_FILE).write_text(text + "\n", encoding="utf-8")
    except OSError:
        pass


def die(message: str, code: int = 1) -> "None":
    report_progress("error", message)
    eprint("error: " + message)
    raise SystemExit(code)


def platform_key() -> str:
    machine = platform.machine().lower()
    if machine in ("amd64", "x86_64", "x64"):
        arch = "x86_64"
    elif machine in ("arm64", "aarch64"):
        arch = "arm64"
    else:
        arch = re.sub(r"[^a-z0-9]+", "-", machine) or "unknown"

    if sys.platform.startswith("win"):
        return "windows-" + arch
    if sys.platform == "darwin":
        return "macos-" + arch
    return "linux-" + arch


def version_tuple(value: str) -> tuple:
    parts = [int(part) for part in re.findall(r"\d+", value or "")[:3]]
    while len(parts) < 3:
        parts.append(0)
    return tuple(parts)


def revision_number(value: str) -> int:
    match = re.search(r"r(\d+)", value or "", re.IGNORECASE)
    return int(match.group(1)) if match else -1


def parse_asset_name(name: str) -> tuple:
    """Return (version, revision, platform) from a release asset name.

    Current releases use ``KBE-Studio-0.7.0-linux-x86_64.zip``.  The older
    ``KBE-Studio-0.5.0-r15-...`` form is still accepted so that installations
    built before the switch can update themselves.
    """
    match = re.match(
        r"^KBE-Studio-(\d+\.\d+\.\d+)(?:-(r\d+))?-(.+)\.zip$", name or "")
    if not match:
        return ("0.0.0", "", "")
    return (match.group(1), match.group(2) or "", match.group(3))


def read_build_info(install_dir: Path, *, package: bool = False) -> dict:
    info = {}
    info_path = install_dir / "build-info.json"
    if info_path.is_file():
        try:
            info = json.loads(info_path.read_text(encoding="utf-8-sig"))
            if not isinstance(info, dict):
                raise ValueError("expected a JSON object")
        except (OSError, ValueError) as exc:
            if package:
                die("invalid package build-info.json: " + str(exc))
            eprint("warning: cannot read build-info.json: " + str(exc))
            info = {}

    version = str(info.get("version") or "")
    revision = str(info.get("revision") or "")
    if not version:
        parsed_version, parsed_revision, _ = parse_asset_name(
            install_dir.name + ".zip")
        version = parsed_version
        revision = revision or parsed_revision

    return {
        "version": version or "0.0.0",
        "revision": revision,
        "platform": str(info.get("platform") or ("" if package else platform_key())),
        "commit": str(info.get("commit") or "unknown"),
        "repository": str(info.get("repository") or REPOSITORY),
    }


def http_open(url: str, token: str | None = None):
    headers = {
        "User-Agent": USER_AGENT,
        "Accept": "application/vnd.github+json",
    }
    if token:
        headers["Authorization"] = "Bearer " + token
    return urllib.request.urlopen(
        urllib.request.Request(url, headers=headers), timeout=60)


def fetch_release(repository: str, token: str | None) -> dict:
    # Prefer the rolling "latest" tag.  A versioned release can also be marked
    # as GitHub's latest, but the updater must always follow the rolling build.
    urls = [
        "https://api.github.com/repos/%s/releases/tags/latest" % repository,
        "https://api.github.com/repos/%s/releases/latest" % repository,
    ]
    last_error = None
    for url in urls:
        try:
            with http_open(url, token) as response:
                return json.loads(response.read().decode("utf-8"))
        except urllib.error.HTTPError as exc:
            if exc.code == 404:
                last_error = exc
                continue
            if exc.code == 403:
                die("GitHub API rate limit exceeded (or access denied). "
                    "Set GITHUB_TOKEN and try again.")
            die("cannot query GitHub release: HTTP %s" % exc.code)
        except urllib.error.URLError as exc:
            die("cannot reach GitHub: " + str(exc.reason))
        except ValueError as exc:
            die("invalid GitHub response: " + str(exc))
    die("cannot find the latest KBE Studio release: HTTP %s" %
        getattr(last_error, "code", "?"))
    raise AssertionError("unreachable")


def commit_matches(local: str, remote: str) -> bool:
    """Compare short/full commit ids; missing ids count as a match."""
    local = (local or "").strip().lower()
    remote = (remote or "").strip().lower()
    if not local or local in ("unknown", "?", "none"):
        return True
    if not remote:
        return True
    length = min(len(local), len(remote))
    return local[:length] == remote[:length]


def release_commit(release: dict) -> str:
    match = re.search(r"Commit:\s*([0-9a-f]{7,40})",
                      str(release.get("body") or ""), re.IGNORECASE)
    return match.group(1) if match else ""


def build_label(version: str, revision: str) -> str:
    """Human-readable version, keeping old ``0.5.0 r15`` labels working."""
    revision = (revision or "").strip()
    if revision:
        return "%s %s" % (version, revision)
    return str(version)


def select_asset(assets: list, target_platform: str) -> dict | None:
    candidates = []
    for asset in assets:
        name = str(asset.get("name") or "")
        if not name.startswith(PRODUCT_PREFIX):
            continue
        if not name.endswith("-" + target_platform + ".zip"):
            continue
        version, revision, _ = parse_asset_name(name)
        # Prefer the normal (no-revision) asset over a legacy bridge copy with
        # the same version.  The bridge exists only for pre-0.5.1 updaters.
        is_bridge = re.search(r"-r\d+-", name) is not None
        candidates.append(((version_tuple(version),
                            0 if is_bridge else 1,
                            revision_number(revision)), asset))
    if not candidates:
        return None
    candidates.sort(key=lambda item: item[0])
    return candidates[-1][1]


def checksum_asset(assets: list, asset: dict) -> dict | None:
    wanted = str(asset.get("name") or "") + ".sha256"
    for candidate in assets:
        if candidate.get("name") == wanted:
            return candidate
    return None


def download(url: str, destination: Path, token: str | None,
             label: str, progress=None) -> int:
    try:
        with http_open(url, token) as response, open(destination, "wb") as out:
            total = int(response.headers.get("Content-Length") or 0)
            done = 0
            if progress is not None:
                progress(0, total)
            while True:
                chunk = response.read(256 * 1024)
                if not chunk:
                    break
                out.write(chunk)
                done += len(chunk)
                if progress is not None:
                    progress(done, total)
                if total and sys.stderr.isatty():
                    percent = min(100, done * 100 // total)
                    print("\r%s %3d%%" % (label, percent),
                          end="", file=sys.stderr, flush=True)
            if total and sys.stderr.isatty():
                print(file=sys.stderr)
            return done
    except urllib.error.HTTPError as exc:
        die("download failed for %s: HTTP %s" % (label, exc.code))
    except urllib.error.URLError as exc:
        die("download failed for %s: %s" % (label, exc.reason))
    raise AssertionError("unreachable")


def verify_sha256(zip_path: Path, checksum_path: Path) -> None:
    text = checksum_path.read_text(encoding="utf-8", errors="replace")
    match = re.search(r"\b([0-9a-fA-F]{64})\b", text)
    if not match:
        die("invalid SHA256 file: " + checksum_path.name)

    expected = match.group(1).lower()
    digest = hashlib.sha256()
    with open(zip_path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)

    actual = digest.hexdigest().lower()
    if actual != expected:
        die("SHA256 mismatch: expected %s, got %s" % (expected, actual))
    print("SHA256 OK: " + actual)


def safe_extract(archive: Path, destination: Path) -> None:
    destination = destination.resolve()
    with zipfile.ZipFile(archive) as source:
        for member in source.infolist():
            name = member.filename
            if name.startswith(("/", "\\")) or ".." in Path(name).parts:
                die("unsafe path in archive: " + name)
            target = (destination / name).resolve()
            if os.path.commonpath([str(destination), str(target)]) != str(destination):
                die("unsafe path in archive: " + name)

            mode = (member.external_attr >> 16) & 0xFFFF
            is_symlink = (mode & 0o170000) == 0o120000
            if is_symlink:
                # macOS .app bundles contain framework symlinks.  Python's
                # extract() would turn them into tiny regular files instead of
                # links, so recreate them explicitly.
                if sys.platform.startswith("win"):
                    die("archive contains a symlink, which is not supported "
                        "on Windows: " + name)
                link_target = source.read(member).decode("utf-8")
                resolved = (target.parent / link_target).resolve()
                if os.path.commonpath([str(destination), str(resolved)]) \
                        != str(destination):
                    die("unsafe symlink target in archive: " + name)
                target.parent.mkdir(parents=True, exist_ok=True)
                if target.exists() or target.is_symlink():
                    target.unlink()
                os.symlink(link_target, target)
                continue

            source.extract(member, destination)

            # Python's extract() does not apply Unix mode bits from the ZIP.
            # Restore them so the updated kbe/run-kbe.sh/update.sh stay
            # executable.
            if not sys.platform.startswith("win"):
                file_mode = mode & 0o777
                if file_mode:
                    try:
                        target.chmod((file_mode | 0o700)
                                     if member.is_dir() else file_mode)
                    except OSError:
                        pass


MANIFEST_FILENAME = ".kbe-manifest.json"
MANIFEST_FORMAT = "kbe-install-manifest"
DELTA_MAX_FILES = 120
DELTA_MAX_RATIO = 0.65


class DeltaUnavailable(Exception):
    """Incremental update cannot be used; caller falls back to the full ZIP."""


def open_asset(url: str, token: str | None = None,
               byte_range: str | None = None, timeout: int = 60):
    headers = {
        "User-Agent": USER_AGENT,
        "Accept": "application/octet-stream",
    }
    if token:
        headers["Authorization"] = "Bearer " + token
    if byte_range:
        headers["Range"] = byte_range
    return urllib.request.urlopen(
        urllib.request.Request(url, headers=headers), timeout=timeout)


def fetch_asset_bytes(url: str, token: str | None,
                      limit: int = 8 * 1024 * 1024) -> bytes:
    try:
        with open_asset(url, token) as response:
            data = response.read(limit + 1)
    except Exception as exc:
        raise DeltaUnavailable("cannot fetch asset: %s" % exc)
    if len(data) > limit:
        raise DeltaUnavailable("asset is too large")
    return data


def manifest_asset(assets: list, asset: dict) -> dict | None:
    name = str(asset.get("name") or "")
    if not name.endswith(".zip"):
        return None
    wanted = name[:-4] + ".manifest.json"
    for candidate in assets:
        if candidate.get("name") == wanted:
            return candidate
    return None


def _safe_relative(path: str) -> str:
    normalized = str(path).replace("\\", "/")
    if not normalized or normalized.startswith("/") or "\x00" in normalized:
        raise DeltaUnavailable("unsafe manifest path")
    parts = Path(normalized).parts
    if any(part in ("", ".", "..") for part in parts):
        raise DeltaUnavailable("unsafe manifest path: " + normalized)
    return "/".join(parts)


def parse_manifest(data: bytes, asset_name: str, target_platform: str) -> dict:
    try:
        manifest = json.loads(data.decode("utf-8"))
    except (UnicodeDecodeError, ValueError) as exc:
        raise DeltaUnavailable("invalid manifest: %s" % exc)
    if not isinstance(manifest, dict):
        raise DeltaUnavailable("manifest is not an object")
    if manifest.get("format") != MANIFEST_FORMAT:
        raise DeltaUnavailable("unsupported manifest format")
    asset_version, _revision, _platform = parse_asset_name(asset_name)
    if manifest.get("version") != asset_version:
        raise DeltaUnavailable("manifest version mismatch")
    if manifest.get("platform") != target_platform:
        raise DeltaUnavailable("manifest platform mismatch")
    if manifest.get("asset") != asset_name:
        raise DeltaUnavailable("manifest asset mismatch")
    root = manifest.get("root")
    if not isinstance(root, str) or not root or "/" in root or "\\" in root:
        raise DeltaUnavailable("invalid manifest root")
    files = manifest.get("files")
    if not isinstance(files, dict) or not files:
        raise DeltaUnavailable("manifest has no files")
    cleaned = {}
    for relative, entry in files.items():
        relative = _safe_relative(relative)
        if not isinstance(entry, dict):
            raise DeltaUnavailable("invalid manifest entry: " + relative)
        kind = entry.get("type")
        if kind == "symlink":
            target = entry.get("target")
            if not isinstance(target, str) or not target:
                raise DeltaUnavailable("invalid symlink target: " + relative)
            cleaned[relative] = {"type": "symlink", "target": target}
        elif kind == "file":
            size = entry.get("size")
            digest = entry.get("sha256")
            mode = entry.get("mode")
            if not isinstance(size, int) or size < 0:
                raise DeltaUnavailable("invalid file size: " + relative)
            if not isinstance(digest, str) or re.fullmatch(r"[0-9a-fA-F]{64}", digest) is None:
                raise DeltaUnavailable("invalid file hash: " + relative)
            item = {"type": "file", "size": size,
                    "sha256": digest.lower()}
            if isinstance(mode, int):
                item["mode"] = mode & 0o777
            cleaned[relative] = item
        else:
            raise DeltaUnavailable("unsupported manifest entry: " + relative)
    manifest = dict(manifest)
    manifest["files"] = cleaned
    return manifest


class RemoteZip:
    """Read just the requested members of a remote ZIP using HTTP Range."""

    def __init__(self, url: str, size: int, token: str | None = None):
        self.url = url
        self.size = int(size or 0)
        self.token = token
        if self.size <= 0:
            raise DeltaUnavailable("remote archive size is unknown")
        self.entries = self._read_directory()

    def _range(self, offset: int, length: int) -> bytes:
        if length <= 0:
            return b""
        end = offset + length - 1
        if offset < 0 or end >= self.size or end < offset:
            raise DeltaUnavailable("range outside archive")
        try:
            with open_asset(self.url, self.token,
                            "bytes=%d-%d" % (offset, end)) as response:
                if getattr(response, "status", None) != 206:
                    raise DeltaUnavailable("server does not support Range")
                data = response.read(length + 1)
        except DeltaUnavailable:
            raise
        except Exception as exc:
            raise DeltaUnavailable("range download failed: %s" % exc)
        if len(data) != length:
            raise DeltaUnavailable("short range response")
        return data

    def _read_directory(self) -> dict:
        tail_length = min(self.size, 22 + 65535)
        tail = self._range(self.size - tail_length, tail_length)
        end_pos = tail.rfind(b"PK\x05\x06")
        if end_pos < 0 or len(tail) - end_pos < 22:
            raise DeltaUnavailable("ZIP end record not found")
        (_sig, _disk, cd_disk, _entries_disk, entries,
         cd_size, cd_offset, _comment_len) = struct.unpack_from(
             "<4s4H2IH", tail, end_pos)
        if cd_disk != 0 or entries == 0 or entries == 0xFFFF or \
                cd_size == 0xFFFFFFFF or cd_offset == 0xFFFFFFFF:
            raise DeltaUnavailable("ZIP64 or empty archive is not supported")
        if cd_offset + cd_size > self.size:
            raise DeltaUnavailable("invalid central directory")
        directory = self._range(cd_offset, cd_size)
        result = {}
        pos = 0
        for _ in range(entries):
            if pos + 46 > len(directory) or directory[pos:pos + 4] != b"PK\x01\x02":
                raise DeltaUnavailable("invalid central directory")
            (_sig, _made, _needed, flags, method, _time, _date, crc,
             compressed, uncompressed, name_len, extra_len, comment_len,
             disk_start, _internal, external, local_offset) = struct.unpack_from(
                 "<4s6H3I5H2I", directory, pos)
            if disk_start != 0 or compressed == 0xFFFFFFFF or \
                    uncompressed == 0xFFFFFFFF or local_offset == 0xFFFFFFFF:
                raise DeltaUnavailable("ZIP64 entries are not supported")
            name_bytes = directory[pos + 46:pos + 46 + name_len]
            encoding = "utf-8" if flags & 0x800 else "cp437"
            try:
                name = name_bytes.decode(encoding)
            except UnicodeDecodeError:
                raise DeltaUnavailable("invalid archive member name")
            mode = (external >> 16) & 0xFFFF
            result[name] = {
                "method": method,
                "compressed": compressed,
                "uncompressed": uncompressed,
                "local": local_offset,
                "mode": mode,
                "crc": crc,
            }
            pos += 46 + name_len + extra_len + comment_len
        if not result:
            raise DeltaUnavailable("empty central directory")
        return result

    def read_member(self, name: str) -> bytes:
        entry = self.entries.get(name)
        if entry is None:
            raise DeltaUnavailable("member missing from remote ZIP: " + name)
        header = self._range(entry["local"], 30)
        if header[:4] != b"PK\x03\x04":
            raise DeltaUnavailable("invalid local ZIP header")
        name_len, extra_len = struct.unpack_from("<HH", header, 26)
        data_offset = entry["local"] + 30 + name_len + extra_len
        compressed = self._range(data_offset, entry["compressed"])
        method = entry["method"]
        if method == 0:
            data = compressed
        elif method == 8:
            try:
                data = zlib.decompress(compressed, -15)
            except zlib.error as exc:
                raise DeltaUnavailable("cannot inflate %s: %s" % (name, exc))
        else:
            raise DeltaUnavailable("unsupported ZIP compression method")
        if len(data) != entry["uncompressed"]:
            raise DeltaUnavailable("size mismatch for " + name)
        if (zlib.crc32(data) & 0xFFFFFFFF) != entry["crc"]:
            raise DeltaUnavailable("CRC mismatch for " + name)
        return data


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def load_installed_manifest(install_dir: Path) -> dict | None:
    path = install_dir / MANIFEST_FILENAME
    if not path.is_file():
        return None
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    if not isinstance(data, dict) or data.get("format") != MANIFEST_FORMAT:
        return None
    files = data.get("files")
    if not isinstance(files, dict):
        return None
    return data


def write_installed_manifest(install_dir: Path, manifest: dict) -> None:
    data = (json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode("utf-8")
    temporary = install_dir / (MANIFEST_FILENAME + ".tmp")
    temporary.write_bytes(data)
    os.replace(temporary, install_dir / MANIFEST_FILENAME)


def plan_delta(install_dir: Path, manifest: dict, remote: RemoteZip,
               old_manifest: dict | None, progress=None) -> dict:
    files = manifest["files"]
    changed = []
    for relative, entry in files.items():
        target = install_dir / relative
        try:
            if entry["type"] == "symlink":
                if target.is_symlink() and os.readlink(target) == entry["target"]:
                    continue
            else:
                if (target.is_file() and not target.is_symlink() and
                        target.stat().st_size == entry["size"] and
                        sha256_file(target) == entry["sha256"]):
                    continue
        except OSError:
            pass
        changed.append(relative)

    total_bytes = sum(
        files[relative]["size"] if files[relative]["type"] == "file" else 0
        for relative in changed)
    if len(changed) > DELTA_MAX_FILES or \
            total_bytes > max(64 * 1024, int(remote.size * DELTA_MAX_RATIO)):
        raise DeltaUnavailable("too many files differ for an incremental update")

    staged = {}
    done = 0
    if progress is not None:
        progress(0, total_bytes)
    for relative in changed:
        entry = files[relative]
        data = remote.read_member(manifest["root"] + "/" + relative)
        if entry["type"] == "symlink":
            try:
                target = data.decode("utf-8")
            except UnicodeDecodeError:
                raise DeltaUnavailable("invalid symlink data: " + relative)
            if target != entry["target"]:
                raise DeltaUnavailable("symlink target mismatch: " + relative)
        else:
            if len(data) != entry["size"] or \
                    hashlib.sha256(data).hexdigest() != entry["sha256"]:
                raise DeltaUnavailable("file checksum mismatch: " + relative)
        staged[relative] = data
        done += len(data)
        if progress is not None:
            progress(done, total_bytes)

    deletions = []
    if old_manifest is not None:
        old_files = old_manifest.get("files") or {}
        if isinstance(old_files, dict):
            for relative in sorted(set(old_files) - set(files)):
                try:
                    deletions.append(_safe_relative(relative))
                except DeltaUnavailable:
                    continue
    return {
        "manifest": manifest,
        "staged": staged,
        "deletions": deletions,
    }


def apply_delta(install_dir: Path, plan: dict) -> None:
    manifest = plan["manifest"]
    files = manifest["files"]
    for relative, data in plan["staged"].items():
        entry = files[relative]
        target = install_dir / relative
        if target.exists() and target.is_dir() and not target.is_symlink():
            raise DeltaUnavailable("target is a directory: " + relative)
        if target.parent.exists() and not target.parent.is_dir():
            raise DeltaUnavailable("parent is not a directory: " + relative)
    for relative in plan["deletions"]:
        target = install_dir / relative
        if target.exists() and target.is_dir() and not target.is_symlink():
            raise DeltaUnavailable("cannot delete directory: " + relative)

    for relative, data in plan["staged"].items():
        entry = files[relative]
        target = install_dir / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        temporary = target.with_name(target.name + ".kbe-tmp")
        try:
            if temporary.exists() or temporary.is_symlink():
                temporary.unlink()
            if entry["type"] == "symlink":
                os.symlink(entry["target"], temporary)
            else:
                with open(temporary, "wb") as handle:
                    handle.write(data)
                if os.name != "nt" and entry.get("mode"):
                    os.chmod(temporary, int(entry["mode"]) & 0o777)
            os.replace(temporary, target)
        except OSError as exc:
            try:
                if temporary.exists() or temporary.is_symlink():
                    temporary.unlink()
            except OSError:
                pass
            raise DeltaUnavailable("cannot replace %s: %s" % (relative, exc))

    for relative in plan["deletions"]:
        target = install_dir / relative
        try:
            if target.is_symlink() or target.is_file():
                target.unlink()
        except OSError:
            continue
        parent = target.parent
        while parent != install_dir and parent.is_dir():
            try:
                parent.rmdir()
            except OSError:
                break
            parent = parent.parent

    write_installed_manifest(install_dir, manifest)


def try_delta_update(install_dir: Path, assets: list, asset: dict,
                     target_platform: str, token: str | None,
                     args: argparse.Namespace, revision_text: str) -> int | None:
    manifest_info = manifest_asset(assets, asset)
    if manifest_info is None:
        return None
    checksum_info = checksum_asset(assets, manifest_info)
    if checksum_info is None:
        return None
    try:
        checksum_text = fetch_asset_bytes(
            checksum_info["browser_download_url"], token).decode(
                "utf-8", errors="replace")
        match = re.search(r"\b([0-9a-fA-F]{64})\b", checksum_text)
        if not match:
            raise DeltaUnavailable("invalid manifest checksum file")
        manifest_data = fetch_asset_bytes(
            manifest_info["browser_download_url"], token)
        if hashlib.sha256(manifest_data).hexdigest().lower() != match.group(1).lower():
            raise DeltaUnavailable("manifest checksum mismatch")
        manifest = parse_manifest(manifest_data, asset["name"], target_platform)
        remote = RemoteZip(asset["browser_download_url"],
                           int(asset.get("size") or 0), token)
        old_manifest = load_installed_manifest(install_dir)
        total_bytes = 0

        def on_delta(done: int, total: int) -> None:
            nonlocal total_bytes
            total_bytes = total
            percent = min(100, done * 100 // total) if total > 0 else 100
            report_progress("downloading", "%s %d %d %d" % (
                asset["name"], percent, done, total))

        plan = plan_delta(install_dir, manifest, remote, old_manifest,
                          on_delta)
    except DeltaUnavailable as exc:
        eprint("Incremental update unavailable (%s); using full archive." % exc)
        return None

    print("Incremental update: %d file(s), %d bytes changed" %
          (len(plan["staged"]), total_bytes))
    if args.dry_run:
        print("Dry run: incremental update is valid; nothing was replaced.")
        report_progress("done")
        return 0

    print("Install directory: " + str(install_dir))
    print("New build: " + build_label(manifest["version"], revision_text))
    report_progress("extracting", asset["name"])
    if args.wait_pid:
        report_progress("ready")
        print("Waiting for KBE process %d to close..." % args.wait_pid,
              flush=True)
        if not wait_for_pid(args.wait_pid):
            die("KBE did not close in time")
    if app_is_running(install_dir):
        die("KBE is running. Close it and run the updater again.")

    try:
        apply_delta(install_dir, plan)
    except DeltaUnavailable as exc:
        eprint("Incremental update failed (%s); using full archive." % exc)
        return None

    print("Updated to " +
          build_label(manifest["version"], revision_text) + ".")
    report_progress("done")
    if not args.no_restart:
        relaunch(install_dir)
    return 0


def is_install_root(path: Path) -> bool:
    if (path / "kbe").is_file() or (path / "kbe.exe").is_file():
        return True
    for app in path.glob("*.app"):
        if (app / "Contents/MacOS/kbe").is_file():
            return True
    return False


def validate_package(root: Path, target: str) -> None:
    if target.startswith("windows-"):
        valid = (root / "kbe.exe").is_file()
    elif target.startswith("macos-"):
        valid = any((app / "Contents/MacOS/kbe").is_file()
                    for app in root.glob("*.app"))
    else:
        valid = target.startswith("linux-") and (root / "kbe").is_file()
    if not valid:
        die("archive does not contain a KBE executable for " + target)


def confirm_install(name: str) -> bool:
    if not sys.stdin.isatty():
        die("confirmation required; pass --yes")
    answer = input("Install %s? [y/N] " % name).strip().lower()
    if answer in ("y", "yes", "д", "да"):
        return True
    print("Cancelled.")
    return False


def find_new_root(extract_dir: Path) -> Path:
    if is_install_root(extract_dir):
        return extract_dir

    children = [item for item in extract_dir.iterdir() if item.is_dir()]
    prefixed = [item for item in children
                if item.name.startswith(PRODUCT_PREFIX)
                and is_install_root(item)]
    if len(prefixed) == 1:
        return prefixed[0]
    if len(children) == 1 and is_install_root(children[0]):
        return children[0]

    die("archive does not contain kbe/kbe.exe or a KBE Studio .app bundle")
    raise AssertionError("unreachable")


def ensure_executables(root: Path) -> None:
    if sys.platform.startswith("win"):
        return
    for name in ("kbe", "run-kbe.sh", "update.sh", "update.command"):
        path = root / name
        if path.is_file():
            try:
                path.chmod(path.stat().st_mode | 0o755)
            except OSError:
                pass


def pid_alive(pid: int) -> bool:
    if pid <= 0:
        return False
    if sys.platform.startswith("win"):
        try:
            result = subprocess.run(
                ["tasklist", "/FI", "PID eq %d" % pid, "/FO", "CSV", "/NH"],
                capture_output=True, text=True, timeout=10)
        except (OSError, subprocess.SubprocessError):
            return False
        return ('"%d"' % pid) in (result.stdout or "")
    try:
        stat = Path("/proc/%d/stat" % pid)
        if stat.is_file():
            fields = stat.read_text(encoding="ascii", errors="replace").rsplit(")", 1)
            if len(fields) == 2 and fields[1].strip().startswith("Z"):
                return False
    except OSError:
        pass
    try:
        os.kill(pid, 0)
    except ProcessLookupError:
        return False
    except PermissionError:
        return True
    return True


def wait_for_pid(pid: int, timeout: float = 180.0) -> bool:
    deadline = time.time() + timeout
    while time.time() < deadline:
        if not pid_alive(pid):
            return True
        time.sleep(0.25)
    return not pid_alive(pid)


def app_is_running(install_dir: Path) -> bool:
    """Best-effort check that prevents replacing a running Windows build."""
    if sys.platform.startswith("win"):
        try:
            result = subprocess.run(
                ["tasklist", "/FI", "IMAGENAME eq kbe.exe",
                 "/FO", "CSV", "/NH"],
                capture_output=True, text=True, timeout=10)
        except (OSError, subprocess.SubprocessError):
            return False
        return "kbe.exe" in (result.stdout or "").lower()

    if sys.platform == "darwin":
        for app in install_dir.glob("*.app"):
            executable = app / "Contents/MacOS/kbe"
            try:
                result = subprocess.run(
                    ["pgrep", "-f", str(executable)],
                    capture_output=True, text=True, timeout=5)
            except (OSError, subprocess.SubprocessError):
                continue
            if result.returncode == 0:
                return True
        return False

    executable = (install_dir / "kbe").resolve()
    proc = Path("/proc")
    if proc.is_dir():
        for entry in proc.iterdir():
            if not entry.name.isdigit():
                continue
            try:
                if (entry / "exe").resolve() == executable:
                    return True
            except OSError:
                continue
    return False


def install_tree(new_root: Path, install_dir: Path, keep_backup: bool) -> None:
    install_dir = install_dir.resolve()
    parent = install_dir.parent
    backup = parent / (install_dir.name + ".backup-" +
                       time.strftime("%Y%m%d-%H%M%S"))
    old_cwd = Path.cwd()

    try:
        os.chdir(tempfile.gettempdir())
    except OSError:
        pass

    try:
        try:
            install_dir.rename(backup)
        except OSError as exc:
            die("cannot move the current installation (%s). "
                "Close KBE and run the updater again." % exc)

        try:
            shutil.move(str(new_root), str(install_dir))
        except Exception:
            if install_dir.exists():
                shutil.rmtree(install_dir, ignore_errors=True)
            try:
                backup.rename(install_dir)
            except OSError:
                eprint("warning: could not restore the previous build; "
                       "it is still at " + str(backup))
            raise
    finally:
        try:
            os.chdir(old_cwd)
        except OSError:
            pass

    if keep_backup:
        print("Previous build kept at " + str(backup))
    else:
        shutil.rmtree(backup, ignore_errors=True)


def relaunch(install_dir: Path) -> None:
    if sys.platform.startswith("win"):
        executable = install_dir / "kbe.exe"
        if executable.is_file():
            flags = (getattr(subprocess, "DETACHED_PROCESS", 0)
                     | getattr(subprocess, "CREATE_NEW_PROCESS_GROUP", 0))
            subprocess.Popen([str(executable)], cwd=str(install_dir),
                             creationflags=flags, close_fds=True)
        return

    if sys.platform == "darwin":
        for app in install_dir.glob("*.app"):
            if app.is_dir():
                subprocess.Popen(["open", str(app)], cwd=str(install_dir))
                return

    runner = install_dir / "run-kbe.sh"
    executable = runner if runner.is_file() else install_dir / "kbe"
    if executable.is_file():
        subprocess.Popen([str(executable)], cwd=str(install_dir),
                         start_new_session=True, close_fds=True)


def main() -> int:
    if sys.version_info < (3, 8):
        die("Python 3.8 or newer is required")
    parser = argparse.ArgumentParser(
        description="Check for and install the latest KBE Studio build.")
    parser.add_argument("--check", action="store_true",
                        help="only report whether an update is available")
    parser.add_argument("--yes", "-y", action="store_true",
                        help="install without asking for confirmation")
    parser.add_argument("--force", action="store_true",
                        help="reinstall even when the version is current")
    parser.add_argument("--dry-run", action="store_true",
                        help="download and extract, but do not install")
    parser.add_argument("--keep-backup", action="store_true",
                        help="keep the previous installation directory")
    parser.add_argument("--no-restart", action="store_true",
                        help="do not start KBE after updating")
    parser.add_argument("--require-checksum", action="store_true",
                        help="refuse to install when no SHA256 is published")
    parser.add_argument("--repo", default="",
                        help="GitHub repository (default: build-info.json)")
    parser.add_argument("--install-dir", default="",
                        help="installation directory (default: script's parent)")
    parser.add_argument("--platform", default="",
                        help="override the release platform suffix")
    parser.add_argument("--from-zip", default="",
                        help="install a local ZIP instead of downloading")
    parser.add_argument("--revision", default="",
                        help="legacy build revision for --from-zip, e.g. r15")
    parser.add_argument("--wait-pid", type=int, default=0,
                        help="wait for this process id to exit before replacing files")
    parser.add_argument("--progress-file", default="",
                        help="write update progress states to this file")
    parser.add_argument("--log-file", default="",
                        help="redirect updater output to this file")
    args = parser.parse_args()

    global PROGRESS_FILE
    if args.progress_file:
        PROGRESS_FILE = args.progress_file
        report_progress("starting")
    if args.log_file:
        try:
            log_stream = open(args.log_file, "a", encoding="utf-8", buffering=1)
            sys.stdout = log_stream
            sys.stderr = log_stream
        except OSError:
            pass

    script_dir = Path(__file__).resolve().parent
    install_dir = Path(args.install_dir).expanduser() if args.install_dir \
        else script_dir.parent
    install_dir = install_dir.resolve()
    if not install_dir.is_dir():
        die("installation directory does not exist: " + str(install_dir))
    if not is_install_root(install_dir):
        die("not a KBE Studio installation (no kbe/kbe.exe or .app bundle "
            "in %s); pass --install-dir explicitly" % install_dir)

    info = read_build_info(install_dir)
    target_platform = args.platform or info["platform"] or platform_key()
    repository = args.repo or info["repository"] or REPOSITORY
    token = os.environ.get("GITHUB_TOKEN") or os.environ.get("GH_TOKEN")
    current_version = version_tuple(info["version"])
    current_revision = revision_number(info["revision"])

    print("KBE Studio %s (%s)" %
          (build_label(info["version"], info["revision"]), target_platform))
    print("Commit: " + info["commit"])

    temp_dir = Path(tempfile.mkdtemp(prefix="kbe-update-"))
    try:
        if args.from_zip:
            archive = Path(args.from_zip).expanduser().resolve()
            if not archive.is_file():
                die("local ZIP does not exist: " + str(archive))

            parsed_version, revision_text, archive_platform = parse_asset_name(archive.name)
            if archive_platform and archive_platform != target_platform:
                die("archive name is for %s, expected %s" %
                    (archive_platform, target_platform))
            checksum_path = Path(str(archive) + ".sha256")
            if checksum_path.is_file():
                report_progress("verifying", archive.name)
                verify_sha256(archive, checksum_path)
            elif args.require_checksum:
                die("missing checksum: " + str(checksum_path))
        else:
            release = fetch_release(repository, token)
            assets = list(release.get("assets") or [])
            asset = select_asset(assets, target_platform)
            if not asset:
                die("release %s has no build for %s" %
                    (release.get("tag_name", "?"), target_platform))

            parsed_version, revision_text, _ = parse_asset_name(asset["name"])
            new_version = version_tuple(parsed_version)
            new_revision = revision_number(revision_text)
            newer = (new_version, new_revision) > (current_version, current_revision)
            same = (new_version, new_revision) == (current_version, current_revision)
            remote_commit = release_commit(release)
            if not args.force and not newer and (
                    not same or commit_matches(info["commit"], remote_commit)):
                print("Already up to date.")
                return 0

            print("Available: " + build_label(parsed_version, revision_text))
            if args.check:
                print("Update available: " + asset["name"])
                return UPDATE_AVAILABLE

            if not args.yes and not args.dry_run and not confirm_install(asset["name"]):
                return 0

            # Prefer a per-file delta when the release publishes a manifest.
            # Any unsupported archive feature or Range failure falls back to
            # the classic full-ZIP download below.
            if not args.force and not args.keep_backup:
                delta_result = try_delta_update(
                    install_dir, assets, asset, target_platform, token,
                    args, revision_text)
                if delta_result is not None:
                    return delta_result

            report_progress("downloading", asset["name"] + " 0 0 0")
            archive = temp_dir / asset["name"]
            print("Downloading " + asset["browser_download_url"])

            def on_download(done: int, total: int) -> None:
                percent = min(100, done * 100 // total) if total > 0 else 0
                report_progress("downloading", "%s %d %d %d" % (
                    asset["name"], percent, done, total))

            size = download(asset["browser_download_url"], archive, token,
                            asset["name"], on_download)
            expected_size = int(asset.get("size") or 0)
            if expected_size and size != expected_size:
                die("size mismatch: expected %d bytes, got %d" %
                    (expected_size, size))

            checksum = checksum_asset(assets, asset)
            if checksum:
                report_progress("verifying", asset["name"])
                checksum_path = temp_dir / checksum["name"]
                download(checksum["browser_download_url"], checksum_path,
                         token, checksum["name"])
                verify_sha256(archive, checksum_path)
            elif args.require_checksum:
                die("release has no SHA256 checksum")
            else:
                eprint("warning: release has no SHA256 checksum; "
                       "only the published size was verified")

        report_progress("extracting", archive.name)
        print("Extracting " + archive.name)
        extract_dir = temp_dir / "extract"
        extract_dir.mkdir()
        safe_extract(archive, extract_dir)
        new_root = find_new_root(extract_dir)
        validate_package(new_root, target_platform)
        new_info = read_build_info(new_root, package=True)
        if new_info["platform"] and new_info["platform"] != target_platform:
            die("package is for %s, expected %s" % (new_info["platform"], target_platform))
        if new_info["version"] == "0.0.0":
            new_info["version"] = parsed_version
        if args.from_zip:
            new_info["revision"] = args.revision or new_info["revision"] or revision_text
            if args.check:
                candidate = (version_tuple(new_info["version"]),
                             revision_number(new_info["revision"]))
                if candidate[0] == (0, 0, 0):
                    die("cannot determine version from ZIP name or build-info.json")
                current = (current_version, current_revision)
                if args.force or candidate > current or (
                        candidate == current and new_info["commit"] != "unknown" and
                        not commit_matches(info["commit"], new_info["commit"])):
                    print("Update available: " + archive.name)
                    return UPDATE_AVAILABLE
                print("Already up to date.")
                return 0
            if not args.dry_run and not args.yes and not confirm_install(archive.name):
                return 0
        ensure_executables(new_root)
        print("Install directory: " + str(install_dir))
        print("New build: " +
              build_label(new_info["version"], new_info["revision"]))

        if args.dry_run:
            print("Dry run: archive is valid; nothing was replaced.")
            report_progress("done")
            return 0

        if args.wait_pid:
            report_progress("ready")
            print("Waiting for KBE process %d to close..." % args.wait_pid,
                  flush=True)
            if not wait_for_pid(args.wait_pid):
                die("KBE did not close in time")

        if app_is_running(install_dir):
            die("KBE is running. Close it and run the updater again.")

        install_tree(new_root, install_dir, args.keep_backup)
        print("Updated to " +
              build_label(new_info["version"], new_info["revision"]) + ".")

        if not args.no_restart:
            relaunch(install_dir)
        return 0
    finally:
        shutil.rmtree(temp_dir, ignore_errors=True)


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except KeyboardInterrupt:
        eprint("cancelled")
        raise SystemExit(130)
