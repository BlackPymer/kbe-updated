# Changelog — KBE Studio fork

## 0.7.5 — safer saves, validated updater and incremental updates

### Added

* Incremental auto-updates: release archives are published with a per-file
  SHA256 manifest (`*.manifest.json`).  The updater downloads only changed,
  added or removed files from the release ZIP using HTTP Range requests,
  verifies every file hash, and falls back to the full archive if a range
  download is unavailable or too many files changed.
* The installed `.kbe-manifest.json` lets subsequent updates clean up files
  removed by newer versions while preserving user documents.

### Fixed

* Unsaved SCS edits are now protected: formatting-only changes mark the
  project dirty, pending debounced edits are flushed before saving, and a
  cancelled or failed save no longer closes the tab.
* GWF, SCS sidecar and standalone SCS saves are staged atomically with
  `QSaveFile`.
* The SCS panel shortcut is `Ctrl+Alt+S` to avoid colliding with Save As
  (`Ctrl+Shift+S`).
* Version ordering compares major/minor/patch numbers correctly.
* Updater validates the platform/layout and `build-info.json` of packages,
  verifies offline ZIP checksums, and supports `--check`, `--dry-run` and
  explicit offline rollback.
* MCP object deletion removes transitive pairs/buses safely (including
  cycles), and patching a newly added UID no longer creates duplicates.

## 0.7.4 — stable macOS release and Not defined nodes

### Fixed

* `node/-/-/not_define` is parsed as a four-part alias again (the permanent
  field is `-`, not `perm`), so Not defined vertices are painted and remain
  visible in light and dark themes, survive GWF save/load and round-trip
  through SCS (`sc_node_not_define`).
* Fixed a use-after-free/double-delete crash when applying SCS edits after a
  delete was undone (clearing the graph undo history could destroy objects
  already removed by the SCS converter).
* Temporary pair/contour dialogs keep readable labels; type picker icons and
  labels follow light/dark themes.

### macOS

* Both `macos-arm64` and `macos-x86_64` archives are built and smoke-tested in
  CI again; the arm64 job now uses the current macOS runner image with a
  matching Qt 5 bottle.
* The packaged `.app` verifies its architecture and bundled dependencies, and
  the in-app/CLI updater replaces the app bundle safely.

## 0.7.3 — full SCg type alphabet

### Added

* Restored the complete original KBE type alphabet for vertices, arrows and
  contours: 49 node types (`const`/`var`/`meta` × `perm`/`temp` ×
  `general`/`group`/`relation`/`role`/`struct`/`super_group`/`terminal`/`tuple`
  plus `not_define`), 32 arrow types (common oriented/undirected, membership
  positive/negative/fuzzy, temporary variants and constancy-unknown core
  pairs) and 4 contour types.
* The type picker now shows the original grouped layout with hotkeys
  (`C`, `V`, `M`, `Q`, `W`, `N`, `X`), original icons and the original visual
  style for temporary/meta nodes and arrows.
* GWF files keep the exact type alias, and legacy 0.3/0.4 spellings
  (`node/const/material`, `arc/const/pos`, `pair/const/synonym`, ...) are
  normalised to the canonical 0.7 aliases on load.
* SCS round trip now understands the full alphabet with OSTIS type keynodes
  (`sc_node_class`, `sc_node_superclass`, `sc_node_terminal`, ...) and KBE
  extensions for variable/temporary/meta nodes, while legacy keynodes remain
  accepted.

## 0.7.2 — field-level collaborative merge and reliable live updates

### Fixed

* Live sessions now merge concurrent edits instead of overwriting each other.
  Clients publish field-level patches (`POST /patch`) that are applied to the
  current document, so three or more participants can edit different objects
  or different fields of the same object simultaneously without losing
  changes.  On the same field the last writer wins; deletions win over
  concurrent updates to the deleted object; additions and removals are
  preserved.  Legacy full-snapshot uploads are still supported and merged
  field-by-field.
