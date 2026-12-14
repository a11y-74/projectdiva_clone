"""Extract Comfy's FARC archives without altering their original asset files.

The layout and AES keys are from ComfyLib/src/IO/Archive/FArc.{h,cpp}.
Requires pycryptodome for encrypted archives: pip install pycryptodome.
"""
import argparse
import pathlib
import struct
import zlib


CLASSIC_KEY = b"project_diva.bin"
MODERN_KEY = bytes.fromhex("1372D57B6E9E31EBA239B83C1557C6BB")


def be32(data, offset):
    return struct.unpack_from(">I", data, offset)[0]


def padded(value, alignment=16):
    return (value + alignment - 1) & ~(alignment - 1)


def extract(path):
    from Crypto.Cipher import AES

    data = pathlib.Path(path).read_bytes()
    signature = data[:4]
    header_size = be32(data, 4)
    if signature not in (b"FArc", b"FArC", b"FARC"):
        raise ValueError("Not a FARC archive")
    compressed = signature == b"FArC"
    encrypted = False
    modern = False
    iv = None
    alignment = be32(data, 8)
    if signature == b"FARC":
        flags = be32(data, 8)
        compressed = bool(flags & 2)
        encrypted = bool(flags & 4)
        alignment = be32(data, 16)
        modern = data[20:24] != b"\0" * 4
        encrypted_table = encrypted and modern and alignment >= 0x1000
        if encrypted_table:
            iv = data[16:32]
            header = AES.new(MODERN_KEY, AES.MODE_CBC, iv).decrypt(
                data[32:32 + padded(header_size)]
            )
            alignment = be32(header, 0)
            count = be32(header, 8)
            pos = 16
        else:
            header = data[20:8 + header_size]
            pos = 12 if modern else 8
            count = be32(header, 4) if modern else None
            if modern:
                alignment = be32(header, 8)
    else:
        header = data[12:8 + header_size]
        pos = 0
        count = None

    entries = []
    while pos < len(header) and (count is None or len(entries) < count):
        end = header.index(b"\0", pos)
        name = header[pos:end].decode("utf-8")
        pos = end + 1
        offset, stored = struct.unpack_from(">II", header, pos)
        pos += 8
        original = be32(header, pos) if signature != b"FArc" else stored
        pos += 4 if signature != b"FArc" else 0
        if modern:
            pos += 4
        entries.append((name, offset, stored, original))
    for name, offset, stored, original in entries:
        length = (padded(stored, alignment) + 16) if compressed else padded(original) + (16 if iv else 0)
        block = data[offset:offset + min(length, len(data) - offset)]
        if encrypted:
            if iv:
                block_iv, block = block[:16], block[16:]
                block = AES.new(MODERN_KEY, AES.MODE_CBC, block_iv).decrypt(block[:len(block) // 16 * 16])
            else:
                block = AES.new(CLASSIC_KEY, AES.MODE_ECB).decrypt(block[:len(block) // 16 * 16])
        content = zlib.decompress(block, wbits=31) if compressed else block[:original]
        if len(content) != original:
            raise ValueError("Wrong length for %s: %d != %d" % (name, len(content), original))
        yield name, content


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("archive")
    parser.add_argument("output")
    args = parser.parse_args()
    root = pathlib.Path(args.output)
    for filename, content in extract(args.archive):
        out = root / filename
        if not out.resolve().is_relative_to(root.resolve()):
            raise ValueError("Unexpected archive path: " + filename)
        out.parent.mkdir(parents=True, exist_ok=True)
        out.write_bytes(content)
        print(filename, len(content))
