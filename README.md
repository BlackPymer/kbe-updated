# KBE Studio 0.7.5

> **Download the latest builds (Linux, Windows and macOS):**
> [github.com/BlackPymer/kbe-updated/releases/latest](https://github.com/BlackPymer/kbe-updated/releases/latest)
>
> **Original application:**
> [github.com/ostis-dev/kbe](https://github.com/ostis-dev/kbe) — this project is
> a modernized fork of that repository. The upstream OSTIS project is the
> original source of KBE, the SCg semantic-graph editor and the GWF/SCS formats.
>
> **Fork maintainer:** [BlackPymer](https://github.com/BlackPymer)

A modernized fork of [ostis-dev/kbe](https://github.com/ostis-dev/kbe) — the
legacy OSTIS knowledge-base source editor. The original application is a Qt/C++
SCg (semantic code graph) editor: nodes, arrows, buses and contours, plus an SCS
text editor.

This fork keeps the file format and the editor model, but replaces the brittle
parts, refreshes the interface and adds a built-in, zero-configuration live
collaboration mode.

> **Status:** usable daily driver for `.gwf` and `.scs` documents on Linux,
> macOS and Windows (Qt 5.15; CMake build). The codebase is still the original
> architecture underneath — see `docs/ARCHITECTURE.md` for the honest list of
> remaining technical debt. Qt 6 is a planned follow-up (`Core5Compat` and a
> few deprecated APIs need to be replaced first).

---

## What changed

### Stability

* Fixed crashes when **re-linking arrows**: a dropped endpoint is snapped back
  instead of leaving a null/dangling endpoint behind. Every geometry method now
  validates its endpoints and point count.
* Fixed crashes on **bus extension**: inserting a bend point no longer makes
  arrows jump to another segment. Attached arrows preserve their exact
  geometric anchor.
* Moving a bus no longer drags its owner node (and every arrow attached to that
  node) down the canvas. Buses are resized with point handles / double-click.
* Fixed double-deletion of scene items when a tab is closed (the old
  `WA_DeleteOnClose` + manual `delete` combination).
* Fixed undo/redo ownership rules: the scene owns attached items; commands own
  only detached items. Closing a window with undo history no longer
  double-frees.
* Fixed null dereferences in GWF parsing, malformed type aliases, content
  viewers, clipboard paste, cloning and single-item context actions.
* Fixed unsaved-state and tab-close handling (`Close`, `Close others`,
  `Close all` now go through the same save prompt).

### Interface

* Light and dark themes, Fusion palette + application stylesheet, HiDPI-aware
  vector icons drawn in code.
* New welcome page with recent documents, one-click new/open/live actions and
  feature cards.
* Rounded tabs, flat toolbars, calmer dot grid, node shadows and selection
  glow, hover states.
* Per-document status strip: edit mode, live object counts and zoom.
* Appearance settings: theme, grid, display name.
* `View` menu: dark theme, grid, appearance settings. `Live` menu: start/join,
  copy invite link, stop session.

### Collaboration (new)

* **Cloud rooms** — host a room on the free KBE Cloud relay (`kbe-relay`) or
  browse active rooms and join with one click. No VPN or port forwarding.
* **Local sessions** remain available for LAN discovery (UDP beacon),
  Tailscale, custom HTTP servers and direct invite links.
* Startup update check with an in-app update prompt and a setting to disable
  update notifications.
* Live participant cursors with a bright per-person colour and a name badge;
  graph positions travel as scene coordinates, SCS carets as text offsets.
  Off-screen participants get an edge arrow and a dot on the minimap.
* Mixed SCG + SCS projects stay in sync: an SCS edit reaches the other
  participant's graph and SCS panel. Generated SCS includes per-node
  coordinate metadata so SCS edits do not move vertices.
* Stable UUIDs for every graph object, pointer-free JSON snapshots and a
  three-way merge on the host: concurrent edits of different objects do not
  overwrite each other; the last writer wins per object.
* Join by link (`kbe://join?...` or `http(s)://host/join?code=...`) or by
  entering the host address and party code.

See [docs/COLLABORATION.md](docs/COLLABORATION.md) for protocol details, free
hosting options and the recommended roadmap.

### Agents (MCP)

A dependency-free MCP bridge is included in `tools/kbe_mcp.py`. It joins an
existing KBE session as a participant and gives an agent tools for reading and
editing the graph (nodes, arrows, buses, contours). See
[docs/MCP.md](docs/MCP.md) for the client configuration and tool list.

---

## Build

### Quick start (Ubuntu 24.04, no root required)

```bash
./scripts/bootstrap_qt5_local.sh   # downloads Qt 5 headers/tools into .qt5/
./scripts/build.sh                 # configures + builds into build/
./scripts/run.sh                   # starts KBE Studio
```

`bootstrap_qt5_local.sh` uses `apt-get download` + `dpkg -x`; it does not modify
the system. If you already have `qtbase5-dev`, `libantlr3c-dev` and a C++17
compiler installed, simply run:

```bash
cmake -S sources -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build --parallel
./build/bin/kbe
```

### Manual configuration with the local kit

```bash
cmake -S sources -B build -G Ninja \
      -DCMAKE_PREFIX_PATH="$PWD/.qt5/usr" \
      -DANTLR3C_LIBRARY="$PWD/.qt5/usr/lib/x86_64-linux-gnu/libantlr3c.so" \
      -DANTLR3C_INCLUDE_DIR="$PWD/.qt5/usr/include"
cmake --build build --parallel
```

### Options

| Option | Default | Meaning |
| --- | --- | --- |
| `KBE_BUILD_SCS` | `ON` | Build the SCS text editor plugin (needs ANTLR 3 C runtime). |
| `KBE_BUILD_TESTS` | `ON` | Build headless regression tests. |

### Portable Linux package

```bash
./scripts/package_linux.sh
```

Creates `dist/KBE-Studio-0.7.5-linux-x86_64.zip` with the application, Qt
libraries/plugins and a `run-kbe.sh` launcher. The packaged `kbe` binary has
an `$ORIGIN/lib` RPATH, so it also runs directly. Packaging needs `patchelf`
(`sudo apt install patchelf`). Recipient platform: **Linux x86_64, Ubuntu
24.04+** (the binary is built against glibc 2.39). They only need to unzip
and run either:

```bash
./kbe
# or
./run-kbe.sh
```

### Portable Windows package

The Windows CI job produces
`dist/KBE-Studio-0.7.5-windows-x86_64.zip` (MSYS2 UCRT64, Qt 5.15). Unzip
and run `kbe.exe`; the archive bundles Qt, the platform/image plugins and the
MinGW runtime, so no separate Qt or MSYS2 installation is needed. The SCS
plugin is not included in the Windows build.

### Portable macOS package

The macOS CI job produces `KBE-Studio-0.7.5-macos-arm64.zip` and
`KBE-Studio-0.7.5-macos-x86_64.zip`. Unzip and open `KBE Studio.app`;
Qt frameworks and plugins are bundled with `macdeployqt`. The app is ad-hoc
signed. If Gatekeeper quarantines the download, use right-click → Open or
`xattr -dr com.apple.quarantine "KBE Studio.app"`.

### Auto-update

All archives ship `tools/kbe_update.py` and a launcher:

- Linux: `./update.sh --check` / `./update.sh --yes`
- Windows: `update.cmd --check` / `update.cmd --yes`
- macOS: `./update.command --check` / `./update.command --yes`

The updater compares the local build version with the rolling `latest`
release, downloads the matching platform ZIP, verifies the published SHA256
when available and swaps the installation folder. Official releases also
publish per-file SHA256 manifests, so small updates download only changed
files from the release ZIP and fall back to the full archive when needed.
KBE must be closed before the swap. Python 3.8+ is required; see
`docs/UPDATE.md`.

### SCS + SCG projects

Every SCg document can be edited together with its SCS source:

- the right-hand **SCS code** panel is toggled from the toolbar, `Edit` or
  `View → SCS code panel` (`Ctrl+Alt+S`);
- graph changes regenerate SCS and SCS edits update the graph in real time;
- a project saves `<name>.gwf` and `<name>.scs` together;
- opening either file imports the same project, including legacy GWFs without
  a sidecar;
- `File → New` offers **SCG + SCS project (two files)**;
- contours, nested contours and their geometry are represented in SCS using
  `kbe_contour` membership plus a small metadata comment.

See `docs/SCS.md` for the supported SCS subset and limitations.

### CI and releases

GitHub Actions ([build.yml](.github/workflows/build.yml)) runs on pull
requests, pushes to `main`, tags matching `v*` and manual dispatch.

| Build | Qt regression tests | Standalone SCS plugin |
| --- | --- | --- |
| Linux x86_64 (Ubuntu 24.04) | Yes | Yes |
| Windows x86_64 (MSYS2 UCRT64) | Yes | No |
| macOS x86_64 | Yes | No |
| macOS arm64 (cross-compiled) | Bundle checks only | No |

All four builds include the SCg editor with its SCS panel. The separate
text-editor plugin requires the ANTLR 3 C runtime. Pull requests build
artifacts without publishing a release. Pushes to `main` update the rolling
`latest` release and `v*` tags publish versioned releases.

### Tests

```bash
cd build
ctest --output-on-failure
# or run individually:
QT_QPA_PLATFORM=offscreen ./bin/kbe_tests
QT_QPA_PLATFORM=offscreen ./bin/collab_tests
QT_QPA_PLATFORM=offscreen ./bin/ui_tests
QT_QPA_PLATFORM=offscreen ./bin/live_tests
```

The suite covers bus-anchor preservation, detached-arrow gestures, JSON
round-trips, undo/redo ownership, the HTTP collaboration protocol and a full
two-document live-session exchange. If Python 3.8+ is available at configure
time, CTest also runs offline updater and MCP checks. Run those separately
from the repository root with `python3 -B tests/test_tools.py`.

---

## Using KBE Studio

* Double-click empty canvas — create a node.
* `1`/`2`/`3`/`4` — select / arrow / bus / contour mode.
* Drag arrow endpoint onto another node to re-link. Release over empty canvas
  to snap back safely.
* Select a bus or arrow, then drag point handles to reshape. Double-click a line
  to insert a bend point. Right-click → **Add bend point** /
  **Remove bend points**.
* `Ctrl + wheel` — zoom. Middle mouse — pan.
* `Ctrl + Shift + L` — live session. `Ctrl + S` — save.
* `Ctrl+N` / `Ctrl+O` / `Ctrl+Shift+S` — new / open / save as.

### Live session in 30 seconds

1. Open or create a `.gwf` document.
2. **Live → Start / join live session… → Start hosting**.
3. Press **Copy link** and send it to a colleague.
4. They open **Live → Join**, paste the link and their name, press **Join**.
5. Guests on the same network see the session in **Join → Sessions on
   this network** and can double-click it. For the internet, forward the TCP
   port shown in the dialog on your router or use a private VPN.

The invite page (`http://host:port/join?code=…`) contains the code and
step-by-step instructions, so the link also works when pasted into a chat.
The page also offers an **Open in KBE Studio** button (`kbe://join?…`). To make
that link work from a browser, run once:

```bash
./scripts/install-desktop.sh
```

This registers KBE as the XDG handler for `kbe://` links and adds a desktop
entry. It is optional; the HTTP page and manual host/code entry always work.

---

## Project layout

```
sources/
  kbe/                    application shell, plugins, themes, collaboration
    collaboration/        embedded HTTP host + polling client + UI
    interfaces/           plugin/editor contracts and vector icon painter
  plugins/scg/            semantic graph editor (scene, commands, GWF I/O)
  plugins/scs/            SCS text editor (ANTLR parser)
  tests/                  headless + UI + live-session tests
scripts/                  local Qt kit, build, run
docs/                     user guide, architecture, collaboration design
example/                  sample ontologies
```

The build produces `build/bin/kbe`, `build/bin/plugins/scg.so` and (when
enabled) `build/bin/plugins/scs.so`.

---

## License

The original project is distributed under the MIT license (`COPYING.MIT`);
individual legacy files still carry their original OSTIS/GPL headers. Keep the
original notices when redistributing.
