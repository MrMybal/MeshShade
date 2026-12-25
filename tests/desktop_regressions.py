# SPDX-License-Identifier: GPL-3.0-or-later
"""Hidden editor and offline render checks: speed, shading, unsaved work, recovery, long strokes and idling."""
from contextlib import contextmanager
import json
import math
import os
from pathlib import Path
import secrets
import socket
import subprocess
import sys
import tempfile
import time

try:
    from PIL import Image, ImageChops
except ModuleNotFoundError:
    print("Skipped: this test needs Pillow")
    raise SystemExit(77)

app = Path(sys.argv[1]).resolve()
tools = app.parent if (app.parent / "resources").is_dir() else app.parent / "bin"
cli = tools / ("meshshade-cli" + app.suffix)
sys.path.insert(0, str(tools / "resources"))
from meshshade_sdk import Client, MeshShadeError


def run_editor(folder, project, *flags, events=(), frames=30, env=None, check=True):
    replay, report = folder / "events.json", folder / "report.json"
    replay.write_text(json.dumps(list(events)), encoding="utf-8")
    report.unlink(missing_ok=True)
    command = [str(app), "--smoke", str(frames), "--smoke-input", str(replay), "--smoke-report", str(report), *flags]
    if project:
        command += ["--open", str(project)]
    result = subprocess.run(command, env={**os.environ, **(env or {})}, timeout=120)
    assert not check or result.returncode == 0, result.returncode
    return json.loads(report.read_text(encoding="utf-8"))


@contextmanager
def live_editor(folder, project, *, events=(), frames=65535, env=None):
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        port = listener.getsockname()[1]
    token = secrets.token_hex(24)
    replay, report = folder / "live-events.json", folder / "live-report.json"
    replay.write_text(json.dumps(list(events)), encoding="utf-8")
    report.unlink(missing_ok=True)
    with subprocess.Popen([str(app), "--mcp-port", str(port), "--smoke", str(frames), "--open", str(project),
                           "--smoke-input", str(replay), "--smoke-report", str(report)],
                          env={**os.environ, "MESHSHADE_TOKEN": token, **(env or {})}) as process:
        try:
            client = Client(port=port, token=token)
            deadline = time.monotonic() + 30
            while True:
                try:
                    client.invoke("view.inspect")
                    break
                except (OSError, MeshShadeError):
                    assert process.poll() is None and time.monotonic() < deadline, "The editor did not start"
                    time.sleep(.05)
            yield client, process, report
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=30)


def wait_for(condition, seconds=30):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if condition():
            return True
        time.sleep(.05)
    return False


def quad(size, z=0., flip=False, normal=1):
    corners = [[-size, -size, z], [size, -size, z], [size, size, z], [-size, size, z]]
    return dict(positions=corners, normals=[[0, 0, normal]] * 4, uv=[[0, 0], [1, 0], [1, 1], [0, 1]],
                indices=[0, 2, 1, 0, 3, 2] if flip else [0, 1, 2, 0, 2, 3])


def render(client, path, view, size=(192, 144), **options):
    client.invoke("render.image", path=str(path), width=size[0], height=size[1], view=view, **options)
    with Image.open(path) as image:
        assert image.size == size
        return image.convert("RGB")


def mean(image, box=None):
    small = (image.crop(box) if box else image).resize((1, 1), Image.Resampling.BOX)
    return small.getpixel((0, 0))


def close(a, b, tolerance):
    return max(abs(x - y) for x, y in zip(a, b)) <= tolerance


def offline(client, folder):
    client.invoke("scene.demo")
    client.invoke("render.image", path=str(folder / "warm.png"), width=64, height=64, mode="raster")
    for mode, samples in [("raster", 1), ("path", 4)]:
        started = time.monotonic()
        path = folder / f"{mode}.png"
        result = client.invoke("render.image", path=str(path), width=2048, height=2048, mode=mode, samples=samples)
        elapsed = time.monotonic() - started
        assert elapsed < 5, (mode, elapsed)
        assert mode == "raster" or result["submits"] > 1, result
        with Image.open(path) as image:
            assert image.size == (2048, 2048) and len(image.resize((64, 64)).getcolors(4096)) > 50
        print(f"2048 x 2048 {mode} in {elapsed:.2f} s")


