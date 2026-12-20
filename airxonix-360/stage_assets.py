#!/usr/bin/env python3
"""Stage the byte-exact resource payloads of the analyzed Windows release."""

import hashlib
import json
import sys
from pathlib import Path


def sha256(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def read_resources(source: Path, executables: tuple[str, ...]) -> dict[str, bytes]:
    resource_map = json.loads(Path(__file__).with_name("resource-map.json").read_text())
    payloads = {}
    for executable in executables:
        mapping = resource_map[executable]
        image = (source / executable).read_bytes()
        if sha256(image) != mapping["sha256"]:
            raise ValueError(f"{executable} differs from the analyzed release")
        for kind, name, language, offset, size, digest in mapping["resources"]:
            payload = image[offset : offset + size]
            if len(payload) != size or sha256(payload) != digest:
                raise ValueError(f"Resource mismatch in {executable}, {kind}/{name}/{language}")
            payloads[f"pe/{executable}/{kind}/{name}/{language}.bin"] = payload
    return payloads


def main(source: Path, destination: Path) -> None:
    payloads = read_resources(source, ("AirXonix.exe", "program.exe"))

    loose_assets = [source / "eng.gif", *sorted((source / "music").glob("*.mus"))]
    if len(loose_assets) != 12:
        raise ValueError("Expected the original GIF and 11 music files")
    for asset in loose_assets:
        payloads[asset.relative_to(source).as_posix()] = asset.read_bytes()

    manifest = {}
    for relative_path, data in payloads.items():
        output = destination / relative_path
        output.parent.mkdir(parents=True, exist_ok=True)
        output.write_bytes(data)
        manifest[relative_path] = {"bytes": len(data), "sha256": sha256(data)}
    manifest_path = destination / "manifest.json"
    manifest_path.write_text(json.dumps(manifest, indent=2, sort_keys=True) + "\n")
    # Confirm the staging filesystem returned the complete original bytes.
    for relative_path, record in manifest.items():
        if sha256((destination / relative_path).read_bytes()) != record["sha256"]:
            raise ValueError(f"Staged file verification failed: {relative_path}")
    print(f"Verified {len(manifest)} byte-exact resource and loose asset files.")


if __name__ == "__main__":
    main(Path(sys.argv[1]), Path(sys.argv[2]))
