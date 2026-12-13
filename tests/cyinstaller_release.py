# SPDX-License-Identifier: GPL-3.0-or-later
"""Test native MeshShade release assets against a local CyInstaller release feed."""
import argparse
import json
import os
from pathlib import Path
import shutil
import signal
import stat
import subprocess
import tempfile
import time
from zipfile import ZipFile


APP = "mrmybal.meshshade"
WINDOWS = os.name == "nt"
PLATFORM = "win-x64" if WINDOWS else "linux-x64"
EXE = ".exe" if WINDOWS else ""


def read(path):
    return json.loads(path.read_text(encoding="utf-8"))


def wait_for(condition, description, timeout=60):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if value := condition():
            return value
        time.sleep(0.25)
    raise AssertionError(description)


def run(arguments, env, timeout=180):
    try:
        return subprocess.run(arguments, env=env, text=True, encoding="utf-8", capture_output=True, timeout=timeout)
    except subprocess.TimeoutExpired as failure:
        output = (failure.output or b"")[-4000:].decode("utf-8", errors="replace")
        raise AssertionError(f"{failure}\n{output}") from failure


def invoke(installation, env, command, *extras, code=0):
    invocation = [installation / ("_cyinstall/cyinstall" + EXE), "--json", "--non-interactive",
                  "--scope", "user", "--yes", command, "--app", APP, *extras]
    changes_payload = "--apply" in extras or command == "rollback"
    result = run(invocation, env, timeout=900 if changes_payload else 360)
    events = [json.loads(line) for line in result.stdout.splitlines() if line.startswith("{")]
    outcome = next((event for event in reversed(events) if event.get("type") == "result"), {})
    assert result.returncode == code, (command, result.returncode, outcome, result.stderr)
    return outcome


def application(root):
    return root / ("MeshShade" + EXE)


def setup(directory, version, env, destination, code=0):
    suffix = ".exe" if WINDOWS else ".run"
    program = directory / f"MeshShade-{version}-{PLATFORM}-setup{suffix}"
    log = Path(env["CYI_SANDBOX"]) / "setup.log"
    log.unlink(missing_ok=True)
    command = [program, "--silent", "--scope", "user", "--dir", destination]
    if WINDOWS:
        command.extend(("--log", log))
    result = run(command, env, timeout=360)
    if code is None:
        assert result.returncode != 0, result.stdout
    else:
        diagnostic = log.read_text(encoding="utf-8") if log.is_file() else result.stderr
        assert result.returncode == code, (result.returncode, result.stdout, diagnostic)


def profile(scratch, feed):
    sandbox = scratch / "sandbox"
    sandbox.mkdir()
    home = sandbox / ("LocalAppData" if WINDOWS else "home")
    home.mkdir()
    config = (home if WINDOWS else home / ".config") / "MeshShade"
    config.mkdir(parents=True)
    env = dict(os.environ, CYI_SANDBOX=str(sandbox), CYI_RELEASES_DIR=str(feed), LOCALAPPDATA=str(home),
               XDG_CONFIG_HOME=str(home / ".config"), PYTHONDONTWRITEBYTECODE="1")
    return env, config


def place_assets(source, feed, version):
    target = feed / "MrMybal/MeshShade" / f"v{version}"
    target.mkdir(parents=True)
    for original in source.iterdir():
        if original.is_file():
            try:
                os.link(original, target / original.name)
            except OSError:
                shutil.copy2(original, target / original.name)
    return target


def extract_portable(directory, version, target):
    with ZipFile(directory / f"MeshShade-{version}-{PLATFORM}-portable.zip") as archive:
        for entry in archive.infolist():
            dest = target / entry.filename
            assert dest.resolve().is_relative_to(target)
            archive.extract(entry, target)
            if not WINDOWS and not entry.is_dir():
                dest.chmod(stat.S_IMODE(entry.external_attr >> 16))


