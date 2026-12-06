#pragma once
#include <string>
#include <vector>
namespace Comfy::IOS {
// The Android port keeps channel 0/1 as the instrumental and channel 2/3 as
// the guide vocal track, so four channel OGG files must stay split here too.
bool DecodeOgg(const std::string& path, int outputRate, std::vector<float>& stereo,
               std::vector<float>* vocals = nullptr);
// Decodes only [startSeconds, startSeconds + seconds) and resamples it to
// outputRate. Song select previews need a short window, not a whole track, so
// the menu never pays for a full decode. The window is clamped into the stream
// so short charts still produce audio instead of silence.
bool DecodeOggWindow(const std::string& path, int outputRate, double startSeconds,
                     double seconds, std::vector<float>& stereo);
}
