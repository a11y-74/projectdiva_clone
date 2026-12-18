#include "NativeAudio.h"
#include "ButtonAudio.h"
#include "PortableSfxEngine.h"
#include "AssetStore.h"
#include <android/log.h>
#include <dlfcn.h>
#include <cmath>
#include <ctime>
#include <limits>
#include <cstring>
#include <utility>

#define STB_VORBIS_NO_STDIO
#include "stb_vorbis.h"

namespace Comfy::Android
{
    namespace
    {
        std::atomic<int> gCustomButtonIdx {0};
        std::atomic<int> gCustomSlideIdx {0};
        std::atomic<int> gCustomChainIdx {0};
        std::atomic<double> gLastInstalledSongDuration {0.0};
        std::vector<std::string> gButtonPresetNames;
        std::vector<std::string> gSlidePresetNames;
        std::vector<std::string> gChainPresetNames;
        std::vector<std::array<std::string, 4>> gChainPresetSets;
    }

    void SetCustomSfxPreset(int buttonIdx, int slideIdx, int chainIdx)
    {
        gCustomButtonIdx.store(std::max(0, buttonIdx), std::memory_order_relaxed);
        gCustomSlideIdx.store(std::max(0, slideIdx), std::memory_order_relaxed);
        gCustomChainIdx.store(std::max(0, chainIdx), std::memory_order_relaxed);
    }
    const std::vector<std::string>& ButtonSfxPresetNames() { return gButtonPresetNames; }
    const std::vector<std::string>& SlideSfxPresetNames() { return gSlidePresetNames; }
    const std::vector<std::string>& ChainSfxPresetNames() { return gChainPresetNames; }
    double LastInstalledSongDurationSeconds() { return gLastInstalledSongDuration.load(std::memory_order_relaxed); }

    namespace
    {
        int64_t Now()
        {
            timespec t {};
            clock_gettime(CLOCK_MONOTONIC, &t);
            return int64_t(t.tv_sec) * 1000000000LL + t.tv_nsec;
        }

        std::vector<float> Resample(const float* pcm, size_t frames, int sourceRate, int rate)
        {
            if (!frames || sourceRate <= 0) return {};
            const auto count = static_cast<size_t>(std::ceil(double(frames) * rate / sourceRate));
            std::vector<float> out(count * 2);
            for (size_t i = 0; i < count; ++i)
            {
                const double at = double(i) * sourceRate / rate;
                const size_t a = std::min(static_cast<size_t>(at), frames - 1);
                const size_t b = std::min(a + 1, frames - 1);
                const float f = static_cast<float>(at - std::floor(at));
                for (int c = 0; c < 2; ++c)
                    out[i * 2 + c] = pcm[a * 2 + c] + (pcm[b * 2 + c] - pcm[a * 2 + c]) * f;
            }
            return out;
        }
    }

    NativeAudio::NativeAudio(int rate, int burst, bool captureSafe)
        : requestedRate(rate > 0 ? rate : 48000),
          rate(rate > 0 ? rate : 48000),
          requestedBurst(burst > 0 ? burst : 192),
          captureSafe(captureSafe) {}

    NativeAudio::~NativeAudio()
    {
        CloseStream();
    }

    void NativeAudio::CloseStream()
    {
        if (stream)
        {
            AAudioStream_requestStop(stream);
            AAudioStream_close(stream); // Joins callback before PCM is destroyed.
            stream = nullptr;
        }
    }

