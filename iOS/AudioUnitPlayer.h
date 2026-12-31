#pragma once
#include "ButtonAudio.h"
#include "PortableSfxEngine.h"
#include "PlaySession.h"
#include <cstdint>
#include <atomic>
#include <array>
#include <mutex>
#include <string>
#include <vector>
#import <AudioToolbox/AudioToolbox.h>
namespace Comfy::IOS {
// Interleaved float stereo PCM; no allocations/locks in the render callback.
//
// Song audio is decoded once and streamed from memory. Gameplay and menu SE are
// mixed by PortableDsc::ButtonAudio, the same mixer the Android port uses, so
// per-sample base volumes, the 0.035 s anti-repeat factor, the looping chain
// slide sub voice and the per-slide-type sound selection all behave identically.
class AudioUnitPlayer {
public:
    ~AudioUnitPlayer();
    bool Open();
    bool Load(const char* path);
    void UnloadSong();
    bool LoadEffects(const char* directory);
    // Loads the original dev_rom SE archives used by the Android port
    // (button.farc, se_ft.farc, slide_*.farc) so menu and gameplay sounds
    // are identical instead of relying on a partial WAV extraction.
    bool LoadDevRomBank();
    // Queues one engine sound event (button, slide, chain, slider touch, ...).
    void Handle(const PortableDsc::SoundEvent& event);
    // Queues a named one-shot, used for menu UI sounds.
    void Effect(const std::string& name, float gain);
    void SetVolumes(float buttons, float effects);
    // Four channel OGG songs carry the guide vocal in channels 2/3.
    void SetVocals(bool enabled);
    // Song select preview: a short window decoded from the selected OGG, mixed
    // on top of the music stream and looped until the selection changes.
    bool LoadPreview(const char* path, double startSeconds, double seconds);
    bool DecodePreviewSamples(const char* path, double startSeconds, double seconds,
                              std::vector<float>& outSamples) const;
    void InstallPreview(const std::vector<float>& samples);
    void PlayPreview();
    void StopPreview();
    void SetPreviewGain(float gain);
    bool PreviewPlaying() const { return previewActive_.load(std::memory_order_relaxed); }
    // Main-menu BGM: a decoded MP3 stream that loops independently of the
    // song transport, matching Android's menu_vox.mp3 behaviour.
    bool LoadMenuMusic(const char* path);
    void PlayMenuMusic();
    void StopMenuMusic();
    void SetMenuMusicGain(float gain);
    bool MenuMusicPlaying() const { return menuMusicActive_.load(std::memory_order_relaxed); }
    // Result-screen BGM: loops as soon as the Result screen becomes active.
    bool LoadResultMusic(const char* path);
    void PlayResultMusic();
    void StopResultMusic();
    void SetResultMusicGain(float gain);
    bool ResultMusicPlaying() const { return resultMusicActive_.load(std::memory_order_relaxed); }
    bool LoadResultFailMusic(const char* path);
    void PlayResultFailMusic();
    void StopResultFailMusic();
    bool ResultFailMusicPlaying() const { return resultFailMusicActive_.load(std::memory_order_relaxed); }
    // Cuts every queued and sounding effect, e.g. when leaving a song.
    void StopSounds();
    void Play();
    void Pause();
    // Stops the output unit itself (background/suspend). Menu SFX and previews
    // need the unit running, so Pause() only stops the song transport.
    void Suspend();
    void ResumeOutput();
    void Seek(double seconds);
    double Position() const;
    double Duration() const;
    std::vector<std::string> HitSoundNames() const;
    void SetHitSoundIndex(int index);
    std::vector<std::string> SlideSoundNames() const;
    std::vector<std::string> ChainSoundNames() const;
    void SetSlideSounds(int slide,int chain);
private:
    static OSStatus Render(void* self, AudioUnitRenderActionFlags*, const AudioTimeStamp*,
                           UInt32, UInt32 frames, AudioBufferList* output);
    AudioComponentInstance unit_ = nullptr;
    std::vector<float> pcm_;
    std::vector<float> vocals_;
    float vocalGain_ = 1.0f;
    std::atomic<bool> vocalTarget_ {true};
    // Double buffered so a menu thread can decode the next preview while the
    // render callback keeps reading the active one. Never resized in Render.
    std::array<std::vector<float>, 2> preview_;
    std::atomic<int> previewIndex_ {0};
    std::atomic<uint64_t> previewFrames_ {0};
    std::atomic<uint64_t> previewCursor_ {0};
    std::atomic<float> previewGain_ {0.55f};
    std::atomic<bool> previewActive_ {false};
    // Main-menu music loops from its own buffer and cursor.
    std::vector<float> menuMusic_;
    std::atomic<uint64_t> menuMusicCursor_ {0};
    std::atomic<float> menuMusicGain_ {0.42f};
    std::atomic<bool> menuMusicActive_ {false};
    std::vector<float> resultMusic_;
    std::atomic<uint64_t> resultMusicCursor_ {0};
    std::atomic<float> resultMusicGain_ {0.55f};
    std::atomic<bool> resultMusicActive_ {false};
    std::vector<float> resultFailMusic_;
    std::atomic<uint64_t> resultFailMusicCursor_ {0};
    std::atomic<bool> resultFailMusicActive_ {false};
    // Song transport. The output unit stays started while the app is active so
    // menu SFX, previews and the guide vocal are audible outside gameplay.
    std::atomic<bool> transport_ {false};
    // Engine mixer. Only touched from Render(), which drains events_ first.
    PortableDsc::ButtonAudio game_;
    PortableDsc::DevRomSfxBank sfxBank_;
    std::vector<unsigned> hitSoundIDs_;
    std::atomic<int> selectedHitSound_ {0};
    int appliedHitSound_ = -1;
    std::atomic<int> selectedSlide_ {-1}, selectedChain_ {-1};
    int appliedSlide_=-1, appliedChain_=-1;
    struct QueuedSoundEvent {
        PortableDsc::SoundEventType type = PortableDsc::SoundEventType::OneShot;
        PortableDsc::ChainSoundSlot slot = PortableDsc::ChainSoundSlot::Left;
        i32 sliderTouchIndex = 0;
        f32 volume = 1.0f;
        double time = 0.0;
        char oneShotName[64] = {};
    };
    std::mutex bufferMutex_;
    std::array<QueuedSoundEvent, 256> events_ {};
    std::atomic<unsigned> write_ {0}, read_ {0};
    std::atomic<bool> resetSounds_ {false};
    std::vector<i16> mixBuffer_;
    double clock_ = 0.0;
    std::atomic<uint64_t> cursor_ {0};
    double sampleRate_ = 48000.0;
    bool running_ = false;
};
}
