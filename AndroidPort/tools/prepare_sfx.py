"""Decode the original button sound archives into Android asset WAVs.

The archives and the HEVAG decoder are Comfy's original data and algorithm
(ComfyEngine/src/Audio/Decoder/Detail/HevagDecoder.cpp). This tool only
converts the assets the playtest uses with the default chart sound IDs.

Usage:
    python prepare_sfx.py <dev_rom_dir> <android_assets_dir>

Requires pycryptodome for the encrypted FARC archives.
"""
import pathlib
import struct
import sys
import json

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
import extract_farc

COEFFICIENTS = [
    (0, 0, 0, 0), (7680, 0, 0, 0), (14720, -6656, 0, 0), (12544, -7040, 0, 0),
    (15616, -7680, 0, 0), (14731, -7059, 0, 0), (14507, -7366, 0, 0), (13920, -7522, 0, 0),
    (13133, -7680, 0, 0), (12028, -7680, 0, 0), (10764, -7680, 0, 0), (9359, -7680, 0, 0),
    (7832, -7680, 0, 0), (6201, -7680, 0, 0), (4488, -7680, 0, 0), (2717, -7680, 0, 0),
    (910, -7680, 0, 0), (-910, -7680, 0, 0), (-2717, -7680, 0, 0), (-4488, -7680, 0, 0),
    (-6201, -7680, 0, 0), (-7832, -7680, 0, 0), (-9359, -7680, 0, 0), (-10764, -7680, 0, 0),
    (-12028, -7680, 0, 0), (-13133, -7680, 0, 0), (-13920, -7522, 0, 0), (-14507, -7366, 0, 0),
    (-14731, -7059, 0, 0), (5376, -9216, 3328, -3072), (-6400, -7168, -3328, -2304),
    (-10496, -7424, -3584, -1024), (-167, -2722, -494, -541), (-7430, -2221, -2298, 424),
    (-8001, -3166, -2814, 289), (6018, -4750, 2649, -1298), (3798, -6946, 3875, -1216),
    (-8237, -2596, -2071, 227), (9199, 1982, -1382, -2316), (13021, -3044, -3792, 1267),
    (13112, -4487, -2250, 1665), (-1668, -3744, -6456, 840), (7819, -4328, 2111, -506),
    (9571, -1336, -757, 487), (10032, -2562, 300, 199), (-4745, -4122, -5486, -1493),
    (-5896, 2378, -4787, -6947), (-1193, -9117, -1237, -3114), (2783, -7108, -1575, -1447),
    (-7334, -2062, -2212, 446), (6127, -2577, -315, -18), (9457, -1858, 102, 258),
    (7876, -4483, 2126, -538), (-7172, -1795, -2069, 482), (-7358, -2102, -2233, 440),
    (-9170, -3509, -2674, -391), (-2638, -2647, -1929, -1637), (1873, 9183, 1860, -5746),
    (9214, 1859, -1124, -2427), (13204, -3012, -4139, 1370), (12437, -4792, -256, 622),
    (-2653, -1144, -3182, -6878), (9331, -1048, -828, 507), (1642, -620, -946, -4229),
    (4246, -7585, -533, -2259), (-8988, -3891, -2807, 44), (-2562, -2735, -1730, -1899),
    (3182, -483, -714, -1421), (7937, -3844, 2821, -1019), (10069, -2609, 314, 195),
    (8400, -3297, 1551, -155), (-8529, -2775, -2432, -336), (9477, -1882, 108, 256),
    (75, -2241, -298, -6937), (-9143, -4160, -2963, 5), (-7270, -1958, -2156, 460),
    (-2740, 3745, 5936, -1089), (8993, 1948, -683, -2704), (13101, -2835, -3854, 1055),
    (9543, -1961, 130, 250), (5272, -4270, 3124, -3157), (-7696, -3383, -2907, -456),
    (7309, 2523, 434, -2461), (10275, -2867, 391, 172), (10940, -3721, 665, 97),
    (24, -310, -1262, 320), (-8122, -2411, -2311, -271), (-8511, -3067, -2337, 163),
    (326, -3846, 419, -933), (8895, 2194, -541, -2880), (12073, -1876, -2017, -601),
    (8729, -3423, 1674, -169), (12950, -3847, -3007, 1946), (10038, -2570, 302, 198),
    (9385, -2757, 1008, 41), (-4720, -5006, -2852, -1161), (7869, -4326, 2135, -501),
    (2450, -8597, 1299, -2780), (10192, -2763, 360, 181), (11313, -4213, 833, 53),
    (10154, -2716, 345, 185), (9638, -1417, -737, 482), (3854, -4554, 2843, -3397),
    (6699, -5659, 2249, -1074), (11082, -3908, 728, 80), (-1026, -9810, -805, -3462),
    (10396, -3746, 1367, -96), (10287, 988, -1915, -1437), (7953, 3878, -764, -3263),
    (12689, -3375, -3354, 2079), (6641, 3166, 231, -2089), (-2348, -7354, -1944, -4122),
    (9290, -4039, 1885, -246), (4633, -6403, 1748, -1619), (11247, -4125, 802, 61),
    (9807, -2284, 219, 222), (9736, -1536, -706, 473), (8440, -3436, 1562, -176),
    (9307, -1021, -835, 509), (1698, -9025, 688, -3037), (10214, -2791, 368, 179),
    (8390, 3248, -758, -2989), (7201, 3316, 46, -2614), (-88, -7809, -538, -4571),
    (6193, -5189, 2760, -1245), (12325, -1290, -3284, 253), (13064, -4075, -2824, 1877),
    (5333, 2999, 775, -1132),
]

