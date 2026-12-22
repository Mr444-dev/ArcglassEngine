"""Create the Arcglass Engine multi-resolution Windows application icon."""
from __future__ import annotations

import math
import struct
import zlib
from pathlib import Path

REPOSITORY_ROOT = Path(__file__).resolve().parents[1]
OUT = REPOSITORY_ROOT / "engine" / "platform" / "resources" / "Arcglass.ico"


# Clockwise facets in a 128 unit square. Both formats use these exact coordinates.
FACETS = [
    ("#80f4d8", [(13, 102), (56, 22), (72, 22), (38, 102)]),
    ("#35b9b1", [(13, 102), (48, 72), (38, 102)]),
    ("#dcfff6", [(56, 22), (72, 22), (115, 102), (91, 102)]),
    ("#63bfd9", [(72, 22), (115, 102), (91, 102)]),
    ("#ffb35a", [(64, 69), (69, 82), (82, 87), (69, 92), (64, 105),
                 (59, 92), (46, 87), (59, 82)]),
]
BACKGROUND = "#0e1a29"
SIZES = (16, 20, 24, 32, 40, 48, 64, 128, 256)


def svg() -> str:
    paths = []
    for color, points in FACETS:
        coordinates = " ".join(f"{x},{y}" for x, y in points)
        paths.append(f'  <polygon fill="{color}" points="{coordinates}"/>')
    return "\n".join([
        '<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 128 128" role="img">',
        '  <title>Arcglass Engine</title>',
        f'  <rect x="2" y="2" width="124" height="124" rx="28" fill="{BACKGROUND}"/>',
        *paths, "</svg>", ""
    ])


def png_chunk(tag: bytes, data: bytes) -> bytes:
    return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)


def make_png(size: int) -> bytes:
    # Supersample horizontal spans, then average covered pixels in straight alpha.
    samples = 4
    width = size * samples
    step = 128 / width
    rows = bytearray()
    for row in range(size):
        sums = [[0, 0, 0, 0] for _ in range(size)]
        for sub in range(samples):
            y = (row * samples + sub + .5) * step
            if y < 2 or y >= 126:
                continue
            dy = max(0, abs(y - 64) - 34)
            edge = round((30 - math.sqrt(28**2 - dy**2)) / step)
            line = [bytes.fromhex(BACKGROUND[1:])] * width
            for color, points in FACETS:
                cuts = sorted(round((x + (y - v) * (u - x) / (w - v)) / step)
                              for (x, v), (u, w) in zip(points, points[1:] + points[:1])
                              if (v <= y < w) or (w <= y < v))
                for start, end in zip(cuts[::2], cuts[1::2]):
                    line[start:end] = [bytes.fromhex(color[1:])] * (end - start)
            for x in range(edge, width - edge):
                pixel = sums[x // samples]
                for i, channel in enumerate(line[x]):
                    pixel[i] += channel
                pixel[3] += 1
        rows.append(0)
        for r, g, b, count in sums:
            rows.extend((r // count, g // count, b // count, round(255 * count / samples**2))
                        if count else (0, 0, 0, 0))
    raw = b"\x89PNG\r\n\x1a\n"
    raw += png_chunk(b"IHDR", struct.pack(">IIBBBBB", size, size, 8, 6, 0, 0, 0))
    raw += png_chunk(b"IDAT", zlib.compress(bytes(rows), 9))
    raw += png_chunk(b"IEND", b"")
    return raw


def main() -> None:
    images = [make_png(size) for size in SIZES]
    header_size = 6 + 16 * len(images)
    directory = bytearray(struct.pack("<HHH", 0, 1, len(images)))
    offset = header_size
    for size, image in zip(SIZES, images):
        directory.extend(struct.pack("<BBBBHHII", size & 255, size & 255, 0, 0, 1, 32, len(image), offset))
        offset += len(image)
    OUT.parent.mkdir(parents=True, exist_ok=True)
    OUT.write_bytes(bytes(directory) + b"".join(images))
    (REPOSITORY_ROOT / "docs/assets/portfolio-mark.svg").write_bytes(svg().encode())
    print(f"Generated {OUT} ({OUT.stat().st_size} bytes, {len(images)} PNG resolutions)")


if __name__ == "__main__":
    main()
