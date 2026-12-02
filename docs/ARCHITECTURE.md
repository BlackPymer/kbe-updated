# KBE Studio architecture notes

This is a short, honest map of the codebase after the modernization pass.
It is written for the next person who has to touch it (possibly future me).

## Layers

```
sources/kbe
  main.cpp                 QApplication, theme, CLI, screenshot mode
  mainwindow.*             tabs, menus, docks, welcome page, live-session glue
  extendedtabwidget.*      tab ownership + close/save flow
  pluginmanager.*          QPluginLoader, editor factories
  apptheme.*               light/dark palette + shared stylesheet
  collaboration/
    collabserver.*         embedded HTTP host + three-way snapshot merge
    collabclient.*         polling client
    collabdialog.*         host/join UI, cloudflared integration
  interfaces/
    plugininterface.h      plugin contract
    editorinterface.h      editor contract (load/save/serialize/theme/grid)
    iconpainter.h          header-only vector icons

sources/plugins/scg
  scgscene.*               QGraphicsScene, modes, undo-command factory
  scgnode/scgpair/scgbus/scgcontour
                           graph items
  scgpointobject.*         shared line geometry and attachment anchoring
  scgview.*                canvas, context menu, zoom, find
  scgwindow.*              editor UI, toolbar, dock widgets, status strip
  commands/                QUndoCommand implementations
  gwf/                     XML reader/writer
  modes/                   select/pair/bus/contour/insert/clone tools

sources/plugins/scs
  ANTLR-based SCS text editor (parser, highlighting, error table)
```

## Ownership rules (important)

The original code mixed scene ownership and command ownership, which produced
double frees on exit and after undo.

Rules now enforced:

1. **The scene owns every item that is currently in the scene.**
   `QGraphicsScene` deletes its items. Never `delete` an attached item from a
   command destructor.
2. **Commands own only detached items.** If a create/insert command is undone,
   the item is removed from the scene and the command becomes its owner. The
   destructor checks `object->scene() == nullptr` before deleting.
3. **Delete commands retain removed objects for undo.** Their destructor
   deletes only objects that are still detached, so closing a window with a
   populated undo stack is safe.
4. **Text/point handles are children of their graph item.** Deleting the graph
   item deletes the handles; never keep parentless handles around.
5. **Modes must be cleaned before a bulk scene replacement.**
   `SCgScene::applyState()` clears the current mode, the undo stack and then
   the scene.

`SCgWindow` destroys the undo stack **before** the view/scene; `MainWindow`
lets `QMainWindow`/`QStackedWidget` own the central widgets.

## Undo model

Every mutation goes through `QUndoCommand` subclasses created by `SCgScene`
factory methods (`createNodeCommand`, `changeIdtfCommand`, …). This is the
single choke point for:

* undo/redo,
* save-dirty state (`QUndoStack::isClean`),
* future operation logging / CRDT adapters.

`SCgScene::serializeState()` is deliberately independent of the undo stack: it
snapshots the current graph. `applyState()` rebuilds the graph from a snapshot
and clears undo history (remote state is a new document revision).

## Geometry and attachment anchoring

A pair stores its attachment to a begin/end object as a `dot` float: the sector
index plus a fraction (e.g. `1.5` = middle of segment 1). A bus/arrow may be an
endpoint of another arrow, so inserting a bend point shifts sector indices.

`SCgPointObject::setPoints()` now:

1. Captures the scene position of every attached arrow anchor **before**
   replacing the point vector.
2. Replaces the points.
3. Recomputes each arrow's dot from the captured anchor (`dotPos`).

This is what prevents “all arrows moved down” when a bus is extended.

`SCgBus` is no longer `ItemIsMovable`: dragging the body used to move the
owner node (and therefore every arrow attached to it). Resize the bus by
dragging its handles; add bend points by double-click or the context menu.

## Stable identity

`SCgObject` has a `QUuid`. It is written to `.gwf` as the optional `uid`
attribute (old files get a fresh one on load). GWF relationships still use the
legacy numeric `id`/`id_b`/`id_e` attributes for backward compatibility, but
collaboration snapshots use UUIDs only.

## Collaboration

The host device is the only server: `CollabServer` embeds an HTTP listener
and a UDP beacon (port 45454).  The beacon is a local-network broadcast only;
there is no cloud component.  Clients accept both a manual `host:port` and
discovery announcements.

The host is authoritative. Clients exchange full snapshots. The host performs
a three-way merge using each peer's last snapshot as a baseline:

* peer object changed relative to baseline → apply to host;
* host object unchanged by peer → keep host version;
* object present in baseline but missing from the peer → delete.

The merge is object-level, not field-level. See
[COLLABORATION.md](COLLABORATION.md) for the protocol and the CRDT roadmap.

## Build system

The old qmake/Qt4 build was replaced by CMake with `AUTOMOC`/`AUTOUIC`/
`AUTORCC`. Qt 5.15 is the current target; the CMake file also detects Qt 6
(`Core5Compat` is added when available). The bundled `depends/antlr3c` headers
are kept for reference; the SCS plugin links the system/local ANTLR 3 C
runtime.

## Known technical debt

* The document is still a `QGraphicsScene`, not a separate model. This makes
  headless operation and fine-grained CRDT integration harder than necessary.
* GWF relationships use pointer ids; only the new `uid` extension is stable.
* Collaboration transfers whole snapshots. Fine for tens/hundreds of objects;
  use Yjs/Automerge for large graphs or offline editing.
* No TLS in the embedded server; use a private tunnel or add TLS at the relay.
* Some legacy files still carry Qt4-era code style and GPL headers.
* SCS parser is generated C from an old ANTLR grammar; treat it as frozen.

## Testing strategy

* `kbe_tests` — scene-level regressions (bus anchors, detached arrows, JSON
  round-trip, undo ownership).
* `ui_tests` — real `QTest` mouse gesture: drag an arrow endpoint onto empty
  canvas and release.
* `collab_tests` — HTTP host, auth, merge, revision flow.
* `live_tests` — two real `SCgWindow`s, host + client, bidirectional edits.

Tests run offscreen and are suitable for CI (`ctest`).
