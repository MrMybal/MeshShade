# SPDX-License-Identifier: GPL-3.0-or-later
"""Synchronous Python client for one MeshShade document."""

import json
import math
import subprocess
import tempfile
from copy import deepcopy
from pathlib import Path
from threading import Lock
import urllib.error
import urllib.request


class MeshShadeError(RuntimeError):
    def __init__(self, code, message):
        self.code = code
        super().__init__(message)


def request_timeout(name):
    """Wait slightly longer than the workers behind an operation, so that their error is reported."""
    if name.startswith(("ai.", "asset.", "export.", "quality.", "shaderixel.", "unreal.")):
        return 10830  # Reconstruction jobs: 180 minutes.
    return 330  # Blender, Python and render workers: 4 minutes, plus the transfer of a large mesh.


class PlanPreviews:
    """Keep only the most recently requested preview for one document/view.

    Issue request() in gesture order, then dispatch client.invoke("plan.preview",
    **args) on workers. Supply the live document revision on delivery and draw.
    No sequencing state is shared between views or sent to other clients.
    """
    def __init__(self):
        self._lock = Lock()
        self._sequence = 0
        self._revision = self._result = None

    def request(self, revision, changes):
        with self._lock:
            self._sequence += 1
            self._revision, self._result = revision, None
            return dict(expected_revision=revision, request_id=self._sequence, changes=deepcopy(changes))

    def accept(self, result, revision):
        with self._lock:
            if (self._revision != revision or result.get("revision") != revision
                    or result.get("request_id") != self._sequence or not result.get("preview")
                    or result.get("stale", True) or self._result is not None):
                return False
            self._result = result
            return True

    def current(self, revision):
        with self._lock:
            return self._result if self._revision == revision else None

    def cancel(self):
        with self._lock:
            self._sequence += 1
            self._revision = self._result = None


