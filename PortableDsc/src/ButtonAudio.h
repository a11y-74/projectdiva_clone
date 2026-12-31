#pragma once
#include "PlaySession.h"
#include <memory>
#include <unordered_map>

namespace Comfy::PortableDsc
{
    struct PcmSound
    {
        u32 rate = 0, channels = 0;
        float baseVolume = 1.0f;
        std::vector<i16> samples;
        i32 loopStart = -1;
        i32 loopEnd = -1;
        double Duration() const { return rate && channels ? double(samples.size()) / channels / rate : 0.0; }
    };

    // Platform-neutral ButtonSoundController voice state, consumed by a PCM
    // output device. All methods must be serialized by the host.
    class ButtonAudio
    {
    public:
        bool LoadWav(const std::string& name, const u8* data, std::size_t size, float baseVolume);
        void SetSource(std::string name, PcmSound sound);
        bool HasSource(const std::string& name) const { return sounds.find(name) != sounds.end(); }
        std::size_t SourceCount() const { return sounds.size(); }
        // Read during Android stream initialization, never from its callback.
        const auto& Sources() const { return sounds; }
        const std::string& ButtonName() const { return resolvedButton; }
        const std::string& SlideName() const { return resolvedSlide; }
        const auto& ChainNames() const { return resolvedChain; }
        const auto& TouchNames() const { return resolvedTouch; }
        void SetResolvedNames(
            std::string buttonName,
            std::string slideName,
            std::array<std::string, 4> chainNames,
            std::array<std::string, 32> touchNames);
        void SetVolumes(float buttons, float effects) { buttonVolume = buttons; effectVolume = effects; }
        void Handle(const SoundEvent& event, double monotonicSeconds);
        void Mix(i16* stereo, std::size_t frames, u32 outputRate);
        void StopAll();

    private:
        struct Voice
        {
            std::shared_ptr<const PcmSound> source;
            double position = 0.0;
            double fadeStart = -1.0;
            float volume = 1.0f;
            bool playing = false, loop = false;
        };
        void Start(Voice& voice, const std::string& name, float volume, double position = 0.0, bool loop = false);
        void Fade(std::size_t slot);
        std::unordered_map<std::string, std::shared_ptr<const PcmSound>> sounds;
        // ButtonSoundController.h: pool sizes and shared button/slide ring.
        std::array<Voice, 24> buttons, touches;
        std::array<std::array<Voice, 12>, 2> starts, ends;
        std::array<Voice, 2> subs;
        Voice longLoop {};
        Voice linkLoop {};
        Voice rushLoop {};
        Voice preview {};
        std::vector<Voice> oneShots;
        std::size_t buttonIndex = 0, touchIndex = 0;
        std::array<std::size_t, 2> startIndex {}, endIndex {};
        std::array<double, 28> lastTime {};
        std::array<bool, 28> hasTime {};
        float buttonVolume = 1.0f, effectVolume = 1.0f;
        std::string resolvedButton = "01_button1";
        std::string resolvedSlide = "slide_se13";
        std::array<std::string, 4> resolvedChain { "slide_long02a", "slide_button08", "slide_ok03", "slide_ng03" };
        std::array<std::string, 32> resolvedTouch {};
    };
}