def relaunched(program, previous):
    if WINDOWS:
        query = "Get-CimInstance Win32_Process -Filter \"Name = 'MeshShade.exe'\" | Select-Object ExecutablePath,CommandLine,ProcessId | ConvertTo-Json -AsArray -Compress"
        process = subprocess.run(["pwsh", "-NoProfile", "-Command", query], text=True,
                                 encoding="utf-8", capture_output=True, check=True, timeout=20)
        for entry in json.loads(process.stdout or "[]"):
            if (entry.get("ExecutablePath") and Path(entry["ExecutablePath"]) == program and
                    f"--cy-updated-from {previous}" in (entry.get("CommandLine") or "").replace('"', "")):
                return entry["ProcessId"]
    else:
        for entry in Path("/proc").iterdir():
            if not entry.name.isdigit():
                continue
            try:
                if (entry / "exe").resolve(strict=True) != program:
                    continue
                args = (entry / "cmdline").read_bytes().split(b"\0")
                index = args.index(b"--cy-updated-from")
                if args[index + 1] == previous.encode():
                    return int(entry.name)
            except (OSError, ValueError):
                pass


def window_matches(pid, env, text):
    if WINDOWS:
        query = f"(Get-Process -Id {pid} -ErrorAction SilentlyContinue).MainWindowTitle"
        title = run(["pwsh", "-NoProfile", "-Command", query], env, timeout=20).stdout
    else:
        title = run(["xwininfo", "-root", "-tree"], env, timeout=20).stdout
    return text in title and "MeshShade" in title


def launch_installed(root, env):
    if WINDOWS:
        result = run([application(root), "--smoke", "4"], env)
        assert result.returncode == 0, (result.stdout, result.stderr)
        return
    # An unmapped X11 window cannot acquire Vulkan swapchain images on some drivers.
    editor = subprocess.Popen([application(root)], env=env)
    try:
        wait_for(lambda: window_matches(editor.pid, env, "Untitled scene"),
                 "the installed Linux editor did not finish starting")
        editor.send_signal(signal.SIGTERM)
        assert editor.wait(timeout=25) == 0
    finally:
        if editor.poll() is None:
            editor.kill()
            editor.wait(timeout=10)


def migrate(legacy, current, work):
    after = read(current / "update.json")["version"]
    before = read(legacy / "update.json")["version"]
    env, config = profile(work, work / "feed")
    place_assets(current, work / "feed", after)
    settings = config / "editor.json"
    settings.write_text('{"access_profile":"protected","test_preference":"keep"}', encoding="utf-8")
    document = work / "Saved project.meshshade"
    shutil.copyfile(work.parent / "project.meshshade", document)
    original = document.read_bytes()
    installation = Path(env["CYI_SANDBOX"]) / "LocalAppData/Programs/MeshShade"
    setup(legacy, before, env, installation)
    receipt = installation / "_cyinstall/app-install.json"
    assert read(receipt)["version"] == before
    engine = installation / "_cyinstall/cyinstall.exe"
    ordinary = run([engine, "--json", "--non-interactive", "--scope", "user", "--yes",
                    "update", "--app", APP, "--download-only"], env, timeout=180)
    assert ordinary.returncode not in {0, 100, 102}, ordinary.stdout
    setup(current, after, env, installation, code=None)
    assert read(receipt)["version"] == before
    invoke(installation, env, "uninstall")
    assert read(settings)["test_preference"] == "keep"
    setup(current, after, env, installation)
    assert read(receipt)["version"] == after
    invoke(installation, env, "verify")
    assert read(settings)["access_profile"] == "protected" and document.read_bytes() == original
    print("Signed Windows installation refused the trust downgrade. Offline reinstallation preserved configuration and projects.")


