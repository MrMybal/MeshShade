# SPDX-License-Identifier: GPL-3.0-or-later
import json
import os
import secrets
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from meshshade_sdk import Client, MeshShadeError


def failure(client, name, /, **arguments):
    try:
        client.invoke(name, **arguments)
    except MeshShadeError:
        return
    raise AssertionError(f"{name} unexpectedly succeeded")


def scene_test(cli, directory):
    saved = directory / "étude.meshshade"
    exported = directory / "laiton.json"
    original = Path(cli).parent / "resources" / "shaderixel-brass.json"
    with Client(cli) as client:
        assert client.invoke("scene.inspect")["objects"] == []
        box = client.invoke("mesh.add", type="box", name="Échantillon", dimensions=[2, 3, 4])
        client.invoke("mesh.array", id=box["id"], count=3, step=[2.25, 0, 0])
        client.invoke("object.transform", id=box["id"], position=[5, 2, 1])
        client.invoke("material.shaderixel_import", id=box["id"])
        client.invoke("material.shaderixel_export", id=box["id"], path=str(exported))
        assert json.loads(exported.read_text(encoding="utf-8")) == json.loads(original.read_text(encoding="utf-8"))
        sphere = client.invoke("mesh.add", type="sphere")
        client.invoke("mesh.sculpt", id=sphere["id"], center=[0, 0, 0.5], radius=0.2, amount=0.1)
        assert client.invoke("history.undo")["changed"]
        assert client.invoke("scene.inspect")["objects"][1]["source"] == "sphere"
        assert client.invoke("history.redo")["changed"]
        assert client.invoke("scene.inspect")["objects"][1]["source"] == "mesh"
        client.invoke("mesh.create", name="Triangle", positions=[[0, 0, 0], [1, 0, 0], [0, 1, 0]],
                      indices=[0, 1, 2])
        failure(client, "mesh.create", name="Invalid", positions=[[0, 0, 0], [1, 0, 0], [0, 1, 0]],
                indices=[0, 1, 3])
        failure(client, "mesh.array", id=box["id"], count=0, step=[2.25, 0, 0])
        client.invoke("view.set", path_preview=True, pitch=0.25, distance=8)
        assert client.invoke("view.inspect")["path_preview"]
        expected = client.invoke("scene.inspect")["objects"]
        assert len(expected) == 3
        rooms = client.invoke("architecture.room", width=5, length=4, height=2.7, thickness=0.2)
        assert len(rooms["ids"]) == 5
        assert client.invoke("history.undo")["changed"]
        assert client.invoke("scene.inspect")["objects"] == expected
        client.invoke("scene.save", path=str(saved))
        client.invoke("scene.save", path=str(saved))  # Repeated save replaces the same document.
        client.invoke("scene.new")
        assert client.invoke("scene.inspect")["objects"] == []
        client.invoke("scene.open", path=str(saved))
        assert client.invoke("scene.inspect")["objects"] == expected
        bad = directory / "invalid.meshshade"
        bad.write_text('{"version":99}', encoding="utf-8")
        failure(client, "scene.open", path=str(bad))
        assert client.invoke("scene.inspect")["objects"] == expected