def shading(client, folder):
    view = dict(target=[0, 0, 0], yaw=-1.57, pitch=1.2, distance=2)
    under = dict(view, pitch=-1.2)

    def panel(**mesh):
        client.invoke("scene.new")
        obj = client.invoke("mesh.create", name="Panel", **mesh)["id"]
        client.invoke("material.set", id=obj, color=[.7, .2, .1], roughness=.6, metallic=0)
        return obj

    # The back of a one-sided sheet is lit like a sheet facing the camera.
    panel(**quad(2))
    behind = mean(render(client, folder / "back.png", under, mode="raster"), (60, 40, 130, 100))
    panel(**quad(2, flip=True, normal=-1))
    front = mean(render(client, folder / "front.png", under, mode="raster"), (60, 40, 130, 100))
    assert close(behind, front, 2), (behind, front)

    # One tangent-space tilt over the whole panel must not vanish at close range or on small UV scales.
    tilt = folder / "tilt.png"
    Image.new("RGB", (16, 16), (225, 128, 208)).save(tilt)
    for size, uv in [(2, 1), (2, 1e-3)]:
        mesh = quad(size)
        mesh["uv"] = [[u * uv, v * uv] for u, v in mesh["uv"]]
        obj = panel(**mesh)
        box = (80, 60, 112, 84)
        flat = mean(render(client, folder / "flat.png", view, mode="raster"), box)
        client.invoke("material.shaderixel_textures", id=obj, slot=0, maps=dict(normal=str(tilt)))
        for distance in (2, .16):
            mapped = mean(render(client, folder / "mapped.png", dict(view, distance=distance), mode="raster"), box)
            assert not close(mapped, flat, 6), (uv, distance, mapped, flat)

    # Minified texels average instead of flickering between the two colours.
    checker = folder / "checker.png"
    image = Image.new("RGB", (512, 512))
    image.putdata([(255, 255, 255) if (x + y) % 2 else (0, 0, 0) for y in range(512) for x in range(512)])
    image.save(checker)
    obj = panel(**quad(2))
    client.invoke("material.shaderixel_textures", id=obj, slot=0, maps=dict(base_color=str(checker)))
    low, high = render(client, folder / "checker-far.png", dict(view, distance=9), mode="raster") \
        .convert("L").crop((88, 66, 104, 78)).getextrema()
    assert high - low < 25, (low, high)

    # Triangles far below a tenth of a millimetre stay visible to path tracing.
    client.invoke("scene.new")
    side, step = 24, 4e-5
    points = [[(i - side / 2) * step, (j - side / 2) * step, 0] for j in range(side + 1) for i in range(side + 1)]
    faces = [index for j in range(side) for i in range(side) for a in [j * (side + 1) + i]
             for index in (a, a + 1, a + side + 2, a, a + side + 2, a + side + 1)]
    # Scaled down and moved near the lens, one triangle still covers many pixels.
    obj = client.invoke("mesh.create", name="Dense", positions=points, indices=faces)["id"]
    client.invoke("material.set", id=obj, color=[0, 1, 0], roughness=.9, metallic=0)
    for backend in ("auto", "software"):
        pixels = render(client, folder / "dense.png", dict(target=[0, 0, 0], yaw=-1.57, pitch=1.4, distance=.16),
                        size=(640, 480), mode="path", samples=8, ray_backend=backend)
        r, g, b = mean(pixels, (318, 238, 322, 242))
        assert g > r + 20 and g > b + 20, (backend, r, g, b)
    print("Back faces, close normal maps, minified textures and tiny triangles verified.")


