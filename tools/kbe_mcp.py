#!/usr/bin/env python3
"""
KBE MCP bridge
==============

A dependency-free Model Context Protocol (stdio) server that joins an existing
KBE live session as a normal participant and exposes graph-editing tools to an
LLM agent.

It speaks the same HTTP protocol as the KBE desktop client:
    GET  /state?code=...&name=...&since=...
    POST /state?code=...&name=...

Configuration (environment variables):
    KBE_URL       http://100.x.y.z:47654  (or https://host.tailnet.ts.net)
    KBE_CODE      party code
    KBE_NAME      participant name shown in KBE (default: Agent)
    KBE_READ_ONLY 1 to expose only read tools
    KBE_TIMEOUT   HTTP timeout in seconds (default: 15)

Run it from an MCP client's config, for example Claude Desktop/Codex/Cursor:
{
  "mcpServers": {
    "kbe": {
      "command": "python3",
      "args": ["/path/to/kbe_mcp.py"],
      "env": {
        "KBE_URL": "http://100.74.62.80:47654",
        "KBE_CODE": "8ZMCA4",
        "KBE_NAME": "Agent"
      }
    }
  }
}

No third-party Python packages are required.
"""

from __future__ import annotations

import copy
import json
import os
import sys
import urllib.error
import urllib.parse
import urllib.request
import uuid
from typing import Any, Callable

SERVER_NAME = "kbe"
SERVER_VERSION = "0.1.0"
PROTOCOL_VERSION = "2024-11-05"
DEFAULT_TIMEOUT = 15.0


class KbeError(RuntimeError):
    pass


