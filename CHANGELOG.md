# Changelog — KBE Studio fork

## r15 — contour round-trip in SCS

### Added

* Contours (including nested contours) are now part of the SCS text:
  `kbe_contour` structure declarations plus membership edges.
* Contour geometry, colours, stable UUIDs and parent/child nesting are
  preserved through a `// kbe-contour ...` metadata comment.
* Regression tests for contour SCG → SCS → SCG round trips and for a real
  contour GWF saved as a paired `.gwf`/`.scs` project.

## r14 — SCS + SCG projects

### Added

* Right-hand SCS source panel for SCg documents with show/hide actions
  (`Ctrl+Shift+S`, toolbar, Edit menu and View menu).
* Real-time two-way conversion between the graph and SCS text.
* Paired `<name>.gwf` + `<name>.scs` projects: saving either file writes both;
  opening either file imports the same project.
* `File → New → SCG + SCS project (two files)`.
* Import of legacy GWF files into SCS and back, including bus arrows (mapped
  through their owner node) and preservation of contours/buses in the GWF.
* Contours are represented in SCS as `kbe_contour` structures with membership
  edges; geometry, colours, nesting and stable UUIDs are preserved through a
  metadata comment.
* Converter unit tests and a UI test covering SCS editing, paired save/load,
  legacy GWF import, panel visibility and bus round trips.

## r13 — bugfixes and macOS builds

### Added

* macOS arm64 and x86_64 CI builds, self-contained `.app` bundles, ad-hoc
  signing, Gatekeeper instructions, and the auto-updater for macOS.
* Regression tests for grid phase stability, nested contour serialization and
  KBE 0.4 identifier positions.

### Fixed

* Grid jitter while nodes/contours move: grid lines are now anchored to the
  scene origin instead of the fractional exposed rectangle.
* Contour contents disappearing in live sessions: collaboration snapshots now
  serialize child objects and their parent contour instead of skipping them.
* Old `.gwf` identifiers overlapping: restored KBE 0.4 `Left`/`Right`
  identifier positions (`idtf_pos=4/5`).
* Nested contours and their nodes are preserved through live-state round trips.
* macOS libc++ build (`std::auto_ptr` removed).

## 0.5.0 — modernization & live collaboration release

### Added

* CMake/Qt 5.15 build (Qt 6 detection), local Qt kit bootstrap script.
* Light/dark theme, shared stylesheet, HiDPI vector icons.
* Welcome page with recent documents and one-click actions.
* Per-document status strip (mode, object counts, zoom).
* Live collaboration: host device is the server (embedded HTTP), polling
  client, UDP LAN discovery, invite page, three-way object merge, `kbe://`
  links, optional XDG handler install script.
* Stable object UUIDs persisted in GWF (`uid` attribute).
* Pointer-free JSON document snapshots (`SCgScene::serializeState/applyState`).
* Appearance settings (theme, grid, display name).
* Headless regression tests, QTest gesture tests and end-to-end live tests.
* Context-menu actions “Add bend point” / “Remove bend points”.
* Legacy GWF compatibility: four-part node aliases (`node/const/perm/struct`,
  `node/const/perm/general`, …), `pair/.../membership`, `contour/const/perm`
  and unknown/empty type aliases are accepted and preserved on save.
* Toolbar icons aligned on one optical axis; ontology rendering restored:
  blue identifiers, classic `#` class glyph, clean outlines without a paint
  trail when vertices are dragged.
* Documentation: README, architecture, collaboration design.

### Fixed

* Crash when re-linking arrows and releasing the endpoint over empty canvas.
* Arrows jumping to another segment when a bus/arrow bend point is inserted.
* Paint trail left behind when dragging a node (shadow/selection glow was
  outside the item's invalidation rect).
* Bus dragging moving its owner node and all of its arrows.
* Double deletion of tabs on close (`WA_DeleteOnClose` + manual delete).
* Double deletion / use-after-free of scene items when closing with undo
  history.
* Null dereferences in GWF parsing, malformed type aliases, empty content,
  clipboard paste, clone mode, context actions and point geometry.
* “Close all / Close others” bypassing the save prompt.
* Save/Save As path handling and empty-extension assertions.
* Plugin loader trying to load non-library files (`*.json`).
* Missing bitmap cursor warnings.
* SCS plugin build against ANTLR 3.4 and Qt 5.

### Changed

* Buses are resized through point handles (no whole-item dragging).
* Toolbar/context icons are theme-aware vector icons.
* Status and error messages are shown in the main status bar instead of silent
  failures.