    bool NativeAudio::OpenStream()
    {
        CloseStream();
        error.store(AAUDIO_OK, std::memory_order_release);

        // In capture-safe mode (default), use AAUDIO_PERFORMANCE_MODE_NONE + SHARED + USAGE_MEDIA
        // so audio always routes through AudioFlinger's PlaybackThread mixer instead of MMAP/FAST.
        // This guarantees Android screen recorders (AudioPlaybackCapture / REMOTE_SUBMIX on AOSP,
        // Samsung, Xiaomi/HyperOS, Pixel, etc.) capture synchronized music + SFX with zero silence.
        // Hardware timestamps (AAudioStream_getTimestamp) compensate mixer latency automatically.
        AAudioStreamBuilder* builder = nullptr;
        if (AAudio_createStreamBuilder(&builder) != AAUDIO_OK) return false;
        AAudioStreamBuilder_setDirection(builder, AAUDIO_DIRECTION_OUTPUT);
        AAudioStreamBuilder_setPerformanceMode(builder,
            captureSafe ? AAUDIO_PERFORMANCE_MODE_NONE : AAUDIO_PERFORMANCE_MODE_LOW_LATENCY);
        AAudioStreamBuilder_setSharingMode(builder, AAUDIO_SHARING_MODE_SHARED);
        // Set usage/content-type dynamically (Android 9+ / API 28+) and capture policy (Android 10+ / API 29+).
        using SetInt32Fn = void(*)(AAudioStreamBuilder*, int32_t);
        if (auto* fn = reinterpret_cast<SetInt32Fn>(dlsym(RTLD_DEFAULT, "AAudioStreamBuilder_setUsage")))
            fn(builder, captureSafe ? 1 /* AAUDIO_USAGE_MEDIA */ : 14 /* AAUDIO_USAGE_GAME */);
        if (auto* fn = reinterpret_cast<SetInt32Fn>(dlsym(RTLD_DEFAULT, "AAudioStreamBuilder_setContentType")))
            fn(builder, 2 /* AAUDIO_CONTENT_TYPE_MUSIC */);
        if (auto* fn = reinterpret_cast<SetInt32Fn>(dlsym(RTLD_DEFAULT, "AAudioStreamBuilder_setAllowedCapturePolicy")))
            fn(builder, 1 /* AAUDIO_ALLOW_CAPTURE_BY_ALL */);
        AAudioStreamBuilder_setFormat(builder, AAUDIO_FORMAT_PCM_FLOAT);
        AAudioStreamBuilder_setSampleRate(builder, rate);
        AAudioStreamBuilder_setChannelCount(builder, 2);
        AAudioStreamBuilder_setBufferCapacityInFrames(builder, std::max(requestedBurst * 8, 2048));
        AAudioStreamBuilder_setDataCallback(builder, Callback, this);
        AAudioStreamBuilder_setErrorCallback(builder, Error, this);
        const auto result = AAudioStreamBuilder_openStream(builder, &stream);
        AAudioStreamBuilder_delete(builder);
        if (result != AAUDIO_OK || !stream) { stream = nullptr; return false; }
        rate = AAudioStream_getSampleRate(stream);
        burst = AAudioStream_getFramesPerBurst(stream);
        if (rate <= 0 || burst <= 0 || AAudioStream_getFormat(stream) != AAUDIO_FORMAT_PCM_FLOAT ||
            AAudioStream_getChannelCount(stream) != 2)
        {
            CloseStream();
            return false;
        }
        // Keep buffer compact (3-4 bursts) for crisp button SFX while avoiding xruns during recording.
        const int targetBuf = std::min(AAudioStream_getBufferCapacityInFrames(stream),
            burst * (captureSafe ? 3 : 4));
        AAudioStream_setBufferSizeInFrames(stream, std::max(burst * 2, targetBuf));
        lastXruns = 0;
        lastTsFrame = 0;
        lastTsTimeNs = 0;
        hasValidTimestamp = false;
        // Reset stream-relative timeline anchor while preserving current song frame & play state.
        written.store(0, std::memory_order_release);
        timeline.Add({0, songFrame, playing, true});
        __android_log_print(ANDROID_LOG_INFO, "ComfyAudio",
            "AAudio opened captureSafe=%d rate=%d burst=%d buffer=%d capacity=%d sharing=%d perf=%d SFX=%zu",
            captureSafe ? 1 : 0, rate, burst, AAudioStream_getBufferSizeInFrames(stream),
            AAudioStream_getBufferCapacityInFrames(stream), AAudioStream_getSharingMode(stream),
            AAudioStream_getPerformanceMode(stream), sounds.size());
        return AAudioStream_requestStart(stream) == AAUDIO_OK;
    }

    bool NativeAudio::Open()
    {
        if (!OpenStream()) return false;
        if (!soundsLoaded)
        {
            if (!LoadSounds()) return false;
            soundsLoaded = true;
        }
        return true;
    }

