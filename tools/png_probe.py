"""Minimal 8-bit PNG reader + colour probe, no third-party dependencies.

Used to verify where a sprite actually landed in a rendered frame instead of
eyeballing a downscaled screenshot.

  python tools/png_probe.py <png> bbox <r> <g> <b> [tolerance]
  python tools/png_probe.py <png> pixel <x> <y>
  python tools/png_probe.py <png> info
"""
import struct
import sys
import zlib


def read_png(path):
    data = open(path, 'rb').read()
    assert data[:8] == b'\x89PNG\r\n\x1a\n', 'not a png'
    pos = 8
    idat = bytearray()
    width = height = depth = color = 0
    while pos < len(data):
        (length,) = struct.unpack('>I', data[pos:pos + 4])
        kind = data[pos + 4:pos + 8]
        body = data[pos + 8:pos + 8 + length]
        if kind == b'IHDR':
            width, height, depth, color, _, _, interlace = struct.unpack('>IIBBBBB', body)
            assert depth == 8 and interlace == 0, 'only 8-bit non-interlaced'
        elif kind == b'IDAT':
            idat += body
        elif kind == b'IEND':
            break
        pos += 12 + length
    channels = {0: 1, 2: 3, 4: 2, 6: 4}[color]
    raw = zlib.decompress(bytes(idat))
    stride = width * channels
    out = bytearray(stride * height)
    prev = bytearray(stride)
    at = 0
    for y in range(height):
        filter_type = raw[at]
        at += 1
        line = bytearray(raw[at:at + stride])
        at += stride
        if filter_type == 1:
            for i in range(channels, stride):
                line[i] = (line[i] + line[i - channels]) & 0xFF
        elif filter_type == 2:
            for i in range(stride):
                line[i] = (line[i] + prev[i]) & 0xFF
        elif filter_type == 3:
            for i in range(stride):
                left = line[i - channels] if i >= channels else 0
                line[i] = (line[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif filter_type == 4:
            for i in range(stride):
                a = line[i - channels] if i >= channels else 0
                b = prev[i]
                c = prev[i - channels] if i >= channels else 0
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                pr = a if (pa <= pb and pa <= pc) else (b if pb <= pc else c)
                line[i] = (line[i] + pr) & 0xFF
        out[y * stride:(y + 1) * stride] = line
        prev = line
    return width, height, channels, out


def main():
    path = sys.argv[1]
    mode = sys.argv[2] if len(sys.argv) > 2 else 'info'
    width, height, channels, pixels = read_png(path)

    def rgb(x, y):
        i = (y * width + x) * channels
        return pixels[i], pixels[i + 1], pixels[i + 2]

    if mode == 'info':
        print(f'{width}x{height} channels={channels}')
    elif mode == 'pixel':
        x, y = int(sys.argv[3]), int(sys.argv[4])
        print(f'{x},{y} = {rgb(x, y)}')
    elif mode == 'bbox':
        r, g, b = (int(v) for v in sys.argv[3:6])
        tol = int(sys.argv[6]) if len(sys.argv) > 6 else 12
        minx, miny, maxx, maxy, count = width, height, -1, -1, 0
        for y in range(height):
            for x in range(width):
                cr, cg, cb = rgb(x, y)
                if abs(cr - r) <= tol and abs(cg - g) <= tol and abs(cb - b) <= tol:
                    count += 1
                    minx = min(minx, x)
                    maxx = max(maxx, x)
                    miny = min(miny, y)
                    maxy = max(maxy, y)
        if count == 0:
            print('no match')
        else:
            print(f'bbox x={minx}..{maxx} y={miny}..{maxy} count={count}')
    else:
        raise SystemExit(f'unknown mode {mode}')


if __name__ == '__main__':
    main()
