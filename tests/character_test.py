# SPDX-License-Identifier: GPL-3.0-or-later
"""Offline character authoring via the installed JSONL client and MCP stdio."""
import json
import math
from pathlib import Path
import subprocess
import sys
import tempfile

cli = Path(sys.argv[1]).resolve()
sys.path.insert(0, str(cli.parent / "resources"))
from meshshade_sdk import Client, MeshShadeError
from meshshade_exchange import read_gltf

operations = {"rig.transfer_skin", "rig.refit_armature", "mesh.rbf_fit_asset", "mesh.verify_canonical",
              "mesh.morph.extract_delta", "mesh.morph.apply", "mesh.morph.export_cydna"}
triangle = [[-1, 0, 0], [1, 0, 0], [0, 1, 0]]
uv = [[0, 0], [1, 0], [.5, 1]]


def create(c, points, indices=(0, 1, 2), **params):
    return c.invoke("mesh.create", name="test", positions=points, indices=indices, **params)["id"]


def reject(fn, *args, **kw):
    try:
        fn(*args, **kw)
    except MeshShadeError:
        return
    raise AssertionError("Invalid edit succeeded")


def weights(c, obj):
    rows = c.invoke("rig.weights_read", id=obj)["weights"]
    assert all(abs(sum(row[1::2]) - 1) < 1e-6 and min(row[1::2]) > 0 for row in rows)
    return [dict(zip(row[::2], row[1::2])) for row in rows]


def bone(c, obj, i, **options):
    return c.invoke("rig.bone_add", id=obj, name=f"B{i}", head=[0, 0, 0], tail=[0, 1, 0], **options)["bone"]


