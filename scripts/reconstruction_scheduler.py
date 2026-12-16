# SPDX-License-Identifier: GPL-3.0-or-later
"""Stage routing. No daemon, remote scanning or implicit installation."""
import os
from pathlib import Path
import re
import shutil
import reconstruction_components as rc


def permitted_peers(schedule):
    policy=schedule.get("policy","local")
    if policy not in ("auto","local","peer"):
        raise ValueError("Invalid execution policy")
    if policy=="local":
        return []
    allowed={v.strip() for v in os.environ.get("MESHSHADE_AI_PEERS","").split(",") if v.strip()}
    default=os.environ.get("MESHSHADE_AI_SSH","")
    if default:
        allowed.add(default)
    requested=schedule.get("peers",[default] if default else [])
    if policy=="peer" and not requested:
        raise ValueError("Choose a trusted peer first")
    if any(v not in allowed or not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9_.-]{0,100}",v) for v in requested):
        raise ValueError("Use only configured MESHSHADE_AI_SSH or MESHSHADE_AI_PEERS aliases")
    return list(dict.fromkeys(requested))


def candidates(component,args,hosts):
    schedule=args.get("schedule",{})
    grid=args.get("resolution",512)
    grids=[grid]
    if component=="trellis" and schedule.get("allow_reduce"):
        grids+=[n for n in (1024,512) if n<grid]
    choices=[]
    rejected=[]
    for host,status in hosts.items():
        if status.get("error") or not status.get("installed",False):
            rejected.append(dict(host=host,reason=status.get("error","Component missing")))
            continue
        hw=status["hardware"]
        devices=[args["gpu"]] if "gpu" in args else [g["index"] for g in hw["gpus"]] or [0]
        if component in ("geometry","segmentation"):
            devices=devices[:1]
        for gpu in devices:
            for resolution in grids:
                try:
                    spec=dict(args,resolution=resolution,gpu=gpu,
                              reserve_ram_mb=max(args.get("reserve_ram_mb",0),schedule.get("reserve_ram_mb",0)))
                    plan=rc.budget(hw,component,spec)
                    if hw["disk_mb"]<128:
                        raise MemoryError("Insufficient workspace reserve")
                    if component=="qwen" and not plan["use_gpu"]:
                        plan["gpu_budget_mb"]=0
                    if plan["ram_budget_mb"]<512:
                        raise MemoryError("Insufficient RAM")
                    choices.append(dict(host=host,gpu=gpu,resolution=resolution,ram_mb=plan["ram_budget_mb"],
                                        vram_mb=plan["gpu_budget_mb"],tile_rows=plan["tile_rows"],
                                        use_gpu=plan["use_gpu"],low_vram=plan["low_vram"],reserve_mb=plan["reserve_mb"]))
                except (MemoryError,ValueError) as e:
                    rejected.append(dict(host=host,gpu=gpu,resolution=resolution,reason=str(e)))
    choices.sort(key=lambda t:(t["resolution"],t["vram_mb"] if component in ("qwen","trellis") else t["ram_mb"],
                               t["host"]=="local"),reverse=True)
    return dict(valid=bool(choices),selected=choices[0] if choices else None,choices=choices,rejected=rejected)


def local_status(component):
    return dict(hardware=rc.hardware(),installed=rc.inspect(component)["state"]=="installed")


def plan(component,args,probe):
    schedule=args.get("schedule",{})
    hosts={}
    if schedule.get("policy","local")!="peer":
        hosts["local"]=local_status(component)
    for host in permitted_peers(schedule):
        try:
            hosts[host]=probe(host,component)
        except Exception as exc:
            hosts[host]=dict(error=str(exc)[:400])
    return candidates(component,args,hosts)


def check_workspace(work,limit):
    if not limit:
        return
    total=0
    for root,dirs,files in os.walk(work,followlinks=False):
        for file in files:
            try:
                total+=(Path(root)/file).stat().st_size
            except FileNotFoundError:
                continue
            if total>limit*rc.MIB:
                raise MemoryError("Workspace cache quota reached. Existing files are retained.")
    if shutil.disk_usage(work).free<128*rc.MIB:
        raise MemoryError("Insufficient free workspace disk")


def dispatch(op,p,component,probe,execute):
    if p.get("remote"):
        raise ValueError("Choose explicit remote or a scheduler policy")
    route=plan(component,p,probe)
    if not route["valid"]:
        raise MemoryError("No eligible worker: "+str(route["rejected"])[:1000])
    attempts=[]
    for choice in route["choices"]:
        worker=dict(p)
        settings=worker.pop("schedule")
        worker["reserve_ram_mb"]=max(worker.get("reserve_ram_mb",0),settings.get("reserve_ram_mb",0))
        if "cache_mb" in settings:
            worker["cache_mb"]=settings["cache_mb"]
        worker["gpu"]=choice["gpu"]
        if component=="trellis":
            worker["resolution"]=choice["resolution"]
        if choice["host"]!="local":
            worker.update(remote=True,peer_alias=choice["host"])
        try:
            result=execute(op,worker)
            return dict(result,worker=choice,previous_attempts=attempts)
        except Exception as exc:
            # Retry resource failures only. Never reinterpret invalid geometry as OOM.
            reason=str(exc)
            if not isinstance(exc,MemoryError) and not any(k in reason.lower() for k in
                ("out of memory","outofmemory","cuda budget","ram reserve","alloc failed","worker unavailable")):
                raise
            if "quota" in reason.lower():
                raise
            attempts.append(dict(worker=choice,error=reason[:300]))
    raise MemoryError("Resource retries exhausted: "+str(attempts)[:1500])
