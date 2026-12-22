# SPDX-License-Identifier: GPL-3.0-or-later
import argparse
from contextlib import contextmanager
import json
import os
from pathlib import Path
import secrets
import socket
import subprocess
import tempfile
import time
from urllib.error import HTTPError, URLError
from urllib.request import ProxyHandler, Request, build_opener


OPENER = build_opener(ProxyHandler({}))
ADVERTISEMENT = "/.well-known/cymcp"
INITIALIZE = {"id": 1, "method": "initialize", "params": {
    "protocolVersion": "2025-11-25", "capabilities": {},
    "clientInfo": {"name": "MeshShade profile test", "version": "1"},
}}


def request(base, path, message=None, headers=None):
    envelope = {"Accept": "application/json, text/event-stream", **(headers or {})}
    payload = None
    if message is not None:
        envelope["Content-Type"] = "application/json"
        payload = json.dumps(message).encode()
    try:
        response = OPENER.open(Request(base + path, data=payload, headers=envelope), timeout=30)
    except HTTPError as error:
        response = error
    with response:
        body = response.read()
        return response.code, response.headers, json.loads(body) if body and response.code == 200 else None


def rpc(base, message, headers=None):
    return request(base, "/mcp", {"jsonrpc": "2.0", **message}, headers)


@contextmanager
def editor(desktop, env, flags):
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        port = listener.getsockname()[1]
    base = f"http://127.0.0.1:{port}"
    with subprocess.Popen(
        [desktop, "--mcp-port", str(port), "--smoke", "65535", *flags],
        env=env, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True,
    ) as process:
        try:
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline and process.poll() is None:
                try:
                    if request(base, ADVERTISEMENT)[0] == 200:
                        break
                except (URLError, TimeoutError):
                    pass
                time.sleep(0.05)
            else:
                detail = process.stderr.read() if process.poll() is not None else ""
                raise AssertionError(f"Desktop advertisement unavailable. {detail}")
            yield base
            assert process.poll() is None, process.stderr.read() if process.poll() is not None else ""
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=10)


def check_profile(base, probe, token, requires_token, controlled):
    status, headers, advertisement = request(base, ADVERTISEMENT)
    assert status == 200 and headers["Cache-Control"] == "no-store"
    version = advertisement["version"]  # Follows the CyMCPSDK release in use.
    assert advertisement == {"name": "MeshShade", "version": version, "protocol": "mcp",
                             "path": "/mcp", "requiresToken": requires_token}
    discovery = json.loads(subprocess.check_output([probe, base + "/mcp"], timeout=10))
    assert discovery == {"name": "MeshShade", "version": version, "advertised": requires_token,
                         "status": "authentication_required" if requires_token else "active"}, discovery

    if requires_token:
        for auth in ({}, {"Authorization": "Bearer incorrect"}):
            status, headers, _ = rpc(base, INITIALIZE, auth)
            assert status == 401 and headers["WWW-Authenticate"] == "Bearer"
    auth = {"Authorization": f"Bearer {token}"} if requires_token else {}
    status, headers, response = rpc(base, INITIALIZE, auth)
    assert status == 200 and response["result"]["serverInfo"] == {"name": "MeshShade", "version": version}
    auth["Mcp-Session-Id"] = headers["Mcp-Session-Id"]
    auth["MCP-Protocol-Version"] = "2025-11-25"
    assert rpc(base, {"method": "notifications/initialized"}, auth)[0] == 202

    def call(name, arguments=None):
        status, _, response = rpc(base, {"id": 2, "method": "tools/call", "params": {
            "name": name, "arguments": arguments or {},
        }}, auth)
        assert status == 200
        return response["result"]

    initial = call("scene.inspect")["structuredContent"]["objects"]
    added = call("mesh.add", {"type": "box", "name": "Via MCP"})
    current = call("scene.inspect")["structuredContent"]["objects"]
    if controlled:
        assert added["isError"] and json.loads(added["content"][0]["text"])["code"] == "AccessDenied"
        assert current == initial
    else:
        assert not added["isError"] and current[-1]["id"] == added["structuredContent"]["id"]

    app_call = {"method": "invoke", "name": "mesh.add", "arguments": {"type": "sphere"}}
    assert request(base, "/mcp", app_call, auth)[0] == 400
    assert request(base, "/v1", app_call)[0] == 401
    assert request(base, "/v1", app_call, {"Authorization": "Bearer incorrect"})[0] == 401
    if token:
        status, _, result = request(base, "/v1", app_call, {"Authorization": f"Bearer {token}"})
        assert status == 200 and "id" in result


