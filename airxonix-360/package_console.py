#!/usr/bin/env python3
"""Package the built Xbox 360 title and its Aurora cover for USB transfer."""

from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile


def main() -> None:
    project = Path(__file__).resolve().parent
    build = project / "build"
    music = sorted((build / "assets/music").glob("*.mus"))
    if len(music) != 11:
        raise ValueError("Build the port first to stage the original 11 audio files")

    cover = project.parent / "assets/cover.png"
    files = {
        "default.xex": build / "airxonix.xex",
        "XSDK-LICENSE.txt": build / "XSDK-LICENSE.txt",
        "THIRD-PARTY-NOTICES.md": build / "THIRD-PARTY-NOTICES.md",
        "cover.png": cover,
        "boxart.png": cover,
    }
    files.update({f"assets/music/{track.name}": track for track in music})

    output = build / "AirXonix-Xbox360-with-cover.zip"
    temporary = output.with_suffix(".zip.tmp")
    try:
        with ZipFile(temporary, "w", ZIP_DEFLATED) as package:
            for name, source in files.items():
                package.write(source, f"AirXonix/{name}")
        temporary.replace(output)
    finally:
        temporary.unlink(missing_ok=True)
    print(output)


if __name__ == "__main__":
    main()
