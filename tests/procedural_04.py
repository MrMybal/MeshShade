# SPDX-License-Identifier: GPL-3.0-or-later
"""Validate procedural branches and build an editable sample from the public SDK."""

import copy
import math
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from meshshade_sdk import Client, MeshShadeError


def courtyard():
    def node(index, op, inputs=(), **params):
        return {"id": index, "op": op, "inputs": list(inputs), "params": params,
                "ui": [55 + ((index - 1) // 2) * 218, 45 + ((index - 1) % 2) * 145]}

    return {"output": 11, "nodes": [
        node(1, "grid", rows=36, columns=36, width=4.6, height=4.6),
        node(2, "noise_displace", (1,), amplitude=.24, frequency=1.2, octaves=3, seed=75),
        node(3, "primitive", type="box", dimensions=[.06, .09, .34]),
        node(4, "transform", (3,), offset=[0, 0, .15]),
        node(5, "scatter", (2, 4), count=72, min_scale=.55, max_scale=1.65, seed=821),
        node(6, "primitive", type="box", dimensions=[.24, .31, 1.2]),
        node(7, "subdivide", (6,)),
        node(8, "twist", (7,), degrees_per_metre=65, axis="z"),
        node(9, "transform", (8,), offset=[0, 0, .56]),
        node(10, "radial_array", (9,), count=20, radius=2.35, sweep_degrees=257),
        node(11, "merge", (5, 10)),
        node(12, "mirror", (1,), axis="x", offset=2.3, keep_original=False),
    ]}


def exercise(client, output):
    operators = {item["op"]: item for item in client.invoke("graph.describe")["operators"]}
    assert operators["scatter"]["inputs"] == 2 and operators["scatter"]["defaults"]["align_normal"]
    assert len(operators) == 11
    graph = courtyard()

    def branch(node):
        return client.invoke("graph.evaluate", graph=graph, node=node, include_mesh=True)

    grid = branch(1)
    terrain = branch(2)
    assert grid["triangles"] == 2 * 35**2 and grid["vertices"] == 36**2
    assert terrain["bounds"]["max"][2] > 0 > terrain["bounds"]["min"][2]
    assert grid["mesh"]["uv"] == terrain["mesh"]["uv"]
    assert branch(8)["mesh"]["positions"] != branch(7)["mesh"]["positions"]
    assert branch(10)["triangles"] == 20 * branch(8)["triangles"]
    mirror = branch(12)["mesh"]
    assert mirror["indices"][:3] == [grid["mesh"]["indices"][i] for i in [0, 2, 1]]
    assert math.isclose(mirror["positions"][0][0], 6.9, abs_tol=1e-5)
    flowers = branch(5)
    assert flowers == branch(5) and flowers["triangles"] == 72 * 12
    seed = graph["nodes"][4]["params"]
    seed["seed"] += 1
    assert flowers["mesh"] != branch(5)["mesh"]
    seed["seed"] -= 1
    initial = client.invoke("graph.set", name="Courtyard", graph=graph)
    obj = initial["id"]
    before = client.invoke("scene.inspect")
    client.invoke("graph.layout", id=obj, nodes=[{"id": 1, "position": [80, 45]}])
    after = client.invoke("scene.inspect")
    assert before["content_revision"] == after["content_revision"]
    assert after["objects"][0]["design"]["nodes"][0]["ui"] == [80, 45]

    cyclic = copy.deepcopy(graph)
    cyclic["nodes"][4]["inputs"][0] = 11
    try:
        client.invoke("graph.set", id=obj, graph=cyclic)
    except MeshShadeError as error:
        assert error.code == "GraphCycle"
    else:
        raise AssertionError("Reachable cycle was accepted")
    assert client.invoke("scene.inspect")["objects"][0] == after["objects"][0]
    client.invoke("object.remove", id=obj)

    # Separate output objects use different materials and keep their graphs editable.
    for name, output_node, color, z in (
        ("Terrain", 2, [0.28, 0.39, 0.29], 0.28),
        ("Seeded scatter", 5, [0.53, 0.75, 0.49], 0.28),
        ("Radial pavilion", 10, [0.21, 0.56, 0.65], 0.28),
    ):
        result = client.invoke("graph.set", name=name, graph={**graph, "output": output_node}, position=[0, 0, z])
        client.invoke("material.set", id=result["id"], color=color, roughness=.44, metallic=.19)
    base = client.invoke("mesh.add", type="box", name="Foundation", dimensions=[4.7, 4.7, .16], position=[0, 0, .06])
    client.invoke("material.set", id=base["id"], color=[.22, .25, .29], roughness=.68, metallic=.05)
    client.invoke("object.select", id=result["id"])
    client.invoke("light.set", slot=1, kind="area", vector=[-4, -1, 5], color=[.52, .78, 1], intensity=24, radius=.7)
    client.invoke("view.set", workspace="graph", target=[0, 0, .6], distance=9.3, yaw=-.91, pitch=.66)
    path = output / "Procedural-Courtyard.meshshade"
    client.invoke("scene.save", path=str(path))
    client.invoke("scene.open", path=str(path))
    saved = client.invoke("graph.evaluate", id=result["id"], node=5, include_mesh=True)
    assert saved == flowers


def main():
    with Client(str(Path(sys.argv[1]).resolve())) as client:
        if len(sys.argv) > 2:
            output = Path(sys.argv[2]).resolve()
            output.mkdir(parents=True, exist_ok=True)
            exercise(client, output)
        else:
            with tempfile.TemporaryDirectory() as temp:
                exercise(client, Path(temp))
    print("Grid, noise, twist, radial arrays, mirror, scatter, layout and graph persistence verified.")


if __name__ == "__main__":
    main()
