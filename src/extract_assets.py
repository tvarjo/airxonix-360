#!/usr/bin/env python3
"""Prepare Xbox 360 art and audio from an installed Windows copy of AirXonix."""

import argparse
import os
import shutil
import subprocess
from pathlib import Path
from tempfile import NamedTemporaryFile, TemporaryDirectory

from stage_assets import read_resources
from upscale_ui import build_ui_pack

TRACKS = tuple(f"{number:02d}.mus" for number in (*range(10), 29))


def windows_path(path: Path) -> str:
    if os.name == "nt":
        return str(path)
    if not shutil.which("wslpath"):
        raise ValueError("Mesh extraction requires Windows or Windows Subsystem for Linux")
    return subprocess.check_output(["wslpath", "-w", str(path)], text=True).strip()


def extract_meshes(source: Path, destination: Path, tracks: dict[str, bytes]) -> bytes:
    script = Path(__file__).with_name("capture-meshes.ps1").resolve()
    script_path = windows_path(script)
    destination.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(prefix="airxonix-capture-", dir=destination) as folder:
        sandbox = Path(folder)
        shutil.copyfile(source / "program.exe", sandbox / "program.exe")
        for optional in ("AirXonix.exe", "eng.gif"):
            if (source / optional).is_file():
                shutil.copyfile(source / optional, sandbox / optional)
        (sandbox / "music").mkdir()
        for name, data in tracks.items():
            (sandbox / name).write_bytes(data)
        mesh_pack = sandbox / "meshes.axm"
        subprocess.run(["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass",
                        "-File", script_path, "-Folder", windows_path(sandbox),
                        "-OutputPath", windows_path(mesh_pack)], check=True)
        return mesh_pack.read_bytes()


def extract(source: Path, destination: Path) -> None:
    resources = read_resources(source, ("program.exe",))
    bitmaps = resources["pe/program.exe/BIN/BMPPACK/1049.bin"]
    title = resources["pe/program.exe/2/TITLE/1049.bin"]
    files = {f"music/{name}": (source / "music" / name).read_bytes() for name in TRACKS}
    for name, data in files.items():
        if not data:
            raise ValueError(f"{name} is empty")
    files["art/meshes.axm"] = extract_meshes(source, destination.parent, files)
    files["art/bitmaps.bin"] = bitmaps
    files["art/ui.argb"] = build_ui_pack(bitmaps, title)
    files["data/levels.bin"] = resources["pe/program.exe/BIN/SOUNDINF/1049.bin"]
    files["data/waves.bin"] = resources["pe/program.exe/BIN/WAVEPACK/1049.bin"]
    for name, data in files.items():
        target = destination / name
        target.parent.mkdir(parents=True, exist_ok=True)
        with NamedTemporaryFile(dir=target.parent, delete=False) as output:
            temporary = Path(output.name)
            try:
                output.write(data)
                output.close()
                temporary.replace(target)
            finally:
                temporary.unlink(missing_ok=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("installation", type=Path, help="folder containing program.exe and music")
    parser.add_argument("--output", type=Path, default=Path(__file__).resolve().parent,
                        help="Xbox game folder, defaults to the folder containing this script")
    args = parser.parse_args()
    destination = args.output.resolve() / "assets"
    try:
        extract(args.installation.resolve(), destination)
    except subprocess.CalledProcessError:
        parser.exit(1, "Could not capture the 3D meshes. See the Windows game error above.\n")
    except (OSError, ValueError) as error:
        parser.exit(1, f"Could not extract AirXonix assets: {error}\n")
    print(f"Prepared artwork and {len(TRACKS)} audio files in {destination}")


if __name__ == "__main__":
    main()
