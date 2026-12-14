# SPDX-License-Identifier: GPL-3.0-or-later
"""Project an industrial vent onto two triangles. Uses only Python and MeshShade.

Pass a CLI with material.bake_high_to_low and a new output directory.
The saved project keeps its hidden high poly and all maps alongside it.
"""
import argparse
import math
from pathlib import Path
import sys


def relief(x, y):
    """Metres. A bevelled frame, countersunk fasteners and recessed louvers."""
    def ramp(v):
        t = min(1., max(0., v))
        return t*t*(3-2*t)

    def edge(a, b, w, h, r):
        dx, dy = abs(a) - w + r, abs(b) - h + r
        return math.hypot(max(dx, 0), max(dy, 0)) + min(max(dx, dy), 0) - r

    d = edge(x, y, .46, .46, .055)
    z = .012*ramp(-d/.017) - .005*ramp(1-abs(d+.033)/.008)
    z -= .014*ramp(-edge(x, y, .353, .36, .038)/.014)
    # The center spine divides each vent into a matching pair.
    row = min(4, max(-4, round(y/.072)))
    v = y - row*.072
    dist = edge(abs(x)-.17, v, .154, .026, .016)
    z -= (.016 - .36*v)*ramp(-dist/.01)
    z += .005*ramp(1-abs(dist-.002)/.006)
    u, v = abs(x)-.397, abs(y)-.397
    r = math.hypot(u, v)
    z -= .012*ramp((.033-r)/.008)
    z += .011*ramp((.024-r)/.005)
    z -= .006*ramp((.004-abs(.84*v-.54*u))/.003)*ramp((.017-r)/.004)
    return z


def build(cli, folder, mode):
    sys.path.insert(0, str(cli.parent / "resources"))
    from meshshade_sdk import Client

    folder.mkdir(parents=True, exist_ok=False)
    n = 400
    positions = [(i/n-.5, j/n-.5, relief(i/n-.5, j/n-.5))
                 for j in range(n+1) for i in range(n+1)]
    indices = [k for j in range(n) for i in range(n) for a in [j*(n+1)+i]
               for k in (a, a+1, a+n+2, a, a+n+2, a+n+1)]
    with Client(str(cli)) as c:
        high = c.invoke("mesh.create", name="Vent_High", positions=positions, indices=indices)["id"]
        uv = [(0,0), (1,0), (1,1), (0,1)]
        low = c.invoke("mesh.create", name="Vent_Low", positions=[(u-.5, v-.5, 0) for u, v in uv],
                       indices=[0,1,2,0,2,3], uv=uv, face_sizes=[4])["id"]
        for obj in (high, low):
            c.invoke("material.set", id=obj, color=[.22,.31,.38], roughness=.35, metallic=.68)
        c.invoke("object.visibility", id=high, visible=False)
        result = c.bake_high_to_low(high, low, folder / "Maps", resolution=512,
                                    front=.04, back=.04, rays=16, attach=True)
        print(result, flush=True)
        if result["misses"]:
            raise RuntimeError("The projection did not cover the whole tile")
        # Height is attached by the bake. POM offsets the normal and masks at oblique angles.
        c.parallax(low, .04, min_steps=8, max_steps=32)
        c.invoke("view.set", target=[0,0,0], pitch=.92, yaw=-1.42, distance=2.09,
                 cyveyl_preview=mode == "cyveyl_rt")
        c.invoke("light.set", slot=0, kind="sun", vector=[-.52,.67,.53], intensity=3.5)
        project = str(folder / "Vent.meshshade")
        c.invoke("scene.save", path=project)
        c.invoke("scene.open", path=project)
        image = c.invoke("render.image", path=str(folder / "Vent.png"), mode=mode,
                         width=768, height=768, samples=16, denoise=True)
        assert image["triangles"] == 2, image
        print(image)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("cli", type=Path)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--mode", choices=["path", "cyveyl_rt"], default="path")
    args = parser.parse_args()
    build(args.cli.resolve(), args.folder.resolve(), args.mode)
