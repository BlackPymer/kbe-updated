#!/usr/bin/env python3
"""Fetch arm64 Qt 5 (Homebrew bottles) for cross-building KBE on Intel macOS.

The bottles are extracted under --prefix (default /opt/homebrew) and their
placeholder load commands are relocated.  Host Qt build tools from
--host-tools-dir are installed into the target prefix's bin/ directory so
AUTOMOC/RCC work on the Intel build host while the resulting binaries link
against arm64 Qt frameworks.
"""

import argparse
import concurrent.futures
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tarfile
import tempfile
import urllib.parse
import urllib.request
from pathlib import Path

FORMULA_API = "https://formulae.brew.sh/api/formula/{}.json"
BOTTLE_TAGS = ("arm64_sequoia", "arm64_sonoma", "arm64_tahoe")
ROOT_FORMULAS = ("qt@5",)


def fetch_json(url: str) -> dict:
    request = urllib.request.Request(url, headers={"User-Agent": "kbe-arm64-bootstrap"})
    with urllib.request.urlopen(request, timeout=90) as response:
        return json.load(response)


def formula_record(name: str) -> dict:
    return fetch_json(FORMULA_API.format(urllib.parse.quote(name, safe="")))


def choose_bottle(record: dict) -> tuple[str, dict]:
    files = record.get("bottle", {}).get("stable", {}).get("files", {})
    for tag in BOTTLE_TAGS:
        if tag in files:
            return tag, files[tag]
    raise RuntimeError("no arm64 bottle for %s (tags: %s)" %
                       (record.get("name"), ", ".join(sorted(files))))


def bottle_token(blob_url: str) -> str:
    # https://ghcr.io/v2/homebrew/core/qt/5/blobs/sha256:...
    path = urllib.parse.urlparse(blob_url).path
    if "/v2/" not in path:
        raise RuntimeError("unexpected bottle URL: " + blob_url)
    repository = path.split("/v2/", 1)[1].split("/blobs/", 1)[0]
    token_url = ("https://ghcr.io/token?service=ghcr.io&scope=" +
                 urllib.parse.quote("repository:%s:pull" % repository, safe=":"))
    with urllib.request.urlopen(token_url, timeout=60) as response:
        return json.load(response)["token"]


def download_bottle(name: str, info: dict, destination: Path) -> None:
    url = info["url"]
    token = bottle_token(url)
    request = urllib.request.Request(url, headers={"Authorization": "Bearer " + token})
    digest = hashlib.sha256()
    with urllib.request.urlopen(request, timeout=300) as response, \
            open(destination, "wb") as output:
        while True:
            chunk = response.read(1024 * 1024)
            if not chunk:
                break
            digest.update(chunk)
            output.write(chunk)
    expected = str(info.get("sha256") or "").lower()
    actual = digest.hexdigest().lower()
    if expected and actual != expected:
        raise RuntimeError("checksum mismatch for %s bottle" % name)
    print("Downloaded %s (%s)" % (name, actual[:12]), flush=True)


def bottle_root(archive: Path) -> tuple[str, str]:
    with tarfile.open(archive, "r:gz") as tar:
        for member in tar.getmembers():
            parts = Path(member.name).parts
            if len(parts) >= 2 and parts[0] and parts[1]:
                return parts[0], parts[1]
    raise RuntimeError("cannot inspect bottle " + str(archive))


def is_macho(path: Path) -> bool:
    try:
        with open(path, "rb") as handle:
            magic = handle.read(4)
    except OSError:
        return False
    return magic in (b"\xcf\xfa\xed\xfe", b"\xfe\xed\xfa\xcf",
                     b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca",
                     b"\xce\xfa\xed\xfe", b"\xfe\xed\xfa\xce")


def run_tool(command: list) -> str:
    result = subprocess.run(command, stdout=subprocess.PIPE,
                            stderr=subprocess.DEVNULL, text=True)
    return result.stdout if result.returncode == 0 else ""


def relocate_text(prefix: Path, cellar: Path) -> None:
    replacements = {
        b"@@HOMEBREW_PREFIX@@": str(prefix).encode(),
        b"@@HOMEBREW_CELLAR@@": str(cellar).encode(),
    }
    suffixes = (".cmake", ".pc", ".prl", ".la", ".conf", ".pri", ".h", ".hpp",
                ".cpp", ".c", ".pkg", ".json", ".txt")
    for root, _dirs, files in os.walk(cellar):
        for name in files:
            path = Path(root) / name
            if path.suffix not in suffixes:
                continue
            try:
                data = path.read_bytes()
            except OSError:
                continue
            if not any(old in data for old in replacements):
                continue
            for old, new in replacements.items():
                data = data.replace(old, new)
            try:
                path.write_bytes(data)
            except OSError:
                pass