class KbeClient:
    def __init__(self) -> None:
        self.base_url = ""
        self.code = ""
        self.name = "Agent"
        self.revision = -1
        self.state: dict[str, Any] | None = None
        self.read_only = os.environ.get("KBE_READ_ONLY", "").strip() in ("1", "true", "yes")
        self.timeout = float(os.environ.get("KBE_TIMEOUT", DEFAULT_TIMEOUT))
        url = os.environ.get("KBE_URL", "").strip()
        code = os.environ.get("KBE_CODE", "").strip()
        name = os.environ.get("KBE_NAME", "").strip()
        if url:
            self.configure(url, code, name or "Agent")

    # ------------------------------------------------------------------ HTTP
    @staticmethod
    def _origin(url: str) -> tuple[str, str]:
        url = url.strip()
        if not url:
            raise KbeError("KBE_URL is empty")
        if "://" not in url:
            url = "http://" + url
        parsed = urllib.parse.urlsplit(url)
        code = urllib.parse.parse_qs(parsed.query).get("code", [""])[0]
        base = urllib.parse.urlunsplit((parsed.scheme, parsed.netloc, "", "", ""))
        return base.rstrip("/"), code

    def configure(self, url: str, code: str = "", name: str = "") -> dict[str, Any]:
        base, url_code = self._origin(url)
        self.base_url = base
        self.code = (code or url_code).strip().upper()
        if name.strip():
            self.name = name.strip()
        self.revision = -1
        self.state = None
        return {
            "url": self.base_url,
            "code": self.code,
            "name": self.name,
            "read_only": self.read_only,
        }

    def _request(self, path: str, body: bytes | None = None) -> dict[str, Any]:
        if not self.base_url:
            raise KbeError("Not connected. Set KBE_URL or call kbe_join first.")
        query = urllib.parse.urlencode({
            "code": self.code,
            "name": self.name,
            "since": self.revision,
        })
        url = f"{self.base_url}{path}?{query}"
        headers = {
            "Accept": "application/json",
            "User-Agent": "KBE-Studio-MCP/0.1.0",
        }
        if body is not None:
            headers["Content-Type"] = "application/json"
        request = urllib.request.Request(url, data=body, headers=headers,
                                         method="POST" if body is not None else "GET")
        try:
            with urllib.request.urlopen(request, timeout=self.timeout) as response:
                raw = response.read()
        except urllib.error.HTTPError as exc:
            detail = exc.read().decode("utf-8", "replace")
            raise KbeError(f"KBE HTTP {exc.code}: {detail}") from exc
        except urllib.error.URLError as exc:
            raise KbeError(f"Cannot reach KBE at {self.base_url}: {exc.reason}") from exc

        try:
            return json.loads(raw.decode("utf-8"))
        except json.JSONDecodeError as exc:
            raise KbeError(f"KBE returned invalid JSON: {exc}") from exc

    def refresh(self) -> dict[str, Any]:
        response = self._request("/state")
        if response.get("revision") is not None:
            self.revision = int(response["revision"])
        if response.get("state"):
            self.state = json.loads(response["state"])
        if self.state is None:
            raise KbeError("KBE did not return a document snapshot")
        return self.state

    def mutate(self, operation: Callable[[dict[str, Any]], Any]) -> Any:
        if self.read_only:
            raise KbeError("This bridge is read-only (KBE_READ_ONLY=1)")
        self.refresh()
        state = copy.deepcopy(self.state)
        result = operation(state)
        raw = json.dumps(state, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
        response = self._request("/state", raw)
        if response.get("state"):
            self.state = json.loads(response["state"])
        if response.get("revision") is not None:
            self.revision = int(response["revision"])
        return result

    # --------------------------------------------------------------- helpers
    @staticmethod
    def objects(state: dict[str, Any]) -> list[dict[str, Any]]:
        objects = state.get("objects")
        if not isinstance(objects, list):
            objects = []
            state["objects"] = objects
        return objects

    @classmethod
    def by_uid(cls, state: dict[str, Any]) -> dict[str, dict[str, Any]]:
        return {str(o.get("uid", "")): o for o in cls.objects(state) if o.get("uid")}

    @staticmethod
    def _find(objects: list[dict[str, Any]], uid: str) -> dict[str, Any]:
        for obj in objects:
            if obj.get("uid") == uid:
                return obj
        raise KbeError(f"Object {uid!r} not found")

    @staticmethod
    def _position(obj: dict[str, Any]) -> tuple[float, float]:
        return float(obj.get("x", 0.0)), float(obj.get("y", 0.0))

    @staticmethod
    def _simple_object(obj: dict[str, Any]) -> dict[str, Any]:
        kind = obj.get("kind")
        result = {
            "uid": obj.get("uid"),
            "kind": kind,
            "idtf": obj.get("idtf", ""),
            "type_alias": obj.get("type_alias", ""),
        }
        if kind == "node":
            result.update({"x": obj.get("x", 0), "y": obj.get("y", 0)})
        elif kind == "pair":
            result.update({
                "begin": obj.get("begin"),
                "end": obj.get("end"),
                "begin_dot": obj.get("begin_dot", 0),
                "end_dot": obj.get("end_dot", 0),
            })
        elif kind == "bus":
            result["owner"] = obj.get("owner")
        return result

    @staticmethod
    def _new_node(uid: str, idtf: str, type_alias: str, x: float, y: float,
                  parent: str | None = None, idtf_pos: int = 0) -> dict[str, Any]:
        node: dict[str, Any] = {
            "uid": uid,
            "kind": "node",
            "type_alias": type_alias or "node/const/perm/general",
            "idtf": idtf,
            "x": x,
            "y": y,
            "idtf_pos": idtf_pos,
            "content": {"type": 0, "mime": "", "file": "", "visible": False},
        }
        if parent:
            node["parent"] = parent
        return node

    @staticmethod
    def _new_pair(uid: str, begin: dict[str, Any], end: dict[str, Any],
                  type_alias: str, points: list[list[float]] | None = None) -> dict[str, Any]:
        if points is None:
            bx, by = KbeClient._position(begin)
            ex, ey = KbeClient._position(end)
            points = [[bx, by], [ex, ey]]
        return {
            "uid": uid,
            "kind": "pair",
            "type_alias": type_alias or "pair/const/pos/perm/orient/accessory",
            "idtf": "",
            "begin": begin["uid"],
            "end": end["uid"],
            "begin_dot": 0.0,
            "end_dot": 0.0,
            "points": points,
        }

    # ------------------------------------------------------------------ API
    def get_graph(self) -> dict[str, Any]:
        state = self.refresh()
        objects = self.objects(state)
        return {
            "revision": self.revision,
            "summary": {
                "nodes": sum(1 for o in objects if o.get("kind") == "node"),
                "pairs": sum(1 for o in objects if o.get("kind") == "pair"),
                "buses": sum(1 for o in objects if o.get("kind") == "bus"),
                "contours": sum(1 for o in objects if o.get("kind") == "contour"),
            },
            "objects": [self._simple_object(o) for o in objects],
        }

    def find_nodes(self, query: str = "", type_alias: str = "", limit: int = 50) -> dict[str, Any]:
        state = self.refresh()
        query_lower = query.casefold()
        result = []
        for obj in self.objects(state):
            if obj.get("kind") != "node":
                continue
            if type_alias and type_alias not in str(obj.get("type_alias", "")):
                continue
            if query_lower and query_lower not in str(obj.get("idtf", "")).casefold():
                continue
            result.append(self._simple_object(obj))
            if len(result) >= max(1, min(limit, 500)):
                break
        return {"revision": self.revision, "count": len(result), "nodes": result}

    def get_object(self, uid: str) -> dict[str, Any]:
        self.refresh()
        return self._find(self.objects(self.state), uid)

    def create_node(self, idtf: str, type_alias: str = "", x: float = 0.0, y: float = 0.0,
                    parent: str = "", idtf_pos: int = 0) -> dict[str, Any]:
        uid = str(uuid.uuid4())

        def operation(state: dict[str, Any]) -> dict[str, Any]:
            node = self._new_node(uid, idtf, type_alias, x, y, parent or None, idtf_pos)
            self.objects(state).append(node)
            return node

        return self.mutate(operation)

    def create_arrow(self, begin_uid: str, end_uid: str, type_alias: str = "") -> dict[str, Any]:
        uid = str(uuid.uuid4())

        def operation(state: dict[str, Any]) -> dict[str, Any]:
            objects = self.objects(state)
            begin = self._find(objects, begin_uid)
            end = self._find(objects, end_uid)
            if begin_uid == end_uid:
                raise KbeError("An arrow cannot connect an object to itself")
            pair = self._new_pair(uid, begin, end, type_alias)
            objects.append(pair)
            return pair

        return self.mutate(operation)

    def update_object(self, uid: str, fields: dict[str, Any]) -> dict[str, Any]:
        def operation(state: dict[str, Any]) -> dict[str, Any]:
            obj = self._find(self.objects(state), uid)
            for key, value in fields.items():
                if key in ("uid", "kind"):
                    continue
                obj[key] = value
            return obj

        return self.mutate(operation)

    def move_node(self, uid: str, x: float, y: float) -> dict[str, Any]:
        def operation(state: dict[str, Any]) -> dict[str, Any]:
            objects = self.objects(state)
            node = self._find(objects, uid)
            if node.get("kind") != "node":
                raise KbeError(f"{uid} is not a node")
            node["x"] = float(x)
            node["y"] = float(y)
            # Keep attached arrows attached to the new position.
            for obj in objects:
                if obj.get("kind") == "pair":
                    points = obj.setdefault("points", [])
                    if obj.get("begin") == uid and points:
                        points[0] = [float(x), float(y)]
                    if obj.get("end") == uid and points:
                        points[-1] = [float(x), float(y)]
            return node

        return self.mutate(operation)

    def delete_object(self, uid: str) -> dict[str, Any]:
        def operation(state: dict[str, Any]) -> dict[str, Any]:
            objects = self.objects(state)
            # A pair may itself be an endpoint. Follow the reverse edges
            # once, independent of snapshot order, even for cyclic graphs.
            dependents = {}
            for obj in objects:
                if obj.get("kind") == "pair":
                    refs = (obj.get("begin"), obj.get("end"))
                elif obj.get("kind") == "bus":
                    refs = (obj.get("owner"),)
                else:
                    continue
                for ref in refs:
                    if ref and obj.get("uid"):
                        dependents.setdefault(ref, []).append(obj["uid"])

            pending = [uid]
            deleted = set()
            while pending:
                current = pending.pop()
                if current not in deleted:
                    deleted.add(current)
                    pending.extend(dependents.get(current, ()))

            removed = []
            keep = []
            for obj in objects:
                if obj.get("uid") in deleted:
                    removed.append(obj["uid"])
                    continue
                if obj.get("parent") in deleted:
                    obj.pop("parent")
                keep.append(obj)
            state["objects"] = keep
            return {"removed": removed}

        return self.mutate(operation)

    def create_bus(self, owner_uid: str, points: list[list[float]] | None = None) -> dict[str, Any]:
        uid = str(uuid.uuid4())

        def operation(state: dict[str, Any]) -> dict[str, Any]:
            objects = self.objects(state)
            owner = self._find(objects, owner_uid)
            if owner.get("kind") != "node":
                raise KbeError(f"{owner_uid} is not a node")
            ox, oy = self._position(owner)
            pts = points or [[ox, oy + 10.0], [ox, oy + 160.0]]
            bus = {
                "uid": uid,
                "kind": "bus",
                "type_alias": "bus",
                "idtf": "",
                "owner": owner_uid,
                "points": pts,
            }
            objects.append(bus)
            return bus

        return self.mutate(operation)

    def apply_patch(self, objects: list[dict[str, Any]] | None = None,
                    deleted: list[str] | None = None) -> dict[str, Any]:
        def operation(state: dict[str, Any]) -> dict[str, Any]:
            current = self.objects(state)
            deleted_set = set(deleted or [])
            current = [o for o in current if o.get("uid") not in deleted_set]
            index = {o.get("uid"): o for o in current}
            for incoming in objects or []:
                uid = incoming.get("uid")
                if not uid:
                    continue
                if uid in index:
                    index[uid].update(incoming)
                else:
                    index[uid] = dict(incoming)
                    current.append(index[uid])
            state["objects"] = current
            return {"objects": len(current), "deleted": sorted(deleted_set)}

        return self.mutate(operation)

    def status(self) -> dict[str, Any]:
        info = {}
        if self.base_url:
            try:
                info = self._request("/info")
            except KbeError as exc:
                info = {"error": str(exc)}
        return {
            "url": self.base_url,
            "code": self.code,
            "name": self.name,
            "read_only": self.read_only,
            "revision": self.revision,
            "session": info,
        }


CLIENT = KbeClient()

READ_TOOLS = {"kbe_status", "kbe_get_graph", "kbe_find_nodes", "kbe_get_object"}

TOOL_DEFINITIONS = [
    {
        "name": "kbe_status",
        "description": "Show the current KBE host, party code, participant name and session info.",
        "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False},
    },
    {
        "name": "kbe_join",
        "description": "Connect this bridge to a KBE live session. Accepts a full invite link or host:port.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "url": {"type": "string", "description": "http://host:port, https://host, or full /join?code=... link"},
                "code": {"type": "string"},
                "name": {"type": "string", "description": "Agent name shown in KBE participants"},
            },
            "required": ["url"],
        },
    },
    {
        "name": "kbe_get_graph",
        "description": "Get the current graph: nodes, arrows, buses, contours and revision.",
        "inputSchema": {"type": "object", "properties": {}, "additionalProperties": False},
    },
    {
        "name": "kbe_find_nodes",
        "description": "Find nodes by identifier substring and/or type alias.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "query": {"type": "string"},
                "type_alias": {"type": "string"},
                "limit": {"type": "integer", "minimum": 1, "maximum": 500},
            },
            "additionalProperties": False,
        },
    },
    {
        "name": "kbe_get_object",
        "description": "Get one full object from the current snapshot by uid.",
        "inputSchema": {
            "type": "object",
            "properties": {"uid": {"type": "string"}},
            "required": ["uid"],
        },
    },
    {
        "name": "kbe_create_node",
        "description": "Create a node and return its uid.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "idtf": {"type": "string"},
                "type_alias": {"type": "string", "description": "e.g. node/const/perm/general or node/const/perm/group"},
                "x": {"type": "number"},
                "y": {"type": "number"},
                "parent": {"type": "string", "description": "Optional parent contour uid"},
                "idtf_pos": {"type": "integer"},
            },
            "required": ["idtf"],
        },
    },
    {
        "name": "kbe_create_arrow",
        "description": "Create an arrow between two objects by uid.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "begin_uid": {"type": "string"},
                "end_uid": {"type": "string"},
                "type_alias": {"type": "string"},
            },
            "required": ["begin_uid", "end_uid"],
        },
    },
    {
        "name": "kbe_update_object",
        "description": "Patch fields of an object (idtf, type_alias, x, y, points, content, ...).",
        "inputSchema": {
            "type": "object",
            "properties": {
                "uid": {"type": "string"},
                "fields": {"type": "object"},
            },
            "required": ["uid", "fields"],
        },
    },
    {
        "name": "kbe_move_node",
        "description": "Move a node and keep attached arrow endpoints in sync.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "uid": {"type": "string"},
                "x": {"type": "number"},
                "y": {"type": "number"},
            },
            "required": ["uid", "x", "y"],
        },
    },
    {
        "name": "kbe_delete_object",
        "description": "Delete an object. Incident arrows and the owned bus are removed too.",
        "inputSchema": {
            "type": "object",
            "properties": {"uid": {"type": "string"}},
            "required": ["uid"],
        },
    },
    {
        "name": "kbe_create_bus",
        "description": "Create a bus owned by a node. Points are scene coordinates.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "owner_uid": {"type": "string"},
                "points": {
                    "type": "array",
                    "items": {"type": "array", "items": {"type": "number"}, "minItems": 2, "maxItems": 2},
                },
            },
            "required": ["owner_uid"],
        },
    },
    {
        "name": "kbe_apply_patch",
        "description": "Low-level snapshot patch: upsert full objects and/or delete uids.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "objects": {"type": "array", "items": {"type": "object"}},
                "deleted": {"type": "array", "items": {"type": "string"}},
            },
        },
    },
]


