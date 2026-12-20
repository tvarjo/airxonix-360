#!/usr/bin/env python3
"""Build the 3× UI textures from the original staged bitmaps."""

import struct
import sys
from pathlib import Path

SCALE = 3
KEYED = set("font cnt2 hear clck levl scor perc xon1".split())
OPAQUE = set("""
    sky3 aaaa rrrr m101 m102 m103 m104 m106 ball xoni spee mony
    gove comp game gm01 gm02 gm03 gm04 lvzr vzrv inf$ inft infl infs infa
""".split())


def cubic(distance):
    d = abs(distance)
    if d < 1:
        return (1.5 * d - 2.5) * d * d + 1
    return ((-0.5 * d + 2.5) * d - 4) * d + 2 if d < 2 else 0


def weights(length, cell, wrap):
    for i in range(length * SCALE):
        start = i // (cell * SCALE) * cell
        end = min(start + cell, length)
        coord = (i + 0.5) / SCALE - 0.5
        center = int(coord // 1)
        yield tuple(
            ((p % length) if wrap else min(max(p, start), end - 1), cubic(p - coord))
            for p in range(center - 1, center + 3)
        )


def resize(argb, width, height, cell, wrap=False):
    # Work in premultiplied color so transparent pixels cannot darken the artwork.
    x_weights = tuple(weights(width, cell[0], wrap))
    lines = []
    for row in argb:
        lines.append([
            tuple(sum(row[x][c] * weight for x, weight in taps) for c in range(4))
            for taps in x_weights
        ])
    result = bytearray()
    for taps in weights(height, cell[1], wrap):
        for x in range(width * SCALE):
            pixel = [round(sum(lines[y][x][c] * weight for y, weight in taps)) for c in range(4)]
            alpha = max(0, min(255, pixel[0]))
            result.extend((alpha, *(max(0, min(alpha, channel)) for channel in pixel[1:])))
    return result


def rgb565(bits, keyed):
    if keyed and bits == 0:
        return (0, 0, 0, 0)
    r, g, b = bits >> 11, (bits >> 5) & 63, bits & 31
    return (255, (r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2))


def build_ui_pack(source, title):
    pack = bytearray()

    def add(tag, pixels, width, height, cell, wrap=False):
        data = resize(pixels, width, height, cell, wrap)
        pack.extend(struct.pack("<I4sII", 16 + len(data), tag.encode()[::-1], width * SCALE, height * SCALE))
        pack.extend(data)

    offset = 0
    seen = set()
    while (length := struct.unpack_from("<I", source, offset)[0]):
        name, width, height = struct.unpack_from("<4sII", source, offset + 4)
        tag = name[::-1].decode("ascii")
        if tag in KEYED or tag in OPAQUE:
            values = struct.unpack_from(f"<{width * height}H", source, offset + 16)
            pixels = [[rgb565(value, tag in KEYED) for value in values[start:start + width]]
                      for start in range(0, len(values), width)]
            cell = {"font": (16, 16), "cnt2": (16, 24)}.get(tag, (width, height))
            add(tag, pixels, width, height, cell, tag == "sky3")
            seen.add(tag)
        offset += length
    if seen != KEYED | OPAQUE:
        raise ValueError(f"Missing UI resources: {sorted((KEYED | OPAQUE) - seen)}")

    width, height = struct.unpack_from("<II", title, 4)
    stride = (width * 3 + 3) & ~3
    pixels = []
    for y in range(height - 1, -1, -1):
        row = title[40 + y * stride:40 + y * stride + width * 3]
        pixels.append([(255, r, g, b) for b, g, r in struct.iter_unpack("BBB", row)])
    add("titl", pixels, width, height, (width, height))
    pack.extend(bytes(4))
    return pack


def main(assets, output):
    base = assets / "pe/program.exe"
    output.write_bytes(build_ui_pack(
        (base / "BIN/BMPPACK/1049.bin").read_bytes(),
        (base / "2/TITLE/1049.bin").read_bytes(),
    ))
    print(f"Upscaled {len(seen) + 1} menu and HUD bitmaps to 3×.")


if __name__ == "__main__":
    main(Path(sys.argv[1]), Path(sys.argv[2]))
