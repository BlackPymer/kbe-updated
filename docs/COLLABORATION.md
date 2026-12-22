# Live collaboration in KBE Studio

This document describes the built-in collaboration feature, the protocol, and
the realistic free options for making it work outside a LAN. It is intentionally
practical: the first section is what is implemented today, the rest is a menu
of approaches for the next iteration.

---

## 1. What is implemented

### Cloud rooms (KBE Cloud relay)

The default cloud relay is `https://kbe-relay.g39palchevski.workers.dev`
(source: [BlackPymer/kbe-server](https://github.com/BlackPymer/kbe-server)).
It is a Cloudflare Worker with SQLite-backed Durable Objects: a global
`Registry` tracks active rooms and one `Room` object holds state, per-peer
merge baselines, participants and cursors. Free-plan limits apply.

In the Live dialog:

- **Host a session** offers `KBE Cloud relay` (default) and
  `Local network / Tailscale` hosting modes. A cloud room is created with
  `POST /rooms`, then KBE joins it as a normal client and seeds the state.
- **Join cloud room** lists active rooms from `GET /rooms` (refreshed every
  4 seconds); select a room and press **Join** / double-click.
- **Local sessions** keeps LAN UDP discovery, manual invite links and
  Tailscale/HTTP addresses.
- The relay URL can be changed in Settings or with `KBE_CLOUD_RELAY`.

### Local session flow

1. Open a `.gwf` document.
2. **Live → Start / join live session… → Host a session → Local network / Tailscale → Start hosting**.
3. KBE starts an embedded HTTP server on a random port and generates a
   6-character party code.
4. **Copy link** produces `http://<lan-ip>:<port>/join?code=CODE`.
5. A guest opens the same dialog and either double-clicks the session in
   **Sessions on this network** (UDP discovery) or pastes the link/address
   and code, enters a display name and presses **Join**.
6. Every participant can edit. Changes are merged and broadcast.
7. Each participant gets a bright cursor colour and their name is shown next
   to the pointer. In SCG + SCS projects the same happens for text carets in
   the SCS panel. Cursors outside your view are indicated by an edge arrow
   and a coloured dot on the minimap.

### Architecture

```
┌────────────────────────── KBE host ──────────────────────────┐
│  SCgScene / QUndoStack                                       │
│      │ serializeState() / applyState()   (JSON, UUID based)  │
│  EditorInterface                                              │
│      │                                                       │
│  CollabServer (QTcpServer, HTTP/1.1)                         │
│   GET  /info?code=…                                          │
│   GET  /state?code=…&name=…&since=REV   → snapshot           │
│   POST /patch?code=…&name=…             ← changed fields     │
│   POST /state?code=…&name=…             ← full snapshot      │
│   POST /cursor?code=…&name=…            ← pointer position   │
│   GET  /join?code=…                     → HTML invite page   │
└──────────────────────────────────────────────────────────────┘
              ▲                         ▲
              │ HTTP polling            │ HTTP polling
      ┌───────┴────────┐        ┌───────┴────────┐
      │ CollabClient A │        │ CollabClient B │
      │ SCg document   │        │ SCg document   │
      └────────────────┘        └────────────────┘
```

Only `QTcpServer` / `QNetworkAccessManager` are used — no QtWebSockets module,
no external server, no account, no database. The host is authoritative.

### Document format

`SCgScene::serializeState()` produces a compact JSON document:

```json
{
  "format": "kbe-state",
  "version": 2,
  "objects": [
    {"uid":"…","kind":"node","type_alias":"node/const/perm/general",
     "idtf":"Sun","x":120,"y":80,"parent":"…","idtf_pos":0,
     "content":{"type":0,"mime":"","file":"","visible":false}},
    {"uid":"…","kind":"pair","type_alias":"pair/const/pos/perm/orient/membership",
     "begin":"…","end":"…","begin_dot":0.0,"end_dot":0.0,
     "points":[[120,80],[420,80]]},
    {"uid":"…","kind":"bus","owner":"…","points":[[120,100],[120,240]]},
    {"uid":"…","kind":"contour","points":[[…]],"color_back":"#66aaff88"}
  ]
}
```

* Object references use **stable UUIDs**, never raw pointers. UUIDs are also
  saved in `.gwf` as an optional `uid` attribute, so identity survives
  save/reload and can be used by future operation logs.
* Object order is sorted by UUID, so snapshots are byte-for-byte stable. This
  makes diffs deterministic and testable.

### Merge algorithm

Live clients publish **field-level patches** relative to the last state they
received from the host:

```json
{"format":"kbe-patch","version":1,
 "added":[{"uid":"…", ...}],
 "updated":[{"uid":"…","set":{"y":120},"unset":["parent"]}],
 "deleted":["…"]}
```

The host applies a patch to its current document:

1. Delete the listed object ids (a deletion also wins over a concurrent update
   to the same object; updating an object that no longer exists is ignored).
2. Insert the added objects.
3. For every update entry, copy only the listed fields (`set`) or remove the
   listed keys (`unset`) from the current object.
4. Apply the merged snapshot to the host editor, bump the revision and return
   the merged document in the patch response.

Concurrent edits of different objects and different fields of one object are
preserved automatically. On the same field the patch that arrives last wins.
Legacy clients that still publish full snapshots are merged field-by-field
using their last acknowledged snapshot as a baseline.

There is still no CRDT and no offline branch merge — see the roadmap.

### Transport details

* Local sessions use KBE's embedded HTTP host directly. Cloud rooms use the
  built-in KBE Cloud Worker relay (`kbe-server`) so guests only need a room
  invite link; the host's document is uploaded to that relay for the session.
* UDP discovery beacon on port `45454` (broadcast, local network only) lets
  guests find sessions without typing an IP. The party code is included in
  the beacon; disable discovery by not using public networks if that matters.
* HTTP/1.1, one request per connection (`Connection: close`). Works through
  HTTP proxies; no WebSocket module required.
* Polling every 200 ms (`GET /state?since=REV`). A request returns
  `{"unchanged":true}` when the revision did not change, so idle traffic is
  tiny.
* Publishing is debounced by 180 ms (`POST /patch`), so a local edit transfers
  only the fields that changed.
* Pointer updates use `POST /cursor` every 100 ms while moving and are included
  in every `/state` and `/cursor` response. Graph coordinates are scene
  coordinates, not screen pixels, so each participant can zoom independently.
  In the SCS panel the cursor is a text position instead. Remote cursors are
  interpolated with a critically damped spring in the UI, so updates are
  smooth and non-linear instead of teleporting between packets. The host
  assigns each participant a stable bright colour and expires cursors after
  6 seconds without updates.
* The SCS text is regenerated from the merged graph on every participant, so
  an SCS edit made by one participant is visible in the other participant's
  SCS panel as well as in the graph.
* Authentication is the party code in the query string. There are no accounts.
* The server is single-threaded (Qt event loop), which is fine for a handful
  of editors. Snapshots, not commands, are transferred, so payload size grows
  with the graph (a few hundred KB for very large graphs).

### Security and privacy

* **No TLS** in the embedded server. LAN traffic is plain HTTP. Use it on a
  trusted network, or put it behind a private tunnel (Tailscale) / Cloudflare
  HTTPS tunnel.
* Anyone with the code (or seeing a public cloud room in the room list) can
  read and edit. Cloud rooms are listed publicly on the relay while active.
  This is a “party” model, not enterprise access control.
* The invite page reveals the party code by design.
* Cloudflare Quick Tunnels terminate TLS at Cloudflare; Cloudflare can see the
  plaintext. Do not use public tunnels for confidential material.

---

## 2. Free ways to go beyond the LAN

All of these are free for personal/small-team use. They differ in setup,
privacy, reliability and whether they survive a restart.

| Option | Cost | Setup | Privacy | Reliability | Verdict |
| --- | --- | --- | --- | --- | --- |
| **Direct LAN** (implemented) | free | none | local only | excellent | best for an office/home |
| **Cloudflare Quick Tunnel** (external, not built-in) | free, no account | `cloudflared` binary | Cloudflare sees traffic; URL is public | temporary URL, rate-limited | optional “send a link now” |
| **Tailscale** | free personal plan | install on both machines | private WireGuard mesh | excellent | best for remote teams that can install Tailscale |
| **ZeroTier** | free small networks | install | private L2 mesh | good | alternative to Tailscale |
| **ngrok free** | free | install | tunnel provider sees traffic | random URL, session limits | alternative to Cloudflare |
| **Self-hosted relay** on Fly.io / Render / Railway free tier | free tier may sleep | deploy one small container | your server | depends on provider | good for a persistent party server |
| **WebRTC DataChannel + free signaling** | free | signaling server (PeerJS/Firebase free) | P2P, encrypted (DTLS) | needs STUN/TURN; TURN quotas | best P2P, more work |
| **CRDT + WebSocket** (Yjs/Automerge) | free server tier | relay + client bindings | depends on relay | excellent | recommended long-term |

### 2.1 Cloudflare Quick Tunnel (external option, not required)

```bash
cloudflared tunnel --url http://127.0.0.1:8765 --no-autoupdate
```

The command prints `https://random-words.trycloudflare.com`. Paste that URL and
the party code into KBE's Join dialog. No Cloudflare account is required.
Limitations: the URL changes on every start, Cloudflare may rate-limit, and it
is not a durable hosting solution.

### 2.2 Tailscale (private, no public exposure)

1. Install Tailscale on the host and guests, join the same tailnet.
2. Start a KBE session as usual.
3. Share the `http://100.x.y.z:PORT/join?code=…` address instead of the LAN
   address. Traffic is encrypted by WireGuard and never leaves the tailnet.

This is the recommended free option for remote teams that are allowed to
install a small VPN client. No code changes are needed.

### 2.3 Self-hosted relay (for “always-on” parties)

A tiny WebSocket relay can run on a free container tier:

* Node.js + `ws` (or Go + `nhooyr.io/websocket`) exposing rooms.
* Store the latest snapshot and revision in memory (or SQLite for durability).
* Authenticate with the party code; optionally add a per-room edit token.
* Deploy to Fly.io/Render/Koyeb; free tiers may sleep when idle.
* KBE would replace the polling client with a WebSocket client; the snapshot
  format and merge logic can stay the same.

### 2.4 WebRTC DataChannel (true peer-to-peer)

* Use a free signaling service (PeerJS Cloud, Firebase, or a 50-line WebSocket
  server).
* Exchange SDP/ICE, then use a DataChannel for snapshots/operations.
* DTLS encrypts traffic end-to-end. NAT traversal needs STUN; symmetric NAT
  needs TURN (free quotas are limited).
* Best when privacy matters and you do not want a relay to see document data.
* More implementation work: ICE, reconnection, backpressure, TURN credentials.

### 2.5 CRDT (the “real LiveShare” answer)

The current merge is deliberately simple. For truly concurrent editing,
presence cursors, offline editing and conflict-free merges, use a CRDT:

* **Yjs** (text + arbitrary shared types) with `y-websocket` relay;
* **Automerge** (JSON documents, Rust/JS) with a sync server;
* or a custom operation log built on the existing `QUndoCommand` layer.

Recommended mapping for KBE:

* One Yjs `Y.Map` per object, keyed by UUID; object fields as nested maps.
* Scene geometry (`x`, `y`, `points`) as last-writer-wins fields; semantic
  fields (`idtf`, `type_alias`, content) as CRDT registers.
* Deletions as tombstones (`deleted: true`) rather than removing keys, so
  concurrent edits do not resurrect objects.
* Presence: a `Y.Awareness` map with name, color, selected UUIDs and cursor
  (the current HTTP protocol already carries name, color and cursor).
* Persistence: append the Yjs update log to a file/SQLite on the relay.

This is the long-term architecture. The current snapshot protocol is a
stepping stone: it already gives every object a stable UUID, a pointer-free
serialization and a host-authoritative merge point, so the scene layer will not
need to be rewritten when the transport is upgraded.

---

## 3. Protocol reference (implemented)

All endpoints accept/return UTF-8 JSON unless noted. `code` is required when
the session has a code (always, in practice).

### `GET /info?code=CODE`

```json
{"name":"KBE Live session","code":"ABC123","revision":4,"participants":["Alice","Bob"]}
```

### `GET /state?code=CODE&name=NAME&since=REV`

* If `REV` equals the current revision: `{"revision":N,"unchanged":true,"participants":[…],"cursors":[…]}`.
* Otherwise: `{"revision":N,"state":"<escaped JSON>","full":true,"participants":[…],"cursors":[…]}`.

`cursors` contains the currently visible participants:
`[{"name":"Alice","color":"#ff2d95","x":120.5,"y":80.0,"text":-1,"in_text":false}]`.
`x`/`y` are SCG scene coordinates; `text` is used when `in_text` is true.

The `state` field is the snapshot serialized as a string to avoid double
escaping issues in some HTTP clients.

### `POST /patch?code=CODE&name=NAME`

Body: a field-level patch (`application/json`):

```json
{"format":"kbe-patch","version":1,
 "added":[{"uid":"…","kind":"node","idtf":"D","x":7,"y":8}],
 "updated":[{"uid":"…","set":{"y":99},"unset":["parent"]}],
 "deleted":["…"]}
```

Response: `{"revision":N,"state":"<merged snapshot>","participants":[…],"cursors":[…]}`.
The host applies the merged snapshot to its own editor and all guests receive
it on their next poll. Malformed patches are rejected with `400`; an empty
patch is a no-op and does not change the revision.

### `POST /state?code=CODE&name=NAME` (legacy)

Body: a full snapshot (`application/json`).

Response: `{"revision":N,"state":"<merged snapshot>","participants":[…],"cursors":[…]}`.
The host applies the merged snapshot to its own editor and all guests receive
it on their next poll. The snapshot is merged against the publishing peer's
last acknowledged snapshot, field by field.

### `POST /cursor?code=CODE&name=NAME`

Body:

```json
{"x":120.5,"y":80.0,"text":-1,"in_text":false,"visible":true}
```

The host assigns and remembers a bright colour per participant, expires
cursors after 6 seconds without updates and returns
`{"ok":true,"color":"#ff2d95","cursors":[…]}` (the cursor table lets a moving
client refresh remote pointers without waiting for the next `/state` poll).
SCS carets send `"in_text":true` and a character offset in `text`.

### `GET /join?code=CODE`

HTML invite page with the code, link and short instructions. Safe to open in a
browser.

### `kbe://` links

`kbe://join?url=<http-url>&code=CODE` is accepted on the command line. Run
`scripts/install-desktop.sh` once to register the XDG scheme handler; after
that, clicking the **Open in KBE Studio** button on the invite page launches
KBE and prefills the join dialog. The HTTP page and manual entry remain the
portable fallback.

---

## 4. Roadmap

| Phase | Deliverable | Notes |
| --- | --- | --- |
| 1 (done) | LAN party, HTTP snapshots + field-level patches, UDP discovery, invite page, tests | zero external services |
| 2 | WebSocket transport + TLS, reconnect/backoff | one relay endpoint; reuse snapshot merge |
| 3 | Operation log + Yjs/Automerge CRDT, offline merge, tombstones | true concurrent editing |
| 4 | Follow-user, comments, per-object history | cursors/presence already implemented |
| 5 | Permissions (view/edit), expiring links, audit log | relay-side tokens |
| 6 | In-browser viewer/editor via the invite page | optional, large scope |

The current implementation is intentionally small and dependency-free so it
can be audited, embedded and replaced piece by piece.


## Room password

The host can set an optional password in the **Host a session** tab for both
KBE Cloud and local/Tailscale hosting.  Locked cloud rooms are marked in the
room list; guests enter the password in the cloud or local join form.  The
cloud relay stores only a SHA-256 hash of the password and returns
`401 password required` / `401 invalid password` for rejected requests; the
local embedded server does the same.  Invite links can also carry
`&password=...` for scripted joins.