def empty_decal(client, folder):
    client.invoke("scene.new")
    image, project = folder / "decal.png", folder / "Decal.meshshade"
    Image.new("RGBA", (32, 32), (255, 0, 0, 255)).save(image)
    box = client.invoke("mesh.add", type="box", position=[0, 0, .5])["id"]
    decal = client.invoke("decal.project", path=str(image), position=[0, 0, 1], dimensions=[.5, .5, .2], target=box)["id"]
    client.invoke("object.transform", id=decal, position=[5, 5, 5])
    assert not client.invoke("mesh.read", id=decal)["indices"]
    client.invoke("object.select", id=decal)
    client.invoke("view.set", workspace="model")
    client.invoke("scene.save", path=str(project))
    frame_key = [dict(frame=8, mouse=[500, 450]), dict(frame=10, key="search"), dict(frame=12, key="search", down=False)]
    report = run_editor(folder, project, events=frame_key)
    assert report["frame_errors"] == 0 and report["scene"]["selected"] == decal
    assert math.dist(report["view"]["target"], [5, 5, 5]) < .3, report["view"]
    print("Selecting and framing an empty decal verified.")


def make_project(client, folder, name, **mesh):
    client.invoke("scene.new")
    obj = client.invoke("mesh.add", type="box", name=name, **mesh)["id"]
    path = folder / f"{name}.meshshade"
    client.invoke("scene.save", path=str(path))
    return path, obj


def guards(client, folder):
    first, box = make_project(client, folder, "First")
    second, _ = make_project(client, folder, "Second")
    with live_editor(folder, first, frames=600) as (editor, process, report):
        editor.invoke("object.transform", id=box, position=[1, 2, 3])
        for command, arguments in [("scene.open", dict(path=str(second))), ("scene.new", {})]:
            try:
                editor.invoke(command, **arguments)
                raise AssertionError(command + " replaced unsaved work")
            except MeshShadeError as error:
                assert error.code == "UnsavedChanges", error
        assert editor.invoke("scene.inspect")["objects"][0]["name"] == "First"
        editor.invoke("scene.save", path=str(first))
        editor.invoke("scene.open", path=str(second))
        editor.invoke("mesh.add", type="box", name="Extra")
        editor.invoke("scene.open", path=str(second), discard_changes=True)
        editor.invoke("mesh.add", type="sphere", name="Kept")
        process.wait(timeout=60)
        state = json.loads(report.read_text(encoding="utf-8"))
    # The window follows the document opened by the other client.
    assert Path(state["project"]) == second and state["title"].startswith("Second *") and state["modified"], state["title"]
    client.invoke("scene.open", path=str(first))
    assert client.invoke("scene.inspect")["objects"][0]["position"] == [1, 2, 3]
    # A headless session has no editor to protect.
    client.invoke("mesh.add", type="box")
    client.invoke("scene.new")

    # Ctrl+S goes to the file the other client opened, never to the previous one.
    before = first.read_bytes()
    save = [dict(frame=300, key="save", ctrl=True), dict(frame=303, key="save", ctrl=False, down=False)]
    with live_editor(folder, first, events=save, frames=420) as (editor, process, report):
        editor.invoke("scene.open", path=str(second))
        editor.invoke("mesh.add", type="box", name="Through the editor")
        process.wait(timeout=60)
        state = json.loads(report.read_text(encoding="utf-8"))
    assert not state["modified"], state
    assert first.read_bytes() == before and b"Through the editor" in second.read_bytes()
    print("Document identity and unsaved-changes protection verified.")


