#include "VorbisDecode.h"
#include "stb_vorbis.h"
#include <algorithm>
#include <cstdlib>
#include <cmath>
namespace Comfy::IOS {
bool DecodeOgg(const std::string& path, int outputRate, std::vector<float>& stereo,
               std::vector<float>* vocals) {
    int channels = 0, rate = 0;
    short* samples = nullptr;
    const int frames = stb_vorbis_decode_filename(path.c_str(), &channels, &rate, &samples);
    if (frames <= 0 || !samples || channels < 1 || rate < 1 || outputRate < 1) {
        std::free(samples); return false;
    }
    const size_t count = static_cast<size_t>(std::ceil(static_cast<double>(frames) * outputRate / rate));
    const bool hasVocals = channels >= 4 && vocals != nullptr;
    stereo.resize(count * 2);
    if (hasVocals) vocals->resize(count * 2);
    auto sampleAt = [&](size_t frame, int channel) {
        return samples[frame * channels + std::min(channel, channels - 1)] / 32768.0f;
    };
    for (size_t i = 0; i < count; ++i) {
        const double at = static_cast<double>(i) * rate / outputRate;
        const size_t first = std::min(static_cast<size_t>(at), static_cast<size_t>(frames - 1));
        const size_t next = std::min(first + 1, static_cast<size_t>(frames - 1));
        const float frac = static_cast<float>(at - first);
        auto mix = [&](int channel) {
            return sampleAt(first, channel) +
                (sampleAt(next, channel) - sampleAt(first, channel)) * frac;
        };
        stereo[2 * i] = mix(0);
        stereo[2 * i + 1] = mix(channels == 1 ? 0 : 1);
        if (hasVocals) {
            (*vocals)[2 * i] = mix(2);
            (*vocals)[2 * i + 1] = mix(3);
        }
    }
    std::free(samples);
    return true;
}
bool DecodeOggWindow(const std::string& path, int outputRate, double startSeconds,
                     double seconds, std::vector<float>& stereo) {
    if (outputRate < 1 || seconds <= 0.0) return false;
    int error = 0;
    stb_vorbis* file = stb_vorbis_open_filename(path.c_str(), &error, nullptr);
    if (!file) return false;
    const stb_vorbis_info info = stb_vorbis_get_info(file);
    const int sourceChannels = info.channels;
    const unsigned sourceRate = info.sample_rate;
    const unsigned total = stb_vorbis_stream_length_in_samples(file);
    if (sourceChannels < 1 || sourceRate < 1 || total == 0) {
        stb_vorbis_close(file); return false;
    }
    // Clamp the window so it always fits inside the stream; a short chart then
    // previews from its beginning instead of returning nothing.
    unsigned want = static_cast<unsigned>(std::ceil(seconds * sourceRate));
    if (want > total) want = total;
    unsigned start = static_cast<unsigned>(std::min(
        std::max(0.0, startSeconds) * sourceRate, static_cast<double>(total)));
    if (start + want > total) start = total > want ? total - want : 0;
    if (stb_vorbis_seek(file, start) != 1) {
        stb_vorbis_close(file); return false;
    }
    // Read all source channels so a 4-channel OGG (instrumental + vocal) can
    // be mixed down to stereo instead of dropping the vocal track.
    const int readChannels = sourceChannels;
    std::vector<float> interleaved(static_cast<size_t>(want) * readChannels);
    const int got = stb_vorbis_get_samples_float_interleaved(
        file, readChannels, interleaved.data(), static_cast<int>(interleaved.size()));
    stb_vorbis_close(file);
    if (got <= 0) return false;
    const size_t frames = static_cast<size_t>(got);
    const size_t count = static_cast<size_t>(
        std::ceil(static_cast<double>(frames) * outputRate / sourceRate));
    if (count == 0) return false;
    stereo.resize(count * 2);
    for (size_t i = 0; i < count; ++i) {
        const double at = static_cast<double>(i) * sourceRate / outputRate;
        const size_t first = std::min(static_cast<size_t>(at), frames - 1);
        const size_t next = std::min(first + 1, frames - 1);
        const float frac = static_cast<float>(at - first);
        for (int c = 0; c < 2; ++c) {
            const float srcC = c;
            const float a = interleaved[first * readChannels + srcC] +
                (sourceChannels >= 4 ? interleaved[first * readChannels + (2 + c)] : 0.0f);
            const float b = interleaved[next * readChannels + srcC] +
                (sourceChannels >= 4 ? interleaved[next * readChannels + (2 + c)] : 0.0f);
            stereo[i * 2 + c] = a + (b - a) * frac;
        }
    }
    return true;
}
}