    bool NativeAudio::Reopen()
    {
        // Only called on UI thread. OpenStream joins the old callback cleanly before restarting.
        const bool ok = OpenStream();
        if (ok)
        {
            reopenAttempts = 0;
            __android_log_print(ANDROID_LOG_INFO, "ComfyAudio",
                "AAudio stream seamlessly reopened after route/recording change (songFrame=%lld playing=%d)",
                static_cast<long long>(songFrame), playing ? 1 : 0);
        }
        return ok;
    }

    void NativeAudio::SetCaptureSafe(bool enabled)
    {
        if (captureSafe == enabled && stream && Healthy()) return;
        captureSafe = enabled;
        if (soundsLoaded)
            Reopen();
    }

    int NativeAudio::Find(const std::string& name) const
    {
        const auto it = names.find(name);
        return it == names.end() ? -1 : it->second;
    }

    bool NativeAudio::LoadSounds()
    {
        PortableDsc::ButtonAudio bankAudio;
        PortableDsc::DevRomSfxBank bank;
        if (!bank.LoadFromDevRom(bankAudio)) return false;
        gButtonPresetNames = bank.buttonNames;
        gSlidePresetNames = bank.slideNames;
        gChainPresetSets = bank.chainSlideNames;
        gChainPresetNames.clear();
        for (const auto& set : bank.chainSlideNames)
            gChainPresetNames.push_back(set[0]);
        for (const auto& entry : bankAudio.Sources())
        {
            const auto& pcm = *entry.second;
            const auto frames = pcm.samples.size() / pcm.channels;
            std::vector<float> stereo(frames * 2);
            for (size_t i = 0; i < frames; ++i)
                for (int c = 0; c < 2; ++c)
                    stereo[i * 2 + c] = pcm.samples[i * pcm.channels +
                        (pcm.channels == 1 ? 0 : c)] / 32768.0f;
            names.emplace(entry.first, static_cast<int>(sounds.size()));
            sounds.push_back({Resample(stereo.data(), frames, pcm.rate, rate), pcm.baseVolume});
        }
        // The supplied menu WAVs take precedence over similarly named FARC
        // entries. Decode once on startup; the realtime callback only mixes PCM.
        for (const auto& [name, file] : {
            std::pair{"se_ft_main_enter_01", "se_ft_main_enter_01 (1).wav"},
            {"se_ft_music_selector_difficulty_change_01", "se_ft_music_selector_difficulty_change_01 (1).wav"},
            {"se_ft_music_selector_enter_01", "se_ft_music_selector_enter_01.wav"},
            {"se_ft_music_selector_select_01", "se_ft_music_selector_select_01.wav"},
            {"se_ft_sys_select_01", "se_ft_sys_select_01 (1).wav"},
            {"se_ft_game_chance_success_01", "se_ft_game_chance_success_01.wav"} })
        {
            std::vector<uint8_t> wav;
            if (!ReadAsset(std::string("menu_sfx/") + file, wav) || wav.size() < 44 ||
                std::memcmp(wav.data(), "RIFF", 4) || std::memcmp(wav.data() + 8, "WAVE", 4))
                continue;
            auto le16 = [&](size_t p) { return uint32_t(wav[p]) | (uint32_t(wav[p + 1]) << 8); };
            auto le32 = [&](size_t p) {
                return le16(p) | (le16(p + 2) << 16);
            };
            int channels = 0, sourceRate = 0;
            size_t dataAt = 0, dataSize = 0;
            for (size_t p = 12; p + 8 <= wav.size(); )
            {
                const size_t size = le32(p + 4);
                if (size > wav.size() - p - 8) break;
                if (!std::memcmp(wav.data() + p, "fmt ", 4) && size >= 16 &&
                    le16(p + 8) == 1 && le16(p + 22) == 16)
                { channels = static_cast<int>(le16(p + 10)); sourceRate = static_cast<int>(le32(p + 12)); }
                if (!std::memcmp(wav.data() + p, "data", 4))
                { dataAt = p + 8; dataSize = size; }
                p += 8 + ((size + 1) & ~size_t(1));
            }
            if ((channels != 1 && channels != 2) || sourceRate <= 0 ||
                !dataSize || dataSize % (channels * 2)) continue;
            const size_t frames = dataSize / (channels * 2);
            std::vector<float> stereo(frames * 2);
            for (size_t i = 0; i < frames; ++i)
                for (int c = 0; c < 2; ++c)
                {
                    const size_t p = dataAt + (i * channels + (channels == 1 ? 0 : c)) * 2;
                    stereo[i * 2 + c] = static_cast<int16_t>(le16(p)) / 32768.0f;
                }
            names[std::string(name)] = static_cast<int>(sounds.size());
            sounds.push_back({Resample(stereo.data(), frames, sourceRate, rate), 1.0f});
        }
        button = Find(bankAudio.ButtonName());
        slide = Find(bankAudio.SlideName());
        for (size_t i = 0; i < chain.size(); ++i) chain[i] = Find(bankAudio.ChainNames()[i]);
        for (size_t i = 0; i < touch.size(); ++i)
        {
            auto name = bankAudio.TouchNames()[i];
            if (name.empty())
            {
                char fallback[64];
                std::snprintf(fallback, sizeof(fallback), "slide_windchime_%02d", int(i + 1));
                name = fallback;
            }
            touch[i] = Find(name);
        }
        return button >= 0;
    }

