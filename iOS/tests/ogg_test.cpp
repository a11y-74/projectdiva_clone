// Verifies the OGG parser used by the iPad port on the real bundled song.
// Project DIVA arcade OGG files are four channels: 0/1 instrumental, 2/3 guide
// vocal. The port must keep them split, otherwise the guide vocal is either
// missing entirely or double-mixed into the instrumental.
#include "VorbisDecode.h"
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace {
bool Rms(const std::vector<float>& interleaved, double& out) {
    if (interleaved.empty()) return false;
    double sum = 0.0;
    for (float sample : interleaved) sum += static_cast<double>(sample) * sample;
    out = std::sqrt(sum / static_cast<double>(interleaved.size()));
    return true;
}
bool NonSilent(const std::vector<float>& interleaved) {
    double rms = 0.0;
    return Rms(interleaved, rms) && rms > 0.01;
}
bool Differs(const std::vector<float>& a, const std::vector<float>& b) {
    if (a.size() != b.size() || a.empty()) return false;
    double sum = 0.0;
    for (size_t i = 0; i < a.size(); ++i) {
        const double d = static_cast<double>(a[i]) - b[i];
        sum += d * d;
    }
    return std::sqrt(sum / static_cast<double>(a.size())) > 0.01;
}
}

int main(int argc, char** argv) {
    const std::string path = argc > 1 ? argv[1] : "AndroidPort/app/src/main/assets/pv_096.ogg";
    constexpr int rate = 48000;

    std::vector<float> instrumental, vocal;
    if (!Comfy::IOS::DecodeOgg(path, rate, instrumental, &vocal)) {
        std::printf("FAIL: DecodeOgg could not open %s\n", path.c_str());
        return 1;
    }
    if (instrumental.size() != vocal.size() || instrumental.empty()) {
        std::printf("FAIL: vocal track missing (instrumental=%zu vocal=%zu samples)\n",
            instrumental.size(), vocal.size());
        return 1;
    }
    double instrumentalRms = 0.0, vocalRms = 0.0;
    Rms(instrumental, instrumentalRms);
    Rms(vocal, vocalRms);
    std::printf("decoded %zu frames: instrumental rms=%.4f vocal rms=%.4f\n",
        instrumental.size() / 2, instrumentalRms, vocalRms);
    if (!NonSilent(instrumental)) { std::printf("FAIL: instrumental is silent\n"); return 1; }
    if (!NonSilent(vocal)) { std::printf("FAIL: guide vocal is silent\n"); return 1; }
    if (!Differs(instrumental, vocal)) {
        std::printf("FAIL: vocal equals instrumental (channels not split)\n");
        return 1;
    }

    // A two channel file must not fabricate a vocal track.
    std::vector<float> stereoOnly, noVocal;
    if (Comfy::IOS::DecodeOggWindow(path, rate, 30.0, 2.0, stereoOnly)) {
        if (stereoOnly.empty()) { std::printf("FAIL: preview window empty\n"); return 1; }
        double windowRms = 0.0;
        Rms(stereoOnly, windowRms);
        std::printf("preview window: %zu frames rms=%.4f\n", stereoOnly.size() / 2, windowRms);
        if (windowRms <= 0.001) { std::printf("FAIL: preview window silent\n"); return 1; }
        if (windowRms <= instrumentalRms) {
            std::printf("FAIL: preview is not louder than instrumental (vocal missing)\n");
            return 1;
        }
        if (stereoOnly.size() > instrumental.size()) {
            std::printf("FAIL: preview window larger than the whole track\n");
            return 1;
        }
    } else {
        std::printf("FAIL: DecodeOggWindow rejected %s\n", path.c_str());
        return 1;
    }

    std::printf("OGG parser: OK\n");
    return 0;
}
