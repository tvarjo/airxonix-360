#!/usr/bin/env python3
"""Package the built Xbox 360 title and its Aurora cover for USB transfer."""

import argparse
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

GAME_FOLDER = "airxonix360"


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--without-game-assets", "--without-music",
        action="store_true",
        help="make a release archive for users to fill from their own game copy",
    )
    args = parser.parse_args()
    project = Path(__file__).resolve().parent
    build = project / "build"
    music = sorted((build / "assets/music").glob("*.mus"))
    if not args.without_game_assets and len(music) != 11:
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
    if not args.without_game_assets:
        files.update({f"assets/music/{track.name}": track for track in music})
        for name in ("bitmaps.bin", "ui.argb"):
            files[f"assets/art/{name}"] = build / "assets/art" / name
    else:
        for name in ("extract_assets.py", "stage_assets.py", "upscale_ui.py", "resource-map.json"):
            files[name] = project / name

    output_name = "AirXonix-Xbox360-v0.5.5.zip" if args.without_game_assets else "AirXonix-Xbox360-with-cover.zip"
    output = build / output_name
    temporary = output.with_suffix(".zip.tmp")
    try:
        with ZipFile(temporary, "w", ZIP_DEFLATED) as package:
            if args.without_game_assets:
                for directory in ("assets/", "assets/art/", "assets/music/"):
                    package.writestr(f"{GAME_FOLDER}/{directory}", "")
                package.writestr(
                    f"{GAME_FOLDER}/README.txt",
                    "On your PC, install Python 3.10 or later. Open PowerShell in this folder and run:\n"
                    '  python .\\extract_assets.py "C:\\Games\\AirXonix"\n'
                    "Use the path to your own Windows installation containing program.exe and music.\n"
                    "Keep assets/art and assets/music beside default.xex. Copy the airxonix360 "
                    "folder to a path Aurora scans, or open default.xex in Xenia.\n"
                    "After Aurora scans the game, you can copy GC41584F4E.asset into "
                    "Aurora's Data/GameData/41584F4E_... folder for the AirXonix entry "
                    "and restart Aurora to display the cover.\n",
                )
            for name, source in files.items():
                package.write(source, f"{GAME_FOLDER}/{name}")
        temporary.replace(output)
    finally:
        temporary.unlink(missing_ok=True)
    print(output)


if __name__ == "__main__":
    main()