    NativeSong* NativeAudio::Decode(const uint8_t* bytes, size_t size)
    {
        if (!bytes || size > std::numeric_limits<int>::max()) return nullptr;
        int errorCode = 0;
        auto* decoder = stb_vorbis_open_memory(bytes, static_cast<int>(size), &errorCode, nullptr);
        if (!decoder) return nullptr;
        const auto info = stb_vorbis_get_info(decoder);
        const auto frames = stb_vorbis_stream_length_in_samples(decoder);
        // Bound memory use for malformed/oversized songs (10 minutes at 48k).
        if (!frames || !info.sample_rate || frames > uint64_t(info.sample_rate) * 600)
        { stb_vorbis_close(decoder); return nullptr; }
        const bool hasVocals = info.channels >= 4;
        const int channels = hasVocals ? 4 : info.channels;
        if (channels < 1 || channels > 4)
        { stb_vorbis_close(decoder); return nullptr; }
        // Bound transient decode memory: a full four-channel interleaved copy
        // next to both stereo tracks can evict the video decoder on phones.
        constexpr size_t decodeFrames = 4096;
        std::vector<float> pcm(decodeFrames * channels);
        std::vector<float> instrumental;
        std::vector<float> vocal;
        instrumental.reserve(static_cast<size_t>(frames) * 2);
        if (hasVocals) vocal.reserve(static_cast<size_t>(frames) * 2);
        size_t decoded = 0;
        while (decoded < frames)
        {
            const auto chunk = std::min<size_t>(frames - decoded, decodeFrames);
            const int count = stb_vorbis_get_samples_float_interleaved(decoder, channels,
                pcm.data(), static_cast<int>(chunk * channels));
            if (count <= 0) break;
            for (int i = 0; i < count; ++i)
            {
                instrumental.push_back(pcm[i * channels]);
                instrumental.push_back(pcm[i * channels + (channels > 1 ? 1 : 0)]);
                if (hasVocals)
                {
                    vocal.push_back(pcm[i * channels + 2]);
                    vocal.push_back(pcm[i * channels + 3]);
                }
            }
            decoded += count;
        }
        stb_vorbis_close(decoder);
        if (!decoded) return nullptr;
        auto song = std::make_unique<NativeSong>();
        song->durationSeconds = static_cast<double>(decoded) / static_cast<double>(info.sample_rate);
        if (info.sample_rate == static_cast<unsigned>(rate))
        {
            song->samples = std::move(instrumental);
            song->vocals = std::move(vocal);
        }
        else
        {
            song->samples = Resample(instrumental.data(), decoded, info.sample_rate, rate);
            if (hasVocals)
                song->vocals = Resample(vocal.data(), decoded, info.sample_rate, rate);
        }
        __android_log_print(ANDROID_LOG_INFO, "ComfyAudio",
            "Song predecoded %zu frames @%d Hz %d channels -> %zu frames @%d Hz vocals=%d",
            decoded, info.sample_rate, info.channels, song->samples.size() / 2, rate,
            hasVocals ? 1 : 0);
        return song.release();
    }

