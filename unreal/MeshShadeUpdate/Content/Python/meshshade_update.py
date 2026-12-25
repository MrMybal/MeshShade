# SPDX-License-Identifier: GPL-3.0-or-later
"""Exchange a skeletal mesh with MeshShade. In the editor:

    import meshshade_update
    meshshade_update.read("/Game/People/SK_Head", "C:/Work/Head")
    meshshade_update.update("/Game/People/SK_Head", "C:/Work/Head_new")             # checks only
    meshshade_update.update("/Game/People/SK_Head", "C:/Work/Head_new", apply=True)

Without a window:

    UnrealEditor-Cmd.exe Project.uproject -run=pythonscript -nullrhi -unattended -script="meshshade_update.py read /Game/People/SK_Head C:/Work/Head"
"""
import json
from pathlib import Path
import sys

import unreal


def _mesh(asset):
    mesh = unreal.EditorAssetLibrary.load_asset(asset)
    if not isinstance(mesh, unreal.SkeletalMesh):
        raise ValueError(f"Not a skeletal mesh: {asset}")
    return mesh


def _answer(text):
    report = json.loads(text)
    if not report["ok"]:
        raise RuntimeError(report["error"])
    unreal.log("MeshShade " + json.dumps(report))
    return report


def read(asset, folder):
    """Write the mesh, its bones, weights and morph targets for MeshShade. Changes nothing."""
    return _answer(unreal.MeshShadeUpdateLibrary.read_mesh(_mesh(asset), str(Path(folder).resolve())))


def update(asset, folder, apply=False, save=True, max_move_cm=12., max_morph_cm=8.):
    """Check a folder made by mesh.export_unreal_update, then write it into the mesh when apply is true."""
    mesh = _mesh(asset)
    report = _answer(unreal.MeshShadeUpdateLibrary.update_mesh(mesh, str(Path(folder).resolve()), apply, max_move_cm, max_morph_cm))
    if apply and save:
        changed = [mesh] + ([mesh.get_editor_property("skeleton")] if report["moved_bones"] else [])
        if not all(unreal.EditorAssetLibrary.save_loaded_asset(asset, False) for asset in changed):
            raise RuntimeError("The mesh changed in the editor, but Unreal could not save it")
    return report


if __name__ == "__main__" and len(sys.argv) >= 4:
    if sys.argv[1] == "read":
        read(sys.argv[2], sys.argv[3])
    elif sys.argv[1] in ("check", "update"):
        update(sys.argv[2], sys.argv[3], apply=sys.argv[1] == "update")
    else:
        raise SystemExit("Use read, check or update")
