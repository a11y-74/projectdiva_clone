#pragma once
#include "AudioTimeline.h"
#include "PresentationClock.h"
#include <aaudio/AAudio.h>
#include <string>
#include <vector>
#include <unordered_map>
#include <memory>

namespace Comfy::Android
{
    void PreviewPreset(int category,int index);
    void SetCustomSfxPreset(int buttonIdx, int slideIdx, int chainIdx);
    const std::vector<std::string>& ButtonSfxPresetNames();
    const std::vector<std::string>& SlideSfxPresetNames();
    const std::vector<std::string>& ChainSfxPresetNames();
    double LastInstalledSongDurationSeconds();

    struct NativeSong
    {
        std::vector<float> samples; // Channels 1–2: instrumental
        std::vector<float> vocals;  // Channels 3–4, when present
        double durationSeconds = 0.0;
    };

    class NativeAudio
    {
    public:
        NativeAudio(int rate, int burst);
        ~NativeAudio();
        bool Open();
        bool Reopen();
        int ImportSound(int category, const std::string& file, bool live);
        NativeSong* Decode(const uint8_t* bytes, size_t size);
        void Install(NativeSong* song); // UI thread; retires previous PCM after callback acknowledgement
        bool Event(int type, int slot, int index, float volume, const std::string& name);
        void Seek(double seconds);
        void Play(bool playing);
        void Volumes(float music, float buttons, float effects);
        void Vocals(bool enabled);
        double Position(int64_t eventNs = 0);
        void Service(); // UI thread: timestamp diagnostics, xruns, route errors
        bool Healthy() const { return error.load() == AAUDIO_OK; }
        int Rate() const { return rate; }
        void Metronome(bool enabled);
    private:
        struct Sound { std::vector<float> samples; float gain = 1; int64_t loopStart = 0, loopEnd = 0; };
        struct Voice
        {
            int sound = -1;
            int64_t frame = 0, fade = -1;
            float gain = 1;
            bool loop = false;
        };
        struct Command
        {
            int kind = 0, type = 0, slot = 0, sound = -1, index = 0;
            float gain = 1, buttons = 1, effects = 1;
            int64_t frame = 0, timeNs = 0;
            NativeSong* song = nullptr;
        };
        static aaudio_data_callback_result_t Callback(AAudioStream*, void*, void*, int32_t);
        static void Error(AAudioStream*, void*, aaudio_result_t);
        void Mix(float* out, int32_t frames);
        void Apply(const Command& command);
        void Start(int slot, int sound, float gain, int64_t frame = 0, bool loop = false);
        bool Push(Command command);
        bool OpenStream();
        void CloseStream();
        bool LoadSounds();
        int Find(const std::string& name) const;
        AAudioStream* stream = nullptr;
        int requestedRate, rate, requestedBurst, burst = 0, lastXruns = 0;

        bool soundsLoaded = false;
        int reopenAttempts = 0;
        int64_t lastReopenNs = 0;
        std::atomic<int> error {AAUDIO_OK};
        AudioQueue<Command, 1024> commands;
        AudioTimeline timeline;
        std::vector<Sound> sounds;
        std::unordered_map<std::string, int> names;
        std::array<int, 4> chain {};
        std::array<int, 32> touch {};
        int button = -1, slide = -1;
        int ncNormalW = -1, ncStar = -1, ncStarW = -1;
        int ncLongOn = -1, ncLongLoop = -1, ncLongOff = -1, ncLongFail = -1;
        int ncChance = -1, ncLink = -1, ncRushOn = -1, ncRushOff = -1;
        std::array<Voice, 128> voices {};
        // Reserved fixed voice slots: 0..1 chain start, 2..3 chain loop, 4 preview, 5 longLoop, 6 linkLoop, 7 rushLoop
        size_t voiceCursor = 8;
        std::array<int64_t, 24> lastEvent {};
        std::atomic<NativeSong*> activeSong {nullptr};
        std::unique_ptr<NativeSong> ownedSong;
        std::vector<std::unique_ptr<NativeSong>> retiredSongs;
        std::atomic<int64_t> written {0};
        int64_t songFrame = 0;
        bool playing = false, metronome = false;
        float musicGain = 1, buttonGain = 1, effectGain = 1;
        float vocalGain = 1, vocalTarget = 1;
        int64_t lastService = 0;
        PresentationClock presentation;
        double lastPosition = 0;
        double pendingSeek = 0;
        std::atomic<uint64_t> seeksApplied {0};
        uint64_t seeksSent = 0;
        std::atomic<uint64_t> installsApplied {0};
        uint64_t installsSent = 0;
    };
}