    bool NativeAudio::Push(Command c)
    {
        if (commands.Push(c)) return true;
        __android_log_print(ANDROID_LOG_ERROR, "ComfyAudio", "Audio command queue full");
        error.store(AAUDIO_ERROR_INTERNAL);
        return false;
    }

    void NativeAudio::Install(NativeSong* song)
    {
        if (ownedSong) retiredSongs.push_back(std::move(ownedSong));
        if (song) gLastInstalledSongDuration.store(song->durationSeconds, std::memory_order_relaxed);
        else gLastInstalledSongDuration.store(0.0, std::memory_order_relaxed);
        ownedSong.reset(song);
        Command c; c.kind = 1; c.song = song;
        if (Push(c)) { ++installsSent; ++seeksSent; pendingSeek = 0; }
    }

    void NativeAudio::Seek(double seconds)
    {
        Command c; c.kind = 2; c.frame = static_cast<int64_t>(std::llround(seconds * rate));
        if (Push(c)) { ++seeksSent; pendingSeek = seconds; }
    }

    void NativeAudio::Play(bool value)
    {
        Command c; c.kind = 3; c.index = value ? 1 : 0; Push(c);
    }

    void NativeAudio::Volumes(float music, float buttons, float effects)
    {
        Command c; c.kind = 4;
        c.gain = music; c.buttons = buttons; c.effects = effects; Push(c);
    }

    void NativeAudio::Vocals(bool enabled)
    {
        Command c; c.kind = 6; c.index = enabled ? 1 : 0; Push(c);
    }

    void NativeAudio::Metronome(bool enabled)
    {
        Command c; c.kind = 5; c.index = enabled ? 1 : 0; Push(c);
    }

    bool NativeAudio::Event(int type, int slot, int index, float volume, const std::string& name)
    {
        if (type < 0 || type > 7 || slot < 0 || slot > 1) return false;
        Command c; c.kind = 0; c.type = type; c.slot = slot; c.index = index;
        c.gain = volume; c.timeNs = Now();
        c.sound = type == 7 ? Find(name) : -1;
        if (type == 0) {
            const int idx = gCustomButtonIdx.load(std::memory_order_relaxed);
            if (idx >= 0 && idx < static_cast<int>(gButtonPresetNames.size()) && !gButtonPresetNames[idx].empty()) {
                const int id = Find(gButtonPresetNames[idx]);
                if (id >= 0) button = id;
            }
        } else if (type == 1) {
            const int idx = gCustomSlideIdx.load(std::memory_order_relaxed);
            if (idx >= 0 && idx < static_cast<int>(gSlidePresetNames.size()) && !gSlidePresetNames[idx].empty()) {
                const int id = Find(gSlidePresetNames[idx]);
                if (id >= 0) slide = id;
            }
        } else if (type >= 2 && type <= 4) {
            const int idx = gCustomChainIdx.load(std::memory_order_relaxed);
            if (idx >= 0 && idx < static_cast<int>(gChainPresetSets.size()) && !gChainPresetSets[idx][0].empty()) {
                for (size_t k = 0; k < 4; ++k) {
                    const int id = Find(gChainPresetSets[idx][k]);
                    if (id >= 0) chain[k] = id;
                }
            }
        }
        if (type == 7 && c.sound < 0 && name == "se_ft_game_chance_success_01")
            c.sound = Find("se_ft_result_rankgage_up_01");
        return Push(c);
    }

    void NativeAudio::Start(int slot, int id, float gain, int64_t frame, bool loop)
    {
        voices[slot] = {id, frame, -1, gain, loop};
    }