def exercise(first, second, work):
    before, after = [read(p / "update.json")["version"] for p in (first, second)]
    feed = work / "feed"
    env, installed_profile = profile(work, feed)
    place_assets(first, feed, before)
    place_assets(second, feed, after)
    env["CYI_RELEASES_DIR"] = str(feed)
    old = work / "copy A"
    other = work / "copy B"
    moving = work / "moved A"
    extract_portable(first, before, old)
    extract_portable(second, after, other)
    old.rename(moving)
    installed = Path(env["CYI_SANDBOX"]) / ("LocalAppData/Programs/MeshShade" if WINDOWS else "home/.local/opt/MeshShade")
    setup(second, after, env, installed)
    invoke(installed, env, "verify")
    launch_installed(installed, env)
    installed_settings = installed_profile / "editor.json"
    installed_settings.write_text('{"test_preference":"installed"}', encoding="utf-8")
    occupied = installed.with_name("existing")
    occupied.mkdir()
    (occupied / "keep.txt").write_text("leave in place")
    setup(second, after, env, occupied, code=None)
    assert (occupied / "keep.txt").is_file() and not application(occupied).exists()

    state = "_cyinstall/state"
    receipt = Path(state) / "receipt.json"
    other_receipt = (other / receipt).read_bytes()
    installed_receipt = (installed / "_cyinstall/app-install.json").read_bytes()
    projects = moving / "Projects"
    projects.mkdir(exist_ok=True)
    document = projects / "Pilot.meshshade"
    shutil.copyfile(work.parent / "project.meshshade", document)
    data = moving / "UserData/data/sentinel.txt"
    data.parent.mkdir(parents=True, exist_ok=True)
    data.write_text("portable data")
    settings = moving / "UserData/config/editor.json"
    settings.parent.mkdir(parents=True, exist_ok=True)
    settings.write_text('{"test_preference":"portable"}', encoding="utf-8")

    altered = place_assets(second, work / "tampered", after)
    asset = read(second / "update.json")["assets"][PLATFORM]["portable_payload"]["file"]
    (altered / asset).unlink()
    shutil.copyfile(second / asset, altered / asset)
    with (altered / asset).open("r+b") as stream:
        first_byte = stream.read(1)
        stream.seek(0)
        stream.write(bytes([first_byte[0] ^ 1]))
    refusal = invoke(moving, dict(env, CYI_RELEASES_DIR=str(work / "tampered")), "update", "--download-only", code=4)
    assert "checksum" in refusal["message"].lower(), refusal
    assert read(moving / receipt)["version"] == before
    print(f"{PLATFORM} genuine setup, portable relocation and rejection of an altered payload verified.", flush=True)

    executable = application(moving)
    editor = subprocess.Popen([executable, "--open", document], env=env)
    try:
        def checked():
            assert editor.poll() is None
            preferences = moving / state / "settings.json"
            return preferences.is_file() and read(preferences).get("last_check", 0)

        wait_for(checked, "the editor did not use the portable update engine")
        assert invoke(moving, env, "check", code=100)["latest_version"] == after
        assert invoke(moving, env, "update", "--download-only", code=102)["version"] == after
        invoke(moving, env, "update", "--apply", "--relaunch")
        assert editor.wait(timeout=45) == 0
        assert read(moving / receipt)["version"] == after
        pid = wait_for(lambda: relaunched(executable, before),
                       "CyInstaller did not relaunch MeshShade with its previous version")
        wait_for(lambda: window_matches(pid, env, "Pilot"), "the updated editor did not reopen the project")
        wait_for(lambda: not (moving / state / "startup.json").exists(), "MeshShade did not confirm startup")
        assert Path(read(settings)["last_project"]) == Path("Projects/Pilot.meshshade")
        invoke(moving, env, "verify")
        invoke(moving, env, "rollback")
        assert read(moving / receipt)["version"] == before
        moved_again = work / "relocated after rollback"
        moving.rename(moved_again)
        invoke(moved_again, env, "verify")
        assert read(moved_again / "UserData/config/editor.json")["test_preference"] == "portable"
        assert (moved_again / "UserData/data/sentinel.txt").read_text() == "portable data"
        assert (moved_again / "Projects/Pilot.meshshade").read_bytes() == document_source(work).read_bytes()
        assert (other / receipt).read_bytes() == other_receipt
        assert (installed / "_cyinstall/app-install.json").read_bytes() == installed_receipt
        assert read(installed_settings)["test_preference"] == "installed"
        print(f"{PLATFORM} shutdown, relaunch, startup confirmation, rollback and isolation verified.", flush=True)
    finally:
        if editor.poll() is None:
            editor.kill()
            editor.wait(timeout=15)
        if (pid := relaunched(executable, before)):
            os.kill(pid, signal.SIGTERM)


def document_source(work):
    return work.parent / "project.meshshade"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("first", type=Path)
    parser.add_argument("second", type=Path)
    parser.add_argument("project", type=Path)
    parser.add_argument("--work", type=Path, required=True)
    parser.add_argument("--legacy-windows", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="meshshade-release-test-", dir=args.work) as temporary:
        root = Path(temporary).resolve()
        shutil.copyfile(args.project, root / "project.meshshade")
        (root / "native").mkdir()
        if args.legacy_windows:
            (root / "migration").mkdir()
            migrate(args.legacy_windows.resolve(), args.second.resolve(), root / "migration")
        exercise(args.first.resolve(), args.second.resolve(), root / "native")
