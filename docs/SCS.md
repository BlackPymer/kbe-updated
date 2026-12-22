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
- type keynodes for the full KBE alphabet: `sc_node`, `sc_node_class`,
  `sc_node_superclass`, `sc_node_role_relation`, `sc_node_norole_relation`,
  `sc_node_struct`, `sc_node_tuple`, `sc_node_terminal`, plus the KBE
  extensions `sc_node_temp_*`, `sc_node_var_*`, `sc_node_var_temp_*`,
  `sc_node_meta_*`, `sc_node_meta_temp_*` and `sc_node_not_define`.
  Legacy spellings such as `sc_node_material` / `sc_node_abstract` are still
  accepted and normalised to the canonical KBE aliases.

An arrow whose endpoint is another arrow is attached to the middle of that
arrow, as in the OSTIS SCg notation, rather than to its first or last point.

## Full SCg type alphabet

KBE 0.7 restores the complete OSTIS SCg type set.  Node types are
`node/{const,var,meta}/{perm,temp}/{general,group,relation,role,struct,super_group,terminal,tuple}`
plus `node/-/-/not_define`; pair types are the common/no-orientation pairs
`pair/{const,var,meta}/-/perm|temp/{orient,noorien}`, the membership pairs
`pair/{const,var,meta}/{pos,neg,fuz}/perm|temp/orient/membership` and the
constancy-unknown core pairs `pair/-/-/-/{orient,noorient}`.  Contours use
`contour/{const,var}/{perm,temp}`.

Node types are written with these SCS keynodes:

| SCg alias | SCS keynode |
| --- | --- |
| `node/const/perm/general` | `sc_node` |
| `node/const/perm/group` | `sc_node_class` |
| `node/const/perm/super_group` | `sc_node_superclass` |
| `node/const/perm/role` | `sc_node_role_relation` |
| `node/const/perm/relation` | `sc_node_norole_relation` |
| `node/const/perm/struct` | `sc_node_struct` |
| `node/const/perm/tuple` | `sc_node_tuple` |
| `node/const/perm/terminal` | `sc_node_terminal` |
| `node/const/temp/<kind>` | `sc_node_temp_<keynode>` |
| `node/var/perm/<kind>` | `sc_node_var_<keynode>` |
| `node/var/temp/<kind>` | `sc_node_var_temp_<keynode>` |
| `node/meta/perm/<kind>` | `sc_node_meta_<keynode>` |
| `node/meta/temp/<kind>` | `sc_node_meta_temp_<keynode>` |
| `node/-/-/not_define` | `sc_node_not_define` |

`<keynode>` is the const/perm keynode from the table above (`class`,
`superclass`, `role_relation`, `norole_relation`, `struct`, `tuple`,
`terminal`).  Legacy three-part aliases (`node/const/group`,
`node/const/material`, ...) and legacy keynodes (`sc_node_material`,
`sc_node_abstract`) are still read and normalised to the canonical alias.

Pairs use the OSTIS connectors:

| SCg alias | SCS connector |
| --- | --- |
| `pair/{constancy}/-/perm/orient` | `=>` / `<=` |
| `pair/{constancy}/-/perm/noorien` | `<=>` |
| `pair/{constancy}/pos/perm/orient/membership` | `->` / `<-` |
| `pair/{constancy}/neg/perm/orient/membership` | `-|>` / `<|-` |
| `pair/{constancy}/fuz/perm/orient/membership` | `/>` / `</` |
| `pair/{constancy}/pos/temp/orient/membership` | `..>` / `<..` |
| `pair/{constancy}/neg/temp/orient/membership` | `..|>` / `<|..` |
| `pair/{constancy}/fuz/temp/orient/membership` | `../>` / `</..` |

Variable pairs use the `_` prefix/suffix on the connector (`_->`, `_=>`,
`<-_`).  Types that have no dedicated connector (meta constancy, temporary
common arcs and the constancy-unknown core pairs) keep the closest OSTIS
connector and store the exact type in `kbe-pair type=...` inside the same
inline comment:

