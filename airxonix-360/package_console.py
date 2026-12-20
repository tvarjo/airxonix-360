#!/usr/bin/env python3
"""Package the built Xbox 360 title and its Aurora cover for USB transfer."""

import argparse
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--without-music",
        action="store_true",
        help="make a release archive for users to fill from their own game copy",
    )
    args = parser.parse_args()
    project = Path(__file__).resolve().parent
    build = project / "build"
    music = sorted((build / "assets/music").glob("*.mus"))
    if not args.without_music and len(music) != 11:
        raise ValueError("Build the port first to stage the original 11 audio files")

    cover = project.parent / "assets/cover.png"
    files = {
        "default.xex": build / "airxonix.xex",
        "XSDK-LICENSE.txt": build / "XSDK-LICENSE.txt",
        "THIRD-PARTY-NOTICES.md": build / "THIRD-PARTY-NOTICES.md",
        "cover.png": cover,
        "boxart.png": cover,
        "GC41584F4E.asset": project.parent / "assets/GC41584F4E.asset",
    }
    if not args.without_music:
        files.update({f"assets/music/{track.name}": track for track in music})

    output_name = "AirXonix-Xbox360-v0.5.4.zip" if args.without_music else "AirXonix-Xbox360-with-cover.zip"
    output = build / output_name
    temporary = output.with_suffix(".zip.tmp")
    try:
        with ZipFile(temporary, "w", ZIP_DEFLATED) as package:
            if args.without_music:
                package.writestr("AirXonix/assets/", "")
                package.writestr("AirXonix/assets/music/", "")
                package.writestr(
                    "AirXonix/README.txt",
                    "Copy music/00.mus through music/09.mus and music/29.mus "
                    "from your own AirXonix installation into assets/music.\n"
                    "After Aurora scans the game, you can copy GC41584F4E.asset into "
                    "Aurora's Data/GameData/41584F4E_... folder for the AirXonix entry "
                    "and restart Aurora to display the cover.\n",
                )
            for name, source in files.items():
                package.write(source, f"AirXonix/{name}")
        temporary.replace(output)
    finally:
        temporary.unlink(missing_ok=True)
    print(output)


if __name__ == "__main__":
    main()
