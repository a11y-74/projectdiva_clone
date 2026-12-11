"""Differential HEVAG check against the actual engine decoder.

python test_sfx.py --zig <zig.exe>
The build adapter supplies only types/DecoderOutputData, not decoding logic.
Every shipped effect and synthetic clipping/shift/stereo cases are compared
sample-for-sample. Temporary products go under LOCALAPPDATA/Temp/opencode.
"""
import argparse
import os
import pathlib
import re
import struct
import subprocess
import tempfile
import wave

from extract_farc import extract
from prepare_sfx import COEFFICIENTS, decode_vag

ROOT = pathlib.Path(__file__).resolve().parents[2]
ENGINE = ROOT / "engine/ComfyEngine/src/Audio/Decoder/Detail/HevagDecoder.cpp"

ADAPTER = r"""
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <fstream>
#include <iterator>
#include <vector>
using i16 = int16_t; using i32 = int32_t; using u8 = uint8_t; using u32 = uint32_t;
template<typename T, typename L, typename H> T Clamp(T x, L lo, H hi) {
    return std::clamp(x, static_cast<T>(lo), static_cast<T>(hi));
}
namespace Comfy {
namespace Util { u32 ByteSwapU32(u32 v) { return __builtin_bswap32(v); } }
namespace Audio {
enum class DecoderResult { Failure, Success };
struct DecoderOutputData {
    u32 ChannelCount, SampleRate; size_t SampleCount; std::unique_ptr<i16[]> SampleData;
};
struct HevagDecoder {
    const char* GetFileExtensions() const;
    DecoderResult DecodeParseAudio(const void*, size_t, DecoderOutputData&);
};
}}
"""
MAIN = r"""
int main(int argc, char** argv) {
    if (argc != 3) return 2;
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<char> data((std::istreambuf_iterator<char>(in)), {});
    Comfy::Audio::DecoderOutputData out {};
    if (Comfy::Audio::HevagDecoder().DecodeParseAudio(data.data(), data.size(), out)
        != Comfy::Audio::DecoderResult::Success) return 1;
    std::ofstream file(argv[2], std::ios::binary);
    file.write(reinterpret_cast<char*>(&out.ChannelCount), 4);
    file.write(reinterpret_cast<char*>(&out.SampleRate), 4);
    file.write(reinterpret_cast<char*>(out.SampleData.get()), out.SampleCount * 2);
}
"""


def fixture(channels, coefficient, shift, value):
    header = bytearray(48)
    header[:4] = b"VAGp"
    blocks = bytes([(coefficient & 15) << 4 | shift, coefficient & 0xF0]) + bytes([value] * 14)
    blocks *= channels * 12
    struct.pack_into(">5I", header, 4, 0x20001, 0, len(blocks), 48000, 0)
    header[30] = channels
    return bytes(header) + blocks


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--zig", required=True)
    args = parser.parse_args()
    source = ENGINE.read_text(encoding="utf-8-sig")
    table = source.split("HevagCoefficients[128][4] =", 1)[1].split("};", 1)[0]
    original = [tuple(map(int, row.split(","))) for row in re.findall(r"\{([^{}]+)\}", table)]
    assert original == COEFFICIENTS
    temp_root = pathlib.Path(os.environ["LOCALAPPDATA"]) / "Temp/opencode"
    with tempfile.TemporaryDirectory(prefix="hevag-check-", dir=temp_root) as tmp:
        temp = pathlib.Path(tmp)
        cpp, exe = temp / "reference.cpp", temp / "reference.exe"
        cpp.write_text(ADAPTER + re.sub(r'^#include .*\n', '', source, flags=re.M) + MAIN, encoding="utf-8")
        subprocess.run([args.zig, "c++", "-std=c++17", "-O2", "-fwrapv", str(cpp), "-o", str(exe)], check=True)
        cases = {}
        assets = ROOT / "AndroidPort/app/src/main/assets"
        wanted = {p.stem for p in (assets / "sfx").glob("*.wav")}
        for archive in ("button", "slide_se", "slide_long", "slide_windchime", "se_ft"):
            for name, data in extract(assets / f"dev_rom/sound/{archive}.farc"):
                if pathlib.Path(name).stem in wanted:
                    cases[pathlib.Path(name).stem] = data
        assert wanted == set(cases)
        for channels in (1, 2, 8):
            for coef, shift in ((0, 0), (1, 0), (29, 0), (127, 15)):
                cases[f"synthetic-{channels}-{coef}-{shift}"] = fixture(channels, coef, shift, 0x77)
        for name, data in cases.items():
            rate_channels = decode_vag(data)
            channels, rate, samples = rate_channels
            vag, raw = temp / "case.vag", temp / "case.pcm"
            vag.write_bytes(data)
            subprocess.run([str(exe), str(vag), str(raw)], check=True)
            expected = raw.read_bytes()
            actual = struct.pack("<II", channels, rate) + struct.pack(f"<{len(samples)}h", *samples)
            assert actual == expected, f"HEVAG mismatch: {name}"
            if name in wanted:
                with wave.open(str(assets / f"sfx/{name}.wav"), "rb") as wav:
                    assert (wav.getnchannels(), wav.getframerate()) == (channels, rate), name
                    assert wav.readframes(wav.getnframes()) == actual[8:], name
        try:
            decode_vag(fixture(2, 0, 0, 0)[:-1])
        except ValueError:
            pass
        else:
            raise AssertionError("Truncated stereo waveform accepted")
        print(f"HEVAG: {len(cases)} sample-exact comparisons passed; {len(wanted)} shipped WAVs verified")


if __name__ == "__main__":
    main()
