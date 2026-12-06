#include "VorbisDecode.h"
#include "stb_vorbis.h"
#include <algorithm>
#include <cstdlib>
#include <cmath>
namespace Comfy::IOS {
bool DecodeOgg(const std::string& path, int outputRate, std::vector<float>& stereo) {
    int channels = 0, rate = 0;
    short* samples = nullptr;
    const int frames = stb_vorbis_decode_filename(path.c_str(), &channels, &rate, &samples);
    if (frames <= 0 || !samples || channels < 1 || rate < 1 || outputRate < 1) {
        std::free(samples); return false;
    }
    const size_t count = static_cast<size_t>(std::ceil(static_cast<double>(frames) * outputRate / rate));
    stereo.resize(count * 2);
    for (size_t i = 0; i < count; ++i) {
        const double at = static_cast<double>(i) * rate / outputRate;
        const size_t first = std::min(static_cast<size_t>(at), static_cast<size_t>(frames - 1));
        const size_t next = std::min(first + 1, static_cast<size_t>(frames - 1));
        const float frac = static_cast<float>(at - first);
        for (int c = 0; c < 2; ++c) {
            const int src = std::min(c, channels - 1);
            const float a = samples[first * channels + src] / 32768.0f;
            const float b = samples[next * channels + src] / 32768.0f;
            stereo[2 * i + c] = a + (b - a) * frac;
        }
    }
    std::free(samples);
    return true;
}
}
