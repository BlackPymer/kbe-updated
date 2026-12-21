# KBE MCP bridge

`tools/kbe_mcp.py` is a dependency-free **Model Context Protocol** server that
connects to a running KBE live session as an ordinary participant. An LLM agent
can inspect the ontology and create/update/delete nodes, arrows, buses and
contours through the same HTTP protocol the desktop client uses.

It does **not** require changes to the KBE application and does not use any
third-party server for the document: the KBE host remains the server.

## Connect

Start KBE, open a document, choose **Live → Start hosting**, and note the party
code. Then configure the MCP client (Claude Desktop, Cursor, Codex/OpenCode,
etc.):

```json
{
  "mcpServers": {
    "kbe": {
      "command": "python3",
      "args": ["/absolute/path/to/tools/kbe_mcp.py"],
      "env": {
        "KBE_URL": "http://100.74.62.80:47654",
        "KBE_CODE": "8ZMCA4",
        "KBE_NAME": "Agent-Claude"
      }
    }
  }
}
```

`KBE_URL` may be a LAN address, a Tailscale `100.x` address, a `https://host`
proxied by Tailscale Serve, or a full `/join?code=...` invite link.

On Windows the Python launcher is usually `python` or `py` rather than
`python3`; use whichever is on `PATH` in the `command` field.

Optional:

```text
KBE_READ_ONLY=1     expose only read tools
KBE_TIMEOUT=15      HTTP timeout in seconds
```

The agent appears in the KBE **Participants** list under `KBE_NAME`, and its
changes are merged with human edits exactly like any other guest.

## Tools

Read:

| Tool | Purpose |
| --- | --- |
| `kbe_status` | host, code, name, revision and session info |
| `kbe_get_graph` | nodes, arrows, buses, contours, summary and revision |
| `kbe_find_nodes` | search by identifier and/or type alias |
| `kbe_get_object` | full JSON object by uid |

Write:

| Tool | Purpose |
| --- | --- |
| `kbe_join` | connect to another host/party without restarting the bridge |
| `kbe_create_node` | create a node (`idtf`, type alias, x/y, optional contour) |
| `kbe_create_arrow` | create an arrow between two object uids |
| `kbe_update_object` | patch object fields |
| `kbe_move_node` | move a node and update attached arrow endpoints |
| `kbe_delete_object` | delete an object and incident arrows/owned bus |
| `kbe_create_bus` | create a bus owned by a node |
| `kbe_apply_patch` | low-level upsert/delete of full JSON objects |

Every mutating call fetches the latest snapshot first, changes only the target
objects, and publishes the merged state back. `uid` values are stable UUIDs;
agents must never invent a new uid for an existing object.

## Example agent prompts

```text
Search the graph for nodes whose identifier contains "человек".
Create a node "NewClass" of type node/const/perm/group at x=400, y=250,
then connect it to the existing node "Person" with a membership arrow.
Move all nodes belonging to the "People" contour into a 40px grid.
Show me the graph summary before making changes.
```

## Safety and limitations

* The party code is the write credential. Use Tailscale/VPN, not a public port.
* `KBE_READ_ONLY=1` is recommended for exploration-only agents.
* The current KBE protocol sends field-level patches, so edits of different
  objects or different fields of one object merge concurrently. Mutating tools
  refetch before writing; simultaneous edits to the same field still use
  last-writer-wins.
* No TLS in the embedded KBE server; terminate TLS at a reverse proxy or use a
  private network.
* Very large graphs mean large snapshots. For thousands of objects and
  fine-grained concurrent editing, the next step is an operation-log/CRDT
  transport (see `COLLABORATION.md`).

## Quick protocol check

The bridge only needs two HTTP endpoints:

```text
GET  /state?code=CODE&name=Agent&since=-1
POST /state?code=CODE&name=Agent   (body: {"format":"kbe-state",...})
```

Both are already implemented by `CollabServer`; no additional server is needed.