# Default chart sound IDs are all zero. ButtonSoundController maps button ID
# zero to database entry one and the other types to entry zero.
BUTTON = "01_button1"
SLIDE = "slide_se13"
CHAIN_FIRST = "slide_long02a"
CHAIN_SUB = "slide_button08"
CHAIN_SUCCESS = "slide_ok03"
CHAIN_FAILURE = "slide_ng03"
SLIDER_TOUCH = "slide_windchime"
ONE_SHOTS = [
    "se_ft_practice_cursor_01",
    "se_ft_practice_restart_01",
    "se_ft_sys_dialog_open",
    "se_ft_sys_dialog_close",
]


def low_nibble(byte):
    return (byte & 7) - (byte & 8)


def high_nibble(byte):
    return ((byte & 0x70) - (byte & 0x80)) >> 4


def decode_vag(data):
    if len(data) < 48 or data[:4] != b"VAGp":
        return None
    version, _, waveform_size, sample_rate, _ = struct.unpack_from(">5I", data, 4)
    channel_count = data[30]
    if version != 0x20001:
        return None
    channel_count = max(1, min(8, channel_count))
    if sample_rate == 0 or waveform_size > len(data) - 48 or waveform_size % (16 * channel_count):
        raise ValueError("Truncated or unaligned HEVAG waveform")
    blocks = data[48:48 + waveform_size]
    block_count = len(blocks) // 16
    history = [[0, 0, 0, 0] for _ in range(8)]
    out = []
    for block in range(block_count // channel_count):
        frames = []
        for channel in range(channel_count):
            raw = blocks[(block * channel_count + channel) * 16:(block * channel_count + channel + 1) * 16]
            coefficient_index = ((raw[1] >> 0) & 0xF0) | ((raw[0] >> 4) & 0xF)
            coefficient_index = min(coefficient_index, 127)
            shift_factor = raw[0] & 0xF
            if shift_factor > 12:
                shift_factor = 9
            shift = 20 - shift_factor
            flag = raw[1] & 0xF
            coef = COEFFICIENTS[coefficient_index]
            samples = []
            for sample in range(28):
                value = 0
                if flag < 7:
                    h = history[channel]
                    nibble = high_nibble(raw[2 + sample // 2]) if sample & 1 else low_nibble(raw[2 + sample // 2])
                    predictor = i32(sum(h[i] * coef[i] for i in range(4))) >> 5
                    value = i32(predictor + (nibble << shift)) >> 8
                h = history[channel]
                h[3], h[2], h[1], h[0] = h[2], h[1], h[0], value
                # The predictor retains the UNCLIPPED decoded sample.
                samples.append(max(-32768, min(32767, value)))
            frames.append(samples)
        for sample in range(28):
            for channel in range(channel_count):
                out.append(frames[channel][sample])
    return channel_count, sample_rate, out


def i32(value):
    return ((value + 0x80000000) & 0xFFFFFFFF) - 0x80000000


def properties(data):
    result = {}
    for line in data.decode("utf-8-sig").splitlines():
        if "=" in line and not line.startswith("#"):
            key, value = line.split("=", 1)
            result[key.strip()] = value.strip()
    return result


def write_wav(path, channel_count, sample_rate, samples):
    data = struct.pack("<" + "h" * len(samples), *samples)
    header = b"RIFF" + struct.pack("<I", 36 + len(data)) + b"WAVE"
    fmt = b"fmt " + struct.pack("<IHHIIHH", 16, 1, channel_count, sample_rate,
                                sample_rate * channel_count * 2, channel_count * 2, 16)
    path.write_bytes(header + fmt + b"data" + struct.pack("<I", len(data)) + data)


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    dev_rom = pathlib.Path(sys.argv[1])
    output = pathlib.Path(sys.argv[2])
    output.mkdir(parents=True, exist_ok=True)
    wanted = {BUTTON, SLIDE, CHAIN_FIRST, CHAIN_SUB, CHAIN_SUCCESS, CHAIN_FAILURE}
    wanted.update(ONE_SHOTS)
    wanted.update(f"{SLIDER_TOUCH}_{i:02d}" for i in range(1, 33))
    archives = {
        "button": "sound/button.farc",
        "slide_se": "sound/slide_se.farc",
        "slide_long": "sound/slide_long.farc",
        "slide_windchime": "sound/slide_windchime.farc",
        "se_ft": "sound/se_ft.farc",
    }
    written = set()
    volumes = {}
    for _, relative in archives.items():
        archive = dev_rom / relative
        if not archive.exists():
            print(f"missing archive: {archive}", file=sys.stderr)
            return 1
        files = dict(extract_farc.extract(str(archive)))
        prop = properties(files["property.txt"])
        for index in range(1, int(prop["max"]) + 1):
            stem = prop.get(f"{index}.name", "")
            if stem not in wanted or stem in written:
                continue
            filename = prop[f"{index}.file_name"]
            content = files[filename]
            decoded = decode_vag(content)
            if decoded is None:
                print(f"cannot decode {relative}<{filename}>", file=sys.stderr)
                return 1
            channels, rate, samples = decoded
            write_wav(output / f"{stem}.wav", channels, rate, samples)
            # SfxArchive.cpp uses entry.Volume, not volume_bias or VAG loops.
            volumes[stem] = float(prop.get(f"{index}.volume", "0"))
            written.add(stem)
    missing = sorted(wanted - written)
    if missing:
        print(f"missing sounds: {', '.join(missing)}", file=sys.stderr)
        return 1
    (output / "volumes.json").write_text(json.dumps(volumes, indent=2), encoding="utf-8")
    (output / "sources.tsv").write_text(
        "".join(f"{name}\t{volume}\n" for name, volume in sorted(volumes.items())), encoding="utf-8")
    print(f"wrote {len(written)} sounds and original source volumes to {output}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
