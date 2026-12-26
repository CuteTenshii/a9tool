#!/usr/bin/env python3
"""Minimal client for Binary Ninja's streamable-HTTP MCP server.

The UI MCP server speaks JSON-RPC at http://127.0.0.1:24642/mcp with bn_*
tool names. The session id returned by initialize is cached in a temp file so
repeated CLI calls reuse one session; a stale id triggers one re-initialize.

Usage:
    bn.py list
    bn.py call <tool> '<json-arguments>'
    bn.py read <va> <length> [outfile]   # bn_memory_read, raw bytes to file

Examples:
    bn.py call bn_section_list '{}'
    bn.py read 0x140000000 64
"""
import json
import os
import sys
import tempfile
import time
import urllib.error
import urllib.request

URL = os.environ.get("BN_MCP_URL", "http://127.0.0.1:24642/mcp")
SESSION_FILE = os.path.join(tempfile.gettempdir(), "bn_mcp_session.txt")


def _post(payload, session=None):
    headers = {
        "Content-Type": "application/json",
        "Accept": "application/json, text/event-stream",
    }
    if session:
        headers["MCP-Session-Id"] = session
    req = urllib.request.Request(
        URL, data=json.dumps(payload).encode("utf-8"), method="POST", headers=headers)
    try:
        resp = urllib.request.urlopen(req, timeout=120)
    except urllib.error.HTTPError as e:
        return e.code, dict(e.headers.items()), e.read().decode("utf-8", "replace")
    except urllib.error.URLError as e:
        sys.exit("cannot reach %s: %s — is Binary Ninja's MCP server running?" % (URL, e.reason))
    return resp.status, dict(resp.headers.items()), resp.read().decode("utf-8", "replace")


def _header(headers, name):
    for k, v in headers.items():
        if k.lower() == name.lower():
            return v
    return None


def _decode(body):
    # Answers arrive either as a bare JSON document or as an SSE stream.
    body = body.strip()
    if body.startswith("{"):
        return json.loads(body)
    lines = [l[len("data:"):].strip() for l in body.splitlines() if l.startswith("data:")]
    if not lines:
        return None
    return json.loads(lines[-1])


def _initialize():
    status, headers, body = _post({
        "jsonrpc": "2.0", "id": int(time.time() * 1000), "method": "initialize",
        "params": {
            "protocolVersion": "2024-11-05", "capabilities": {},
            "clientInfo": {"name": "a9tool", "version": "1.0"},
        },
    })
    if status != 200:
        sys.exit("initialize failed: HTTP %d\n%s" % (status, body[:800]))
    session = _header(headers, "MCP-Session-Id")
    if not session:
        sys.exit("initialize succeeded but no MCP-Session-Id header was sent")
    with open(SESSION_FILE, "w") as f:
        f.write(session)
    _post({"jsonrpc": "2.0", "method": "notifications/initialized"}, session)
    return session


def _session():
    if os.path.exists(SESSION_FILE):
        with open(SESSION_FILE) as f:
            session = f.read().strip()
        if session:
            return session
    return _initialize()


def _rpc(method, params):
    session = _session()
    for attempt in (0, 1):
        status, headers, body = _post(
            {"jsonrpc": "2.0", "id": int(time.time() * 1000), "method": method, "params": params},
            session)
        if status in (400, 404) and attempt == 0:
            session = _initialize()
            continue
        if status != 200:
            sys.exit("%s failed: HTTP %d\n%s" % (method, status, body[:800]))
        msg = _decode(body)
        if msg is None or "result" not in msg:
            sys.exit("%s: malformed response\n%s" % (method, body[:800]))
        return msg["result"]
    sys.exit("%s: session could not be re-established" % method)


def _text(result):
    for item in result.get("content", []):
        if item.get("type") == "text":
            return item.get("text", "")
    return json.dumps(result)


def call(tool, args):
    result = _rpc("tools/call", {"name": tool, "arguments": args})
    if result.get("isError"):
        sys.exit("bn error: %s" % _text(result))
    return _text(result)


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 1
    if sys.argv[1] == "list":
        tools = _rpc("tools/list", {}).get("tools", [])
        for tool in tools:
            print("%-28s %s" % (
                tool.get("name", "?"), (tool.get("description") or "").split("\n")[0][:100]))
        return 0
    if sys.argv[1] == "call":
        if len(sys.argv) < 3:
            print("call needs a tool name")
            return 1
        args = json.loads(sys.argv[3]) if len(sys.argv) > 3 else {}
        print(call(sys.argv[2], args))
        return 0
    if sys.argv[1] == "read":
        if len(sys.argv) < 4:
            print("read needs <va> <length>")
            return 1
        payload = json.loads(call(
            "bn_memory_read", {"address": hex(int(sys.argv[2], 0)), "length": int(sys.argv[3], 0)}))
        blob = bytes.fromhex(payload["hex"])
        if len(sys.argv) > 4:
            with open(sys.argv[4], "wb") as f:
                f.write(blob)
            print("wrote %d bytes to %s" % (len(blob), sys.argv[4]))
        else:
            print(payload["hex"])
        return 0
    print(__doc__)
    return 1


if __name__ == "__main__":
    sys.exit(main())
