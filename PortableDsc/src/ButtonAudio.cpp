#include "ButtonAudio.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace Comfy::PortableDsc
{
    namespace
    {
        u32 LE32(const u8* p) { return u32(p[0]) | u32(p[1]) << 8 | u32(p[2]) << 16 | u32(p[3]) << 24; }
        u32 LE16(const u8* p) { return u32(p[0]) | u32(p[1]) << 8; }
    }

    bool ButtonAudio::LoadWav(const std::string& name, const u8* data, std::size_t size, float baseVolume)
    {
        if (size < 12 || std::memcmp(data, "RIFF", 4) || std::memcmp(data + 8, "WAVE", 4)) return false;
        PcmSound sound;
        sound.baseVolume = baseVolume;
        const u8* pcm = nullptr;
        std::size_t bytes = 0;
        bool format = false;
        for (std::size_t p = 12; p + 8 <= size;)
        {
            const auto length = LE32(data + p + 4);
            if (length > size - p - 8) return false;
            if (!std::memcmp(data + p, "fmt ", 4))
            {
                if (length < 16 || LE16(data + p + 8) != 1 || LE16(data + p + 22) != 16) return false;
                sound.channels = LE16(data + p + 10);
                sound.rate = LE32(data + p + 12);
                format = true;
            }
            if (!std::memcmp(data + p, "data", 4)) { pcm = data + p + 8; bytes = length; }
            p += 8 + std::size_t(length) + (length & 1);
        }
        if (!format || !pcm || !bytes || !sound.rate || sound.channels < 1 || sound.channels > 2 ||
            bytes % (sound.channels * 2)) return false;
        sound.samples.resize(bytes / 2);
        for (std::size_t i = 0; i < sound.samples.size(); ++i)
            sound.samples[i] = static_cast<i16>(LE16(pcm + i * 2));
        SetSource(name, std::move(sound));
        return true;
    }

    void ButtonAudio::SetSource(std::string name, PcmSound sound)
    {
        sounds[std::move(name)] = std::make_shared<PcmSound>(std::move(sound));
    }

    void ButtonAudio::SetResolvedNames(
        std::string buttonName,
        std::string slideName,
        std::array<std::string, 4> chainNames,
        std::array<std::string, 32> touchNames)
    {
        resolvedButton = std::move(buttonName);
        resolvedSlide = std::move(slideName);
        resolvedChain = std::move(chainNames);
        resolvedTouch = std::move(touchNames);
    }

    void ButtonAudio::Start(Voice& voice, const std::string& name, float volume, double position, bool loop)
    {
        voice = {};
        auto found = sounds.find(name);
        if (found == sounds.end() && name == "se_ft_game_chance_success_01")
        {
            for (const char* fb : {
                "se_ft_game_chance_success", "se_ft_chance_success_01", "se_ft_chance_success",
                "se_ft_result_rankgage_up_01" })
            {
                found = sounds.find(fb);
                if (found != sounds.end()) break;
            }
        }
        if (found == sounds.end() || found->second->Duration() <= 0.0) return;
        voice.source = found->second;
        voice.position = position;
        voice.volume = volume;
        voice.loop = loop;
        voice.playing = true;
    }

    void ButtonAudio::Fade(std::size_t slot)
    {
        auto& first = starts[slot][(startIndex[slot] + 11) % 12];
        first.fadeStart = first.position;
        auto& sub = subs[slot];
        if (sub.position < 0.0) sub.playing = false;
        else sub.loop = false; // Finish the current iteration; don't cut it off.
    }

    void ButtonAudio::Handle(const SoundEvent& event, double now)
    {
        if (event.type == SoundEventType::Preview) {
            preview = {};
            if (!event.oneShotName.empty()) Start(preview, event.oneShotName, effectVolume * event.volume);
            return;
        }
        const auto slot = static_cast<std::size_t>(event.slot);
        const auto type = static_cast<std::size_t>(event.type);
        if (slot >= 2 || type >= lastTime.size()) return;
        if (event.type == SoundEventType::ChainFadeOut) { Fade(slot); return; }
        float factor = 1.0f;
        if (event.type != SoundEventType::SliderTouch && event.type != SoundEventType::OneShot)
        {
            const double since = hasTime[type] ? now - lastTime[type] : 1.0;
            lastTime[type] = now;
            hasTime[type] = true;
            if (since < 0.035) factor = static_cast<float>(std::clamp((since / 0.035) * (since / 0.035), 0.0, 1.0));
        }
        const float volume = buttonVolume * event.volume * factor;
        switch (event.type)
        {
        case SoundEventType::Button:
        case SoundEventType::Slide:
            Start(buttons[buttonIndex], event.type == SoundEventType::Button ? resolvedButton : resolvedSlide, volume);
            buttonIndex = (buttonIndex + 1) % buttons.size();
            break;
        case SoundEventType::ChainStart:
        {
            auto& first = starts[slot][startIndex[slot]];
            startIndex[slot] = (startIndex[slot] + 1) % 12;
            Start(first, resolvedChain[0], volume);
            Start(subs[slot], resolvedChain[1], buttonVolume, first.source ? -first.source->Duration() : 0.0, true);
            break;
        }
        case SoundEventType::ChainSuccess:
        case SoundEventType::ChainFailure:
            Start(ends[slot][endIndex[slot]], event.type == SoundEventType::ChainSuccess ? resolvedChain[2] : resolvedChain[3], volume);
            endIndex[slot] = (endIndex[slot] + 1) % 12;
            break;
        case SoundEventType::SliderTouch:
        {
            const int idx = std::clamp(event.sliderTouchIndex, 0, 31);
            if (!resolvedTouch[idx].empty())
            {
                Start(touches[touchIndex], resolvedTouch[idx], buttonVolume * event.volume);
            }
            else
            {
                char name[64];
                std::snprintf(name, sizeof(name), "slide_windchime_%02d", idx + 1);
                Start(touches[touchIndex], name, buttonVolume * event.volume);
            }
            touchIndex = (touchIndex + 1) % touches.size();
            break;
        }
        case SoundEventType::OneShot:
        {
            auto available = std::find_if(oneShots.begin(), oneShots.end(), [](const auto& v) { return !v.playing; });
            if (available == oneShots.end()) { oneShots.emplace_back(); available = oneShots.end() - 1; }
            Start(*available, event.oneShotName, effectVolume * event.volume);
            break;
        }
        default: break;
        }
    }

    void ButtonAudio::Mix(i16* stereo, std::size_t frames, u32 outputRate)
    {
        std::fill_n(stereo, frames * 2, i16(0));
        if (!outputRate) return;
        const double step = 1.0 / outputRate;
        auto mixVoice = [&](Voice& voice)
        {
            if (!voice.playing || !voice.source) return;
            const auto& sound = *voice.source;
            const auto count = sound.samples.size() / sound.channels;
            const double duration = sound.Duration();
            for (std::size_t i = 0; i < frames; ++i)
            {
                if (voice.position >= duration)
                {
                    if (voice.loop) voice.position = std::fmod(voice.position, duration);
                    else { voice.position = duration; voice.playing = false; break; }
                }
                if (voice.position >= 0.0)
                {
                    const double at = voice.position * sound.rate;
                    const auto first = static_cast<std::size_t>(at);
                    const double fraction = at - first;
                    const float fade = voice.fadeStart < 0.0 ? 1.0f :
                        static_cast<float>(std::clamp(1.0 - (voice.position - voice.fadeStart) / 0.2, 0.0, 1.0));
                    const double volume = sound.baseVolume * voice.volume * fade;
                    for (std::size_t c = 0; c < 2; ++c)
                    {
                        const auto channel = sound.channels == 1 ? 0 : c;
                        const auto a = first < count ? sound.samples[first * sound.channels + channel] : 0;
                        const auto b = first + 1 < count ? sound.samples[(first + 1) * sound.channels + channel] : 0;
                        // Linear interpolation, silence beyond source; saturated
                        // i16 accumulation as Audio/Core/SampleMix.h.
                        const auto sample = static_cast<i32>(std::clamp(
                            ((1.0 - fraction) * a + fraction * b) * volume, -32768.0, 32767.0));
                        stereo[i * 2 + c] = static_cast<i16>(std::clamp(i32(stereo[i * 2 + c]) + sample, -32768, 32767));
                    }
                }
                voice.position += step;
                // Avoid a one-frame delay at zero due to floating round-off.
                if (std::abs(voice.position) < 1e-10) voice.position = 0.0;
            }
        };
        for (auto& v : buttons) mixVoice(v);
        for (auto& v : touches) mixVoice(v);
        for (auto& pool : starts) for (auto& v : pool) mixVoice(v);
        for (auto& pool : ends) for (auto& v : pool) mixVoice(v);
        for (auto& v : subs) mixVoice(v);
        mixVoice(preview);
        for (auto& v : oneShots) mixVoice(v);
    }

    void ButtonAudio::StopAll()
    {
        for (auto& v : buttons) v = {};
        for (auto& v : touches) v = {};
        for (auto& pool : starts) for (auto& v : pool) v = {};
        for (auto& pool : ends) for (auto& v : pool) v = {};
        for (auto& v : subs) v = {};
        preview = {};
        oneShots.clear();
    }
}
