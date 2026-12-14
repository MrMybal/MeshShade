# SPDX-License-Identifier: GPL-3.0-or-later
"""Synchronous Python client for one MeshShade document."""

import json
import math
import subprocess
import tempfile
from pathlib import Path
import urllib.error
import urllib.request


class MeshShadeError(RuntimeError):
    def __init__(self, code, message):
        self.code = code
        super().__init__(message)


class Client:
    def __init__(self, executable=None, *, port=None, token=None):
        if (executable is None) == (port is None):
            raise ValueError("Provide a CLI executable or a desktop port")
        if port is not None and (not isinstance(port, int) or not 1 <= port <= 65535 or not token):
            raise ValueError("Provide a valid desktop port and token")
        self.port, self.token = port, token
        self.process = None
        if executable is not None:
            self.process = subprocess.Popen(
                [executable, "jsonl"], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                text=True, encoding="utf-8",
            )
        self.closed = False

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()

    def close(self):
        if self.closed:
            return
        self.closed = True
        if self.process is not None:
            self.process.stdin.close()
            try:
                self.process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.process.terminate()
                try:
                    self.process.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    self.process.kill()
                    self.process.wait()
            finally:
                self.process.stdout.close()

    def _request(self, request):
        if self.closed:
            raise MeshShadeError("Closed", "The MeshShade client is closed")
        body = json.dumps(request, ensure_ascii=True, allow_nan=False)
        if self.process is not None:
            try:
                self.process.stdin.write(body + "\n")
                self.process.stdin.flush()
                payload = self.process.stdout.readline()
            except BrokenPipeError as error:
                raise MeshShadeError("ConnectionClosed", "MeshShade CLI stopped") from error
            if not payload:
                raise MeshShadeError("ConnectionClosed", "MeshShade CLI stopped")
            response = json.loads(payload)
        else:
            req = urllib.request.Request(
                f"http://127.0.0.1:{self.port}/v1", data=body.encode("utf-8"),
                headers={"Content-Type": "application/json", "Authorization": f"Bearer {self.token}"},
            )
            # The document lives on the same machine, independent of ambient HTTP proxies.
            opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
            try:
                with opener.open(req, timeout=150) as stream:
                    response = json.load(stream)
            except urllib.error.HTTPError as error:
                try:
                    response = json.loads(error.read())
                except (ValueError, UnicodeError):
                    raise MeshShadeError(str(error.code), error.reason) from error
                if not isinstance(response, dict) or "error" not in response:
                    raise MeshShadeError(str(error.code), error.reason) from error
        if "error" in response:
            error = response["error"]
            raise MeshShadeError(error["code"], error["message"])
        return response

    def describe(self):
        return self._request({"method": "describe"})["operations"]

    def invoke(self, name, /, **arguments):
        request = {"method": "invoke", "name": name, "arguments": arguments}
        if name == "mesh.create":
            # Keep large arrays off the bounded JSONL / localhost transport.
            if (len(arguments.get("indices", ())) > 50000 or len(arguments.get("positions", ())) > 10000
                    or len(json.dumps(request, ensure_ascii=True, allow_nan=False)) > 1024 * 1024):
                with tempfile.TemporaryDirectory(prefix="meshshade-") as directory:
                    path = Path(directory) / "mesh.json"
                    with path.open("w", encoding="utf-8") as file:
                        json.dump(arguments, file, allow_nan=False, separators=(",", ":"))
                    return self.invoke("mesh.create_file", path=str(path))
        return self._request(request)


    # Coordinates are metres, Euler angles are degrees. Creation helpers return
    # an object ID so it can be passed directly to every subsequent operation.
    def extrude(self, profile, height, **options):
        """Extrude a simple open list of XY corners along positive Z."""
        return self.invoke("mesh.extrude_profile", profile=profile, height=height, **options)["id"]

    def sweep(self, profile, path, **options):
        """Carry a closed profile along a 3D polyline with minimal rotation."""
        return self.invoke("mesh.sweep", profile=profile, path=path, **options)["id"]

    def loft(self, sections, path, **options):
        """Interpolate matching outlines at successive path points."""
        return self.invoke("mesh.loft", sections=sections, path=path, **options)["id"]

    def tube(self, path, radius, **options):
        return self.invoke("mesh.tube", path=path, radius=radius, **options)["id"]

    def beam(self, start, end, width, height=None, *, chamfer=0, **options):
        return self.sweep(rectangle(width, width if height is None else height, chamfer),
                          [start, end], **options)

    def panel(self, width, height, depth, *, chamfer=0, bevel=0, **options):
        """XY panel with optional clipped corners and bevels on both rims."""
        outer = rectangle(width, height, chamfer)
        if not bevel:
            return self.extrude(outer, depth, **options)
        if bevel <= 0 or 2 * bevel >= min(width, height, depth):
            raise ValueError("Bevel must leave a positive wall and core")
        inset = rectangle(width - 2*bevel, height - 2*bevel,
                          chamfer - (2 - math.sqrt(2))*bevel if chamfer else 0)
        if len(inset) != len(outer):
            raise ValueError("Reduce bevel to retain the chamfer")
        return self.loft([inset, outer, outer, inset], [[0, 0, z] for z in (0, bevel, depth-bevel, depth)],
                         **options)

    def faces(self, obj, **where):
        """Base polygons filtered by local normal, angle, min_area, max_area and slot."""
        return self.invoke("mesh.select_faces", id=obj, where=where)["faces"]

    def assign_where(self, obj, destination, **where):
        """Filter and assign in one native transaction without downloading the mesh."""
        return self.invoke("material.assign", id=obj, slot=destination, where=where)

    def assign(self, obj, slot, faces):
        if not faces:
            raise ValueError("No matching polygons")
        return self.invoke("material.assign", id=obj, slot=slot, faces=list(faces))

    def socket(self, obj, name, kind, position, normal, up=(0, 0, 1), polarity="neutral"):
        """Create a local, named module connection. Supply an up vector off the normal axis."""
        return self.invoke("socket.set", id=obj, name=name, type=kind, position=position,
                           normal=normal, up=up, polarity=polarity)

    def sockets(self, obj):
        return self.invoke("socket.list", id=obj)["sockets"]

    def snap(self, obj, socket, target, target_socket, *, turn=0, gap=0):
        """Align once, face to face, with optional roll (degrees) and separation (metres)."""
        return self.invoke("socket.snap", id=obj, socket=socket, target=target,
                           target_socket=target_socket, turn=turn, gap=gap)

    def bevel(self, obj, radius, *, segments=4, angle=30, edges=None, **options):
        """Native bevel in metres. Choose explicit vertex pairs or a dihedral threshold."""
        if edges is not None:
            options["edges"] = list(edges)
        else:
            options["angle"] = angle
        return self.invoke("mesh.bevel", id=obj, radius=radius, segments=segments, **options)

    def parallax(self, obj, depth, *, slot=0, min_steps=8, max_steps=32, height=None):
        """Set per-slot POM in UV units. Zero depth immediately disables it."""
        maps = {} if height is None else {"height": str(Path(height).absolute())}
        return self.invoke("material.parallax", id=obj, slot=slot, depth=depth,
                           min_steps=min_steps, max_steps=max_steps, **maps)

    def bake_high_to_low(self, high, low, directory, *, resolution=1024, rays=16, attach=False, **options):
        """Project evaluated high detail onto the low UVs. front and back are in metres.

        Use a new or empty folder. Normal maps default to DirectX. Pass
        directx_normal=False for OpenGL. Check result["misses"] before shipping.
        """
        return self.invoke("material.bake_high_to_low", high=high, low=low,
                           directory=str(Path(directory).resolve()), resolution=resolution,
                           rays=rays, attach=attach, **options)

    def coating(self, obj, *, slot=0, **values):
        return self.invoke("material.coating", id=obj, slot=slot, parameters=values)

    def project_decal(self, target, image, position, dimensions, *, normal=None, **options):
        """Project along -Z. normal points away from the receiver."""
        if normal is not None:
            if "rotation" in options:
                raise ValueError("Specify either normal or rotation")
            options["rotation"] = projector_rotation(normal)
        return self.invoke("decal.project", target=target, position=position, dimensions=dimensions,
                           **decal_input(image), **options)["id"]

    def mesh_decal(self, image, *, obj=None, **options):
        """Use an existing UV object or create a decal quad."""
        if obj is not None:
            options["id"] = obj
        return self.invoke("decal.mesh", **decal_input(image), **options)["id"]

    def export_decals(self, directory, *, glb=True, unreal=False):
        """Create a new, relocatable folder. Mesh exports use local Blender."""
        result = self.invoke("scene.export_decals", path=str(Path(directory).resolve()),
                             package=True, glb=glb, unreal=unreal)
        return Path(result["path"])


def decal_input(image):
    if isinstance(image, dict):
        return {"maps": {k: str(v) if isinstance(v, Path) else v for k, v in image.items()}}
    return {"path": str(image)}


def rectangle(width, height, chamfer=0):
    """CCW rectangle centred on the origin, optionally clipped on all corners."""
    x, y = width/2, height/2
    if not 0 <= chamfer < min(x, y):
        raise ValueError("Invalid rectangle dimensions or corner size")
    if not chamfer:
        return [[-x, -y], [x, -y], [x, y], [-x, y]]
    a, b = x-chamfer, y-chamfer
    return [[-a, -y], [a, -y], [x, -b], [x, b], [a, y], [-a, y], [-x, b], [-x, -b]]


def projector_rotation(normal):
    """Align +Z with an outward normal while keeping +V upright on walls."""
    x, y, z = normal
    if math.hypot(x, y, z) == 0:
        raise ValueError("Use a nonzero projection normal")
    horizontal = math.hypot(x, y)
    return [math.degrees(math.atan2(horizontal, z)), 0,
            math.degrees(math.atan2(x, -y)) if horizontal else 0]
