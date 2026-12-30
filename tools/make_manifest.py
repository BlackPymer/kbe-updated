#!/usr/bin/env python3
"""Generate a per-file SHA256 manifest for a KBE Studio release ZIP.

The manifest lets the updater download only files that differ from the local
installation (incremental update).  It is published next to the release ZIP
as ``<name>.manifest.json`` with a matching ``.sha256`` checksum.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import stat
import sys
import zipfile
from pathlib import Path

FORMAT = "kbe-install-manifest"
ASSET_RE = re.compile(r"^(KBE-Studio-(\d+\.\d+\.\d+)-(r\d+-)?(.+))\.zip$")


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_stream(stream) -> tuple[int, str]:
    digest = hashlib.sha256()
    total = 0
    while True:
        chunk = stream.read(1024 * 1024)
        if not chunk:
            break
        total += len(chunk)
        digest.update(chunk)
    return total, digest.hexdigest()


def build_manifest(zip_path: Path) -> dict:
    match = ASSET_RE.match(zip_path.name)
    if not match:
        raise ValueError("unexpected release archive name: " + zip_path.name)
    asset_name, version, _revision, platform = match.groups()

    with zipfile.ZipFile(zip_path) as archive:
        entries = [
            info for info in archive.infolist()
            if not info.is_dir() and not stat.S_ISDIR((info.external_attr >> 16) & 0xFFFF)
        ]
        if not entries:
            raise ValueError("archive is empty: " + str(zip_path))

        roots = set()
        for info in entries:
            normalized = info.filename.replace("\\", "/")
            parts = [part for part in normalized.split("/") if part]
            if not parts:
                raise ValueError("empty archive path in " + zip_path.name)
            roots.add(parts[0])
        if len(roots) != 1:
            raise ValueError("release archive must have one top-level folder")
        root = roots.pop()

        files: dict[str, dict] = {}
        for info in entries:
            normalized = info.filename.replace("\\", "/")
            if not normalized.startswith(root + "/"):
                raise ValueError("archive entry outside %s: %s" % (root, normalized))
            relative = normalized[len(root) + 1:]
            parts = Path(relative).parts
            if not relative or relative.startswith("/") or ".." in parts:
                raise ValueError("unsafe archive path: " + normalized)

            mode = (info.external_attr >> 16) & 0xFFFF
            if stat.S_ISLNK(mode):
                target = archive.read(info).decode("utf-8")
                files[relative] = {"type": "symlink", "target": target}
                continue

            with archive.open(info) as stream:
                size, digest = sha256_stream(stream)
            entry = {
                "type": "file",
                "size": size,
                "sha256": digest,
            }
            if mode & 0o777:
                entry["mode"] = mode & 0o777
            files[relative] = entry

    return {
        "format": FORMAT,
        "version": version,
        "platform": platform,
        "asset": asset_name + ".zip",
        "root": root,
        "files": dict(sorted(files.items())),
    }


def write_manifest(zip_path: Path, output: Path | None = None) -> tuple[Path, Path]:
    manifest = build_manifest(zip_path)
    if output is None:
        output = zip_path.with_suffix(".manifest.json")
    data = (json.dumps(manifest, indent=2, sort_keys=True) + "\n").encode("utf-8")
    output.write_bytes(data)
    checksum = Path(str(output) + ".sha256")
    checksum.write_text("%s  %s\n" % (sha256_bytes(data), output.name), encoding="utf-8")
    return output, checksum


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archives", nargs="+", type=Path)
    args = parser.parse_args(argv)
    for archive in args.archives:
        output, checksum = write_manifest(archive)
        print("Manifest: %s (%s)" % (output, checksum))
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as exc:
        print("error: %s" % exc, file=sys.stderr)
        raise SystemExit(1)