def recovery(client, folder):
    project, box = make_project(client, folder, "Precious")
    original = project.read_bytes()
    store = folder / "Recovery"
    env = dict(MESHSHADE_RECOVERY_DIR=str(store), MESHSHADE_RECOVERY_SECONDS=".3")
    with live_editor(folder, project, env=env) as (editor, process, _):
        editor.invoke("object.transform", id=box, position=[4, 5, 6])
        assert wait_for(lambda: list(store.glob("*.json"))), "No recovery copy was written"
        # A second editor must not offer the work of one that is still running.
        assert run_editor(folder, project, env=env, frames=6)["recovery_offers"] == []
        process.kill()
        process.wait(timeout=30)
    assert project.read_bytes() == original
    later = run_editor(folder, None, env=env, frames=6)
    assert later["recovery_offers"] == ["Precious"]
    assert "Precious" not in [obj["name"] for obj in later["scene"]["objects"]]

    accept = [dict(frame=10, key="enter"), dict(frame=12, key="enter", down=False)]
    # The starting scene is unmodified, so it can be replaced.
    restored = run_editor(folder, None, env=env, events=accept, frames=120)
    assert restored["recovery_offers"] == [] and restored["modified"] and not restored["project"], restored["title"]
    assert restored["title"].startswith("Precious (recovered)")
    assert restored["scene"]["objects"][0]["position"] == [4, 5, 6]
    assert project.read_bytes() == original
    assert not list(store.glob("*.meshshade")), "A clean exit left a recovery copy"

    # Saving makes the copy unnecessary.
    with live_editor(folder, project, env=env) as (editor, _, _):
        editor.invoke("object.transform", id=box, position=[7, 5, 6])
        assert wait_for(lambda: list(store.glob("*.json")))
        editor.invoke("scene.save", path=str(project))
        assert wait_for(lambda: not list(store.glob("*.json")))
    print("Recovery copies, restore and cleanup verified.")


def undo_count(editor):
    count = 0
    while editor.invoke("history.undo")["changed"]:
        count += 1
    return count


def strokes(client, folder):
    client.invoke("scene.new")
    sheet = client.invoke("mesh.add", type="plane", name="Sheet", dimensions=[6, 6, 1])["id"]
    for _ in range(4):
        client.invoke("mesh.subdivide", id=sheet)
    client.invoke("object.select", id=sheet)
    top = dict(target=[0, 0, 0], yaw=-1.57, pitch=1.5, distance=8)
    client.invoke("view.set", workspace="sculpt", **top)
    project = folder / "Sculpt.meshshade"
    client.invoke("scene.save", path=str(project))

    def wait_for_strokes(editor, count):
        # Opening the project sets content_revision to 1. Wait for each edit
        # to publish before reading the result or undoing a pending stroke.
        assert wait_for(lambda: editor.invoke("scene.inspect")["content_revision"] >= 1 + count), (
            "Unfinished strokes", count, editor.invoke("scene.inspect")["content_revision"])

    def sweep(frame, passes, step=1):
        x0, x1, y0, y1 = 380, 760, 260, 640
        path = [[x0 + (x1 - x0) * (k / 9 if row % 2 == 0 else 1 - k / 9), y0 + (y1 - y0) * row / max(1, passes - 1)]
                for row in range(passes) for k in range(10)]
        events = [dict(frame=frame, mouse=path[0]), dict(frame=frame + 1, left=True)]
        events += [dict(frame=frame + 2 + i * step, mouse=point) for i, point in enumerate(path[1:])]
        return events + [dict(frame=frame + 4 + len(path) * step, left=False)]

    events = sweep(5, 14)
    flat = [p[2] for p in client.invoke("mesh.read", id=sheet)["positions"]]
    with live_editor(folder, project, events=events) as (editor, _, _):
        wait_for_strokes(editor, 1)
        sculpted = editor.invoke("mesh.read", id=sheet)["positions"]
        raised = [p for p, z in zip(sculpted, flat) if abs(p[2] - z) > 1e-3]
        # The first and last passes are both there.
        assert raised and min(p[1] for p in raised) < -1.2 and max(p[1] for p in raised) > 1.2, len(raised)
        assert undo_count(editor) == 1, "One gesture is one undo step"

    client.invoke("view.set", workspace="paint", paint_layout="model")
    project = folder / "Paint.meshshade"
    client.invoke("scene.save", path=str(project))
    # Three short strokes follow each other faster than the first can be applied.
    events, frame = [], 8
    for i in range(3):
        y = 300 + i * 140
        events += [dict(frame=frame, mouse=[420, y]), dict(frame=frame + 1, left=True), dict(frame=frame + 2, mouse=[520, y]),
                   dict(frame=frame + 3, mouse=[640, y]), dict(frame=frame + 4, left=False)]
        frame += 6
    with live_editor(folder, project, events=events) as (editor, _, _):
        wait_for_strokes(editor, 3)
        count = undo_count(editor)
        assert count == 3, count
    print("Long sculpt strokes and queued paint strokes verified.")