class Client:
    def __init__(self, executable=None, *, port=None, token=None):
        if (executable is None) == (port is None):
            raise ValueError("Provide a CLI executable or a desktop port")
        if port is not None and (not isinstance(port, int) or not 1 <= port <= 65535 or not token):
            raise ValueError("Provide a valid desktop port and token")
        self.port, self.token = port, token
        self.process = None
        self._jsonl_lock = Lock()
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
                # The CLI has no response IDs. Keep each request paired with its
                # own line even when several preview workers share one client.
                with self._jsonl_lock:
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
                timeout = request_timeout(request.get("name", ""))
                with opener.open(req, timeout=timeout) as stream:
                    response = json.load(stream)
            except (TimeoutError, ConnectionError, urllib.error.URLError) as error:
                if not isinstance(error, urllib.error.HTTPError):
                    reason = getattr(error, "reason", error)
                    if isinstance(reason, TimeoutError):
                        raise MeshShadeError("Timeout", f"No answer from MeshShade after {timeout} seconds") from error
                    raise MeshShadeError("ConnectionClosed", f"Cannot reach MeshShade: {reason}") from error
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


    def transfer_skin(self, source, target, **options):
        """Project the source binding to the target in shared local rest space."""
        return self.invoke("rig.transfer_skin", id=target, source=source, **options)

    def refit_armature(self, base_body, target_body, **options):
        return self.invoke("rig.refit_armature", id=target_body, base_body=base_body, **options)

    def rbf_fit_asset(self, base_body, target_body, asset, **options):
        """Fit asset in place. Pass transfer_skin=True to bind in the same transaction."""
        return self.invoke("mesh.rbf_fit_asset", id=asset, base_body=base_body, target_body=target_body, **options)

    def morph_extract_delta(self, neutral, target, name, **options):
        return self.invoke("mesh.morph.extract_delta", id=neutral, target=target, name=name, **options)

    def morph_extract_zone(self, neutral, target, zone, name, **options):
        """Take one named zone of target, such as its nose. split=["shape", "size", "position"] gives three weights."""
        return self.invoke("mesh.morph.extract_zone", id=neutral, target=target, zone=zone, name=name, **options)

    def morph_freeze(self, obj, names=None):
        return self.invoke("mesh.morph.freeze", id=obj, **({"names": list(names)} if names is not None else {}))

    def morph_save(self, obj, path, **options):
        return self.invoke("mesh.morph.save", id=obj, path=str(Path(path).resolve()), **options)

    def morph_load(self, obj, path, **options):
        return self.invoke("mesh.morph.load", id=obj, path=str(Path(path).resolve()), **options)

    def zone_store(self, obj, name):
        """Keep the painted sculpt mask as a named zone."""
        return self.invoke("mesh.zone.store", id=obj, name=name)

    def zone_load(self, obj, name, combine="replace"):
        return self.invoke("mesh.zone.load", id=obj, name=name, combine=combine)

    def zone_list(self, obj):
        return self.invoke("mesh.zone.list", id=obj)["zones"]

    def zone_copy(self, source, obj):
        return self.invoke("mesh.zone.copy", id=obj, source=source)

    def zone_remove(self, obj, name):
        """Remove a named zone without changing the sculpt mask."""
        return self.invoke("mesh.zone.remove", id=obj, name=name)

    def photo_load(self, obj, path, name, **options):
        """Add a reference photo. pose="front", "three_quarter" or "profile" gives the expected turn of the head."""
        return self.invoke("view.photo.load", id=obj, path=str(Path(path).resolve()), name=name, **options)

    def photo_mark(self, obj, view, marks):
        """Place landmarks given as {name, px, vertex}, {name, px, position} or {name, px, vertices, weights}."""
        return self.invoke("view.photo.mark", id=obj, view=view, marks=list(marks))

    def photo_contour(self, obj, view, name, points=None, **options):
        """Trace the edge of the skin on a photo. Give outside="right" or inside_px=[u, v] for the first time."""
        return self.invoke("view.photo.contour", id=obj, view=view, name=name, **options,
                           **({"px": [list(p) for p in points]} if points is not None else {}))

    def photo_solve(self, obj, **options):
        """Find the cameras. identity=[names] also searches the weights of FaceIdentity morphs."""
        return self.invoke("view.photo.solve", id=obj, **options)

    def photo_list(self, obj):
        return self.invoke("view.photo.list", id=obj)

    def photo_remove(self, obj, view):
        """Remove a view, its landmarks and contours. Keep the image file."""
        return self.invoke("view.photo.remove", id=obj, view=view)

    def photo_show(self, obj, view=None, **options):
        """Look through a calibrated photo, or return to the free camera when view is omitted."""
        return self.invoke("view.photo.show", id=obj, **options, **({"view": view} if view is not None else {}))

    def photo_save(self, obj, path, **options):
        return self.invoke("view.photo.save", id=obj, path=str(Path(path).resolve()), **options)

    def photo_open(self, obj, path, **options):
        return self.invoke("view.photo.open", id=obj, path=str(Path(path).resolve()), **options)

    def photo_measure(self, obj, *, path=None, **options):
        """Gap in millimetres between the traced contours and the edge of the model."""
        return self.invoke("mesh.photo.measure", id=obj, **options, **({"path": str(Path(path).resolve())} if path is not None else {}))

    def photo_fit(self, obj, zone=None, *, apply=False, **options):
        """Smoothest displacement onto the landmarks and contours. Read the figures first, then pass apply=True."""
        return self.invoke("mesh.photo.fit_shape", id=obj, apply=apply, **options, **({"zone": zone} if zone is not None else {}))

    def face_check(self, obj, reference=None, **options):
        """Lids, blinks, lips, folded faces and size of the expressions. Changes nothing."""
        return self.invoke("mesh.face.check", id=obj, **options, **({"reference": reference} if reference is not None else {}))

    def face_seat_lids(self, obj, *, apply=False, **options):
        """Seat the eyelids on the eyeballs at rest and in the expressions. Read the figures first, then pass apply=True."""
        return self.invoke("mesh.face.seat_lids", id=obj, apply=apply, **options)

    def face_bake(self, obj, parts=None, *, apply=False, **options):
        """Fix a face composed by zones, with expressions that follow each donor. Pass name= to keep the original."""
        return self.invoke("mesh.face.bake", id=obj, apply=apply, **options, **({"parts": parts} if parts is not None else {}))

    def export_unreal_update(self, obj, path, *, source=None, reference=None, **options):
        """Files for the MeshShadeUpdate plugin. Give source, the folder read from Unreal, or reference, the head as it was read."""
        return self.invoke("mesh.export_unreal_update", id=obj, path=str(Path(path).resolve()), **options,
                           **({"source": str(Path(source).resolve())} if source is not None else {}),
                           **({"reference": reference} if reference is not None else {}))

    def preview_image(self, obj, *, path=None, **options):
        """Grey picture drawn on the processor, without a graphics card."""
        return self.invoke("mesh.preview_image", id=obj, **options, **({"path": str(Path(path).resolve())} if path is not None else {}))

    def morph_edit(self, obj, name=None, **options):
        """Isolate a target for Sculpt/Organic, or resume the blend when name is omitted."""
        return self.invoke("mesh.morph.edit", id=obj, **options, **({"name": name} if name is not None else {}))

    def morph_apply(self, obj, name, weight=1.0):
        return self.invoke("mesh.morph.apply", id=obj, name=name, weight=weight)

    def morph_export_cydna(self, obj, path, *, name=None, **options):
        return self.invoke("mesh.morph.export_cydna", id=obj, path=str(Path(path).resolve()), **options,
                           **({"name": name} if name is not None else {}))

    def verify_canonical(self, reference, obj, **options):
        return self.invoke("mesh.verify_canonical", id=obj, reference=reference, **options)

    def reconstruction(self, steps):
        """Run explicit {op, args} steps, stopping on validation failures."""
        return self.invoke("ai.workflow.run", steps=steps)

    def organic(self, obj, mode, lower, upper, *, apply=False, **settings):
        """Preview a local edit. Apply creates a separate copy by default."""
        return self.invoke("mesh.organic",id=obj,mode=mode,min=lower,max=upper,apply=apply,**settings)

    def variants(self, obj, lower, upper, modes=("organic","erode","fracture","asymmetric"), **settings):
        return self.invoke("mesh.organic.variants",id=obj,min=lower,max=upper,modes=list(modes),**settings)

    def compare_views(self, source, target, workspace, *, reference=None, **settings):
        if reference is not None:
            settings["reference"]=str(Path(reference).resolve())
        return self.invoke("mesh.compare_views",source=source,target=target,workspace=str(Path(workspace).resolve()),**settings)

    def adaptive_project(self, source, target, workspace, **settings):
        return self.invoke("material.adaptive_project",source=source,target=target,workspace=str(Path(workspace).resolve()),**settings)

    def patch(self, obj, image, workspace, lower, upper, **settings):
        """Generate a donor or pass a dual.npz with resume=True. Fit only the specified region."""
        return self.invoke("ai.mesh.patch",id=obj,input=str(Path(image).resolve()),workspace=str(Path(workspace).resolve()),
                           min=lower,max=upper,**settings)

    def game_ready(self, obj, workspace, name, **settings):
        return self.invoke("unreal.prepare",id=obj,workspace=str(Path(workspace).resolve()),name=name,**settings)

    def run_graph(self, graph, workspace, **settings):
        """Take a node list, saved graph or graph path. Results are linked by $node/key/field."""
        if isinstance(graph,(str,Path)):
            graph=json.loads(Path(graph).read_bytes())
        if isinstance(graph,list):
            graph=dict(nodes=graph)
        return self.invoke("workflow.run",workspace=str(Path(workspace).resolve()),graph=graph,**settings)

    def thickness(self, obj, center=(0,0,0), direction=(0,0,1), **options):
        """Local metres as input. Each grid value is solid thickness in cm, None for a miss or -1 for an odd hit count."""
        return self.invoke("mesh.thickness",id=obj,center=center,direction=direction,**options)

    def consolidate(self, obj, lower, upper, *, target_cm, max_move_cm, direction=(0,0,1), apply=False, **options):
        """Preview by default. Pass the preview's expected_document_stamp when applying."""
        return self.invoke("mesh.region.consolidate",id=obj,min=lower,max=upper,direction=direction,
                           target_cm=target_cm,max_move_cm=max_move_cm,apply=apply,**options)

    def quality_batch(self, items, workspace, *, profile="full", raster=False, uv_overlaps=False, roundtrip=False):
        """Audit only the GLBs explicitly supplied. Each item is a path or a dict of per-file settings."""
        entries=[]
        for item in items:
            row=dict(item) if isinstance(item,dict) else dict(path=item)
            for key in ("path","reference"):
                if key in row:
                    row[key]=str(Path(row[key]).resolve())
            entries.append(row)
        return self.invoke("quality.batch",workspace=str(Path(workspace).resolve()),items=entries,profile=profile,
                           raster=raster,uv_overlaps=uv_overlaps,roundtrip=roundtrip)

    def quality_review(self, obj, workspace, *, center=(0,0,0), direction=(0,0,1), reference=None, **options):
        """Local Qwen visual review with independent measurements. No scene changes."""
        if reference:
            options["reference"]=str(Path(reference).resolve())
        return self.invoke("ai.quality.review",id=obj,workspace=str(Path(workspace).resolve()),center=center,
                           direction=direction,**options)

    def decode(self, image, workspace, *, seed, resolution=512, size_m=1., segment=True, remote=False, **options):
        """Stop at a grey editable surface. Each file stage is independently cached."""
        inputs = dict(workspace=str(Path(workspace).resolve()), input=str(Path(image).resolve()), remote=remote)
        steps = []
        if segment:
            steps.append(dict(op="ai.reference.segment", args=dict(inputs, method="u2net")))
            inputs["input"] = "$previous.output"
        steps.append(dict(op="ai.mesh.generate", args=dict(inputs, seed=seed, resolution=resolution,
                                                           size_m=size_m, **options)))
        steps.append(dict(op="mesh.surface.load", args=dict(path="$previous.output")))
        return self.reconstruction(steps)

    def compare_reference(self, obj, reference, workspace, *, prompt=None, **options):
        """Render the active camera and compare in a separate Qwen process."""
        with tempfile.TemporaryDirectory(prefix="meshshade-view-") as directory:
            path = str(Path(directory)/"render.png")
            self.invoke("render.image", path=path, mode="raster", isolate=obj, frame_isolated=True,
                        view=options.pop("view",{}), width=1024, height=1024)
            if prompt:
                options["prompt"] = prompt
            return self.invoke("ai.reference.compare", input=path, reference=str(Path(reference).resolve()),
                               workspace=str(Path(workspace).resolve()), **options)

    def project_low(self, high, workspace, *, faces=30000, resolution=1024, max_miss_ratio=.05,
                    transfer_material=False, reference=None, seed=42, grid=512, remote=False, **options):
        """Retain the high object. Build UV0, import the low surface and bake with a coverage gate."""
        import uuid
        folder = Path(workspace).resolve()/("projection-"+uuid.uuid4().hex)
        folder.mkdir(parents=True)
        steps = [
            dict(op="mesh.surface.save", args=dict(id=high, path=str(folder/"edited.msf"))),
            dict(op="ai.mesh.retopology", args=dict(input="$previous.output", workspace=str(folder.parent),
                                                     faces=faces, remote=remote)),
            dict(op="mesh.surface.load", args=dict(path="$previous.surface", name="UV target")),
            dict(op="material.bake_high_to_low", args=dict(high=high, low="$previous.id", directory=str(folder/"maps"),
                 attach=True, resolution=resolution, transfer_material=transfer_material, max_miss_ratio=max_miss_ratio, **options))
        ]
        if reference is not None:
            if resolution not in (512,1024,2048,4096):
                raise ValueError("Textured delivery requires 512, 1024, 2048 or 4096 pixels")
            steps.extend([
                dict(op="ai.mesh.texture", args=dict(input="$steps/1/result/output", workspace=str(folder.parent),
                     reference=str(Path(reference).resolve()), seed=seed, resolution=grid, atlas=resolution, remote=remote)),
                dict(op="ai.mesh.finish", args=dict(input="$steps/1/result/output", workspace=str(folder.parent),
                     texture="$previous.output", normal="$steps/3/result/maps/normal", ao="$steps/3/result/maps/ao",
                     directx_normal="$steps/3/result/directx_normal"))
            ])
        return self.reconstruction(steps)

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

    def revolve(self, profile, **options):
        """Turn a [radius, height] profile about local Z."""
        return self.invoke("mesh.revolve", profile=profile, **options)["id"]

    def combine(self, obj, operands, mode="union", **options):
        """Exact boolean of closed meshes. The result replaces obj, operands are hidden by default."""
        operands = [operands] if isinstance(operands, int) else list(operands)
        return self.invoke("mesh.boolean", id=obj, operands=operands, mode=mode, **options)

    def measure(self, obj, other=None):
        """World size, bounds, area, volume and openings. Pass other for the gap between both boxes."""
        return self.invoke("mesh.measure", id=obj, **({} if other is None else {"other": other}))

    def unwrap(self, obj, **options):
        """Create non-overlapping UVs without Blender. Use channel="uv1" for a lightmap."""
        return self.invoke("mesh.unwrap", id=obj, **options)

    def export(self, path, objects=None, **options):
        """Write static GLB, OBJ, STL or PLY without Blender."""
        return self.invoke("mesh.export", path=str(Path(path).resolve()), **options,
                           **({} if objects is None else {"ids": list(objects)}))

    def group(self, name, objects):
        return self.invoke("group.set", group=name, ids=list(objects))

    def batch(self, operations, **options):
        """Run [tool, arguments, name] steps as one undoable edit, or change nothing on failure.

        A string such as "$name.id" reads a field from the result of a named step.
        """
        steps = [dict(zip(("tool", "arguments", "as"), step)) if isinstance(step, (list, tuple)) else step
                 for step in operations]
        return self.invoke("scene.batch", operations=steps, **options)

    def sheet(self, path, views=None, **options):
        """Save labelled, framed views of the scene, a group or some ids in one PNG."""
        return self.invoke("render.sheet", path=str(Path(path).resolve()), **options,
                           **({} if views is None else {"views": list(views)}))

    def check_contacts(self, objects=None, **options):
        """Gaps, overlaps, floating pieces and lost supports between placed parts, in metres."""
        return self.invoke("scene.check_contacts", **options, **({} if objects is None else {"ids": list(objects)}))

    def attach(self, obj, target, **options):
        """Seat a part on a surface and remember the link. Call follow() after reshaping the target."""
        return self.invoke("support.set", id=obj, target=target, **options)

    def clear_support(self, objects):
        """Remove support links without moving the parts."""
        return self.invoke("support.clear", ids=list(objects))

    def preview_follow(self, objects=None, **options):
        """Report moves and missing supports without changing the scene."""
        return self.invoke("support.preview", **options, **({} if objects is None else {"ids": list(objects)}))

    def follow(self, objects=None, **options):
        """Put attached parts back on their supports. The result lists those whose support is gone."""
        return self.invoke("support.follow", **options, **({} if objects is None else {"ids": list(objects)}))

    def clean_borders(self, obj, *, apply=False, **options):
        """Preview saw-toothed material borders. Set apply=True to straighten them."""
        return self.invoke("material.clean_borders", id=obj, apply=apply, **options)

    def stretch(self, obj, **options):
        """Share of each material whose texture is pulled beyond the threshold, 4:1 by default."""
        return self.invoke("uv.stretch", id=obj, **options)

    def show(self, path, position=None, *, obj=None, faces=None, radius=None, **options):
        """Picture the surroundings of a defect, from a world position or from faces painted red."""
        focus = {"position": list(position)} if position is not None else {"id": obj, "faces": list(faces)}
        if radius is not None:
            focus["radius"] = radius
        return self.sheet(path, focus=focus, **options)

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

    def transfer_attributes(self, source, target, *, apply=False, materials="none", **options):
        """Preview distances or transfer linear RGBA, mask, UV1 and polygon slots.

        "atlas" names individual slots while retaining a shared baked target atlas.
        "copy" copies the original bindings and assumes a compatible target UV0.
        Provide max_distance in metres to reject any unmatched sample atomically.
        """
        return self.invoke("mesh.transfer_attributes", source=source, target=target,
                           materials=materials, apply=apply, **options)

    def boolean(self, obj, operand, operation, *, resolution=96, smooth=0, apply=False):
        """Voxel union, difference or intersection, with preview by default. See combine for exact results."""
        if operation not in ("union", "difference", "intersection"):
            raise ValueError("Choose union, difference or intersection")
        return self.reconstruct_volume(obj, mode=operation, resolution=resolution,
                                       operand=operand, smooth=smooth, apply=apply)

    def retopologize(self, obj, *, faces=2000, **options):
        """Create an independent quad cage with Blender QuadriFlow."""
        return self.invoke("retopo.auto", target=obj, faces=faces, **options)

    def audit_asset(self, obj, *, uv=True, **limits):
        """Check topology and visible scene budgets without editing the scene."""
        topology = self.analyze_topology(obj, intersections=True, uv_overlaps=uv, limit=16)["welded"]
        budget = self.invoke("scene.budget")
        failures = [key for key in ("boundary_edges", "winding_conflicts", "non_manifold_edges",
                                     "degenerate_triangles", "singular_vertices", "self_intersections")
                    if topology.get(key)]
        if uv:
            failures.extend(k for k in ("zero_uv_triangles", "uv_overlap_pairs") if topology.get(k))
        for key, limit in limits.items():
            if key not in budget:
                raise ValueError(f"Unknown scene budget {key}")
            if budget[key] > limit:
                failures.append(key)
        return dict(topology=topology, visible_scene=budget, limits=limits,
                    issues=failures, passed=not failures)

    def compare_assets(self, source, target, directory, *, view, width=720, height=440):
        """Render both objects in isolation without mutating visibility or selection."""
        root = Path(directory).resolve()
        root.mkdir(parents=True, exist_ok=True)
        pair = {}
        for key, obj in (("source", source), ("target", target)):
            path = root / (key + ".png")
            if path.exists():
                raise FileExistsError(path)
            pair[key] = self.invoke("render.image", path=str(path), isolate=obj, view=view, mode="raster",
                                    width=width, height=height, samples=1)
        try:
            from PIL import Image, ImageChops, ImageStat
        except ImportError:
            return pair
        with Image.open(root / "source.png") as a, Image.open(root / "target.png") as b:
            stats = ImageStat.Stat(ImageChops.difference(a.convert("RGB"), b.convert("RGB")))
            pair["mae_rgb_8bit"] = stats.mean
        return pair

    def finish_asset(self, source, directory, *, target=None, volume=None, quad_faces=None,
                     resolution=1024, rays=16, front=.05, back=.05, nearest_distance=0,
                     uv_angles=(45, 38, 28), uv_margin=.002, view=None, fit_bounds=None,
                     max_nearest_ratio=.25, export=True):
        """Reconstruct or finish an independent mesh, bake a shared atlas, check and export.

        Uses a new directory. Each scene edit is undoable. If supplied, target must
        be a disposable, unpainted single-slot copy. Use uv_angles=() to keep UVs.
        Returns evidence and warnings, including a separate nearest coverage mask.
        """
        if target is not None and (volume is not None or quad_faces is not None):
            raise ValueError("Choose an existing target or generate a new one")
        if not 0 <= max_nearest_ratio <= 1:
            raise ValueError("max_nearest_ratio must be in [0,1]")
        if target is not None:
            current = next((o for o in self.invoke("scene.inspect")["objects"] if o["id"] == target), None)
            if not current or target == source or current.get("instance_of") or current["material_count"] != 1:
                raise ValueError("Supply a distinct, independent single-slot target")
        volume = dict(volume or {})
        if fit_bounds is None:
            fit_bounds = "dimensions" in volume
        root = Path(directory).resolve()
        root.mkdir(parents=True, exist_ok=False)
        report = dict(source=source, fit_bounds=fit_bounds, warnings=[], ready=False)
        try:
            if target is None:
                base = source
                if volume or quad_faces is None:
                    report["volume"] = self.reconstruct_volume(source, apply=True, **volume)
                    base = report["volume"]["id"]
                    if report["volume"]["odd_columns"]:
                        report["warnings"].append("odd_columns")
                    report["notes"] = list(report["volume"].get("warnings", ()))
                target = self.retopologize(base, faces=quad_faces, hide_target=True)["id"] if quad_faces else base
            report["target"] = target
            preview = self.repair_orientation(target)
            if preview["count"]:
                report["orientation"] = self.repair_orientation(target, apply=True)
            report["uv_trials"] = []
            for angle in tuple(uv_angles) or (None,):
                if angle is not None:
                    self.unwrap_uv(target, angle=angle, margin=uv_margin)
                audit = self.analyze_topology(target, uv_overlaps=True, limit=4)["welded"]
                report["uv_trials"].append(dict(angle=angle, overlaps=audit["uv_overlap_pairs"],
                                                collapsed=audit["zero_uv_triangles"]))
                if not audit["uv_overlap_pairs"] and not audit["zero_uv_triangles"]:
                    break
            else:
                raise ValueError("Cannot bake overlapping or collapsed UVs")
            preview = self.transfer_attributes(source, target, materials="atlas", fit_bounds=fit_bounds)
            report["preview"] = preview
            if preview["opposing_normals"]:
                report["warnings"].append("opposing_normals")
            bake = self.bake_high_to_low(source, target, root / "Maps", resolution=resolution, rays=rays,
                                         attach=True, transfer_material=True, prefer_source_masks=True, stabilize_normals=True,
                                         front=front, back=back, nearest_distance=nearest_distance,
                                         max_miss_ratio=0, fit_bounds=fit_bounds)
            report["bake"] = bake
            if not bake["attached"]:
                report["warnings"].append("incomplete_coverage")
                return report
            if bake["nearest_texels"] > bake["texels"] * max_nearest_ratio:
                report["warnings"].append("nearest_coverage")
            report["transfer"] = self.transfer_attributes(source, target, materials="atlas",
                                                          fit_bounds=fit_bounds, apply=True)
            report["audit"] = self.audit_asset(target)
            if view is not None:
                report["comparison"] = self.compare_assets(source, target, root, view=view)
            if export:
                self.invoke("scene.export_file", id=target, path=str(root / "surface.glb"), animation=False)
            report["ready"] = report["audit"]["passed"] and not report["warnings"]
            return report
        except Exception as exc:
            report["failure"] = str(exc)
            raise
        finally:
            (root / "report.json").write_text(json.dumps(report, indent=2, ensure_ascii=False), encoding="utf-8")

    def unwrap_uv(self, obj, *, angle=45, margin=.025):
        """Use Blender's Smart UV Project with an angle in degrees after reconstructing a surface."""
        return self.invoke("mesh.blender_edit", id=obj, method="uv", value=angle, uv_margin=margin)

    def generate_lods(self, objects, ratios=(.65, .35), *, sharp_angle=50, distances=None):
        """Generate hidden levels. Constrained levels may retain more triangles."""
        options = {} if distances is None else {"distances": list(distances)}
        return self.invoke("mesh.generate_lods", ids=list(objects), ratios=list(ratios), sharp_angle=sharp_angle, **options)

    def reconstruct_volume(self, obj, *, mode="solid", resolution=96, apply=False, **options):
        """Preview voxel silhouettes or create a new surface and hide the original.

        Use protect=[dict(min=[...], max=[...])] in original object space.
        Set mode="base" to extend the occupied columns toward the local floor.
        UVs and masks need reprojection on the new untextured mesh.
        """
        return self.invoke("mesh.reconstruct_volume", id=obj, mode=mode, resolution=resolution,
                           apply=apply, **options)

    def instance(self, source, offset=(0, 0, 0), **options):
        """Share evaluated geometry and sockets with independent material slots and placement."""
        return self.invoke("object.duplicate", id=source, offset=offset, linked=True, **options)["id"]

    def detach(self, obj):
        return self.invoke("object.detach", id=obj)

    def assemble(self, layout, modules):
        """Load a metre layout with named placements and pairs of socket endpoints."""
        if not isinstance(layout, dict):
            layout = json.loads(Path(layout).read_bytes())
        if layout.get("unit", "m") != "m":
            raise ValueError("Convert the layout to metres first")
        return self.invoke("scene.assemble", modules={k:str(Path(v).resolve()) for k,v in modules.items()},
                           instances=layout["instances"], links=layout.get("links", []))

    def refresh_source(self, obj, path, *, apply=False):
        """Preview impact on sockets and links before applying the replacement."""
        return self.invoke("object.refresh_source", id=obj, path=str(Path(path).resolve()), apply=apply)

    def ice_mesh(self, name, positions, indices, normals, curvature, thickness_cm, **options):
        """Create opaque qanga.ice.v1 masks from measured values in local Z-up space.

        Supply normalized curvature (flat = 0.5) and thickness in cm per vertex.
        Geometry is in metres. No thickness is inferred from AO or bounding boxes.
        """
        if not positions or any(len(values) != len(positions) for values in (normals, curvature, thickness_cm)):
            raise ValueError("Supply a normal, curvature and thickness for each position")
        z_min = min(p[2] for p in positions)
        size = [max(col) - min(col) for col in zip(*positions)]
        span_cm = 100 * max(size)
        if span_cm <= 0 or any(not math.isfinite(t) or t < 0 for t in thickness_cm):
            raise ValueError("Expected a positive span and non-negative thickness")
        if any(math.hypot(*n) == 0 for n in normals):
            raise ValueError("Expected nonzero local normals")
        colors = [[r, .5 + .5 * n[2] / math.hypot(*n), (p[2] - z_min) / size[2] if size[2] else 0,
                   math.sqrt(min(1., t / span_cm))]
                  for p, n, r, t in zip(positions, normals, curvature, thickness_cm)]
        return self.invoke("mesh.create", name=name, positions=positions, indices=indices, normals=normals,
                           colors=colors, mask_profile="qanga.ice.v1", **options)["id"]

    def analyze_topology(self, obj, *, tolerance=0, intersections=False, uv_overlaps=False, **options):
        """Read-only audit. Tolerance is local metres, zero means exact position.
        Contact IDs are representative triangle indices in component_details.
        Null measurements mean unchecked or not applicable.
        """
        return self.invoke("mesh.analyze_topology", id=obj, tolerance=tolerance, intersections=intersections,
                           uv_overlaps=uv_overlaps, **options)

    def repair_orientation(self, obj, *, apply=False):
        """Preview inconsistent face winding. Explicit application is undoable."""
        return self.invoke("mesh.repair_orientation", id=obj, apply=apply)

    def bevel(self, obj, radius, *, segments=4, angle=30, edges=None, **options):
        """Native bevel in metres. Choose explicit vertex pairs or a dihedral threshold."""
        if edges is not None:
            options["edges"] = list(edges)
        else:
            options["angle"] = angle
        return self.invoke("mesh.bevel", id=obj, radius=radius, segments=segments, **options)

    def audit_materials(self, **options):
        """Missing images, relief left in a Shaderixel profile and textures without UVs. Issues give the call that fixes them."""
        return self.invoke("material.audit", **options)

    def parallax(self, obj, depth, *, slot=0, min_steps=8, max_steps=32, height=None):
        """Set per-slot POM in UV units. Zero depth immediately disables it."""
        maps = {} if height is None else {"height": str(Path(height).absolute())}
        return self.invoke("material.parallax", id=obj, slot=slot, depth=depth,
                           min_steps=min_steps, max_steps=max_steps, **maps)

    def bake_high_to_low(self, high, low, directory, *, resolution=1024, rays=16, attach=False, **options):
        """Project evaluated high detail onto the low UVs. front and back are in metres.

        Use a new or empty folder. Normal maps default to DirectX. Pass
        directx_normal=False for OpenGL. Check misses and the white pixels of
        miss_mask. transfer_material=True also projects base color, ORM and
        available vertex or mesh masks from the actual high-poly hits.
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

    def export_unreal_assembly(self, directory, *, objects=None, ucx=None, hierarchical=False, names=None):
        """Package one local FBX per source, optional LODs, collisions and grouped placements.

        Pass a mapping from source IDs to local UCX boxes. Unreal import only
        creates content assets, never places or saves actors in the open level.

        Assets are named after the object label. Use names={source_id: "SM_MN_004"}
        to choose them. Height maps and parallax settings are exported per slot.
        """
        import hashlib
        import shutil
        root = Path(directory).resolve()
        scene = self.invoke("scene.inspect")
        items = {o["id"]: o for o in scene["objects"]}
        selected = set(objects) if objects is not None else {i for i, o in items.items() if o.get("visible", True)}
        if not selected or not selected.issubset(items):
            raise ValueError("Select existing static placements")
        sources, groups, textures = {}, {}, {}
        warnings = []
        for obj_id in sorted(selected):
            o = items[obj_id]
            if any(k in o for k in ("decal", "rig", "keyframes", "lod_of")):
                raise ValueError("Use static base meshes, not decals, animations or individual levels")
            for slot in [o["material"], *o.get("extra_materials", [])]:
                for key in ("base_color", "normal", "orm", "emissive", "height"):
                    src = slot.get("textures", {}).get(key)
                    if src and not Path(src).is_file():
                        raise ValueError(f"{obj_id} / {slot.get('name', '')}: missing {key} texture {src}")
        labels = {i: items[i]["name"] for i in sorted({items[i].get("instance_of", i) for i in selected})}
        stems = assembly_names(labels, names or {}, {i: sum(x.get("lod_of") == i for x in items.values()) for i in labels})
        root.mkdir(parents=True, exist_ok=False)
        for obj_id in sorted(selected):
            o = items[obj_id]
            source = o.get("instance_of", obj_id)
            if source not in sources:
                stem = stems[source]
                boxes = (ucx or {}).get(source, [])
                self.invoke("scene.export_file", id=source, local_fbx_name=stem, animation=False, textures=False,
                            path=str(root / (stem + ".fbx")), ucx=boxes)
                levels = sorted((x for x in items.values() if x.get("lod_of") == source),
                                key=lambda x: x["lod_distance"])
                record = dict(id=source, name=stem, label=items[source]["name"], lods=[])
                for i, lod in enumerate(levels, 1):
                    name = f"{stem}_LOD{i}"
                    self.invoke("scene.export_file", id=lod["id"], local_fbx_name=name, textures=False,
                                path=str(root / (name + ".fbx")), animation=False)
                    record["lods"].append(dict(name=name, distance_m=lod["lod_distance"]))
                sources[source] = record
            mats = []
            for slot in [o["material"], *o.get("extra_materials", [])]:
                m = {k: slot[k] for k in ("name", "color", "metallic", "roughness") if k in slot}
                maps = slot.get("textures", {})
                dropped = [k for k in ("coating", "paint_channels") if k in slot]
                if "occlusion" in maps:
                    dropped.append("separate occlusion")
                if dropped:
                    warnings.append(f"{obj_id} / {slot.get('name', '')}: not exported: {', '.join(dropped)}")
                if "height" in maps:
                    relief = slot.get("parallax", {})
                    m["parallax"] = dict(depth=relief.get("depth", 0), min_steps=relief.get("min_steps", 8),
                                         max_steps=relief.get("max_steps", 32))
                    if not m["parallax"]["depth"]:
                        warnings.append(f"{obj_id} / {slot.get('name', '')}: height map with zero parallax depth, "
                                        "relief stays disabled")
                for key in ("base_color", "normal", "orm", "emissive", "height"):
                    if key not in maps:
                        continue
                    src = Path(maps[key])
                    if src not in textures:
                        digest = hashlib.sha256(src.read_bytes()).hexdigest()
                        filename = "T_" + digest + ".png"
                        if not (root / filename).exists():
                            shutil.copyfile(src, root / filename)
                        textures[src] = filename
                    m[key] = textures[src]
                m["directx"] = maps.get("directx_normal", False)
                m["mr_only"] = maps.get("mr_only", False)
                mats.append(m)
            key = (source, json.dumps(mats, sort_keys=True))
            group = groups.setdefault(key, dict(source=source, materials=mats, placements=[]))
            for i in range(o["array_count"]):
                pos = [p + i * d for p, d in zip(o["position"], o["array_step"])]
                group["placements"].append(dict(id=obj_id, name=o["name"], location=pos,
                                                scale=o.get("scale", [1, 1, 1]), rotation=o.get("rotation", [0, 0, 0])))
        package = dict(format="MeshShade.Assembly.1", unit="m", component="HISM" if hierarchical else "ISM",
                       sources=list(sources.values()), groups=list(groups.values()), warnings=warnings)
        shutil.copyfile(Path(__file__).with_name("unreal_assembly.py"), root / "unreal_assembly.py")
        (root / "assembly.json").write_text(json.dumps(package, ensure_ascii=False, indent=2), encoding="utf-8")
        return package

    def export_decals(self, directory, *, glb=True, unreal=False):
        """Create a new, relocatable folder. Mesh exports use local Blender."""
        result = self.invoke("scene.export_decals", path=str(Path(directory).resolve()),
                             package=True, glb=glb, unreal=unreal)
        return Path(result["path"])


def assembly_names(labels, names, levels):
    """Unreal asset name per source ID. Explicit names win, generated duplicates get _2, _3... in ID order."""
    import re
    import unicodedata
    unknown = sorted(set(names) - set(labels))
    if unknown:
        raise ValueError(f"names must use exported source IDs, not {unknown}")
    # Blender 4 keeps 63 characters, shared with the UCX_ prefix, the collision index and the LOD suffix.
    taken, result = {}, {}

    def claim(source, stem):
        files = [stem] + [f"{stem}_LOD{i}" for i in range(1, levels[source] + 1)]
        clash = next((taken[f.lower()] for f in files if f.lower() in taken), None)
        if clash is None:
            taken.update((f.lower(), source) for f in files)
            result[source] = stem
        return clash

    for source, stem in sorted(names.items()):
        if not isinstance(stem, str) or not re.fullmatch(r"SM_(?!SM_)[A-Za-z0-9_]{1,48}", stem):
            raise ValueError(f"Invalid name {stem!r}. Use SM_ followed by 1 to 48 ASCII letters, digits or underscores")
        clash = claim(source, stem)
        if clash is not None:
            raise ValueError(f"Name {stem} of object {source} is already used by object {clash}")
    letters = str.maketrans({"\u00e6": "ae", "\u00c6": "AE", "\u0153": "oe", "\u0152": "OE", "\u00f8": "o", "\u00d8": "O",
                             "\u00df": "ss", "\u0142": "l", "\u0141": "L", "\u0111": "d", "\u0110": "D"})
    for source in sorted(set(labels) - set(names)):
        text = unicodedata.normalize("NFKD", labels[source].translate(letters))
        text = "".join(c for c in text if not unicodedata.combining(c))
        text = re.sub(r"[^A-Za-z0-9_]+", "_", text).strip("_")
        text = re.sub(r"^(?:SM(?:_+|$))+", "", text, flags=re.IGNORECASE)[:44].strip("_")
        stem = base = "SM_" + (text or f"Mesh_{source}")
        n = 1
        while claim(source, stem) is not None:
            n += 1
            stem = f"{base}_{n}"
    return result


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


class ShaderixelLive:
    """Explicit, single-document bridge to a new Paint 3D fill. No background writes on project open.

    MeshShade stores linear base colors and Shaderixel exchanges sRGB: values compared and reported here are sRGB.
    """

    @staticmethod
    def _to_srgb(x):
        return 12.92*x if x <= .0031308 else 1.055*x**(1/2.4) - .055

    @staticmethod
    def _to_linear(x):
        return x/12.92 if x <= .04045 else ((x + .055)/1.055)**2.4

    def __init__(self, client, obj, cli, pid, *, slot=0):
        import uuid
        self.client, self.obj, self.slot = client, obj, slot
        self.command = [str(cli), "--instance", str(int(pid)), "invoke"]
        self.label = "MeshShade_" + uuid.uuid4().hex[:12]
        self.last = self._local()
        listing = self._call("document.list")
        self.tab = listing["active"]
        # Recent versions give each tab a stable id: the link keeps working while another tab is shown.
        row = next((d for d in listing["documents"] if d["index"] == self.tab), {})
        self.target = {"document": row["id"]} if "id" in row else {}
        self.document = self._call("document.info", **self.target)["name"]
        self.mesh = self._call("paint3d.info", **self.target)["mesh"]
        fill = self._call("paint3d.material", **self.target, action="fill", name=self.label, fullMask=True,
                          baseColor=list(self.last[:3]), roughness=self.last[3], metallic=self.last[4])
        self.layer = fill["id"]
        # Shaderixel allocates the three fill layers in base, roughness, metallic order.
        # Verify the IDs, kind, initial values and dedicated name before writing.
        layers = self._layers()
        self.ids = tuple(sorted(layers))
        if len(self.ids) != 3 or self.ids[0] != fill["activeLayer"] or not self._same(self.last, self._remote(layers)):
            raise ValueError("Unexpected Paint 3D fill layout")

    def _call(self, tool, **params):
        proc = subprocess.run([*self.command, tool, "-"], input=json.dumps(params).encode("utf-8"),
                              capture_output=True, timeout=15)
        result = json.loads(proc.stdout or proc.stderr)
        if proc.returncode or "error" in result:
            raise RuntimeError(result.get("error", tool))
        return result

    def _layers(self):
        if self.target:
            doc = self._call("document.info", **self.target)  # an error once the tab is closed
        else:
            if self._call("document.list")["active"] != self.tab:
                raise RuntimeError("Shaderixel tab changed")
            doc = self._call("document.info")
            if doc["name"] != self.document:
                raise RuntimeError("Shaderixel document changed")
        return {x["id"]: x["effect"]["params"]["color"] for x in doc["layers"]
                if x["name"] == self.label and x.get("effect", {}).get("effect") == "solid_color"}

    def _local(self):
        objects = self.client.invoke("scene.inspect")["objects"]
        item = next((o for o in objects if o["id"] == self.obj), None)
        if not item:
            raise RuntimeError("Linked MeshShade object is missing")
        mat = [item["material"], *item.get("extra_materials", [])][self.slot]
        return tuple(map(self._to_srgb, mat["color"][:3])) + (mat["roughness"], mat["metallic"])

    def _remote(self, layers):
        if tuple(sorted(layers)) != self.ids:
            raise RuntimeError("Shaderixel layer binding changed")
        a, b, c = self.ids
        return tuple(layers[a][:3]) + (layers[b][0], layers[c][0])

    @staticmethod
    def _same(a, b):
        return all(abs(x-y) < 1e-5 for x, y in zip(a, b))

    def tick(self):
        """Merge disjoint edits. Stop before writing if both sides changed a channel differently."""
        local = self._local()
        layers = self._layers()
        remote = self._remote(layers)
        merged = []
        for i, (a, b, base) in enumerate(zip(local, remote, self.last)):
            if abs(a-b) >= 1e-5 and abs(a-base) >= 1e-5 and abs(b-base) >= 1e-5:
                raise RuntimeError(f"Concurrent edit to channel {i}. Reconcile before resuming the link")
            merged.append(a if abs(a-base) >= 1e-5 else b)
        push, pull = not self._same(remote, merged), not self._same(local, merged)
        if push:
            if self._layers() != layers:
                raise RuntimeError("Shaderixel changed during synchronization")
            for idx, value in zip(self.ids, (merged[:3], [merged[3]]*3, [merged[4]]*3)):
                if not self._same(layers[idx][:3], value):
                    self._call("layer.update", **self.target, id=idx, params={"color": value+[layers[idx][3]]})
            if not self._same(self._remote(self._layers()), merged):
                raise RuntimeError("Shaderixel did not accept all channel changes")
        if pull:
            if not self._same(local, self._local()):
                raise RuntimeError("MeshShade changed during synchronization")
            self.client.invoke("material.set", id=self.obj, slot=self.slot, color=[self._to_linear(x) for x in merged[:3]],
                               roughness=merged[3], metallic=merged[4])
        self.last = tuple(merged)
        return dict(to_shaderixel=push, to_meshshade=pull, values=merged)

    def watch(self, stop_event, interval=.5):
        """Poll on the calling thread. Stop via threading.Event or interrupt."""
        while not stop_event.wait(max(.1, interval)):
            self.tick()
