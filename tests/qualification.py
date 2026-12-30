# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the cross-project acceptance and timing checks against a frozen set of deliveries."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
import ctypes
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import secrets
import socket
import statistics
import struct
import subprocess
import sys
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "examples"))
from build_travee import Client, pass_load, reference
from meshshade_sdk import MeshShadeError, PlanPreviews

# Independent expectations. A red diagnostic is required for every negative control.
CASES = {
    1: ["Transit-0-10m", "Transit-0-6m", "Transit-120-10m", "Transit-120-6m"],
    2: ["Construction"],
    3: ["Escale", "Escale-obstacle"],
    4: ["Confluence", "Obstacle-vol", "Variante-Chantiers"],
    5: ["Travee-17", "Conception", "Collisions", "Cycle", "Fermee", "Palette", "Reimport-FBX"],
    6: ["Atelier", "Atelier-Conflit", "Soute", "Soute-Conflit"],
}
FAILURES = {
    "Transit-0-6m": ["o17"], "Transit-120-6m": ["o17"], "Escale-obstacle": ["routeL"],
    "Variante-Chantiers": ["chantiers.routeL"],
    "Obstacle-vol": ["flight.60.180", "flight.180.60", "flight.180.300", "flight.300.180"],
    "Atelier-Conflit": ["Visite"], "Soute-Conflit": ["Ravitaillement"],
}
BENCH = ["Transit-0-10m", "Travee-17", "Escale", "Confluence", "Atelier", "Soute"]
DOORS = {"Transit-0-10m": "o17", "Escale": "porteT", "Confluence": "escale.porteT"}


def check(condition, message):
    if not condition:
        raise RuntimeError(str(message))


def sha(file):
    return hashlib.sha256(file.read_bytes()).hexdigest()


def read(path):
    return json.loads(path.read_bytes())


def write(file, value):
    file.write_text(json.dumps(value, ensure_ascii=False, indent=2, allow_nan=False)+"\n", encoding="utf-8")


def sources(folder):
    expected = read(folder/"originaux.json")
    files = {name: folder/f"Lot{lot}"/(name+".meshshade") for lot, names in CASES.items() for name in names}
    found = {}
    for p in files.values():
        found[p.relative_to(folder).as_posix()] = sha(p)
        arrays = read(p).get("arrays")
        if arrays:
            asset = p.parent/arrays["file"]
            check(asset.parent == p.with_suffix(".assets") and asset.stat().st_size == arrays["bytes"], p)
            found[asset.relative_to(folder).as_posix()] = sha(asset)
    check(found == expected, "The project corpus has changed. Use a fresh copy of the deliveries.")
    return files


def content(scene):
    return {k: v for k,v in scene.items() if k not in ("revision","content_revision","document_stamp")}


def diagnostic(name, report, version):
    if version == 12:
        check(report["state"] == "not_run" and "clear" not in report, name)
        return []
    expected = FAILURES.get(name, [])
    failed = [r["id"] for k in ("walks", "routes", "flights") for r in report.get(k, []) if not r["clear"]]
    if version == 13 and not report["clear"]:
        failed.append(report["opening"])
    check(report["clear"] == (not expected) and sorted(failed) == sorted(expected), (name, failed))
    if name == "Confluence":
        check(len(report["routes"]) == len(report["flights"]) == 6 and report["walking"]["clear"], name)
    if name in ("Atelier","Soute"):
        check(len(report["walks"]) == 2 and len(report.get("routes", [])) == int(name == "Soute"), name)
    return failed


def inventory(cli, projects, scratch):
    rows = []
    with Client(str(cli)) as c:
        call = c.invoke
        for lot, names in CASES.items():
            for name in names:
                src = projects[name]
                version = read(src)["version"]
                check(version == [0,13,14,14,15,12,14][lot], src)
                call("scene.open", path=str(src))
                before = content(call("scene.inspect"))
                budget = call("scene.budget")
                report = call("plan.validate")
                blocked = diagnostic(name, report, version)
                if version == 12:
                    check(call("plan.inspect")["plan"] is None, name)
                target = scratch/src.name
                call("scene.save", path=str(target), binary=True)
                check(read(target)["version"] == version, name)
                call("scene.open", path=str(target))
                check(content(call("scene.inspect")) == before, name+" changed on reopen")
                check(call("scene.budget") == budget, name+" budget changed")
                diagnostic(name, call("plan.validate"), version)
                rows.append(dict(name=name, lot=lot, version=version, objects=len(before["objects"]),
                                 state=report["state"], blocked=blocked, budget=budget, sha256=sha(src)))
    return rows