def clicks(points, start=10, gap=10):
    events = []
    for i, point in enumerate(points):
        frame = start + i * gap
        events += [dict(frame=frame, mouse=point), dict(frame=frame + 2, left=True), dict(frame=frame + 3, left=False)]
    return events


def faces(client, folder):
    from face_composer_test import create, face, nose, smooth
    client.invoke("scene.new")
    mesh = face(.3)
    base = create(client, mesh, "Base", normals=smooth(mesh))
    nose(client, base)
    client.invoke("mesh.clear_mask", id=base)
    for name, height in (("Donor", .5), ("Other", .2)):
        client.invoke("object.visibility", id=create(client, face(height), name), visible=False)
    client.invoke("object.select", id=base)
    client.invoke("view.set", workspace="sculpt", target=[0, 0, 0], yaw=-1.2, pitch=.9, distance=4)
    project = folder / "Face.meshshade"
    client.invoke("scene.save", path=str(project))
    # Open Zones and show the nose. Only the picture changes.
    header, show, spot = [1188, 673], [1276, 732], (560, 390, 610, 430)
    pictures = []
    for name, points in (("plain", [header]), ("zone", [header, show])):
        capture = folder / f"{name}.png"
        report = run_editor(folder, project, "--capture", str(capture), events=clicks(points), frames=45)
        assert not report["error"] and not report["modified"], report
        with Image.open(capture) as image:
            pictures.append(mean(image.convert("RGB"), spot))
    plain, zone = pictures
    assert zone[2] - zone[1] > plain[2] - plain[1] + 20, (plain, zone)
    # Open Face, choose the donor, then drag its Shape slider. Two edits are two undo steps.
    drag = [dict(frame=300, mouse=[1210, 396]), dict(frame=302, left=True), dict(frame=305, mouse=[1190, 396]),
            dict(frame=308, mouse=[1166, 396]), dict(frame=312, left=False)]
    events = clicks([[1171, 330], [1325, 363], [1253, 418]]) + drag
    with live_editor(folder, project, events=events) as (editor, _, _):
        weights = lambda: {m["name"]: m["weight"] for m in editor.invoke("scene.inspect")["objects"][0].get("morphs", [])}
        assert wait_for(lambda: .3 < weights().get("nose_Donor", 0) < .7), weights()
        assert set(weights()) == {"nose_Donor", "nose_Donor_size", "nose_Donor_position"}
        shaped = editor.invoke("mesh.read", id=base, evaluated=True)["positions"]
        assert editor.invoke("mesh.morph.freeze", id=base)["remaining"] == 0
        assert editor.invoke("mesh.read", id=base)["positions"] == shaped
        assert undo_count(editor) == 3 and not weights()
    print("Zone display and the face panel verified.")


