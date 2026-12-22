# SPDX-License-Identifier: GPL-3.0-or-later
"""Build native CyInstaller distributions and combine their GitHub assets."""
import argparse
from hashlib import file_digest
import json
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[1]
MANIFEST = ROOT / ".cyinstaller/cyinstaller.json"
CHANGELOG = ROOT / "CHANGELOG.md"
APP_ID = "mrmybal.meshshade"


def sha256(path):
    with path.open("rb") as stream:
        return file_digest(stream, "sha256").hexdigest()


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8"))


def engine_call(engine, *arguments):
    env = os.environ.copy()
    env.pop("CYINSTALLER_SIGNING_KEY", None)
    subprocess.run([engine.resolve(strict=True), *arguments], check=True, env=env)


def require_empty(output):
    if output.exists() and any(output.iterdir()):
        raise ValueError(f"Choose an empty output directory: {output}")


def build(args):
    payload, output, engine = args.app_dir.resolve(), args.out.resolve(), args.engine.resolve()
    if output.is_relative_to(payload) or payload.is_relative_to(output):
        raise ValueError("Keep the application payload and release output in separate folders.")
    require_empty(output)
    if (payload / "_cyinstall").exists():
        raise ValueError("Stage a fresh CMake install without an updater.")
    windows = os.name == "nt"
    platform = "win-x64" if windows else "linux-x64"
    app = payload / ("MeshShade.exe" if windows else "MeshShade")
    if not app.is_file() or not engine.with_name("cyinstall-ui" + engine.suffix).is_file():
        raise ValueError("The application and the matching CyInstaller UI are required.")
    version = args.version
    if not windows:
        built = subprocess.check_output([app, "--version"], text=True).strip()
        if version and version != built:
            raise ValueError("The requested version differs from the native binary.")
        version = built
    if not version:
        raise ValueError("Use package-cyinstaller.ps1 to read the Windows application version.")
    if args.previous:
        previous = read_json(args.previous)
        if previous.get("app_id") != APP_ID or previous.get("signing") != {"mode": "github"}:
            raise ValueError("The previous release must belong to MeshShade and use GitHub mode.")

    with tempfile.TemporaryDirectory(prefix="meshshade-cyi-") as scratch:
        manifest = Path(scratch) / MANIFEST.name
        # Windows and Linux must embed the same bytes regardless of Git checkout settings.
        manifest.write_bytes(MANIFEST.read_bytes().replace(b"\r\n", b"\n"))
        assets = manifest.parent / "assets"
        assets.mkdir()
        shutil.copyfile(ROOT / "assets/meshshade.ico", assets / "meshshade.ico")
        shutil.copyfile(ROOT / "LICENSE", assets / "LICENSE")
        engine_call(engine, "manifest", "validate", manifest)
        command = ["release", "--platform", platform, "--manifest", manifest, "--changelog", args.changelog.resolve(),
                   "--app-dir", payload, "--version", version, "--out", output, "--no-websetup"]
        if args.previous:
            command.extend(("--previous", args.previous.resolve()))
        engine_call(engine, *command)


def merge(args):
    output = args.out.resolve()
    require_empty(output)
    versions, platforms, manifests = set(), set(), set()
    for directory in args.inputs:
        update = read_json(directory / "update.json")
        if update.get("app_id") != APP_ID or update.get("signing") != {"mode": "github"}:
            raise ValueError("Input is not a GitHub-mode MeshShade release.")
        versions.add(update["version"])
        manifests.add((directory / "cyinstaller.json").read_bytes())
        incoming = set(update["assets"])
        if platforms & incoming:
            raise ValueError("Duplicate native platform.")
        platforms.update(incoming)
    if len(versions) != 1 or len(manifests) != 1 or platforms != {"win-x64", "linux-x64"}:
        raise ValueError("Windows and Linux must have identical versions and application manifests.")

    output.mkdir(parents=True, exist_ok=True)
    for directory in args.inputs:
        for source in directory.iterdir():
            if source.name in {"update.json", "SHA256SUMS.txt"}:
                continue
            if not source.is_file() or source.suffix == ".sig":
                raise ValueError(f"Unexpected release input: {source}")
            target = output / source.name
            if not target.exists():
                shutil.copyfile(source, target)
            elif sha256(target) != sha256(source):
                raise ValueError(f"Conflicting asset: {source.name}")

    engine_call(args.engine, "release-manifest", "--manifest", output / "cyinstaller.json",
                "--changelog", CHANGELOG, "--version", versions.pop(), "--assets", output)
    merged = read_json(output / "update.json")
    if merged.get("signing") != {"mode": "github"} or set(merged["assets"]) != platforms:
        raise ValueError("Combined metadata differs from the native releases.")
    for platform, assets in merged["assets"].items():
        expected = {"payload", "engine", "setup", "portable", "portable_payload"}
        if platform == "linux-x64":
            expected.add("deb")
        if not expected <= assets.keys():
            raise ValueError(f"Missing release assets for {platform}: {expected - assets.keys()}")
        for asset in assets.values():
            if isinstance(asset, dict) and "file" in asset:
                path = output / asset["file"]
                if path.stat().st_size != asset["size"] or sha256(path) != asset["sha256"]:
                    raise ValueError(f"Bad metadata for {path.name}")
    sums = output / "SHA256SUMS.txt"
    sums.write_text("".join(f"{sha256(path)}  {path.name}\n" for path in sorted(output.iterdir())
                            if path != sums), encoding="utf-8", newline="\n")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(required=True)
    native = commands.add_parser("build")
    native.add_argument("--app-dir", type=Path, required=True)
    native.add_argument("--out", type=Path, required=True)
    native.add_argument("--engine", type=Path, required=True)
    native.add_argument("--version")
    native.add_argument("--previous", type=Path)
    native.add_argument("--changelog", type=Path, default=CHANGELOG)
    native.set_defaults(action=build)
    combined = commands.add_parser("merge")
    combined.add_argument("inputs", type=Path, nargs=2)
    combined.add_argument("--out", type=Path, required=True)
    combined.add_argument("--engine", type=Path, required=True)
    combined.set_defaults(action=merge)
    options = parser.parse_args()
    options.action(options)