def exercise(cli, projects, ref):
    with Client(str(cli)) as c:
        call = c.invoke
        call("scene.open", path=str(projects["Travee-17"]))
        original = content(call("scene.inspect"))
        check(pass_load(c, ref)["clear"], "Legacy cargo path")
        obj = original["objects"][0]
        x,y,z = obj["position"]
        call("object.transform", id=obj["id"], position=[x,y,z+.25])
        check(call("scene.inspect")["objects"][0]["position"][2] == z+.25, "Legacy edit")
        check(call("history.undo")["changed"] and content(call("scene.inspect")) == original, "Legacy undo")
        check(call("history.redo")["changed"], "Legacy redo")
        check(call("history.undo")["changed"] and content(call("scene.inspect")) == original, "Legacy restore")
        call("scene.open", path=str(projects["Fermee"]))
        check(not pass_load(c,ref)["clear"], "Closed shutter missed")
        call("scene.open", path=str(projects["Confluence"]))
        before = call("scene.inspect")
        report = call("plan.validate")
        rev = before["revision"]
        valid = dict(id="chantiers.porteL", width=6)
        try:
            call("plan.apply", expected_revision=rev, changes=[valid,dict(id="chantiers.lift",width=8)])
        except MeshShadeError as exc:
            check(exc.code == "InvalidPlan", exc.code)
        else:
            raise RuntimeError("Illegal override accepted")
        check(call("scene.inspect") == before and call("plan.validate") == report, "Partial edit")
        check(not call("history.undo")["changed"], "Invalid edit in history")
        # A committed change makes the pending preview invalid even when its sequence is current.
        q = PlanPreviews()
        pending = call("plan.preview", **q.request(rev,[valid]))
        applied = call("plan.apply", expected_revision=rev, changes=[valid])
        diagnostic("Variante-Chantiers", applied, 15)
        check(not q.accept(pending, applied["revision"]), "Stale base revision")
        check(call("history.undo")["changed"] and content(call("scene.inspect")) == content(before), "Undo station")
        return dict(legacy_edit=True, closed_shutter=True, atomic_rejection=True,
                    unchanged_scene=True, unchanged_history=True, stale_revision_rejected=True)


def exercise_previews(c):
    before = c.invoke("scene.inspect")
    revision = before["revision"]
    q = PlanPreviews()
    barrier = threading.Barrier(2)
    release = threading.Event()
    def task(args, delay):
        barrier.wait(timeout=20)
        result = c.invoke("plan.preview", **args)
        if delay:
            check(release.wait(30), "Delivery barrier timed out")
        return result, q.accept(result, revision)
    old, new = [q.request(revision,[dict(id="o17",width=w)]) for w in (10,6)]
    with ThreadPoolExecutor(max_workers=2) as pool:
        a, b = pool.submit(task,old,True), pool.submit(task,new,False)
        try:
            r2, accepted = b.result()
            check(accepted and not r2["clear"] and r2["width"] == 6, "Missing latest response")
        finally:
            release.set()
        r1, accepted = a.result()
        check(not accepted and r1["clear"] and r1["width"] == 10 and not r1["stale"], "Out-of-order result")
    check(q.current(revision) == r2 and not q.current(revision+1), "Stale display")
    q.cancel()
    check(q.current(revision) is None and not q.accept(r2,revision), "Cancelled result")
    check(c.invoke("scene.inspect") == before, "Preview changed the scene")
    return dict(order=[r2["request_id"],r1["request_id"]], kept_width_m=r2["width"],
                delayed_width_m=r1["width"], cancelled=True, unchanged_scene=True)


