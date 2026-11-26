# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise two locally signed MeshShade releases with CyInstaller's sandbox."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import time


def wait_for(condition, description, timeout=45):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = condition()
        if result:
            return result
        time.sleep(0.2)
    raise AssertionError(description)


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def relaunch_pid(executable, before, env):
    command = """Get-CimInstance Win32_Process -Filter "Name = 'MeshShade.exe'" |
        Select-Object ExecutablePath, CommandLine, ProcessId | ConvertTo-Json -Compress -AsArray"""
    result = subprocess.check_output(
        ["pwsh", "-NoProfile", "-Command", command], env=env, text=True, timeout=15,
    )
    for process in json.loads(result or "[]"):
        if (process.get("ExecutablePath") and Path(process["ExecutablePath"]) == executable and
                f"--cy-updated-from {before}" in process.get("CommandLine", "").replace('"', "")):
            return process["ProcessId"]
    return None


def run(first, second, sandbox, project):
    manifest = read_json(first / "cyinstaller.json")
    app_id = manifest["app"]["id"]
    repo = Path(*manifest["source"]["github"].split("/"))
    releases = first.parents[len(repo.parts)]
    assert first.parent == second.parent
    assert first.parent == releases / repo
    before = read_json(first / "update.json")["version"]
    after = read_json(second / "update.json")["version"]
    sandbox.mkdir(parents=True, exist_ok=False)
    local = sandbox / "LocalAppData"
    install = local / "Programs/MeshShade"
    state = local / "CyInstaller/apps" / app_id
    config = local / "MeshShade/editor.json"
    config.parent.mkdir(parents=True)
    config.write_text('{"access_profile":"protected","test_preference":"keep"}', encoding="utf-8")
    document = sandbox / "Documents/User scene.meshshade"
    document.parent.mkdir()
    shutil.copyfile(project, document)
    original = document.read_bytes()
    env = {**os.environ, "CYI_SANDBOX": str(sandbox), "CYI_RELEASES_DIR": str(releases), "LOCALAPPDATA": str(local)}
    setup = first / f"MeshShade-{before}-win-x64-setup.exe"
    executable = install / "MeshShade.exe"
    engine = install / "_cyinstall/cyinstall.exe"

    def invoke(command, *args, code=0, release_dir=releases):
        result = subprocess.run(
            [engine, "--json", "--non-interactive", "--scope", "user", "--yes",
             command, "--app", app_id, *args],
            env={**env, "CYI_RELEASES_DIR": str(release_dir)}, capture_output=True, text=True,
            encoding="utf-8", timeout=240,
        )
        events = [json.loads(line) for line in result.stdout.splitlines() if line.startswith("{")]
        event = next((event for event in reversed(events) if event.get("type") == "result"), {})
        assert result.returncode == code, (command, result.returncode, event, result.stderr)
        return event

    occupied = local / "Programs/MeshShade-occupied"
    occupied.mkdir(parents=True)
    sentinel = occupied / "existing.txt"
    sentinel.write_text("keep", encoding="utf-8")
    refusal = subprocess.run([setup, "--silent", "--scope", "user", "--dir", occupied],
                             env=env, timeout=240)
    assert refusal.returncode != 0 and sentinel.read_text(encoding="utf-8") == "keep"
    assert not (occupied / "MeshShade.exe").exists()

    subprocess.run([setup, "--silent", "--scope", "user"], env=env, check=True, timeout=240)
    assert read_json(state / "receipt.json")["version"] == before
    assert (install / "_cyinstall/app-install.json").is_file()
    invoke("verify")
    print(f"Offline setup, occupied-directory refusal and managed receipt verified for {before}.", flush=True)

    tampered_releases = sandbox / "tampered"
    tampered_tag = tampered_releases / repo / second.name
    tampered_tag.mkdir(parents=True)
    (tampered_tag / "update.json").write_bytes((second / "update.json").read_bytes() + b"\n")
    shutil.copyfile(second / "update.json.sig", tampered_tag / "update.json.sig")
    invoke("check", code=4, release_dir=tampered_releases)
    assert read_json(state / "receipt.json")["version"] == before
    print("A modified update manifest with its original signature was rejected.", flush=True)

    editor = subprocess.Popen([executable, "--open", document], env=env)
    try:
        updates = state / "settings.json"
        wait_for(lambda: updates.exists() and read_json(updates).get("last_check", 0) > 0,
                 "MeshShade did not run its startup update check")
        assert editor.poll() is None
        assert invoke("check", code=100)["latest_version"] == after
        assert invoke("update", "--download-only", code=102)["version"] == after
        invoke("update", "--apply", "--relaunch")
        assert editor.wait(timeout=30) == 0, "MeshShade did not close normally for the update"
        assert read_json(state / "receipt.json")["version"] == after
        assert wait_for(lambda: relaunch_pid(executable, before, env), "MeshShade did not relaunch")
        wait_for(lambda: not (state / "startup.json").exists(), "MeshShade did not confirm its startup")
        invoke("verify")
        print(f"Signed update to {after}, graceful shutdown, relaunch and startup confirmation verified.", flush=True)

        invoke("rollback")
        assert read_json(state / "receipt.json")["version"] == before
        invoke("verify")
        invoke("uninstall", "--clean", "--keep", "config,data")
        assert not executable.exists()
        saved = read_json(config)
        assert saved["access_profile"] == "protected" and saved["test_preference"] == "keep"
        assert document.read_bytes() == original
        print("Rollback and uninstall preserved the MCP preference and the user project.", flush=True)
    finally:
        if editor.poll() is None:
            editor.terminate()
            editor.wait(timeout=10)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("first", type=Path)
    parser.add_argument("second", type=Path)
    parser.add_argument("sandbox", type=Path)
    parser.add_argument("project", type=Path)
    args = parser.parse_args()
    run(args.first.resolve(), args.second.resolve(), args.sandbox.resolve(), args.project.resolve())