def check_tools(base, controlled):
    """A reduced catalogue still reaches every tool, under the same access rules."""
    auth = {"Mcp-Session-Id": rpc(base, INITIALIZE)[1]["Mcp-Session-Id"], "MCP-Protocol-Version": "2025-11-25"}
    rpc(base, {"method": "notifications/initialized"}, auth)
    listed = rpc(base, {"id": 2, "method": "tools/list", "params": {}}, auth)[2]["result"]
    names = {tool["name"] for tool in listed["tools"]}
    assert "nextCursor" not in listed and {"tools.find", "tools.invoke", "scene.inspect"} <= names and len(names) < 45

    def call(name, **arguments):
        return rpc(base, {"id": 3, "method": "tools/call", "params": {"name": name, "arguments": arguments}}, auth)[2]["result"]

    made = call("tools.invoke", tool="mesh.add", arguments={"type": "box"})
    if controlled:
        assert made["isError"] and "AccessDenied" in made["content"][0]["text"]
        return
    assert made["structuredContent"]["measure"]["closed"]
    sheet = call("render.sheet", views=["iso"], size=128)
    assert not sheet.get("isError"), sheet
    assert sheet["content"][1]["type"] == "image" and "data" not in sheet["structuredContent"]["image"]


def check_hub(hub, workspace, base, requires_token):
    inventory = json.loads(subprocess.check_output(
        [hub, "--list", "--workspace", str(workspace)], timeout=45,
    ))
    matches = [server for server in inventory["servers"]
               if server.get("connection", {}).get("url", "").rstrip("/") == base + "/mcp"]
    assert len(matches) == 1, f"Hub did not discover {base}/mcp"
    match = matches[0]
    assert match["source"] == "Local TCP"
    assert match["serverName"] == "MeshShade" and match["serverVersion"]
    assert match["status"] == ("authentication_required" if requires_token else "verified")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("desktop", type=Path)
    parser.add_argument("probe", type=Path)
    parser.add_argument("--hub", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as temp:
        workspace = Path(temp)
        profile = workspace / "MeshShade" / "editor.json"
        profile.parent.mkdir()
        env = {**os.environ, "LOCALAPPDATA": temp, "XDG_CONFIG_HOME": temp}
        env.pop("MESHSHADE_TOKEN", None)
        env.pop("MESHSHADE_MCP_PROFILE", None)
        token = secrets.token_hex(24)
        for profile_name, saved, override, requires_token, controlled, has_token in (
            ("free", {}, None, False, False, False),
            ("local_controlled", {"access_profile": "local_controlled"}, None, False, True, True),
            ("token_only", {"mcp_without_token": False, "allow_changes": True}, None, True, False, True),
            ("protected", {"access_profile": "protected"}, None, True, True, True),
            ("override", {"access_profile": "protected"}, "free", False, False, True),
        ):
            profile.write_text(json.dumps(saved), encoding="utf-8")
            flags = ["--mcp-profile", override] if override else []
            process_env = {**env, "MESHSHADE_TOKEN": token} if has_token else env
            with editor(args.desktop.resolve(), process_env, flags) as base:
                check_profile(base, args.probe.resolve(), token if has_token else None, requires_token, controlled)
                if args.hub and profile_name in ("free", "protected"):
                    check_hub(args.hub.resolve(), workspace, base, requires_token)
                    print(f"CyMCPHub {profile_name} verified.")
            assert json.loads(profile.read_text(encoding="utf-8")) == saved
            print(f"MCP {profile_name} verified.")
        for profile_name in ("free", "local_controlled"):
            flags = ["--mcp-tools", "essential", "--mcp-profile", profile_name]
            with editor(args.desktop.resolve(), {**env, "MESHSHADE_TOKEN": token}, flags) as base:
                check_tools(base, profile_name == "local_controlled")
            print(f"MCP tool selection verified with {profile_name} access.")
