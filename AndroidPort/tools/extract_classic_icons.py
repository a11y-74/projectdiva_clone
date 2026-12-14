"""Extract the four flattened Classic buttons from the supplied 1920x1080 PSD.

Usage: py -3.10 tools/extract_classic_icons.py path/to/reference.psd
Requires ffmpeg; the exported PNGs are checked into Android assets.
"""
import pathlib
import struct
import subprocess
import sys
import zlib

WIDTH, HEIGHT = 1920, 1080
SIZE = 244
BUTTONS = {
    "triangle": (382, 539),
    "square": (172, 738),
    "cross": (376, 924),
    "circle": (583, 731),
    "combo": (895, 950),
}


def chunk(kind, data):
    return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))


def main(source):
    rgb = subprocess.check_output([
        "C:/ffmpeg/ffmpeg.exe", "-v", "error", "-i", str(source),
        "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"
    ])
    if len(rgb) != WIDTH * HEIGHT * 3:
        raise ValueError(f"Expected {WIDTH}x{HEIGHT} RGB, got {len(rgb)} bytes")
    output = pathlib.Path(__file__).resolve().parents[1] / "app/src/main/assets/classic"
    output.mkdir(parents=True, exist_ok=True)
    for name, (cx, cy) in BUTTONS.items():
        rows = []
        raw = bytearray()
        for y in range(SIZE):
            row = bytearray(b"\0")
            for x in range(SIZE):
                sx, sy = cx + x - SIZE // 2, cy + y - SIZE // 2
                offset = (sy * WIDTH + sx) * 3
                distance = ((x - SIZE / 2) ** 2 + (y - SIZE / 2) ** 2) ** 0.5
                alpha = max(0, min(255, round(((105 if name == "combo" else 119) - distance) * 85)))
                pixel = rgb[offset:offset + 3] + bytes((alpha,))
                row.extend(pixel)
                raw.extend(pixel)
            rows.append(row)
        png = (b"\x89PNG\r\n\x1a\n"
               + chunk(b"IHDR", struct.pack(">IIBBBBB", SIZE, SIZE, 8, 6, 0, 0, 0))
               + chunk(b"IDAT", zlib.compress(b"".join(rows), 9))
               + chunk(b"IEND", b""))
        target = output / f"{name}.png"
        target.write_bytes(png)
        (output / f"{name}.rgba").write_bytes(raw)
        print(target)


if __name__ == "__main__":
    main(pathlib.Path(sys.argv[1]))
