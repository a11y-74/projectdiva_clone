#include "Audio.h"
#include "VorbisDecode.h"
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>

namespace Comfy::LinuxAudio {
namespace fs = std::filesystem;

SDL_AudioDeviceID Mixer::open() {
    SDL_AudioSpec spec{};
    spec.freq = rate;
    spec.format = AUDIO_S16SYS;
    spec.channels = 2;
    spec.samples = 512;
    spec.callback = render;
    spec.userdata = this;
    // SDL converts from the callback format to the device format when needed.
    auto device = SDL_OpenAudioDevice(nullptr, 0, &spec, nullptr, 0);
    if (device) SDL_PauseAudioDevice(device, 0);
    else SDL_LogError(SDL_LOG_CATEGORY_AUDIO, "Cannot open audio output: %s", SDL_GetError());
    return device;
}

void Track::mix(float* stereo, size_t frames) {
    if (preview.empty()) {
        bgm.Mix(stereo, frames);
        return;
    }
    for (size_t i = 0; i < frames * 2; ++i) {
        stereo[i] += preview[cursor++] * 0.55f;
        if (cursor == preview.size()) cursor = 0;
    }
}

void Mixer::render(void* ptr, Uint8* bytes, int length) {
    auto& m = *static_cast<Mixer*>(ptr);
    auto* pcm = reinterpret_cast<int16_t*>(bytes);
    const size_t count = length / 4;
    m.effects.Mix(pcm, count, rate);
    if (!m.active && !m.background.bgm.Playing() && m.background.preview.empty()) return;
    for (size_t pos = 0; pos < count; pos += 512) {
        const size_t frames = std::min<size_t>(512, count - pos);
        float samples[1024]{};
        if (!m.active) {
            m.background.mix(samples, frames);
        } else {
            for (size_t i = 0; i < frames; ++i, ++m.frame) {
                if (m.frame < 0 || size_t(m.frame) >= m.music.size()/2) continue;
                for (int c = 0; c < 2; ++c) {
                    const size_t j = 2*m.frame+c;
                    samples[2*i+c] = m.music[j] + (m.sing && j < m.vocals.size() ? m.vocals[j] : 0.f);
                }
            }
        }
        for (size_t i = 0; i < frames*2; ++i) {
            auto& out = pcm[2*pos+i];
            out = int16_t(std::clamp(out + samples[i]*30000.f, -32768.f, 32767.f));
        }
    }
}

void loadEffects(PortableDsc::ButtonAudio& effects, const std::string& root) {
    for (const auto* dir : {"sfx", "menu_sfx"}) {
        std::error_code ec;
        fs::directory_iterator it(fs::path(root)/dir, ec);
        for (; !ec && it != fs::directory_iterator{}; it.increment(ec)) {
            const auto& path = it->path();
            if (SDL_strcasecmp(path.extension().c_str(), ".wav") || !it->is_regular_file(ec)) continue;
            auto name = path.stem().string();
            if (name.size() > 4 && name.compare(name.size()-4, 4, " (1)") == 0)
                name.resize(name.size()-4);
            if (effects.HasSource(name) && name != "se_ft_game_chance_success_01") continue;
            std::ifstream input(path, std::ios::binary | std::ios::ate);
            const auto size = input.tellg();
            if (size <= 0 || size > 32*1024*1024) continue;
            std::vector<uint8_t> data(static_cast<size_t>(size));
            input.seekg(0);
            if (input.read(reinterpret_cast<char*>(data.data()), size))
                effects.LoadWav(name, data.data(), data.size(), 1.f);
        }
    }
}

void menuSound(PortableDsc::ButtonAudio& effects, int action, double now) {
    const char* name;
    switch (action) {
    case 1: name = "se_ft_music_selector_enter_01"; break;
    case 2: case 6: name = "se_ft_music_selector_select_01"; break;
    case 3: name = "se_ft_music_selector_difficulty_change_01"; break;
    case 4: case 9: name = "se_ft_sys_select_01"; break;
    case 5: name = "se_ft_sys_cansel_01"; break;
    case 7: name = "se_ft_main_enter_01"; break;
    default: return;
    }
    PortableDsc::SoundEvent event{};
    event.type = PortableDsc::SoundEventType::OneShot;
    event.oneShotName = effects.HasSource(name) ? name : "se_ft_sys_select_01";
    effects.Handle(event, now);
}

static Track decode(const std::string& root, Scene scene, int theme, const std::string& preview) {
    Track track;
    if (scene == Scene::Preview) {
        if (!IOS::DecodeOggWindow(preview, rate, 30., 12., track.preview))
            SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "Cannot decode preview: %s", preview.c_str());
        return track;
    }
    const bool menu = scene == Scene::Menu;
    auto load = [&](const char* filename) {
        return track.bgm.Load(root + "/" + filename) ||
               track.bgm.Load(root + "/dev_rom/sound/bgm/" + filename);
    };
    if (theme == 1) load(menu ? "music/ironia.mp3" : "music/shine.mp3");
    if (theme == 2) load(menu ? "music/deadheat.mp3" : "music/doitagain.mp3");
    if (!track.bgm.Loaded()) {
        if (menu) {
            if (!load("menu_vox.mp3")) load("menu_vox_ipad.mp3");
        } else if (scene != Scene::Fail || !load("result_fail_bgm.mp3")) {
            load("result_bgm.mp3");
        }
    }
    if (!track.bgm.Loaded()) SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "Missing music in %s", root.c_str());
    track.bgm.SetGain(menu ? 0.42f : 0.55f);
    track.bgm.Play();
    return track;
}

void Background::update(Mixer& mixer, SDL_AudioDeviceID device, const std::string& root,
                        Scene scene, int theme, const std::string& preview, double now) {
    const auto key = scene == Scene::Silent ? std::string{} :
        scene == Scene::Preview ? preview : std::to_string(int(scene)) + "/" + std::to_string(theme);
    auto install = [&](Track track) {
        SDL_LockAudioDevice(device);
        std::swap(mixer.background, track);
        SDL_UnlockAudioDevice(device);
    };
    if (key != requested) {
        requested = key;
        install({});
        pending = !key.empty();
        due = now + (scene == Scene::Preview ? 0.18 : 0.);
    }
    if (job.valid()) {
        if (job.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        auto track = job.get();
        if (decoding == requested) {
            install(std::move(track));
            pending = false;
        }
    }
    if (pending && now >= due) {
        decoding = requested;
        pending = false;
        job = std::async(std::launch::async, decode, root, scene, theme, preview);
    }
}
}