```text
a => b;; // kbe-coords 100,100;400,100 kbe-arrow 100,100;400,100 type=pair/meta/-/perm/orient
```


## Stable nodes and duplicate identifiers

SCS treats repeated identifiers as one node, while an SCg graph can contain
several nodes with the same visible label, unnamed content nodes, or labels
with punctuation/whitespace.  Named nodes get readable SCS tokens: simple
unique identifiers are written verbatim, and labels with spaces/punctuation
are turned into readable tokens such as `bank_account` (a numeric suffix is
added on collisions).  These tokens are used everywhere, including contour
membership and compound edge expressions, so vertex names stay recognisable.

The generated document starts with real SCS sentences and has no leading
metadata block and no `kbe-node` comments.  Existing projects keep their
original SCS identifiers: when a project already has a `.scs` sidecar, label
to identifier pairs from `=> nrel_main_idtf: [label]` are reused, so
`concept_bank_account` stays `concept_bank_account` instead of being replaced
by an opaque generated name.  Every generated statement carries only an
inline `// kbe-coords x,y;...` comment listing the coordinates of its vertices
in textual order:

```text
bank_account <- sc_node_class;; // kbe-coords 240,160
apple -> pear;; // kbe-coords 240,260;480,220
```

The inline comment is an ordinary SCS line comment ignored by OSTIS, so the
file remains a valid SCS document.  Coordinates are read back on import from
these comments.  Editing any coordinate occurrence moves the corresponding
vertex, and changing it back restores the exact original layout.  Legacy
project files whose sidecar starts with the old `// kbe-contours-managed` /
`// kbe-node` metadata block are regenerated cleanly from the graph when
opened, and legacy metadata comments are still accepted by the parser.

Arrow geometry is written at the end of the same inline comment.  A single
arrow on a line uses `kbe-arrow` with its full polyline (start, every bend,
end); lines with nested/compound arrows use `kbe-arrows` with geometries
separated by `|`.  Arrows attached to another arrow or bus also store their
attachment fraction (`bdot`/`edot`):

```text
a -> b;; // kbe-coords 100,100;400,100 kbe-arrow 100,100;400,100
a -> b;; // kbe-coords 100,100;400,100 kbe-arrow 100,100;220,40;300,150;400,100
c -> (a -> b);; // kbe-coords 250,300;100,100;400,100 kbe-arrows 100,100;220,40;400,100 | 250,300;250,100 edots=0,0.5
```

Editing bend coordinates in `kbe-arrow`/`kbe-arrows` moves the arrow; reverting
the edit restores the exact shape.  Moving the text cursor onto a vertex
coordinate inside `// kbe-coords` highlights the matching vertex in the graph
and the corresponding token in the line.  Moving it onto an arrow coordinate
inside `kbe-arrow` / `kbe-arrows` selects and reveals the matching arrow on
the canvas (statements can mention three or more objects, e.g. an edge with an
attribute).

## Contours

SCg contours are represented as structure-like elements with membership
edges for their nodes and nested contours:

```text
zone <- kbe_contour;; // kbe-coords 208,-441 kbe-contour points=x,y;x,y;... color=#aarrggbb back=#aarrggbb uid=<uuid>
zone -> child_node;; // kbe-coords 208,-441;120,90
zone -> inner_zone;; // kbe-coords 208,-441;180,-100
```

The contour geometry, colours and stable UUID are stored inline in the
contour declaration comment.  `kbe_contour` is a KBE extension keynode; other
SCS tools can treat it as an ordinary type node.  Arrows are emitted once in
their own sentence (or as an `@alias` when a compound edge is shared), and
their contour membership is restored geometrically on import, so nested
contours and their children survive a round trip without duplicating arrow
expressions.  Documents containing contour declarations are treated as
contour-managed, which lets KBE remove contours deleted from the SCS text.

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