* Fixed participants silently missing remote document updates while their
  cursors kept moving.  A client no longer marks a server revision as seen
  when it skipped the snapshot because of a pending or deferred local change:
  it merges its local edits onto the fetched state, uploads the remaining
  patch and keeps the latest revision.  The host/relay now stores the merged
  state (not the peer's stale upload) as the peer baseline.
* Collaboration HTTP requests (document poll, upload and cursor) now time out
  and retry instead of hanging forever and blocking document sync while cursor
  traffic continued.  Stale mouse-press/drawing interaction flags are cleared
  when the window loses focus or after a lost mouse release, and polling
  resumes as soon as the interaction ends.
* Deferred remote states now carry the editor baseline they were merged
  against, so local edits made during a drag, arrow/contour drawing, modal
  dialog or SCS debounce survive multiple intervening host revisions.

### Added

* Shared C++ snapshot/patch helpers (`collabstate.h/.cpp`) used by the embedded
  host and HTTP client, with deterministic field diff/apply and three-way
  merge.
* Cloud relay (`BlackPymer/kbe-server`) now exposes `POST /patch` and uses the
  same field-level merge; smoke/unit tests cover patch validation, concurrent
  field edits, additions, deletions and no-op patches.
* Regression tests for three participants editing different objects, two
  participants editing different fields of one object, repeated concurrent
  edits, deferred multi-revision updates and recovery from a hung poll.

## 0.7.1 — locked rooms, contour fixes and relay quota resilience

### Added

* Room password UX: the host form now has a **Locked (require password)**
  checkbox; the password field is enabled only while it is checked.  An
  unchecked/cleared password leaves the room open.  While hosting, toggling the
  checkbox or editing the password updates the cloud relay (`POST
  /rooms/password`) or local server live, so a locked room can be unlocked
  without recreating it.
* Cloud rooms expose `locked` in the room list and show a lock marker; wrong
  or missing passwords return clear errors.

### Fixed

* Contours no longer intercept clicks inside their area: only the outline and
  point handles are interactive, and contours are drawn below buses, arrows
  and nodes so objects inside stay selectable and visible.
* Removed visually ambiguous `Q` from generated room codes (alongside `O`)
  and gave the party-code field a proper monospace font/height so characters
  cannot be clipped into each other.
* Cloud relay now survives Cloudflare Durable Objects free-tier row-write
  quota exhaustion: presence/cursors/baselines stay in memory, polling does
  not write SQLite, and active rooms keep working even before quota resets.

## 0.7.0 — cloud rooms, layout-safe SCS and in-app updates

### Added

* Every generated SCS sentence now carries only an inline `// kbe-coords ...`
  comment with its vertex coordinates; coordinates are read back on import,
  so ordinary SCS edits (including edit-and-revert) keep the exact layout.
  Leading `// kbe-contours-managed` / `// kbe-node` metadata blocks are gone,
  and opening a project with a legacy metadata sidecar regenerates it cleanly.
  Named vertices keep readable tokens (and existing `.scs` projects preserve
  original identifiers such as `concept_bank_account` via `nrel_main_idtf`
  labels) instead of opaque `kbe_node_*` ids; contours stay readable and
  compound edges are emitted once (using `@alias` for shared inner edges).
* Placing the SCS cursor on a coordinate inside `// kbe-coords` highlights
  the corresponding object on the canvas and the related token in the SCS
  line, including statements that mention three or more objects.  Hovering
  coordinates inside `kbe-arrow` / `kbe-arrows` selects the matching arrow on
  the canvas.
* Arrow geometry (including bent arrows and attachments to other arrows or
  buses) is stored inline: `kbe-arrow p1;p2;...` for a single arrow and
  `kbe-arrows ... | ...` for lines with nested arrows, with optional
  `bdot`/`edot` attachment fractions.  Editing a bend coordinate moves the
  arrow and reverting restores the exact shape.
* Windows portable builds now ship the OpenSSL runtime DLLs required by Qt 5,
  fixing `TLS initialization failed` when joining KBE Cloud rooms.
* The Python MCP bridge now sends a KBE user agent so Cloudflare does not
  reject cloud-room HTTP requests with error 1010.
* Startup update check with a dialog offering to update, plus a
  "Don't notify me about updates" checkbox and a Help → Check for updates
  action.  The updater script accepts `--wait-pid`, `--progress-file` and
  `--log-file` so the in-app update can download, install and restart KBE.
  The update dialog now shows a live progress bar with downloaded percentage
  and byte counts, then verification, extraction and installation stages.
* Cloud rooms backed by the separate `BlackPymer/kbe-server` Cloudflare
  Worker + Durable Objects relay (`https://kbe-relay.g39palchevski.workers.dev`).
  The Live dialog has **Join cloud room** with a live room list and a
  **Local sessions** section for LAN/Tailscale/HTTP links; hosting can use
  either the cloud relay or a direct local server.
* Settings now expose the cloud relay URL and a "Notify me about new versions"
  toggle.

### Fixed

* Editing SCS code no longer scatters or merges vertices: duplicate
  identifiers, unnamed/content nodes, padded or punctuated identifiers keep
  their UUIDs, positions, type and content.  Isolated default nodes are
  emitted as `sc_node` so they are not dropped.
* Arrows attached to buses or using legacy `.../orient/membership` pair
  types are now matched by normalized arrow operation, so editing a
  coordinate in the SCS no longer recreates them as straight lines from the
  owner node.  Their bus attachment and full geometry survive apply/revert.
* Changing a node or arrow in a live session no longer crashes:
  collaboration snapshots are deferred while the mouse is held, during
  drawing, while a modal dialog or context menu is open, and while an SCS
  text edit is waiting for its conversion debounce; the merged state is
  applied after the interaction finishes, so simultaneous arrow geometry
  changes and SCS edits converge without dropping either side.
* Host edits are merged and applied outside `QUndoStack::indexChanged`, so a
  pending remote change can no longer rebuild the scene while a command is
  being pushed.  Guest edits made during a host gesture are preserved.
* Context-menu actions and dialogs resolve their target object by stable UUID
  after nested event loops, avoiding stale item pointers after a scene rebuild.
* `SCgScene::applyState` deletes top-level items safely and restores chained
  (arrow-to-arrow) pairs regardless of UUID ordering; closing an editor with
  undo history no longer fires collaboration callbacks during teardown.
* Live participant cursors no longer jump between sparse updates: pointers are
  sent/polled more often (100 ms / 200 ms) and remote graph, minimap and SCS
  carets are interpolated in the UI with a smooth critically damped spring.

## 0.6.4 — nested contour hierarchy repair

### Fixed

* GWF files whose explicit contour parents contradict the drawn shapes are
  normalised geometrically on load.  Moving any nested contour now moves its
  own vertices, instead of clicking/selecting an overlapping outer contour.
* The same geometric normalisation is applied after SCS import and remote
  collaboration snapshots.

## 0.6.3 — dark-theme readability and parallel contour drawing

### Fixed

* Selected identifiers now switch to the selected text colour when the node
  is selected (the colour change previously only happened on theme reload).
* Common/binary arrows use the canvas background for their inner stroke
  instead of hard-coded white, so they no longer become solid white blocks in
  the dark theme.
* Remote collaboration snapshots are deferred while the local user is drawing
  a contour, arrow or bus.  Parallel contour creation no longer cancels the
  gesture; host-side changes are merged into the latest remote state when the
  drawing finishes.

## 0.6.2 — auto-updater migration and same-version rebuilds

### Fixed

* Cursor colours no longer use pale yellow; the palette is curated for both
  light and dark themes, badges pick their text colour by luminance and
  arrows/carets get a theme-aware outline.
* Auto-updating from r15 and older installations. Those releases shipped an
  updater that only recognised `KBE-Studio-<version>-rNN-<platform>.zip`
  asset names; the rolling `latest` release now includes temporary `-r0-`
  bridge copies for 0.6.x so those installations can migrate once. Normal
  0.6.x updaters prefer the regular names.
* The updater now also compares the build commit when the version is
  unchanged, so a rebuilt release with the same version is still offered.
* Grid alignment no longer hides the configured canvas grid and only snaps
  nodes; arrows keep their bend points and follow the nodes instead of
  dragging entire fragments away.
* Pressing Enter to create a blank SCS line no longer re-applies the whole
  document and does not recreate anonymous nodes at default positions.
* Closing a document after stopping a live session no longer leaves the Live
  dialog or main window with a dangling editor pointer, which could crash on
  the next Live action or on exit.

## 0.6.1 — off-screen participant cursors

### Added

* When another participant's cursor is outside the visible part of the
  canvas, an arrow is drawn on the matching viewport edge, pointing towards
  the cursor and labelled with the participant's name.
* Remote participant cursors are marked with coloured dots on the minimap,
  including cursors outside the current view. Points outside the scene are
  clamped to the minimap edge instead of disappearing.

## 0.6.0 — live cursors for online sessions

### Added

* Participant cursors in live sessions. Each participant receives a stable
  bright colour assigned by the host, and the cursor is drawn with the
  participant's name underneath.
* Graph pointer positions are converted to KBE scene coordinates before they
  are transmitted, so cursors remain correct at any zoom or scroll offset.
* The SCS source panel shows remote participants' text carets with the same
  colour and name badge.
* SCS edits are synchronised in mixed SCG + SCS projects: an edit in either
  panel reaches the graph and the other participant's SCS panel.
* Protocol support for `POST /cursor`, cursor state in `/state` responses,
  stale-cursor expiry and automatic fallback for older hosts.

### Fixed

* Collaboration participants no longer produce a storm of participant-change
  events on every pointer update.

## 0.5.1 — SCS notation, identifiers and updater polish

### Added

* OSTIS row/column notation for SCS identifiers: `*` (non-role relation),
  `'` (role relation) and `^` (parameter/class) now select the matching node
  type, and `=>` (common arc) is kept distinct from `->` (membership arc).
* Arrows that point at another arrow now attach to its middle instead of an
  endpoint, matching the OSTIS SCg notation.
* Regression tests for the edge-kind round trip, suffix type inference,
  arrow-to-arrow attachment and incremental SCS typing.

### Fixed

* Blue identifier trails left behind while dragging nodes or identifiers.
* A crash that could occur when typing an SCS triple with an anonymous
  object into an existing document.
* The version label no longer contains an `rNN` build revision; releases are
  plain `0.5.1`, `0.5.2`, ... and the updater compares those versions.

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
