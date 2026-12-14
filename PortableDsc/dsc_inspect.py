"""Desktop DSC inspector. Reads the command table directly from ComfyLib, not a second list."""
import argparse
import re
import struct
import sys
from pathlib import Path

HEADER = Path(__file__).resolve().parents[1] / "ComfyLib/src/Script/PVScript.h"
ENTRY = re.compile(
    r'\{\s*PVCommandType::(\w+),\s*(\d+),\s*"([^"]+)"\s*,?\s*\}'
)


def command_table():
    source = HEADER.read_text(encoding="utf-8")
    enum_body = source.split("enum class PVCommandType : u32", 1)[1].split("};", 1)[0]
    ids = re.findall(r"^\s*(\w+)\s*,", enum_body, re.MULTILINE)
    entries = ENTRY.findall(source.split("PVCommandInfoTable =", 1)[1].split("};", 1)[0])
    if len(entries) != len(ids) - 1 or [entry[0] for entry in entries] != ids[:-1]:
        raise ValueError("PVScript.h command table and enum disagree")
    return entries


def inspect(data):
    entries = command_table()
    if len(data) < 4 or len(data) % 4:
        raise ValueError("DSC must contain a 4-byte version and whole 32-bit words")
    words = struct.unpack("<" + "I" * (len(data) // 4), data)
    version = words[0]
    commands = 0
    notes = []
    current_time = 0.0
    flying_time = 1.0  # PVScriptUtil.cpp:35
    offset = 1
    while offset < len(words):
        id_ = words[offset]
        if id_ >= len(entries):
            raise ValueError(f"Unknown DSC command at byte offset {offset * 4}: {id_}")
        name, count, _ = entries[id_]
        count = int(count)
        if count > len(words) - offset - 1:
            raise ValueError(f"Truncated DSC command at byte offset {offset * 4}")
        params = words[offset + 1:offset + 1 + count]
        signed = tuple(p if p < 0x80000000 else p - 0x100000000 for p in params)
        commands += 1
        offset += 1 + count
        if name == "Time":
            current_time = signed[0] / 100000.0
        elif name == "TargetFlyingTime":
            flying_time = signed[0] / 1000.0
        elif name == "BarTimeSet":
            if signed[0] == 0:
                raise ValueError("BAR_TIME_SET has zero BPM")
            flying_time = 60.0 * (signed[1] + 1) / signed[0]
        elif name == "Target":
            notes.append((current_time, current_time + flying_time, signed))
    return version, commands, notes


def main():
    parser = argparse.ArgumentParser(description="Inspect an existing Project DIVA DSC chart")
    parser.add_argument("chart", type=Path)
    args = parser.parse_args()
    try:
        version, commands, notes = inspect(args.chart.read_bytes())
    except (OSError, ValueError) as error:
        print(error, file=sys.stderr)
        return 1
    print(f"version=0x{version:x} commands={commands} targets={len(notes)}")
    for spawn, hit, params in notes:
        type_, x, y, angle, distance, amplitude, frequency = params
        print(f"TARGET type={type_} spawn={spawn:.5f} hit={hit:.5f}"
              f" x={x} y={y} angle={angle} distance={distance}"
              f" amplitude={amplitude} frequency={frequency}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