def call_tool(name: str, arguments: dict[str, Any]) -> Any:
    if CLIENT.read_only and name not in READ_TOOLS and name != "kbe_join":
        raise KbeError("This bridge is read-only (KBE_READ_ONLY=1)")

    if name == "kbe_status":
        return CLIENT.status()
    if name == "kbe_join":
        return CLIENT.configure(arguments["url"], arguments.get("code", ""),
                                arguments.get("name", ""))
    if name == "kbe_get_graph":
        return CLIENT.get_graph()
    if name == "kbe_find_nodes":
        return CLIENT.find_nodes(arguments.get("query", ""),
                                 arguments.get("type_alias", ""),
                                 int(arguments.get("limit", 50)))
    if name == "kbe_get_object":
        return CLIENT.get_object(arguments["uid"])
    if name == "kbe_create_node":
        return CLIENT.create_node(arguments["idtf"],
                                  arguments.get("type_alias", ""),
                                  float(arguments.get("x", 0)),
                                  float(arguments.get("y", 0)),
                                  arguments.get("parent", ""),
                                  int(arguments.get("idtf_pos", 0)))
    if name == "kbe_create_arrow":
        return CLIENT.create_arrow(arguments["begin_uid"], arguments["end_uid"],
                                   arguments.get("type_alias", ""))
    if name == "kbe_update_object":
        return CLIENT.update_object(arguments["uid"], arguments["fields"])
    if name == "kbe_move_node":
        return CLIENT.move_node(arguments["uid"], float(arguments["x"]), float(arguments["y"]))
    if name == "kbe_delete_object":
        return CLIENT.delete_object(arguments["uid"])
    if name == "kbe_create_bus":
        return CLIENT.create_bus(arguments["owner_uid"], arguments.get("points"))
    if name == "kbe_apply_patch":
        return CLIENT.apply_patch(arguments.get("objects"), arguments.get("deleted"))
    raise KbeError(f"Unknown tool: {name}")


