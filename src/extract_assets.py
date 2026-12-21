#!/usr/bin/env python3
"""Prepare Xbox 360 art and audio from an installed Windows copy of AirXonix."""

import argparse
from pathlib import Path
from tempfile import NamedTemporaryFile

from stage_assets import read_resources
from upscale_ui import build_ui_pack

TRACKS = tuple(f"{number:02d}.mus" for number in (*range(10), 29))


def extract(source: Path, destination: Path) -> None:
    resources = read_resources(source, ("program.exe",))
    bitmaps = resources["pe/program.exe/BIN/BMPPACK/1049.bin"]
    title = resources["pe/program.exe/2/TITLE/1049.bin"]
    files = {f"music/{name}": (source / "music" / name).read_bytes() for name in TRACKS}
    for name, data in files.items():
        if not data:
            raise ValueError(f"{name} is empty")
    files["art/bitmaps.bin"] = bitmaps
    files["art/ui.argb"] = build_ui_pack(bitmaps, title)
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
    except (OSError, ValueError) as error:
        parser.exit(1, f"Could not extract AirXonix assets: {error}\n")
    print(f"Prepared artwork and {len(TRACKS)} audio files in {destination}")


if __name__ == "__main__":
    main()