    void NativeAudio::Apply(const Command& c)
    {
        if (c.kind == 1)
        {
            playing = false; songFrame = 0;
            vocalGain = vocalTarget = 1.0f;
            for (auto& v : voices) v = {};
            activeSong.store(c.song, std::memory_order_release);
            timeline.Add({written.load(), 0, false, true});
            seeksApplied.fetch_add(1, std::memory_order_release);
            installsApplied.fetch_add(1, std::memory_order_release);
            return;
        }
        if (c.kind == 2 || c.kind == 3)
        {
            if (c.kind == 2) { songFrame = c.frame; for (auto& v : voices) v = {}; }
            else playing = c.index != 0;
            timeline.Add({written.load(), songFrame, playing, c.kind == 2});
            if (c.kind == 2) seeksApplied.fetch_add(1, std::memory_order_release);
            return;
        }
        if (c.kind == 4)
        { musicGain = c.gain; buttonGain = c.buttons; effectGain = c.effects; return; }
        if (c.kind == 5) { metronome = c.index != 0; return; }
        if (c.kind == 6) { vocalTarget = c.index ? 1.0f : 0.0f; return; }
        float factor = 1.0f;
        if (c.type != 5 && c.type != 6 && c.type != 7)
        {
            const double since = lastEvent[c.type] ? (c.timeNs - lastEvent[c.type]) / 1e9 : 1.0;
            factor = static_cast<float>(std::clamp(since * since / (0.035 * 0.035), 0.0, 1.0));
            lastEvent[c.type] = c.timeNs;
        }
        const float gain = c.gain * buttonGain * factor;
        const int next = static_cast<int>(voiceCursor);
        voiceCursor = 4 + (voiceCursor - 4 + 1) % (voices.size() - 4);
        switch (c.type)
        {
        case 0: Start(next, button, gain); break;
        case 1: Start(next, slide, gain); break;
        case 2:
            Start(c.slot, chain[0], gain);
            Start(2 + c.slot, chain[1], buttonGain,
                chain[0] < 0 ? 0 : -static_cast<int64_t>(sounds[chain[0]].samples.size() / 2), true);
            break;
        case 3: case 4: Start(next, chain[c.type - 1], gain); break;
        case 5:
            voices[c.slot].fade = 0;
            if (voices[2 + c.slot].frame < 0) voices[2 + c.slot].sound = -1;
            else voices[2 + c.slot].loop = false;
            break;
        case 6: Start(next, touch[std::clamp(c.index, 0, 31)], c.gain * buttonGain); break;
        case 7: Start(next, c.sound, c.gain * effectGain); break;
        }
    }

    aaudio_data_callback_result_t NativeAudio::Callback(AAudioStream*, void* user, void* data, int32_t n)
    {
        static_cast<NativeAudio*>(user)->Mix(static_cast<float*>(data), n);
        return AAUDIO_CALLBACK_RESULT_CONTINUE;
    }

    void NativeAudio::Error(AAudioStream*, void* user, aaudio_result_t result)
    {
        static_cast<NativeAudio*>(user)->error.store(result);
    }

    void NativeAudio::Mix(float* out, int32_t frames)
    {
        Command c;
        // Bound work even if UI is generating commands concurrently.
        for (int i = 0; i < 1024 && commands.Pop(c); ++i) Apply(c);
        std::fill_n(out, frames * 2, 0.0f);
        const auto* song = activeSong.load(std::memory_order_relaxed);
        if (playing)
        {
            constexpr float fadeSeconds = 0.12f;
            const float vocalStep = 1.0f / (fadeSeconds * rate);
            const float baseScale = (song && !song->vocals.empty()) ? 0.65f : 0.80f;
            for (int i = 0; i < frames; ++i)
            {
                if (vocalGain < vocalTarget)
                    vocalGain = std::min(vocalTarget, vocalGain + vocalStep);
                else if (vocalGain > vocalTarget)
                    vocalGain = std::max(vocalTarget, vocalGain - vocalStep);
                const auto at = songFrame + i;
                if (song && at >= 0 && static_cast<uint64_t>(at) < song->samples.size() / 2)
                    for (int channel = 0; channel < 2; ++channel)
                    {
                        const auto index = at * 2 + channel;
                        const float vocal = song->vocals.empty() ? 0.0f :
                            song->vocals[index] * vocalGain;
                        out[i * 2 + channel] =
                            (song->samples[index] + vocal) * baseScale * musicGain;
                    }
                if (metronome && at >= 0)
                {
                    const auto phase = at % (rate / 2); // 120 BPM, beat 0 at song time 0.
                    if (phase < rate / 100)
                    {
                        const float click = 0.35f * (1.0f - float(phase) / (rate / 100)) *
                            std::sin(6.28318530718 * 1500 * phase / rate);
                        out[i * 2] += click; out[i * 2 + 1] += click;
                    }
                }
            }
            songFrame += frames;
        }
        for (auto& voice : voices)
        {
            if (voice.sound < 0) continue;
            const auto& sound = sounds[voice.sound];
            const int64_t count = sound.samples.size() / 2;
            if (!count) { voice.sound = -1; continue; }
            for (int i = 0; i < frames; ++i)
            {
                if (voice.frame >= count)
                {
                    if (voice.loop) voice.frame %= count;
                    else { voice.sound = -1; break; }
                }
                const float fade = voice.fade < 0 ? 1.0f :
                    std::max(0.0f, 1.0f - float(voice.fade++) / (rate * 0.2f));
                if (voice.frame >= 0)
                    for (int channel = 0; channel < 2; ++channel)
                        out[i * 2 + channel] += sound.samples[voice.frame * 2 + channel] *
                            voice.gain * sound.gain * fade;
                ++voice.frame;
            }
        }
        // Float summing first, clamp only once at the output.
        for (int i = 0; i < frames * 2; ++i) out[i] = std::clamp(out[i], -1.0f, 1.0f);
        written.fetch_add(frames, std::memory_order_release);
    }