def photos(client, folder):
    from photo_test import add_photos, head, pick
    client.invoke("scene.new")
    points, triangles = head()
    obj = client.invoke("mesh.create", name="Head", positions=points, indices=triangles)["id"]
    add_photos(client, obj, folder, pick(points), points, origin=[0, 0, 160])
    client.photo_solve(obj)
    client.invoke("view.set", workspace="sculpt", target=[0, 0, 1.6], yaw=1, pitch=.3, distance=1)
    project = folder / "Photos.meshshade"
    client.invoke("scene.save", path=str(project))
    # A click on a thumbnail looks through that photo, here half of it beside the model.
    spots = {"first": [98, 804], "Half": [372, 791], "Outline": [534, 791]}
    capture = folder / "photo.png"
    report = run_editor(folder, project, "--capture", str(capture), events=clicks([spots["first"], spots["Half"]]), frames=45)
    assert not report["error"] and not report["modified"], report
    with Image.open(capture) as image:
        left, right = (mean(image.convert("RGB"), (x, 440, x + 20, 460)) for x in (520, 620))
    assert close(left, (120, 90, 80), 2) and not close(right, left, 20), (left, right)
    # Turning with the right button leaves it from the same place.
    turn = [dict(frame=100, mouse=[600, 300]), dict(frame=102, right=True), dict(frame=104, mouse=[604, 300]), dict(frame=106, right=False)]
    with live_editor(folder, project, events=clicks([spots["first"], spots["Outline"]]) + turn) as (editor, _, _):
        assert wait_for(lambda: "photo" not in editor.invoke("view.inspect") and abs(editor.invoke("view.inspect")["yaw"] - 1) > .5)
        view = editor.invoke("view.inspect")
        assert abs(math.remainder(view["yaw"] + math.pi / 2, math.tau)) < .1 and abs(view["target"][2] - 1.6) < .1, view
    with live_editor(folder, project, events=clicks([spots["first"], spots["Outline"]])) as (editor, _, _):
        assert wait_for(lambda: editor.invoke("view.inspect").get("photo", {}).get("mode") == "outline")
        assert editor.invoke("view.inspect")["photo"]["view"] == "face"
    # The photo camera of an offline render agrees with the processor picture.
    client.photo_show(obj, "trois_quarts")
    seen = render(client, folder / "through.png", {}, size=(400, 450), mode="raster")
    background = seen.getpixel((2, 2))
    box = ImageChops.difference(seen, Image.new("RGB", seen.size, background)).point(lambda v: 255 if v > 8 else 0).getbbox()
    cell = client.preview_image(obj, path=folder / "grey.png", views=["trois_quarts"], size=400)["cells"][0]["window_px"]
    with Image.open(folder / "grey.png") as image:
        grey = ImageChops.difference(image.convert("RGB"), Image.new("RGB", image.size, (90, 90, 90)))
    grey.paste((0, 0, 0), (0, 0, 200, 30))
    drawn, scale = grey.point(lambda v: 255 if v > 4 else 0).getbbox(), (cell[2] - cell[0]) / 400
    expected = [cell[i % 2] + drawn[i] * scale for i in range(4)]
    assert all(abs(2 * a - b) < 4 for a, b in zip(box[1:], expected[1:])), (box, expected)
    client.photo_show(obj)
    print("Photo strip, display modes and the photo camera verified.")


def resilience(client, folder):
    client.invoke("scene.new")
    obj = client.invoke("mesh.add", type="box", name="Wide")["id"]
    wide = folder / "wide.png"
    Image.new("RGB", (40000, 1), (255, 0, 0)).save(wide)
    try:
        client.invoke("material.shaderixel_textures", id=obj, slot=0, maps=dict(base_color=str(wide)))
    except MeshShadeError as error:
        print("Skipped the refused texture check:", error)
        return
    project = folder / "Wide.meshshade"
    client.invoke("scene.save", path=str(project))
    report = run_editor(folder, project, check=False)
    assert report["frame_errors"] and "maxImageDimension2D" in report["error"], report["error"]
    print("The editor stays open when the GPU refuses a scene.")


def idle(client, folder):
    project, _ = make_project(client, folder, "Idle")
    # The first second runs at the display rate. An editor that never sleeps draws three times more in 6 s than in 2 s.
    short, long = (run_editor(folder, project, "--smoke-idle", seconds, frames=5)["idle_frames"] for seconds in ("2", "6"))
    assert 0 < long < 2 * short, (short, long)
    print("Idle editor drew", short, "frames in 2 s and", long, "in 6 s")


def main():
    with Client(str(cli)) as client, tempfile.TemporaryDirectory() as directory:
        folder = Path(directory).resolve()
        checks = [offline, shading, empty_decal, guards, recovery, strokes, faces, photos, resilience, idle]
        for check in checks:
            if len(sys.argv) < 3 or check.__name__ in sys.argv[2:]:
                check(client, folder)


if __name__ == "__main__":
    main()
