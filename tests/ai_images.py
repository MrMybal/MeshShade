# SPDX-License-Identifier: GPL-3.0-or-later
"""Inline renders, contact sheets and reduced tool catalogues over a real MCP connection."""

import base64
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time


class Mcp:
    def __init__(self, executable, *arguments):
        self.process = subprocess.Popen([executable, "mcp", *arguments], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                        text=True, encoding="utf-8")
        self.count = 0
        self.request("initialize", {"protocolVersion": "2025-06-18", "capabilities": {},
                                    "clientInfo": {"name": "test", "version": "1"}})
        self.send({"jsonrpc": "2.0", "method": "notifications/initialized"})

    def send(self, message):
        self.process.stdin.write(json.dumps(message) + "\n")
        self.process.stdin.flush()

    def request(self, method, params):
        self.count += 1
        self.send({"jsonrpc": "2.0", "id": self.count, "method": method, "params": params})
        reply = json.loads(self.process.stdout.readline())
        assert reply["id"] == self.count
        return reply

    def call(self, _name, **arguments):
        result = self.request("tools/call", {"name": _name, "arguments": arguments})["result"]
        assert not result.get("isError"), result["content"]
        return result

    def tools(self):
        found, cursor = [], {}
        while True:
            page = self.request("tools/list", cursor)["result"]
            found += page["tools"]
            if not page.get("nextCursor"):
                return found
            cursor = {"cursor": page["nextCursor"]}

    def close(self):
        self.process.stdin.close()
        assert self.process.wait(10) == 0


def picture(result):
    text, *images = result["content"]
    assert text["type"] == "text" and len(images) == 1 and images[0]["type"] == "image"
    assert json.loads(text["text"]) == result["structuredContent"], "Text and structured results must agree"
    described = result["structuredContent"]["image"]
    assert "data" not in described and described["mime"] == images[0]["mimeType"]
    data = base64.b64decode(images[0]["data"], validate=True)
    if images[0]["mimeType"] == "image/png":
        assert data[:8] == b"\x89PNG\r\n\x1a\n" and struct.unpack(">II", data[16:24]) == (described["width"], described["height"])
    return data, described


def main():
    cli = sys.argv[1]
    client = Mcp(cli)
    full = client.tools()
    assert not any(t["name"].startswith("tools.") for t in full)
    client.call("scene.batch", operations=[
        {"tool": "mesh.add", "arguments": {"type": "box", "dimensions": [30, 20, 10], "position": [0, 0, 0]}, "as": "base"},
        {"tool": "mesh.add", "arguments": {"type": "cone", "position": [100, 0, 0]}, "as": "far"},
        {"tool": "group.set", "arguments": {"ids": ["$base.id"], "group": "Focus"}}])
    if any(t["name"] == "render.sheet" for t in full):
        started = time.perf_counter()
        sheet = client.call("render.sheet", group="Focus", size=256)
        print(f"four views: {time.perf_counter() - started:.2f} s")
        data, described = picture(sheet)
        assert described["width"] == described["height"] == 514 and "path" not in sheet["structuredContent"]
        views = sheet["structuredContent"]["views"]
        assert [v["view"] for v in views] == ["front", "right", "top", "iso"] and views[3]["column"] == views[3]["row"] == 1
        assert sheet["structuredContent"]["bounds"]["max"] == [15, 10, 5]
        shot = client.call("render.image", width=1600, height=900, mode="raster", fit=True)
        data, described = picture(shot)
        assert (described["width"], described["height"]) == (1024, 576) and "path" not in shot["structuredContent"]
        with tempfile.TemporaryDirectory() as folder:
            file = Path(folder) / "Sheet é.png"
            saved = client.call("render.sheet", path=str(file), views=["iso", "iso back"], size=128)
            assert len(saved["content"]) == 1 and struct.unpack(">II", file.read_bytes()[16:24]) == (258, 128)
            both = client.call("render.image", path=str(file), width=200, height=100, mode="raster", include_image=True)
            assert len(both["content"]) == 2 and file.is_file()
            if len(sys.argv) > 2:
                client.call("render.sheet", path=sys.argv[2], views=[
                    "front", "right", "back", "left", "top", "bottom", "iso", "iso back"], size=256, group="Focus")
        nested = client.call("scene.batch", operations=[{"tool": "render.sheet", "arguments": {"size": 128}}])
        assert nested["content"][1]["type"] == "image"
    else:
        print("no desktop renderer in this build, images skipped")
    client.close()

    complete = len(json.dumps(full))
    face_tools = {
        "mesh.zone.store", "mesh.zone.load", "mesh.zone.list", "mesh.zone.copy", "mesh.zone.remove",
        "view.photo.load", "view.photo.mark", "view.photo.contour", "view.photo.solve", "view.photo.list",
        "view.photo.show", "view.photo.save", "view.photo.open", "view.photo.remove",
        "mesh.photo.measure", "mesh.photo.fit_shape", "mesh.preview_image",
        "mesh.face.check", "mesh.face.seat_lids", "mesh.face.bake",
    }
    expected = {
        "sculpt": face_tools,
        "animation": face_tools | {"mesh.morph.extract_zone", "mesh.morph.freeze", "mesh.morph.save", "mesh.morph.load"},
        "production": {"mesh.export_unreal_update", "mesh.preview_image"},
    }
    assert set().union(*expected.values()) <= {tool["name"] for tool in full}
    for name in ("essential", "modeling", "materials", "sculpt", "animation", "production", "cad"):
        client = Mcp(cli, "--tools", name)
        tools = {t["name"]: t for t in client.tools()}
        size = len(json.dumps(list(tools.values())))
        print(f"{name}: {len(tools)} tools, {size / complete:.0%} of the catalogue")
        assert {"scene.inspect", "scene.batch", "tools.find", "tools.invoke"} <= set(tools) and size < complete * .55
        missing = expected.get(name, set()) - tools.keys()
        assert not missing, (name, missing)
        for tool in full:
            if tool["name"] in tools:
                assert tools[tool["name"]] == tool, tool["name"]
        if name == "essential":
            assert size < complete * .2
            found = client.call("tools.find", query="bone weights", limit=4)["structuredContent"]
            assert found["tools"] and any(t["tool"].startswith("rig.") for t in found["tools"])
            exact = client.call("tools.find", query="mesh.loft")["structuredContent"]["tools"][0]
            assert exact["tool"] == "mesh.loft" and "sections" in exact["arguments"]["properties"]
            made = client.call("tools.invoke", tool="light.environment", arguments={"sky": .5})["structuredContent"]
            assert made["sky"] == .5
            bad = client.request("tools/call", {"name": "mesh.add", "arguments": {"type": "blob"}})
            assert bad.get("error") or bad["result"].get("isError"), "Arguments must still be validated"
        client.close()
    unknown = subprocess.run([cli, "mcp", "--tools", "nope"], capture_output=True, text=True, stdin=subprocess.DEVNULL)
    assert unknown.returncode == 1 and "modeling" in unknown.stderr
    print("ai images: ok")


if __name__ == "__main__":
    main()
