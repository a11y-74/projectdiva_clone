#pragma once
// Include after stb_vorbis.h in each platform's decoder translation unit.
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

namespace Comfy::PortableDsc
{
    // Stream directly into the device-rate buffers. Keep the previous sample
    // across blocks so linear interpolation also works on block boundaries.
    inline bool DecodeSongVorbis(stb_vorbis* input, int rate, std::vector<float>& music,
                                 std::vector<float>* vocals)
    {
        std::unique_ptr<stb_vorbis, decltype(&stb_vorbis_close)> file(input, stb_vorbis_close);
        if (!input || rate <= 0 || rate > 192000) return false;
        const auto info = stb_vorbis_get_info(input);
        if (!info.sample_rate || info.sample_rate > 192000 || info.channels < 1) return false;
        const auto length = stb_vorbis_stream_length_in_samples(input);
        const size_t limit = size_t(info.sample_rate) * 600;
        if (length > limit && length != ~0u) return false;
        if (!length || length == ~0u) {
            if (!stb_vorbis_seek_start(input)) return false;
        }
        const bool split = vocals && info.channels >= 4;
        music.clear();
        if (vocals) vocals->clear();
        if (length && length <= limit) {
            const size_t capacity = size_t(std::ceil(double(length) * rate / info.sample_rate)) * 2;
            music.reserve(capacity);
            if (split) vocals->reserve(capacity);
        }
        constexpr int block = 4096;
        std::vector<float> pcm(block * info.channels);
        float previous[4] = {};
        size_t source = 0, output = 0;
        const double step = double(info.sample_rate) / rate;
        auto emit = [&](const float* current, float t) {
            auto sample = [&](int c) { return previous[c] + (current[c] - previous[c]) * t; };
            music.push_back(sample(0));
            music.push_back(sample(info.channels == 1 ? 0 : 1));
            if (split) {
                vocals->push_back(sample(2));
                vocals->push_back(sample(3));
            }
            ++output;
        };
        while (int count = stb_vorbis_get_samples_float_interleaved(input, info.channels,
                                                                    pcm.data(), int(pcm.size()))) {
            if (count < 0 || source + count > limit) return false;
            for (int i = 0; i < count; ++i, ++source) {
                const auto* current = pcm.data() + i * info.channels;
                while (output * step <= source)
                    emit(current, float(1.0 + output * step - source));
                std::copy_n(current, std::min(4, info.channels), previous);
            }
        }
        while (output * step < source) emit(previous, 0);
        return source != 0;
    }
}
