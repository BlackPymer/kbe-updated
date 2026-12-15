# SCS source and SCG graph

KBE can keep an SCG graph and its SCS text side by side.  The graph is edited
on the left, the SCS source is shown on the right, and changes are converted
in both directions after a short pause.

## Files

A project uses two files with the same base name:

```text
bank.gwf   — graph geometry, contours, buses, identifiers
bank.scs   — textual SC-code of the same graph
```

The SCS sidecar is created automatically when a GWF is saved.  Saving either
file writes both.  Opening either file opens the same project:

- opening `bank.gwf` loads the graph and pairs/loads `bank.scs`;
- opening `bank.scs` imports the SCS into the graph and pairs `bank.gwf`;
- opening a legacy GWF without a sidecar generates the SCS text from the graph.

## New project

`File → New` lists **SCG + SCS project (two files)**.  It creates a normal SCg
editor with the SCS panel visible.  On the first save both files are written.

The panel can be shown/hidden with the **SCS** toolbar button, the Edit menu,
or `View → SCS code panel` (`Ctrl+Shift+S`).

## Real-time conversion

- Graph edits (nodes, arrows, types, content, movement) regenerate the SCS
  text in the panel.
- SCS edits are parsed after 300 ms and applied to the graph.  Parse errors
  are displayed in the panel header and do not destroy the graph.
- Existing node positions and pair bend points are preserved when possible;
  new nodes are placed on a small grid.
- Contours and buses are kept in the GWF even though SCS has no direct syntax
  for them.  Bus arrows are represented through their owner node in SCS and
  are mapped back to the bus when the project is round-tripped.

## Supported SCS subset

The converter understands the practical part of SCS used by graph editors:

- level 1: `subject | predicate | object;;`
- level 2 connectors, keeping the OSTIS distinction between them:
  - `=>` / `<=` — common oriented arc;
  - `->` / `<-` — positive permanent membership arc;
  - `<=>` — undirected common edge;
  - `..>` (`~>`, `%>`), `-|>`, `..|>`, `/>` and their reversed forms for
    temporal, negative and fuzzy arcs;
  - `_` prefix/suffix for variable arcs, e.g. `_=>`, `_->`, `<-_`;
- identifier suffixes from the OSTIS notation: `relation*` (non-role
  relation), `role'` (role relation) and `parameter^` (parameter/class of
  classes);
- level 3 attributes: `a -> c: b;;` and `::`;
- level 4 continuation: `a -> b; <- c; -> d;;`;
- aliases `@name = (...)`, `[text]` link content and `"file://..."`;
- type keynodes (`sc_node_class`, `sc_node_material`, `sc_node_struct`,
  `sc_node_tuple`, `sc_node_abstract`, `sc_node_role_relation`,
  `sc_node_non_role_relation`, ...).

An arrow whose endpoint is another arrow is attached to the middle of that
arrow, as in the OSTIS SCg notation, rather than to its first or last point.

## Stable nodes and duplicate identifiers

SCS treats repeated identifiers as one node, while an SCg graph can contain
several nodes with the same visible label, unnamed content nodes, or labels
with punctuation/whitespace.  To keep those nodes distinct across edits the
generator gives them synthetic tokens (`kbe_node_<uid>`) and emits a metadata
comment:

```text
// kbe-node kbe_node_1a2b3c4d uid=<uuid> idtf=... type=... content=...
```

The comment preserves the original identifier, type, UUID and content, so
editing SCS text updates the existing graph objects in place instead of
deleting and recreating them at default positions.  Ordinary unique
identifiers are still written verbatim, and default nodes are declared with
`node <- sc_node;;` so isolated vertices are not lost.

Every node has such a metadata comment with its scene coordinates and
identifier position, and every generated statement carries an inline
`// kbe-coords x,y;...` comment listing the coordinates of its vertices:

```text
// kbe-node apple uid=<uuid> idtf=apple type=node%2Fconst%2Fmaterial x=240 y=160 idtf_pos=0
apple <- sc_node_material;; // kbe-coords 240,160
apple -> pear;; // kbe-coords 240,160;480,220
```

Both comment forms are ordinary SCS line comments, ignored by OSTIS, so the
file remains a valid SCS document.  KBE reads the `// kbe-node` coordinates
back during import, which keeps the layout stable across any SCS edit.

In the SCS editor, moving the text cursor onto one coordinate pair inside a
`// kbe-coords` comment highlights the matching vertex in the graph and
highlights the corresponding token in the statement line (statements can
mention three or more objects, e.g. an edge with an attribute).

## Contours

SCg contours are represented as structure-like elements with membership
edges:

```text
kbe_contour_1a2b3c4d <- kbe_contour;;
kbe_contour_1a2b3c4d -> child_node;;
kbe_contour_1a2b3c4d -> another_child;;
```

`kbe_contour` is a KBE extension keynode; other SCS tools can treat it as an
ordinary type node.  The generator also emits two comments before each
contour:

```text
// kbe-contours-managed
// kbe-contour <id> points=x,y;x,y;... color=#aarrggbb back=#aarrggbb uid=<uuid>
```

The comments preserve the exact contour geometry, colours and stable UUID;
nested contours and their parent/child relations survive a round trip.  The
`kbe-contours-managed` marker lets KBE remove contours deleted from the SCS
text; an external SCS without the marker leaves existing contours alone.

Buses still have no direct SCS syntax: their arrows are emitted through the
owner node and mapped back to the original bus when the project is round-tripped.

Advanced SCS constructs (nested `(* ... *)` internal sentences, `[* ... *]`
structures, `{ ... }` set aliases and arbitrary numeric content syntax) are
not required for the graph round trip and may be normalised or ignored.

## Limitations

- Pair identifiers are not emitted by the generator; pair endpoints/type are
  preserved.
- Large graphs regenerate the whole text; this is intentional and keeps the
  two views deterministic.
