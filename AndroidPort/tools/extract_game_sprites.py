"""Export unmodified target/button sprite pixels from original spr_gam_cmn.farc.

The decoding follows SprSet.cpp and TextureCompression.cpp; no art is painted.
Python dependencies: pycryptodome, pillow, numpy.
"""
import argparse
import io
import pathlib
import struct
import numpy as np
from PIL import Image
from extract_farc import extract


SPRITES = (
    "BUTTON_SANKAKU", "BUTTON_SHIKAKU", "BUTTON_BATSU", "BUTTON_MARU",
    "BUTTON_SLIDE20_L", "BUTTON_SLIDE20_R",
    "TGT_SANKAKU", "TGT_SHIKAKU", "TGT_BATSU", "TGT_MARU",
    "TGT_L", "TGT_R", "TGT_SANKAKU_S", "TGT_SHIKAKU_S",
    "TGT_BATSU_S", "TGT_MARU_S", "TGT_SLIDE20", "TGT_SLIDE20_S",
)


def decode_bc5(mip):
    width, height, fmt, size = mip[:4]
    if fmt != 11:
        raise ValueError("Expected RGTC2, got %d" % fmt)
    return Image.frombytes("RGB", (width, height), mip[4], "bcn", 5, "BC5")


def read_mip(binary, base, index):
    offset = base + struct.unpack_from("<I", binary, base + 12 + index * 4)[0]
    signature, width, height, fmt, _, _, _, size = struct.unpack_from(
        "<4siiiBBHI", binary, offset
    )
    if signature != b"TXP\x02":
        raise ValueError("Unexpected texture mip signature")
    return width, height, fmt, size, binary[offset + 24:offset + 24 + size]


def decode_texture(binary, index):
    set_base = struct.unpack_from("<I", binary, 4)[0]
    texture = set_base + struct.unpack_from("<I", binary, set_base + 12 + index * 4)[0]
    if binary[texture:texture + 4] != b"TXP\x04":
        raise ValueError("Unexpected texture signature")
    ya = read_mip(binary, texture, 0)
    cbcr = read_mip(binary, texture, 1)
    if (ya[0] // 2, ya[1] // 2) != cbcr[:2]:
        raise ValueError("Unexpected chroma size")
    # In ComfyLib, BC5 channels are (Y, A) and (Cr, Cb).
    luma = np.asarray(decode_bc5(ya), dtype=np.float32)
    chroma = np.asarray(decode_bc5(cbcr).resize(ya[:2], Image.Resampling.BILINEAR),
                        dtype=np.float32)
    y = luma[:, :, 0] / 255.0
    cb = chroma[:, :, 1] / 255.0 * 1.003922 - 0.503929
    cr = chroma[:, :, 0] / 255.0 * 1.003922 - 0.503929
    rgb = np.stack((y + 1.5748 * cr,
                    y - 0.4681 * cr - 0.1873 * cb,
                    y + 1.8556 * cb,
                    luma[:, :, 1] / 255.0), axis=-1)
    return Image.fromarray((np.clip(rgb, 0, 1) * 255).astype(np.uint8), "RGBA")


def export(archive, output):
    binary = dict(extract(archive))["spr_gam_cmn.bin"]
    _, _, _, count, sprites, _, names, _ = struct.unpack_from("<8I", binary)
    output = pathlib.Path(output)
    output.mkdir(parents=True, exist_ok=True)
    texture_cache = {}
    seen = set()
    for i in range(count):
        name_offset = struct.unpack_from("<I", binary, names + 4 * i)[0]
        name = binary[name_offset:binary.index(b"\0", name_offset)].decode()
        if name not in SPRITES:
            continue
        texture_index, rotate, *regions = struct.unpack_from("<ii8f", binary, sprites + 40 * i)
        if texture_index not in texture_cache:
            texture_cache[texture_index] = decode_texture(binary, texture_index)
        image = texture_cache[texture_index]
        x, y, width, height = (int(round(v)) for v in regions[4:])
        if x < 0 or y < 0 or x + width > image.width or y + height > image.height:
            raise ValueError("Invalid sprite rectangle " + name)
        # SpriteExtraction.cpp:88-96 flips the texture Y axis for exported sprites.
        sprite = image.crop((x, image.height - y - height, x + width, image.height - y))
        sprite = sprite.transpose(Image.Transpose.FLIP_TOP_BOTTOM)
        sprite.save(output / (name.lower() + ".png"))
        print(name, sprite.size, "rotate", rotate)
        seen.add(name)
    if seen != set(SPRITES):
        raise ValueError("Missing sprites: " + repr(set(SPRITES) - seen))


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("archive")
    parser.add_argument("output")
    args = parser.parse_args()
    export(args.archive, args.output)
