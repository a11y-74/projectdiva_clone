#pragma once
#include <cstdint>
#include <atomic>
#include <array>
#include <string>
#include <unordered_map>
#include <vector>
#import <AudioToolbox/AudioToolbox.h>
namespace Comfy::IOS {
// Interleaved float stereo PCM; no allocations/locks in the render callback.
class AudioUnitPlayer {
public:
    ~AudioUnitPlayer();
    bool Open();
    bool Load(const char* path);
    bool LoadEffects(const char* directory);
    // Loads the original dev_rom SE archives used by the Android port
    // (button.farc, se_ft.farc, slide_*.farc) so menu and gameplay sounds
    // are identical instead of relying on a partial WAV extraction.
    bool LoadDevRomBank();
    void Effect(const std::string& name, float gain);
    // Four channel OGG songs carry the guide vocal in channels 2/3.
    void SetVocals(bool enabled);
    void Play();
    void Pause();
    void Seek(double seconds);
    double Position() const;
private:
    struct EffectSample { std::vector<float> pcm; };
    struct Voice { int sample = -1; size_t frame = 0; float gain = 1; };
    struct Event { int sample = -1; float gain = 1; };
    static OSStatus Render(void* self, AudioUnitRenderActionFlags*, const AudioTimeStamp*,
                           UInt32, UInt32 frames, AudioBufferList* output);
    AudioComponentInstance unit_ = nullptr;
    std::vector<float> pcm_;
    std::vector<float> vocals_;
    float vocalGain_ = 1.0f;
    std::atomic<bool> vocalTarget_ {true};
    std::atomic<uint64_t> cursor_ {0};
    double sampleRate_ = 48000.0;
    bool running_ = false;
    std::vector<EffectSample> effects_;
    std::unordered_map<std::string, int> names_;
    std::array<Voice, 16> voices_ {};
    std::array<Event, 256> events_ {};
    std::atomic<unsigned> write_ {0}, read_ {0};
};
}
