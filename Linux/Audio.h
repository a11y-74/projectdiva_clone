#pragma once
#include "ButtonAudio.h"
#include "MenuMusic.h"
#include <SDL2/SDL.h>
#include <future>

namespace Comfy::LinuxAudio {
constexpr int rate = PortableDsc::MenuMusic::OutputSampleRate;

enum class Scene { Silent, Menu, Preview, Clear, Fail };

struct Track {
    PortableDsc::MenuMusic bgm;
    std::vector<float> preview;
    size_t cursor = 0;

    void mix(float* stereo, size_t frames);
};

struct Mixer {
    std::vector<float> music, vocals;
    PortableDsc::ButtonAudio effects;
    int64_t frame = 0;
    bool active = false, sing = true;
    Track background;

    SDL_AudioDeviceID open();
    static void render(void* ptr, Uint8* bytes, int length);
};

void loadEffects(PortableDsc::ButtonAudio& effects, const std::string& root);
void menuSound(PortableDsc::ButtonAudio& effects, int action, double now);

// A single background job decodes the latest selection outside the audio lock.
class Background {
    std::string requested, decoding;
    std::future<Track> job;
    double due = 0;
    bool pending = false;
public:
    void update(Mixer& mixer, SDL_AudioDeviceID device, const std::string& root,
                Scene scene, int theme, const std::string& preview, double now);
};
}
