# SPDX-License-Identifier: GPL-3.0-or-later
"""Invoke a tool from a plugin explicitly enabled by the host at startup."""

import json
from pathlib import Path
import runpy
import sys

source, destination = (Path(arg) for arg in sys.argv[1:])
try:
    request = json.loads(source.read_text(encoding="utf-8"))
    path = Path(request["entry"])
    sys.path.insert(0, str(path.parent))
    sys.path.insert(0, str(Path(__file__).resolve().parent / "python-packages"))
    module = runpy.run_path(str(path.resolve()))
    result = module["invoke"](request["tool"], request["arguments"],
                              {"design_schema": request.get("design_schema")})
    response = {"result": result}
except Exception as error:
    response = {"error": f"{type(error).__name__}: {error}"}
destination.write_text(json.dumps(response, allow_nan=False, separators=(",", ":")), encoding="utf-8")