@contextmanager
def editor(app, project, scratch):
    with socket.socket() as sock:
        sock.bind(("127.0.0.1",0))
        port = sock.getsockname()[1]
    token = secrets.token_hex(24)
    args = [str(app),"--open",str(project),"--mcp-port",str(port),"--smoke","65535"]
    env = dict(os.environ, LOCALAPPDATA=str(scratch/"profile"), MESHSHADE_TOKEN=token)
    with subprocess.Popen(args,env=env,stdout=subprocess.DEVNULL) as proc:
        try:
            with Client(port=port,token=token) as c:
                deadline = time.monotonic()+35
                while True:
                    try:
                        if c.invoke("plan.inspect")["plan"] is not None:
                            break
                    except (OSError,MeshShadeError):
                        pass
                    check(proc.poll() is None and time.monotonic()<deadline, "Hidden editor unavailable")
                    time.sleep(.05)
                yield c
        finally:
            if proc.poll() is None:
                proc.terminate()
                proc.wait(timeout=20)


def summarize(values):
    check(values and all(math.isfinite(x) and x >= 0 for x in values), "Empty or invalid metric")
    return dict(n=len(values), median=round(statistics.median(values),4),
                p95=round(sorted(values)[math.ceil(len(values)*.95)-1],4),
                samples=[round(x,6) for x in values])


def working_set(pid):
    # Read just the benchmark process. PROCESS_MEMORY_COUNTERS uses two DWORDs then eight SIZE_Ts.
    from ctypes import wintypes as w
    class Counters(ctypes.Structure):
        _fields_ = [("cb", w.DWORD), ("faults", w.DWORD), ("peak",ctypes.c_size_t),
                    ("working",ctypes.c_size_t), ("other",ctypes.c_size_t*6)]
    kernel = ctypes.WinDLL("kernel32", use_last_error=True)
    query = ctypes.WinDLL("psapi", use_last_error=True).GetProcessMemoryInfo
    query.argtypes = [w.HANDLE, ctypes.POINTER(Counters), w.DWORD]
    kernel.OpenProcess.argtypes = [w.DWORD, w.BOOL, w.DWORD]
    kernel.OpenProcess.restype = w.HANDLE
    kernel.CloseHandle.argtypes = [w.HANDLE]
    handle = kernel.OpenProcess(0x0400|0x0010, False, pid)
    if not handle:
        raise ctypes.WinError(ctypes.get_last_error())
    try:
        counters = Counters()
        counters.cb = ctypes.sizeof(counters)
        if not query(handle, ctypes.byref(counters), counters.cb):
            raise ctypes.WinError(ctypes.get_last_error())
        return counters.working / (1024*1024)
    finally:
        kernel.CloseHandle(handle)


def operations(cli, source, runs, scratch, ref):
    name = source.stem
    samples = {k: [] for k in ("open_ms","rss_mib","validation_ms","save_ms")}
    if name in DOORS:
        samples["preview_ms"] = []
    def timed(key, method, *args, **kwargs):
        start = time.perf_counter_ns()
        value = method(*args, **kwargs)
        elapsed = (time.perf_counter_ns()-start)/1e6
        if collect:
            samples[key].append(elapsed)
        return value

    with Client(str(cli)) as c:
        call = c.invoke
        for i in range(-2,runs):
            collect = i >= 0
            call("scene.new", reset_history=True)
            timed("open_ms",call,"scene.open",path=str(source))
            if collect:
                samples["rss_mib"].append(working_set(c.process.pid))
            if name == "Travee-17":
                result = timed("validation_ms",pass_load,c,ref)
            else:
                result = timed("validation_ms",call,"plan.validate")
            check(result["clear"], name)
            if name in DOORS:
                preview = timed("preview_ms",call,"plan.preview",expected_revision=result["revision"],
                                changes=[dict(id=DOORS[name],width=6)],request_id=i+2)
                check(not preview["clear"] and not preview["stale"], name+" preview")
            file = scratch/f"{name}-{i}.meshshade"
            timed("save_ms",call,"scene.save",path=str(file),binary=True)
            check(file.exists() and (scratch/read(file)["arrays"]["file"]).is_file(), file)
        check(call("scene.inspect")["objects"], name)
    return {k:summarize(v) for k,v in samples.items()}