    double NativeAudio::Position(int64_t eventNs)
    {
        if (seeksApplied.load(std::memory_order_acquire) != seeksSent) return pendingSeek;
        if (!stream) return lastPosition;
        int64_t frame = 0, timeNs = 0;
        if (AAudioStream_getTimestamp(stream, CLOCK_MONOTONIC, &frame, &timeNs) == AAUDIO_OK &&
            frame >= 0 && timeNs > 0)
        {
            lastTsFrame = frame;
            lastTsTimeNs = timeNs;
            hasValidTimestamp = true;
        }
        const int64_t when = eventNs > 0 ? eventNs : Now();
        const double maxWritten = static_cast<double>(written.load(std::memory_order_acquire));
        double audible = 0.0;
        if (hasValidTimestamp)
        {
            // Clamp extrapolation window so stale HAL timestamps or clock glitches can never jump.
            const double dtSec = std::clamp(static_cast<double>(when - lastTsTimeNs) * 1e-9, -0.25, 0.5);
            audible = std::clamp(static_cast<double>(lastTsFrame) + dtSec * static_cast<double>(rate),
                0.0, maxWritten);
        }
        else
        {
            // Smooth fallback before the first HAL hardware timestamp arrives.
            const int64_t readFrames = std::max<int64_t>(0, AAudioStream_getFramesRead(stream));
            audible = std::clamp(static_cast<double>(readFrames), 0.0, maxWritten);
        }
        const double value = timeline.SongFrame(audible) / rate;
        if (!eventNs) lastPosition = value;
        return value;
    }

    void NativeAudio::Service()
    {
        // Called on the UI thread, not in the callback.
        if (installsApplied.load(std::memory_order_acquire) == installsSent &&
            activeSong.load(std::memory_order_acquire) == ownedSong.get())
            retiredSongs.clear();
        const auto now = Now();
        // Automatically recover from AAUDIO_ERROR_DISCONNECTED (screen recording start/stop,
        // Bluetooth/headphone route change) without dropping audio or breaking chart sync.
        if (!Healthy() && reopenAttempts < 4 && (now - lastReopenNs) >= 250000000LL)
        {
            lastReopenNs = now;
            ++reopenAttempts;
            __android_log_print(ANDROID_LOG_WARN, "ComfyAudio",
                "Audio stream error %d; attempting seamless reopen (%d/4)", error.load(), reopenAttempts);
            if (Reopen())
                return;
        }
        if (now - lastService < 1000000000LL || !stream) return;
        lastService = now;
        const int xruns = AAudioStream_getXRunCount(stream);
        if (xruns > lastXruns)
        {
            const int old = AAudioStream_getBufferSizeInFrames(stream);
            const int actual = AAudioStream_setBufferSizeInFrames(stream,
                std::min(old + burst, AAudioStream_getBufferCapacityInFrames(stream)));
            __android_log_print(ANDROID_LOG_WARN, "ComfyAudio",
                "Underruns %d -> %d; adaptive buffer %d -> %d frames", lastXruns, xruns, old, actual);
        }
        lastXruns = std::max(0, xruns);
        if (!Healthy())
            __android_log_print(ANDROID_LOG_ERROR, "ComfyAudio",
                "Audio route/stream error %d; pause required", error.load());
    }
}
