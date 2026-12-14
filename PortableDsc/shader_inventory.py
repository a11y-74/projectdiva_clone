"""Compare PDAFT shader directory entries, IDA string names and DivaGL stage bindings."""
import argparse
import collections
import pathlib
import re
import struct
import zipfile


def programs(path):
    data = path.read_bytes()
    magic, size, alignment = struct.unpack_from(">4sII", data)
    end = size + 8
    if magic != b"FArc" or not 12 <= end <= len(data):
        raise ValueError("Expected uncompressed FArc: %s" % path)
    pos = 12
    while pos < end:
        stop = data.index(0, pos, end)
        name = data[pos:stop].decode("ascii")
        pos = stop + 9
        offset, length = struct.unpack_from(">II", data, stop + 1)
        if pos > end or offset < end or offset + length > len(data):
            raise ValueError(name)
        yield name


def bindings(path):
    with zipfile.ZipFile(path) as archive:
        table, = [n for n in archive.namelist() if n.endswith("/src/DivaGL/shader_ft.cpp")]
        source = archive.read(table).decode("utf-8-sig")
        files = {pathlib.PurePosixPath(n).name for n in archive.namelist() if "/res/ft_shaders/" in n}
    pairs = re.findall(r"^\s*shader_sub_table_struct\(\w+,\s*(\w+),\s*(\w+)\)", source, re.M)
    return {(v, f) for v, f in pairs if v + ".vert" in files and f + ".frag" in files}


def renderer_bindings(pairs, source):
    """Report explicit dispatch separately from the validation loop over ftPairs."""
    code = source.read_text(encoding="utf-8")
    post = set(re.findall(r'LinkFt\(\s*"([^"]+)"\s*,\s*"([^"]+)"', code))
    choices = re.findall(r'\bfrag\s*=\s*([^;]+);', code)
    materials = {name for choice in choices for name in re.findall(r'"(\w+)"', choice)}
    detected = post | {(v, f) for v, f in pairs if f in materials}
    print("\n## Embedded renderer dispatch\n")
    print("Explicit program names in %s cover %d of %d DivaGL pairs. "
          "This counts source references, not executed draws or equivalent custom GLSL." %
          (source.name, len(pairs & detected), len(pairs)))
    print("\n| Vertex | Fragment | Dispatch |\n|---|---|---|")
    for v, f in sorted(pairs):
        state = "Pass" if (v, f) in post else "Material" if f in materials else "No direct binding"
        print("| %s | %s | %s |" % (v, f, state))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=pathlib.Path)
    parser.add_argument("aftmods", type=pathlib.Path)
    parser.add_argument("--ida-names", type=pathlib.Path, help="One .fp or .vp string per line")
    parser.add_argument("--renderer", type=pathlib.Path, help="Check direct bindings in Diva3DRenderer.cpp")
    args = parser.parse_args()
    pairs = bindings(args.aftmods)
    names = set(args.ida_names.read_text().splitlines()) if args.ida_names else None
    print("# PDAFT / DivaGL\n")
    print("DivaGL shader_ft.cpp: %d distinct vertex/fragment pairs with both source files." % len(pairs))
    print("Name matching only. Shared stages, renames and split passes require manual comparison.")
    print("IDA matches indicate string presence, not runtime usage.")
    for filename in ("shader.farc", "shader_cg.farc"):
        entries = list(programs(args.rom / filename))
        groups = collections.defaultdict(list)
        for name in entries:
            groups[name.split(".")[0]].append(name)
        print("\n## %s\n" % filename)
        print("%d entries, %d unique names, %d families." % (len(entries), len(set(entries)), len(groups)))
        if names is not None:
            print("%d unique names also in IDA." % len(names.intersection(entries)))
        print("\n| Family | VP | FP | IDA entries | DivaGL VP + FP (exact FP name or prefix) |")
        print("|---|---:|---:|---:|---|")
        for family, group in sorted(groups.items()):
            vp = sum(n.endswith(".vp") for n in group)
            fp = sum(n.endswith(".fp") for n in group)
            matches = ["%s + %s" % (v, f) for v, f in sorted(pairs)
                       if f == family or f.startswith(family + "_")]
            hits = sum(n in names for n in group) if names is not None else "-"
            print("| %s | %d | %d | %s | %s |" % (family, vp, fp, hits, ", ".join(matches) or "-"))
    if args.renderer:
        renderer_bindings(pairs, args.renderer)


if __name__ == "__main__":
    main()