# -------------------------------------------------------------------- MCP I/O
def send(message: dict[str, Any]) -> None:
    sys.stdout.write(json.dumps(message, ensure_ascii=False) + "\n")
    sys.stdout.flush()


def result(request_id: Any, value: Any) -> None:
    send({"jsonrpc": "2.0", "id": request_id, "result": value})


def error(request_id: Any, code: int, message: str) -> None:
    send({"jsonrpc": "2.0", "id": request_id,
          "error": {"code": code, "message": message}})


def handle(message: dict[str, Any]) -> None:
    method = message.get("method", "")
    request_id = message.get("id")

    if method == "initialize":
        result(request_id, {
            "protocolVersion": PROTOCOL_VERSION,
            "capabilities": {"tools": {}},
            "serverInfo": {"name": SERVER_NAME, "version": SERVER_VERSION},
        })
        return

    if method in ("notifications/initialized", "initialized"):
        return

    if method == "ping":
        result(request_id, {})
        return

    if method == "tools/list":
        result(request_id, {"tools": TOOL_DEFINITIONS})
        return

    if method == "tools/call":
        params = message.get("params") or {}
        name = params.get("name", "")
        arguments = params.get("arguments") or {}
        try:
            value = call_tool(name, arguments)
            text = json.dumps(value, ensure_ascii=False, indent=2)
            result(request_id, {
                "content": [{"type": "text", "text": text}],
                "isError": False,
            })
        except Exception as exc:  # noqa: BLE001 - MCP must return tool errors
            result(request_id, {
                "content": [{"type": "text", "text": str(exc)}],
                "isError": True,
            })
        return

    if request_id is not None:
        error(request_id, -32601, f"Method not found: {method}")


def main() -> None:
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            message = json.loads(line)
        except json.JSONDecodeError as exc:
            print(f"KBE MCP: invalid JSON: {exc}", file=sys.stderr)
            continue
        if isinstance(message, dict):
            handle(message)


if __name__ == "__main__":
    main()
