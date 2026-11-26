# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise sculpt propagation, pressure, and history through the installed SDK host."""

import math
from pathlib import Path
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from meshshade_sdk import Client, MeshShadeError


def exercise(client, directory):
    obj = client.invoke("mesh.create", name="Subdivision test",
                        positions=[[0, 0, 0], [2, 0, 0], [0, 2, 0]], indices=[0, 1, 2])["id"]

    def level(number):
        client.invoke("mesh.sculpt_level", id=obj, level=number)
        return client.invoke("mesh.read", id=obj)

    def stroke(brush, center, radius, strength, pressure=1, **fields):
        return client.invoke("mesh.stroke", id=obj, brush=brush, radius=radius, strength=strength,
                             dabs=[{"center": center, "pressure": pressure}], **fields)

    for _ in range(2):
        client.invoke("mesh.subdivide", id=obj)
    stroke("inflate", [1, 0, 0], 0.2, 0.24, pressure=0.5)
    fine_before = client.invoke("mesh.read", id=obj)
    assert math.isclose(fine_before["positions"][3][2], 0.12, abs_tol=1e-6)
    level(0)
    assert stroke("inflate", [0, 0, 0], 1, 0.4)["sculpt_levels"] == 3
    assert client.invoke("history.undo")["changed"]
    assert client.invoke("mesh.read", id=obj)["positions"][0][2] == 0
    assert client.invoke("history.redo")["changed"]
    fine_after = level(2)
    assert fine_after["indices"] == fine_before["indices"]
    assert math.isclose(fine_after["positions"][3][2], 0.32, abs_tol=1e-6)
    assert math.isclose(fine_after["positions"][0][2], 0.4, abs_tol=1e-6)
    level(0)
    stroke("mask", [0, 0, 0.4], 0.5, 0.8)
    assert math.isclose(level(2)["mask"][3], 0.4, abs_tol=1e-6)
    level(0)
    path = directory / "Sculpt-levels.meshshade"
    client.invoke("scene.save", path=str(path))
    client.invoke("scene.open", path=str(path))
    saved = level(2)
    assert saved["positions"] == fine_after["positions"]
    assert math.isclose(saved["mask"][3], 0.4, abs_tol=1e-6)
    level(0)
    assert client.invoke("mesh.subdivide", id=obj)["sculpt_level"] == 3
    assert level(2) == saved
    level(0)
    assert client.invoke("mesh.sculpt_delete_higher", id=obj)["sculpt_levels"] == 1
    client.invoke("history.undo")
    assert level(2) == saved
    try:
        stroke("inflate", [0, 0, 0], 4, 0.5, expected_content_revision=0)
    except MeshShadeError as error:
        assert error.code == "SceneChanged"
    else:
        raise AssertionError("A stroke for a stale scene was accepted")

    demo = client.invoke("mesh.add", type="sphere", name="Sculpt study",
                         dimensions=[2, 2, 2], position=[0, 0, 1.03])["id"]
    client.invoke("object.remove", id=obj)
    for _ in range(3):
        current = client.invoke("mesh.subdivide", id=demo)
    assert current["vertices"] >= 4096
    start = time.perf_counter()
    for brush, latitude, strength in (("clay", .3, .045), ("pinch", .3, .55), ("crease", -.22, .65)):
        dabs = []
        for tick in range(96):
            angle = tick * math.tau / 96
            z = latitude + .12 * math.sin(5 * angle)
            radius = math.sqrt(1 - z * z)
            dabs.append({"center": [radius * math.cos(angle), radius * math.sin(angle), z],
                         "pressure": .7 + .3 * math.cos(angle) ** 2})
        client.invoke("mesh.stroke", id=demo, brush=brush, radius=.24, strength=strength, dabs=dabs)
    print(f"Three 96-dab strokes on {current['vertices']:,} vertices took {time.perf_counter() - start:.2f}s.")
    client.invoke("view.set", workspace="sculpt", target=[0, 0, 1], distance=4.2)
    client.invoke("scene.save", path=str(directory / "Sculpt-study.meshshade"))


def main():
    with Client(str(Path(sys.argv[1]).resolve())) as client:
        if len(sys.argv) > 2:
            output = Path(sys.argv[2]).resolve()
            output.mkdir(parents=True, exist_ok=True)
            exercise(client, output)
        else:
            with tempfile.TemporaryDirectory() as temp:
                exercise(client, Path(temp))
    print("Higher-level detail, masks, pressure, history, and persistence verified.")


if __name__ == "__main__":
    main()