def rigging(c, folder):
    base = create(c, triangle, uv=uv)
    for i in range(512):
        assert bone(c, base, i, parent=i) == i + 1
    reject(bone, c, base, 512)
    c.invoke("rig.bind", id=base)
    assert len(weights(c, base)[0]) == 4
    c.invoke("rig.bind", id=base, max_influences=8)
    assert len(weights(c, base)[0]) == 8
    c.invoke("rig.weights_set", id=base, vertices=[dict(vertex=i, weights=[j, 1]) for i, j in enumerate((1, 2, 512))])
    c.invoke("rig.key_set", id=base, bone=512, frame=2, position=[0, 0, 1])
    frame = c.invoke("rig.frame", id=base, frame=2, mesh=True)
    assert math.dist(frame["mesh"]["positions"][2], [0, 1, 1]) < 1e-5
    asset = create(c, [[0, .5, .01], [-.5, .25, .01], [.1, .1, .01]])
    c.transfer_skin(base, asset)
    original = weights(c, asset)
    assert original[0] == {1: .25, 2: .25, 512: .5}, original
    c.transfer_skin(base, asset, smoothing_iterations=2)
    assert weights(c, asset) != original
    reject(c.transfer_skin, base, asset, max_distance=.001)
    assert c.invoke("history.undo")["changed"]
    assert weights(c, asset) == original
    target = create(c, [[x * 1.5, y * 1.2, z + .25] for x, y, z in triangle], uv=uv)
    assert c.refit_armature(base, target)["bound"]
    last = c.invoke("rig.inspect", id=target)["bones"][-1]
    assert last["parent"] == 511 and last["keys"]
    assert math.dist(last["head"], [0, 0, .25]) < 1e-6 and math.dist(last["tail"], [0, 1.2, .25]) < 1e-6
    assert c.rbf_fit_asset(base, target, asset, transfer_skin=True, smoothing_iterations=1)["bound"]
    assert weights(c, asset)
    path = str(folder / "512.meshshade")
    c.invoke("scene.save", path=path)
    c.invoke("scene.open", path=path)
    assert len(c.invoke("rig.inspect", id=asset)["bones"]) == 512
    # The nearest opposing surface must not hide a farther eligible triangle.
    layers = create(c, triangle + [[x, y, .1] for x, y, _ in triangle], [0, 1, 2, 3, 5, 4])
    for i in range(2):
        bone(c, layers, i)
    c.invoke("rig.bind", id=layers)
    c.invoke("rig.weights_set", id=layers, vertices=[dict(vertex=i, weights=[1 + i // 3, 1]) for i in range(6)])
    cloth = create(c, [[x, y, .09] for x, y, _ in triangle])
    c.transfer_skin(layers, cloth)
    assert weights(c, cloth)[0] == {2: 1}
    c.transfer_skin(layers, cloth, min_normal_dot=.5)
    assert weights(c, cloth)[0] == {1: 1}


def fit(c):
    # Closed, outward-wound cube, deformed non-affinely at a lower corner.
    cube = [[x, y, z] for z in (-1, 1) for x, y in ((-1, -1), (1, -1), (1, 1), (-1, 1))]
    indices = [0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4, 1, 2, 6, 1, 6, 5,
               2, 3, 7, 2, 7, 6, 3, 0, 4, 3, 4, 7]
    base = create(c, cube, indices)
    deformed = [[x * 1.2, y, z + .25] for x, y, z in cube]
    deformed[0][0] -= .2
    target = create(c, deformed, indices)
    patch = create(c, [[-.2, -.2, .9], [.2, -.2, .9], [0, .25, .9]], uv=uv)
    before = c.invoke("mesh.read", id=patch)
    reject(c.rbf_fit_asset, base, target, patch, transfer_skin=True)
    assert c.invoke("mesh.read", id=patch) == before
    c.rbf_fit_asset(base, target, patch, push_outside_margin=.02)
    fitted = c.invoke("mesh.read", id=patch)
    assert fitted["indices"] == before["indices"] and fitted["uv"] == uv
    assert all(math.isfinite(x) for k in ("positions", "normals") for v in fitted[k] for x in v)
    assert all(1.27 <= p[2] <= 1.271 for p in fitted["positions"]), fitted
    # An identity fit must leave fine details unchanged.
    c.rbf_fit_asset(base, base, patch)
    assert c.invoke("mesh.read", id=patch)["positions"] == fitted["positions"]


def morphs(c, folder):
    neutral = create(c, triangle, uv=uv)
    shape = create(c, [[-1, 0, 0], [1, 0, 0], [0, 1, .25]], uv=uv)
    rest = c.invoke("mesh.read", id=neutral)
    expected = c.invoke("mesh.read", id=shape)
    assert c.verify_canonical(neutral, shape)["valid"]
    assert c.morph_extract_delta(neutral, shape, "JawOpen", category="FacsExpression")["count"] == 3
    c.morph_apply(neutral, "JawOpen")
    read = lambda: c.invoke("mesh.read", id=neutral, evaluated=True)
    assert read()["positions"] == expected["positions"]
    assert math.dist(read()["normals"][0], expected["normals"][0]) < 1e-6
    c.morph_apply(neutral, "JawOpen", .5)
    assert read()["positions"][2][2] == .125
    c.morph_edit(neutral, "Blink", category="FacsCorrective")
    assert read()["positions"] == triangle
    c.invoke("mesh.stroke", id=neutral, brush="inflate", radius=.3, strength=.25, dabs=[dict(center=[0, 1, 0])])
    assert read()["positions"] == expected["positions"]
    assert c.organic(neutral, "inflate", [-2]*3, [2]*3, apply=True, amount_cm=.5)["id"] == neutral
    assert read()["positions"] != expected["positions"]
    c.invoke("history.undo")
    c.morph_edit(neutral)
    assert read()["positions"][2][2] == .375
    assert c.invoke("mesh.read", id=neutral) == rest
    reject(c.invoke, "mesh.subdivide", id=neutral)
    reject(c.morph_extract_delta, neutral, create(c, triangle, [0, 2, 1]), "Reindexed")
    project = folder / "Shapes.meshshade"
    c.invoke("scene.save", path=str(project))
    c.invoke("scene.new")
    c.invoke("scene.open", path=str(project))
    assert read()["positions"][2][2] == .375
    output = folder / "jaw.json"
    c.morph_export_cydna(neutral, output, name="JawOpen")
    data = json.loads(output.read_text(encoding="utf-8"))
    assert data["vertex_count"] == 3 and data["schema"] == "meshshade.cydna.morphs.v1"
    jaw, = data["targets"]
    assert jaw["weight"] == .5 and jaw["name"] == "JawOpen" and jaw["category"] == "FacsExpression"
    pack = folder / "jaw.cydnapack"
    c.morph_export_cydna(neutral, pack, name="JawOpen", part="Head")
    assert pack.read_bytes()[:12] == b"CYDNAPCK\x01\0\0\0"
    positions = [list(v) for v in triangle]
    for i, dp, dn in jaw["deltas"]:
        positions[i] = [a + b for a, b in zip(positions[i], dp)]
        assert any(dn)
    assert positions == expected["positions"]


def canonical(c):
    base = create(c, triangle, uv=uv)
    assert not c.verify_canonical(base, create(c, triangle))["uv_count"]
    assert not c.verify_canonical(base, create(c, triangle + [[3, 4, 5]]))["vertex_count"]
    assert not c.verify_canonical(base, create(c, triangle[::-1], uv=uv))["vertex_order"]
    reverse = c.verify_canonical(base, create(c, triangle, [0, 2, 1], uv=uv))
    assert not reverse["valid"] and reverse["inverted_faces"] == 1
    flipped = create(c, triangle, uv=uv, normals=[[0, 0, -1]] * 3)
    assert c.verify_canonical(base, flipped)["inverted_normals"] == 3
    mirrored = create(c, [[-y, x, z] for x, y, z in triangle])
    assert c.verify_canonical(mirrored, mirrored, mirror_axis="Y")["valid"]
    corners = [[-1, 0, 0], [1, 0, 0], [1, 1, 0], [-1, 1, 0]]
    asymmetric = create(c, corners, [0, 1, 2, 0, 2, 3])
    assert c.verify_canonical(asymmetric, asymmetric)["asymmetric_faces"] == 2
    quad = create(c, corners, [0, 1, 2, 0, 2, 3], face_sizes=[4])
    assert c.verify_canonical(quad, quad)["valid"]
    split = [corners[i] for i in [0, 1, 2, 0, 2, 3]]
    coords = uv + [[.25, 0], [.75, 1], [0, 1]]
    seam = create(c, split, list(range(6)), uv=coords)
    coords[3] = coords[0]
    broken = create(c, split, list(range(6)), uv=coords)
    assert c.verify_canonical(seam, broken, symmetry=False)["broken_seams"] == 1


def mcp(folder):
    with subprocess.Popen([cli, "mcp"], text=True, encoding="utf-8", stdin=subprocess.PIPE, stdout=subprocess.PIPE) as p:
        # MCP forbids using an id twice in a session.
        ids = iter(range(1, 1000))

        def rpc(method, params, answered=True):
            request = dict(jsonrpc="2.0", method=method, params=params)
            if answered:
                request["id"] = next(ids)
            p.stdin.write(json.dumps(request) + "\n")
            p.stdin.flush()
            if answered:
                return json.loads(p.stdout.readline())["result"]

        def call(name, /, **args):
            result = rpc("tools/call", {"name": name, "arguments": args})
            assert not result.get("isError"), result
            return result["structuredContent"]

        rpc("initialize", dict(protocolVersion="2025-11-25", capabilities={}, clientInfo=dict(name="offline", version="1")))
        rpc("notifications/initialized", {}, False)
        page, names = {}, set()
        while True:
            result = rpc("tools/list", page)
            names.update(t["name"] for t in result["tools"])
            if "nextCursor" not in result:
                break
            page = dict(cursor=result["nextCursor"])
        assert operations <= names
        body, target, asset = [call("mesh.create", name=name, positions=triangle, indices=[0, 1, 2])["id"]
                               for name in ("Body", "Style", "Shirt")]
        call("rig.bone_add", id=body, name="Root", head=[0, 0, 0], tail=[0, 1, 0])
        call("rig.bind", id=body)
        assert call("mesh.verify_canonical", id=target, reference=body)["valid"]
        call("rig.refit_armature", id=target, base_body=body)
        call("mesh.rbf_fit_asset", id=asset, base_body=body, target_body=target)
        assert call("rig.transfer_skin", id=asset, source=target)["bound"]
        call("mesh.morph.extract_delta", id=body, target=target, name="Style")
        call("mesh.morph.apply", id=body, name="Style", weight=.7)
        assert call("mesh.morph.export_cydna", id=body, path=str(folder / "mcp.json"))["targets"] == 1
        p.stdin.close()
        assert p.wait(timeout=10) == 0


def interchange(c, folder):
    obj = create(c, triangle, uv=uv)
    for i in range(512):
        bone(c, obj, i)
    c.invoke("rig.bind", id=obj, max_influences=8)
    row = [value for j in (1, 2, 3, 4, 5, 6, 7, 512) for value in (j, .125)]
    c.invoke("rig.weights_set", id=obj, vertices=[dict(vertex=0, weights=row)])
    shape = create(c, [[-1, 0, 0], [1, 0, 0], [0, 1, .25]], uv=uv)
    c.morph_extract_delta(obj, shape, "Jaw", weight=.75)
    for ext in (".glb", ".gltf"):
        path = folder / ("Face" + ext)
        c.invoke("scene.export_file", id=obj, path=str(path))
        doc, _ = read_gltf(path)
        assert len(doc["skins"][0]["joints"]) == 512
        mesh = doc["meshes"][0]
        prim = mesh["primitives"][0]
        assert mesh["weights"] == [.75] and mesh["extras"]["targetNames"] == ["Jaw"]
        assert {"JOINTS_0", "JOINTS_1", "WEIGHTS_0", "WEIGHTS_1"} <= prim["attributes"].keys()
        assert set(prim["targets"][0]) == {"POSITION", "NORMAL"}
        restored = c.invoke("scene.import_file", path=str(path))["selected"]
        assert weights(c, restored)[0] == dict(zip(row[::2], row[1::2]))
        actual = c.invoke("mesh.read", id=restored, evaluated=True)
        assert math.dist(actual["positions"][2], [0, 1, .1875]) < 1e-5
        assert math.dist(actual["normals"][2], c.invoke("mesh.read", id=obj, evaluated=True)["normals"][2]) < 1e-5

    # A non-sequential first face exercises the loop-to-rest mapping without a skeleton.
    corners = triangle + [[0, -1, 0]]
    coords = uv + [[.5, -1]]
    indices = [1, 2, 0, 0, 3, 1]
    neutral = create(c, corners, indices, uv=coords)
    target = create(c, corners[:2] + [[0, 1, .25], corners[3]], indices, uv=coords)
    c.morph_extract_delta(neutral, target, "Style", weight=1)
    path = folder / "Static.glb"
    c.invoke("scene.export_file", id=neutral, path=str(path))
    restored = c.invoke("scene.import_file", path=str(path))["selected"]
    assert c.verify_canonical(neutral, restored)["valid"]
    assert c.invoke("mesh.read", id=restored, evaluated=True)["positions"] == c.invoke("mesh.read", id=target)["positions"]


with tempfile.TemporaryDirectory() as temp, Client(cli) as client:
    folder = Path(temp)
    if "--exchange" in sys.argv:
        interchange(client, folder)
    else:
        rigging(client, folder)
        fit(client)
        morphs(client, folder)
        canonical(client)
        mcp(folder)