def relocate_macho(prefix: Path, cellar: Path, otool: str,
                   install_name_tool: str) -> None:
    replacements = (
        ("@@HOMEBREW_PREFIX@@", str(prefix)),
        ("@@HOMEBREW_CELLAR@@", str(cellar)),
    )

    def expand(value: str) -> str:
        for old, new in replacements:
            value = value.replace(old, new)
        return value

    count = 0
    for root, _dirs, files in os.walk(cellar):
        for name in files:
            path = Path(root) / name
            if not path.is_file() or path.is_symlink() or not is_macho(path):
                continue
            changed = False
            id_output = run_tool([otool, "-D", str(path)]).splitlines()
            file_id = id_output[1].strip() if len(id_output) > 1 else ""
            if file_id and "@@" in file_id:
                new_id = expand(file_id)
                if new_id != file_id:
                    subprocess.run([install_name_tool, "-id", new_id, str(path)],
                                   check=True)
                    changed = True
            deps_output = run_tool([otool, "-L", str(path)]).splitlines()
            for line in deps_output[1:]:
                dependency = line.split(" (compatibility version", 1)[0].strip()
                if not dependency or dependency == file_id or "@@" not in dependency:
                    continue
                new_dependency = expand(dependency)
                subprocess.run([install_name_tool, "-change", dependency,
                                new_dependency, str(path)], check=True)
                changed = True
            if changed:
                count += 1
    print("Relocated %d Mach-O files" % count)


def install_host_tools(target_prefix: Path, host_bin: Path) -> None:
    for tool in ("moc", "rcc", "uic"):
        source = (host_bin / tool).resolve()
        if not source.is_file():
            raise RuntimeError("missing host Qt tool: " + str(source))
        destination = target_prefix / "bin" / tool
        destination.parent.mkdir(parents=True, exist_ok=True)
        if destination.exists() or destination.is_symlink():
            destination.unlink()
        # A wrapper keeps the host binary at its original path, so its
        # @rpath/@executable_path resolve to the x86_64 host Qt frameworks
        # instead of the arm64 target frameworks next to this prefix.
        destination.write_text("#!/bin/sh\nexec '%s' \"$@\"\n" % source,
                               encoding="utf-8")
        destination.chmod(0o755)
    print("Installed host build-tool wrappers into %s" % (target_prefix / "bin"))


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--prefix", default="/opt/homebrew")
    parser.add_argument("--host-tools-dir", required=True)
    parser.add_argument("--otool", default=os.environ.get("OTOOL", "otool"))
    parser.add_argument("--install-name-tool",
                        default=os.environ.get("INSTALL_NAME_TOOL",
                                               "install_name_tool"))
    parser.add_argument("--formula", action="append", default=[])
    args = parser.parse_args()

    prefix = Path(args.prefix)
    cellar = prefix / "Cellar"
    opt = prefix / "opt"
    cellar.mkdir(parents=True, exist_ok=True)
    opt.mkdir(parents=True, exist_ok=True)

    marker = prefix / ".kbe-arm64-qt-ready"
    if marker.is_file() and (opt / "qt@5" / "bin" / "moc").exists():
        print("Using cached arm64 Qt at %s" % (opt / "qt@5"), flush=True)
        install_host_tools(opt / "qt@5", Path(args.host_tools_dir))
        return 0

    roots = args.formula or list(ROOT_FORMULAS)
    records = {}
    stack = list(roots)
    while stack:
        name = stack.pop()
        if name in records:
            continue
        record = formula_record(name)
        records[name] = record
        for dep in record.get("dependencies", []):
            if dep not in records:
                stack.append(dep)

    with tempfile.TemporaryDirectory(prefix="kbe-arm64-bottles-") as temp_dir:
        temp = Path(temp_dir)
        jobs = []
        for name in sorted(records):
            record = records[name]
            tag, info = choose_bottle(record)
            version = record["versions"]["stable"]
            archive = temp / (name.replace("/", "_") + ".tar.gz")
            jobs.append((name, version, tag, info, archive))

        print("Downloading %d arm64 bottles..." % len(jobs), flush=True)
        with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
            futures = [pool.submit(download_bottle, name, info, archive)
                       for name, _version, _tag, info, archive in jobs]
            for future in concurrent.futures.as_completed(futures):
                future.result()

        for name, version, _tag, _info, archive in jobs:
            root_name, root_version = bottle_root(archive)
            if root_name != name:
                raise RuntimeError("unexpected bottle root %s for %s" %
                                   (root_name, name))
            with tarfile.open(archive, "r:gz") as tar:
                tar.extractall(cellar)
            install_dir = cellar / root_name / root_version
            link = opt / name
            if link.is_symlink() or link.exists():
                link.unlink()
            os.symlink(os.path.relpath(install_dir, opt), link)

    relocate_text(prefix, cellar)
    relocate_macho(prefix, cellar, args.otool, args.install_name_tool)

    target_qt = opt / "qt@5"
    install_host_tools(target_qt, Path(args.host_tools_dir))
    marker.write_text("ok\n", encoding="utf-8")
    print("arm64 Qt ready at %s" % target_qt, flush=True)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as error:
        print("error: %s" % error, file=sys.stderr)
        raise