def clicks(*points, start=3):
    return [event for i,p in enumerate(points) for event in (
        dict(frame=start+8*i,mouse=p),dict(frame=start+8*i+2,left=True),dict(frame=start+8*i+4,left=False))]


def replay(app, project, scratch, events, frames, capture=None, target=None):
    actions, report = scratch/"input.json", scratch/"view.json"
    write(actions,events)
    report.unlink(missing_ok=True)
    cmd = [str(app),"--open",str(project),"--smoke",str(frames),"--size","1440x880","--smoke-metrics",
           "--smoke-input",str(actions),"--smoke-report",str(report)]
    if capture:
        cmd += ["--capture",str(capture)]
    if target:
        cmd += ["--smoke-export",str(target)]
    subprocess.run(cmd, check=True, timeout=160, stdout=subprocess.DEVNULL,
                   env=dict(os.environ,LOCALAPPDATA=str(scratch/"profile")))
    data = read(report)
    check(not data["frame_errors"] and not data["error"] and not data["modified"], (project, data["error"]))
    m = data["metrics"]
    check(len(m["frame_ms"]) == frames and m["size"] == [1440,880], "Unstable replay conditions")
    return m, data["scene"]


def interactive(app, source, scratch):
    # Always measure orbit in the original full view. The optional door test follows
    # after changing tabs and waiting for the camera to settle. Never time a screenshot.
    name = source.stem
    events = [dict(frame=12,mouse=[480,412]),dict(frame=15,right=True)]
    events += [dict(frame=20+i,mouse=[480+3*min(i+1,59-i),412]) for i in range(60)]
    events.append(dict(frame=82,right=False))
    test_door = name in DOORS
    if test_door:
        if name != BENCH[0]:
            events.extend(clicks([1375,411],start=88))
        x,y = (851,380) if name==BENCH[0] else (839,367)
        events += [dict(frame=100,mouse=[x,y]),dict(frame=102,left=True)]
        events += [dict(frame=108+i,mouse=[x-3*(i+1),y]) for i in range(40)]
        events += [dict(frame=151,key="escape"),dict(frame=152,left=False),dict(frame=153,key="escape",down=False)]
    m, scene = replay(app,source,scratch,events,160 if test_door else 90)
    frames = m["frame_ms"]
    metrics = dict(frame_ms=summarize(frames[20:80]))
    orbit = [v for v in m["gestures"] if v["kind"]=="orbit" and 20<=v["frame"]<80]
    check(len(orbit)==60, (name,"orbit",len(orbit)))
    metrics["orbit_ms"] = summarize([v["ms"] for v in orbit])
    if test_door:
        door = [v for v in m["gestures"] if v["kind"]=="door"]
        check([v["frame"] for v in door]==list(range(108,148)) and door[0]["width"]>9.7
              and door[-1]["width"]<6 and all(a["width"]>b["width"] for a,b in zip(door,door[1:])),
              (name,"gesture",door))
        check(scene["plan"]["definition"] == read(source)["plan"]["definition"], name+" cancelled drag committed")
        metrics["door_ms"] = summarize([v["ms"] for v in door])
    return m["device"], metrics


def glb_summary(path, objects):
    data = path.read_bytes()
    signature,version,count,size,kind = struct.unpack_from("<4sIIII",data)
    check((signature,version,count,kind)==(b"glTF",2,len(data),0x4e4f534a),path)
    doc = json.loads(data[20:20+size])
    nodes = [node for node in doc["nodes"] if "mesh" in node]
    triangles = sum(doc["accessors"][p["indices"]]["count"]//3 for node in nodes
                    for p in doc["meshes"][node["mesh"]]["primitives"])
    check(len(nodes)==sum(o["array_count"] for o in objects) and
          triangles==sum(o["triangles"]*o["array_count"] for o in objects),path)
    return dict(nodes=len(nodes),triangles=triangles,sha256=sha(path))


