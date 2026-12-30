# KBE Studio auto-update

KBE checks for a newer build automatically at startup. When an update is
available it shows a prompt with an **Update** button and a
**Don't notify me about updates** checkbox (the same setting is in
Settings → Notify me about new versions). **Help → Check for updates…** runs
the check manually even when automatic notifications are disabled.

The portable archives include `tools/kbe_update.py` and a small launcher:

| Platform | Launcher |
| --- | --- |
| Linux | `./update.sh` |
| Windows | `update.cmd` |
| macOS | `./update.command` |

All three launchers pass their arguments to the Python script. The script checks
the rolling GitHub release, compares versions (for example `0.6.4` → `0.7.5`),
downloads the matching ZIP and replaces the installation directory. There is
no third-party update server: only GitHub releases are used.

## Updating from r15 or older

r15 and older releases shipped an updater that only understood asset names
containing `-rNN-`. The rolling release keeps temporary `-r0-` bridge copies,
so `./update.sh` from such an installation updates to the current build once.
After that the normal updater (0.6.x+) is installed and the bridge is ignored.

## Requirements

- Python 3.8 or newer (`python3` on Linux, `py -3` or `python` on Windows).
- Network access to `github.com` and `api.github.com`.
- KBE must be closed before installing an update.

If Python is not installed, download the archive manually from
<https://github.com/BlackPymer/kbe-updated/releases/latest> and unpack it over
(or next to) the old folder.

## Usage

```bash
# only check, do not download (exit code 10 means an update is available)
./update.sh --check

# ask for confirmation, then install and restart KBE
./update.sh

# install without a prompt
./update.sh --yes
```

On Windows use `update.cmd` with the same options:

```bat
update.cmd --check
update.cmd --yes
```

## In-app progress

When KBE starts the updater from the update prompt it passes `--progress-file`.
The modal update dialog polls that file and shows a determinate progress bar:
downloaded percentage inside the bar, `X of Y MB` in the status line, then
checksum verification, extraction and the final restart step.  The updater
reports progress for every downloaded chunk, including the checksum download.

## Incremental updates

Starting with 0.7.5, releases also include a per-file manifest
(`KBE-Studio-<version>-<platform>.manifest.json` and its `.sha256`).  When the
release has a manifest, the updater compares local file SHA256 hashes with the
manifest and downloads only changed/new files from the release ZIP using HTTP
Range requests.  If the server does not support Range requests, the manifest is
missing, or too many files changed, the updater automatically falls back to the
classic full ZIP download.  Every file and the manifest itself are verified
against their published SHA256 checksums before installation.

## What is verified

- The asset name and platform (Linux, Windows and macOS), the executable layout and the platform in build-info.json when present.
- The ZIP size reported by the GitHub API.
- The published SHA256 checksum (`<archive>.zip.sha256`), when the release
  contains one. Use `--require-checksum` to make a missing checksum fatal.
- Archive paths are checked to prevent extracting files outside the target
  directory.

## Local ZIPs

With `--from-zip FILE.zip`, the updater checks `FILE.zip.sha256` when present.
Use `--require-checksum` to require this file. `--check` inspects the package
in a temporary directory, returns 10 for an available update or 0 for a
current or older build, and never swaps the installation. Use `--dry-run` to
validate without installing. An offline install requires confirmation or
`--yes` and allows a deliberate rollback to an older build.

## Useful options

| Option | Meaning |
| --- | --- |
| `--check` | report only; exit code `10` means an update is available |
| `--yes`, `-y` | no confirmation prompt |
| `--force` | reinstall even if the version is current |
| `--dry-run` | download and validate the archive, but do not replace files |
| `--keep-backup` | keep the previous folder as `<name>.backup-<timestamp>` |
| `--no-restart` | do not start KBE after updating |
| `--require-checksum` | fail if the release has no SHA256 asset |
| `--repo OWNER/REPO` | use another repository |
| `--install-dir PATH` | update another unpacked copy |
| `--from-zip FILE.zip [--revision rNN]` | install a local archive (offline/testing; `--revision` is legacy-only) |
| `--wait-pid PID` | wait for KBE to close before replacing files (used by in-app update) |
| `--progress-file FILE` | write update phases (`starting`, `downloading <asset> <percent> <done> <total>`, `verifying`, `extracting`, `ready`, `error`) |
| `--log-file FILE` | redirect updater output to a log file |

## Rollback

By default the previous installation directory is removed after a successful
swap. Run the updater with `--keep-backup` to keep it; if the new build fails
to start, rename the `.backup-*` folder back to the original name.

Keep documents outside the portable folder. The entire folder is replaced.
Settings live in `QSettings` (registry on Windows, `~/.config` on Linux).