def mcp_test(cli):
    with subprocess.Popen([cli, "mcp"], text=True, encoding="utf-8",
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process:
        def send(message):
            process.stdin.write(json.dumps({"jsonrpc": "2.0", **message}) + "\n")
            process.stdin.flush()

        try:
            send({"id": 1, "method": "initialize", "params": {"protocolVersion": "2025-11-25",
                  "capabilities": {}, "clientInfo": {"name": "MeshShade smoke", "version": "1"}}})
            assert json.loads(process.stdout.readline())["result"]["serverInfo"]["name"] == "MeshShade"
            send({"method": "notifications/initialized"})
            names = set()
            params = {}
            page_id = 20
            while True:
                send({"id": page_id, "method": "tools/list", "params": params})
                page = json.loads(process.stdout.readline())["result"]
                names.update(tool["name"] for tool in page["tools"])
                if not page.get("nextCursor"):
                    break
                params = {"cursor": page["nextCursor"]}
                page_id += 1
            assert {"scene.inspect", "mesh.sculpt", "view.set", "paint.stroke", "paint.layer_add",
                    "paint.uv_stroke", "physics.bake", "modifier.add", "retopo.project", "retopo.grid_patch"} <= names
            send({"id": 3, "method": "tools/call", "params": {"name": "mesh.add",
                                                            "arguments": {"type": "box"}}})
            assert json.loads(process.stdout.readline())["result"]["structuredContent"]["triangles"] == 12
            send({"id": 4, "method": "tools/call", "params": {"name": "scene.inspect"}})
            assert len(json.loads(process.stdout.readline())["result"]["structuredContent"]["objects"]) == 1
            send({"id": 5, "method": "tools/call", "params": {"name": "mesh.add", "arguments": {"type": "plane"}}})
            plane = json.loads(process.stdout.readline())["result"]["structuredContent"]
            send({"id": 6, "method": "tools/call", "params": {"name": "paint.fill", "arguments":
                  {"id": plane["id"], "channel": "base_color", "value": [.4, .3, .2]}}})
            painted = json.loads(process.stdout.readline())["result"]["structuredContent"]
            assert painted["material"]["paint_channels"] == ["base_color"]
            send({"id": 7, "method": "tools/call", "params": {"name": "physics.configure", "arguments":
                  {"id": plane["id"], "body": {"kind": "collider"}}}})
            collider = json.loads(process.stdout.readline())["result"]["structuredContent"]
            assert collider["physics_body"]["kind"] == "collider"
            send({"id": 8, "method": "tools/call", "params": {"name": "paint.layer_add", "arguments":
                  {"id": plane["id"], "name": "MCP overglaze"}}})
            layer = json.loads(process.stdout.readline())["result"]["structuredContent"]
            send({"id": 9, "method": "tools/call", "params": {"name": "paint.uv_stroke", "arguments":
                  {"id": plane["id"], "layer_id": layer["layer_id"], "channel": "normal", "radius": .08,
                   "brush": "recessed", "dabs": [{"uv": [.5, .6]}]}}})
            stroke = json.loads(process.stdout.readline())["result"]["structuredContent"]
            assert stroke["material"]["paint_layers"] == 2 and "normal" in stroke["material"]["paint_channels"]
            send({"id": 10, "method": "tools/call", "params": {"name": "modifier.add", "arguments":
                  {"id": plane["id"], "type": "array", "parameters": {"count": 2, "step": [2, 0, 0]}}}})
            assert json.loads(process.stdout.readline())["result"]["structuredContent"]["type"] == "array"
            send({"id": 11, "method": "tools/call", "params": {"name": "retopo.project", "arguments":
                  {"target": plane["id"], "origin": [2, 0, 2], "direction": [0, 0, -1]}}})
            assert json.loads(process.stdout.readline())["result"]["structuredContent"]["position"] == [2, 0, 0]
        finally:
            process.stdin.close()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        assert process.returncode == 0


def blender_test(cli, directory, blender):
    blend = directory / "géométrie.blend"
    source = directory / "fixture.py"
    source.write_text(
        "import bpy, sys\n"
        "bpy.ops.object.select_all(action='SELECT')\n"
        "bpy.ops.object.delete()\n"
        "bpy.ops.mesh.primitive_cube_add()\n"
        "obj = bpy.context.object\n"
        "obj.name = 'Evaluated cube'\n"
        "obj.location = (2, 1, 3)\n"
        "obj.modifiers.new('Subdivision', 'SUBSURF').levels = 1\n"
        "bpy.ops.wm.save_as_mainfile(filepath=sys.argv[-1])\n",
        encoding="utf-8",
    )
    subprocess.run([blender, "--background", "--factory-startup", "--python-exit-code", "7",
                    "--python", str(source), "--", str(blend)], check=True, timeout=60,
                   capture_output=True)
    with Client(cli) as client:
        assert client.invoke("scene.import_blender", path=str(blend))["imported"] == 1
        obj = client.invoke("scene.inspect")["objects"][0]
        assert obj["name"] == "Evaluated cube" and obj["triangles"] == 48
        assert obj["position"] == [2, 1, 3]


def desktop_test(desktop):
    with socket.socket() as address:
        address.bind(("127.0.0.1", 0))
        port = address.getsockname()[1]
    token = secrets.token_hex(24)
    with subprocess.Popen([desktop, "--mcp-port", str(port), "--smoke", "180"], text=True,
                          stdout=subprocess.PIPE,
                          env={**os.environ, "MESHSHADE_TOKEN": token}) as process:
        try:
            assert "automation at 127.0.0.1:" in process.stdout.readline()
            with Client(port=port, token=token) as app:
                initial = app.invoke("scene.inspect")
                assert len(initial["objects"]) == 2
                added = app.invoke("mesh.add", type="sphere")
                assert added["id"] == app.invoke("scene.inspect")["selected"]
                app.invoke("view.set", path_preview=True, distance=5.3)
                assert app.invoke("view.inspect")["path_preview"]
                graph = app.invoke("graph.set")
                for workspace in ("graph", "cad", "architecture", "sculpt", "model"):
                    app.invoke("view.set", workspace=workspace)
                    assert app.invoke("view.inspect")["workspace"] == workspace
                    time.sleep(0.12)
                app.invoke("object.remove", id=graph["id"])
            headers = {"Content-Type": "application/json", "Accept": "application/json, text/event-stream",
                       "Authorization": f"Bearer {token}"}

            def request(message):
                endpoint = urllib.request.Request(
                    f"http://127.0.0.1:{port}/mcp", headers=headers,
                    data=json.dumps({"jsonrpc": "2.0", **message}).encode(),
                )
                return urllib.request.urlopen(endpoint, timeout=10)

            with request({"id": 1, "method": "initialize", "params": {"protocolVersion": "2025-11-25",
                         "capabilities": {}, "clientInfo": {"name": "Live smoke", "version": "1"}}}) as response:
                assert json.load(response)["result"]["serverInfo"]["name"] == "MeshShade"
                headers["Mcp-Session-Id"] = response.headers["Mcp-Session-Id"]
                headers["MCP-Protocol-Version"] = "2025-11-25"
            with request({"method": "notifications/initialized"}) as response:
                assert response.status == 202
            with request({"id": 2, "method": "tools/call", "params": {"name": "scene.inspect"}}) as response:
                assert len(json.load(response)["result"]["structuredContent"]["objects"]) == 3
            summary, _ = process.communicate(timeout=60)
            assert process.returncode == 0 and "90 path-traced" in summary
        finally:
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=10)