def exports(cli, app, projects, scratch, out):
    # Compare complete GLBs. Even a small translation under a nested group changes the bytes.
    tests = [
        ("Transit-0-10m","Seuil",[[1131,395]],dict(guides=False)),
        ("Transit-0-6m","Conflit",[],dict(guides=True)),
        ("Escale","Livraison",[[1283,570],[1259,509]],dict(guides=False,panel=0)),
        ("Confluence","Vol",[[1301,412],[1240,573]],dict(guides=False,panel=4)),
        ("Atelier","Etages",[[1131,557],[1131,707]],dict(guides=False,panel=1,exploded=True)),
        ("Soute","Arrimage",[[1283,570],[1259,509]],dict(guides=False,panel=0)),
    ]
    rows = []
    with Client(str(cli)) as c:
        for name,label,points,expect in tests:
            source = projects[name]
            c.invoke("scene.open",path=str(source))
            original = c.invoke("scene.inspect")["objects"]
            baseline, actual = scratch/"basis.glb", out/(label+".glb")
            c.invoke("mesh.export",path=str(baseline),up="y")
            events = clicks(*points) or [dict(frame=3,mouse=[460,210])]
            if label == "Etages":
                events += [dict(frame=21,mouse=[500,450]),dict(frame=23,wheel=-1)]
            m, scene = replay(app,source,scratch,events,events[-1]["frame"]+10,out/(label+".png"),actual)
            check(all(m[k]==v for k,v in expect.items()),(label,{k:m[k] for k in expect}))
            check(original == scene["objects"],name+" view changed scene data")
            check(baseline.read_bytes()==actual.read_bytes(),label+" viewport leaked to GLB")
            if label == "Etages":
                check(m["shifted_objects"]>0, "Exploded view inactive")
            if label in ("Livraison","Vol","Arrimage"):
                check(m["display_objects"]>len(original),label+" preview geometry missing")
            stats = glb_summary(actual,original)
            rows.append(dict(name=name,label=label,objects=len(original),identical=True,
                             display={k:m[k] for k in ("exploded","shifted_objects","guides","display_objects","panel")},
                             **stats))
            print("Export",label,stats["nodes"],"placements OK",flush=True)
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out",type=Path,help="New output directory")
    parser.add_argument("--projects",type=Path,default=ROOT/"Projets")
    parser.add_argument("--app",type=Path,default=ROOT/"MeshShade.exe")
    parser.add_argument("--cli",type=Path,default=ROOT/"bin/meshshade-cli.exe")
    parser.add_argument("--runs",type=int,default=30)
    opt = parser.parse_args()
    if os.name!="nt" or opt.runs<20:
        parser.error("Use Windows and at least 20 samples for P95.")
    cli, app, folder, out = [p.resolve() for p in (opt.cli,opt.app,opt.projects,opt.out)]
    projects = sources(folder)
    check(cli.is_file() and app.is_file(), "Missing binaries")
    out.mkdir(parents=True,exist_ok=False)
    ref = reference()
    report = dict(schema="meshshade.acceptance.1",runs=opt.runs, warmup=2,
                  system=platform.platform(),cpu=platform.processor(),threads=os.cpu_count(),
                  python=platform.python_version(),cli_sha256=sha(cli),app_sha256=sha(app),
                  resolution=[1440,880],timings={},started_utc=time.strftime("%Y-%m-%dT%H:%M:%SZ",time.gmtime()))
    with tempfile.TemporaryDirectory() as d:
        scratch = Path(d)
        report["cases"] = inventory(cli,projects,scratch)
        report["checks"] = exercise(cli,projects,ref)
        with editor(app,projects[BENCH[0]],scratch) as c:
            report["previews"] = exercise_previews(c)
        print("21 documents, legacy operation, transaction and delivery order OK",flush=True)
        report["exports"] = exports(cli,app,projects,scratch,out)
        for name in BENCH:
            perf = operations(cli,projects[name],opt.runs,scratch,ref)
            gpu, interactive_perf = interactive(app,projects[name],scratch)
            check(gpu==report.setdefault("gpu",gpu),"Changed GPU")
            report["timings"][name] = dict(perf,**interactive_perf)
            print(name,{k:(v["median"],v["p95"]) for k,v in report["timings"][name].items()},flush=True)
    check(sources(folder)==projects, "Source corpus changed")
    report["complete"] = True
    write(out/"mesures.json",report)
    from qualification_report import render
    render(out)
    print("OK",out/"Recette.html")


if __name__=="__main__":
    main()
