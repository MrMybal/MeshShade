# SPDX-License-Identifier: GPL-3.0-or-later
"""Linked placements, static LOD batches and non-destructive volume reconstruction."""
import json
from pathlib import Path
import tempfile

from scene_scale import cli, Client, rejected


with Client(str(cli)) as c, tempfile.TemporaryDirectory() as work:
    call = c.invoke
    path = Path(work) / "scene.meshshade"
    a = call("mesh.add", type="box", dimensions=[1, 1, 1])["id"]
    b = c.instance(a, [2, 0, 0])
    c.socket(a, "right", "dock", [.5, 0, 0], [1, 0, 0])
    assert c.sockets(b)[0]["position"] == c.sockets(a)[0]["position"]
    assert c.sockets(b)[0]["world"]["position"][0] == 2.5
    call("material.set", id=b, color=[.5, .2, .4], metallic=.3, roughness=.5)
    rejected(c, "object.remove", id=a)
    rejected(c, "mesh.bevel", id=b, radius=.04)
    c.bevel(a, .04)
    assert call("mesh.read", id=b) == call("mesh.read", id=a)
    call("scene.save", path=str(path))
    data = json.loads(path.read_bytes())
    follower = data["objects"][1]
    assert data["version"] == 9 and follower["instance_of"] == a and "mesh" not in follower
    call("scene.open", path=str(path))
    restored = call("scene.inspect")["objects"][1]
    assert restored["position"][0] == 2 and restored["material"]["color"][0] == .5
    c.detach(b)
    call("socket.remove", id=b, name="right")
    assert not c.sockets(b) and c.sockets(a)
    call("history.undo")
    call("history.undo")
    assert call("scene.inspect")["objects"][1]["instance_of"] == a
    follower["instance_of"] = b
    path.write_text(json.dumps(data))
    rejected(c, "scene.open", path=str(path))

    call("scene.new", reset_history=True)
    a = call("mesh.add", type="box", dimensions=[1, 1, 1])["id"]
    c.socket(a, "right", "dock", [.5, 0, 0], [1, 0, 0])
    c.socket(a, "left", "dock", [-.5, 0, 0], [-1, 0, 0])
    call("scene.save", path=str(path))
    call("scene.new", reset_history=True)
    layout = dict(instances=[dict(id="P1", module="A", origin_m=[0, 0, 0]),
                             dict(id="P2", module="A", origin_m=[1, 0, 0])],
                  links=[[["P1", "right"], ["P2", "left"]]])
    result = c.assemble(layout, {"A": path})
    assert result["instances"] == 1 and not result["issues"]
    a, b = result["ids"]["P1"], result["ids"]["P2"]
    spec = json.loads(path.read_bytes())
    spec["objects"][0]["sockets"][0]["type"] = "cargo"
    path.write_text(json.dumps(spec))
    assert c.refresh_source(a, path)["issues"][0]["reason"] == "incompatible"
    assert not call("scene.check_connections")["issues"]
    assert c.refresh_source(a, path, apply=True)["placements"] == 2
    assert call("scene.check_connections")["issues"]
    call("history.undo")
    assert not call("scene.check_connections")["issues"]
    call("object.transform", id=b, position=[2, 0, 0])
    assert call("scene.check_connections")["issues"][0]["reason"] == "gap"
    call("history.undo")
    assert not c.generate_lods([a], [.5])["levels"]
    assert len(call("scene.inspect")["objects"]) == 2

    call("scene.new", reset_history=True)
    a = call("mesh.add", type="sphere", dimensions=[1, 1, 1])["id"]
    b = c.instance(a, [2, 0, 0])
    rejected(c, "mesh.generate_lods", ids=[a], ratios=[.3, .7])
    rejected(c, "mesh.generate_lods", ids=[a, a], ratios=[.3])
    result = c.generate_lods([a, b], [.8, .5])
    assert result["unique_sources"] == 1
    levels = result["levels"]
    assert len(levels) == 4 and levels[0]["triangles"] > levels[1]["triangles"]
    assert call("mesh.read", id=levels[0]["id"]) == call("mesh.read", id=levels[2]["id"])
    call("history.undo")
    assert len(call("scene.inspect")["objects"]) == 2
    params = dict(mode="base", resolution=28, strength=.85, dimensions=[2, 1, 1])
    preview = c.reconstruct_volume(a, **params)
    assert not preview["applied"] and preview["changed_voxels"] > 0
    assert len(call("scene.inspect")["objects"]) == 2
    protected = c.reconstruct_volume(a, **params, protect=[dict(min=[-5]*3, max=[5]*3)])
    assert protected["changed_voxels"] == 0
    rejected(c, "mesh.reconstruct_volume", id=a, apply=True, expected_document_stamp=0)
    rejected(c, "mesh.reconstruct_volume", id=a, protect=[dict(min=[1]*3, max=[0]*3)])
    result = c.reconstruct_volume(a, apply=True, **params)
    topo = result["topology"]
    assert result["requires_reprojection"] and topo == preview["topology"]
    assert topo["components"] == 1 and topo["closed_oriented_manifold"] and not topo["self_intersections"]
    assert not call("scene.inspect")["objects"][0]["visible"]
    call("history.undo")
    assert len(call("scene.inspect")["objects"]) == 2

print("Linked placements, LODs and volume reconstruction passed")
