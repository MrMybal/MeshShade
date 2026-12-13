# SPDX-License-Identifier: GPL-3.0-or-later
"""MeshShade Live starts once on plugin load, without executing project data."""
from pathlib import Path
import unreal


def _start_meshshade():
    if "-run=" in unreal.SystemLibrary.get_command_line().lower():
        return
    import meshshade_instances
    saved = Path(unreal.Paths.convert_relative_path_to_full(unreal.Paths.project_saved_dir()))
    meshshade_instances.start_watch(saved / "MeshShade" / "Live.json")


_start_meshshade()
