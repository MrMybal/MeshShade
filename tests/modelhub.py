# SPDX-License-Identifier: GPL-3.0-or-later
"""Use a real CyModelHub service and a synthetic GGUF in an isolated profile."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import stat
import struct
import subprocess
import tempfile
import time


def gguf_fixture():
    def gguf_string(text):
        data = text.encode("utf-8")
        return struct.pack("<Q", len(data)) + data

    metadata = {
        "general.architecture": "llama",
        "general.name": "MeshShade fixture",
    }
    return b"GGUF" + struct.pack("<IQQ", 3, 0, len(metadata)) + b"".join(
        gguf_string(key) + struct.pack("<I", 8) + gguf_string(value)
        for key, value in metadata.items()
    )


def run(cli, hub_cli, service, runner, sample=None):
    with tempfile.TemporaryDirectory(prefix="meshshade-modelhub-") as scratch:
        root = Path(scratch)
        profile = root / "profile"
        shared = root / "shared models" / "Modèle fictif"
        weights = shared / "weights" / "fixture.gguf"
        weights.parent.mkdir(parents=True)
        profile.mkdir()
        original = sample.read_bytes() if sample else gguf_fixture()
        weights.write_bytes(original)
        original_mtime = weights.stat().st_mtime_ns
        env = {
            **os.environ,
            "CYMODELHUB_DATA": str(profile),
            "CYMODELHUB_SERVICE": str(root / "no-service"),
            "MESHSHADE_LLAMA_COMPLETION": str(runner),
            "MESHSHADE_TEST_SHARED_MODEL": str(weights),
            "HF_HUB_CACHE": str(root / "hf-cache"),
            "OLLAMA_MODELS": str(root / "ollama-cache"),
            "LOCALAPPDATA": str(root / "local"),
            "APPDATA": str(root / "appdata"),
            "XDG_DATA_HOME": str(root / "xdg-data"),
        }

        def mesh(operation, environment=env, **arguments):
            line = json.dumps({"method": "invoke", "name": operation, "arguments": arguments})
            result = subprocess.run([cli, "jsonl"], input=line + "\n", check=True,
                                    capture_output=True, encoding="utf-8", env=environment, timeout=30)
            return json.loads(result.stdout)

        def hub(operation, **arguments):
            result = subprocess.run([hub_cli, "call", operation, json.dumps(arguments)], check=True,
                                    capture_output=True, encoding="utf-8", env=env, timeout=10)
            return json.loads(result.stdout)

        unavailable = mesh("ai.modelhub.list")
        assert unavailable["error"]["code"] == "ServiceUnavailable", unavailable
        assert "https://github.com/MrMybal/CyModelHub/releases/latest" in unavailable["error"]["message"]
        with subprocess.Popen([service, "--data", str(profile), "--port", "0", "--no-scan"],
                              env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL) as process:
            try:
                deadline = time.monotonic() + 10
                descriptor = profile / "service.json"
                while not descriptor.is_file():
                    assert time.monotonic() < deadline and process.poll() is None, "CyModelHub did not start"
                    time.sleep(0.05)
                assert mesh("ai.modelhub.list")["models"] == []
                assert mesh("ai.modelhub.resolve", id="meshshade-absent")["status"] == "absent"
                absent = mesh("ai.suggest_design", prompt="Design a pedestal.", modelhub_id="meshshade-absent")
                assert absent["error"]["code"] == "ModelAbsent", absent

                hub("roots_add", path=str(shared.parent))
                package = {
                    "identity": {"name": "MeshShade fixture", "repository": "meshshade-test/fixture"},
                    "classification": {"format": "gguf", "type": "model", "modality": "text"},
                    "entry": "weights/fixture.gguf",
                    "files": [{"path": "weights/fixture.gguf", "role": "weights",
                               "size": len(original), "sha256": hashlib.sha256(original).hexdigest()}],
                }
                running = hub("models_register", root=str(shared), package=package)
                deadline = time.monotonic() + 10
                while True:
                    job = hub("jobs_get", id=running["job"])["job"]
                    if job["state"] == "done":
                        break
                    assert job["state"] in ("queued", "running") and time.monotonic() < deadline, job
                    time.sleep(0.05)
                catalogue = mesh("ai.modelhub.list", query="MeshShade fixture")
                chosen = catalogue["models"][0]
                assert len(catalogue["models"]) == 1 and chosen["state"] == "ready"
                ready = mesh("ai.modelhub.resolve", id=chosen["id"])
                assert ready["status"] == "ready", ready
                assert Path(ready["path"]) == shared and Path(ready["entry"]) == weights, ready

                missing_runtime = mesh("ai.suggest_design", prompt="Design a pedestal.", modelhub_id=chosen["id"],
                                       environment={**env, "MESHSHADE_LLAMA_COMPLETION": str(root / "no-engine")})
                assert missing_runtime["error"]["code"] == "LlamaRuntimeMissing", missing_runtime
                weights.chmod(stat.S_IREAD)
                try:
                    proposal = mesh("ai.suggest_design", prompt="Design a pedestal.", modelhub_id=chosen["id"])
                    assert isinstance(proposal.get("objects"), list) and proposal["objects"], proposal
                    if not sample:
                        assert proposal["objects"] == [
                            {"type": "box", "name": "Pedestal", "dimensions": [2, 2, 1], "position": [0, 0, 0.5]},
                        ], proposal
                    assert weights.read_bytes() == original and weights.stat().st_mtime_ns == original_mtime
                    assert list(shared.parent.rglob("*.gguf")) == [weights]
                    assert not list(profile.rglob("*.gguf"))
                finally:
                    weights.chmod(stat.S_IREAD | stat.S_IWRITE)
                assert process.poll() is None, "MeshShade stopped the shared service"
            finally:
                if process.poll() is None:
                    process.terminate()
                    process.wait(timeout=10)
    print("CyModelHub connection, strict resolution, shared read-only loading, missing model and unavailable service verified.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("meshshade_cli", type=Path)
    parser.add_argument("hub_cli", type=Path)
    parser.add_argument("hub_service", type=Path)
    parser.add_argument("completion_fixture", type=Path)
    parser.add_argument("--sample", type=Path, help="small real GGUF to run with an actual llama-completion")
    args = parser.parse_args()
    run(args.meshshade_cli.resolve(), args.hub_cli.resolve(), args.hub_service.resolve(),
        args.completion_fixture.resolve(), args.sample)