def ollama_test(cli):
    proposal = {"objects": [{"type": "box", "name": "Pedestal", "dimensions": [2, 2, 1],
                             "position": [0, 0, 0.5]}]}

    class OllamaFixture(BaseHTTPRequestHandler):
        def reply(self, content, content_type):
            self.send_response(200)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(content)))
            self.end_headers()
            self.wfile.write(content)

        def do_GET(self):
            assert self.path == "/api/tags"
            self.reply(b'{"models":[{"model":"meshshade-test"}]}', "application/json")

        def do_POST(self):
            assert self.path == "/api/chat"
            body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
            assert body["model"] == "meshshade-test" and not body.get("tools")
            assert body["stream"] is False and body["format"]["type"] == "object"
            assert body["messages"][-1]["content"] == "Design a pedestal."
            result = json.dumps({"message": {"role": "assistant", "content": json.dumps(proposal)},
                                 "done": True, "done_reason": "stop"}) + "\n"
            self.reply(result.encode(), "application/json")

        def log_message(self, *_):
            pass

    with ThreadingHTTPServer(("127.0.0.1", 0), OllamaFixture) as server:
        worker = threading.Thread(target=server.serve_forever, daemon=True)
        worker.start()
        try:
            env = {**os.environ, "MESHSHADE_OLLAMA_MODEL": "meshshade-test",
                   "MESHSHADE_OLLAMA_URL": f"http://127.0.0.1:{server.server_port}"}
            completed = subprocess.run([cli, "invoke", "ai.suggest_design",
                                       json.dumps({"prompt": "Design a pedestal."})],
                                       env=env, check=False, timeout=15, capture_output=True, text=True)
            assert completed.returncode == 0, completed.stderr
            assert json.loads(completed.stdout) == proposal
            with Client(cli) as client:
                assert client.invoke("scene.inspect")["objects"] == []
                assert len(client.invoke("scene.add_primitives", **proposal)["ids"]) == 1
                assert client.invoke("history.undo")["changed"]
                assert client.invoke("scene.inspect")["objects"] == []
        finally:
            server.shutdown()
            worker.join()


if __name__ == "__main__":
    cli = str(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        scene_test(cli, directory)
        mcp_test(cli)
        blender = os.getenv("MESHSHADE_TEST_BLENDER") or os.getenv("MESHSHADE_BLENDER")
        if blender:
            blender_test(cli, directory, blender)
            print("Blender evaluated mesh import verified.")
    if len(sys.argv) > 2:
        desktop_test(str(Path(sys.argv[2]).resolve()))
        ollama_test(cli)
        print("Desktop loopback, Vulkan presentation and Ollama protocol fixture verified.")
    print("Automation, persistence, materials and MCP verified.")
