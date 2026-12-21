#include "GameRuntime.h"
#include "FileSystem_iOS.h"
#include "MobileStageVideo.h"
#include "PortableRenderSession.h"
#include "PortableSfxEngine.h"
#include "VorbisDecode.h"
#include <SDL2/SDL.h>
#include <filesystem>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace fs = std::filesystem;
namespace Comfy::IOS {
std::string DocumentsPath() { return fs::current_path().string(); }
std::string ResolveAssetsRoot() { return DocumentsPath() + "/assets"; }
bool PrepareDocuments() {
    fs::create_directories("mods");
    fs::create_directories("assets");
    return true;
}
bool HasRequiredAssets(const std::string& root) {
    return fs::is_regular_file(root + "/dev_rom/fontmap.farc");
}
std::string MissingAssetsMessage() { return "Extract ProjectDivaFT_Assets.zip into " + ResolveAssetsRoot(); }
}
namespace Comfy::Diva3D {
struct NoVideo final : MobileStageVideo {
    bool Open(const std::string&) override { return false; }
    unsigned Frame(double) override { return 0; }
};
std::unique_ptr<MobileStageVideo> CreateMobileStageVideo() { return std::make_unique<NoVideo>(); }
}

namespace {
using namespace Comfy;
using namespace Comfy::IOS;
constexpr int rate = 48000;
struct Mixer {
    std::vector<float> music, vocals;
    PortableDsc::ButtonAudio effects;
    int64_t frame = 0;
    bool active = false, sing = true;
    static void render(void* ptr, Uint8* bytes, int length) {
        auto& m = *static_cast<Mixer*>(ptr);
        auto* pcm = reinterpret_cast<int16_t*>(bytes);
        const int count = length / 4;
        std::fill_n(pcm, count * 2, 0);
        m.effects.Mix(pcm, count, rate);
        if (!m.active) return;
        for (int i = 0; i < count; ++i, ++m.frame) {
            if (m.frame < 0 || size_t(m.frame) >= m.music.size()/2) continue;
            for (int c = 0; c < 2; ++c) {
                const size_t j = 2*m.frame+c;
                float v = m.music[j] + (m.sing && j < m.vocals.size() ? m.vocals[j] : 0.f);
                pcm[2*i+c] = int16_t(std::clamp(pcm[2*i+c]+v*30000.f,-32768.f,32767.f));
            }
        }
    }
};

int run(SDL_Window* window) {
    GameRuntime game;
    std::string error;
    if (!game.Initialize(ResolveAssetsRoot(), DocumentsPath(), error)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,"Project Diva FT",error.c_str(),window);
        return 1;
    }
    Mixer mix;
    PortableDsc::DevRomSfxBank bank;
    bank.LoadFromDevRom(mix.effects);
    game.SetHitSoundNames(bank.buttonNames);
    SDL_AudioSpec spec{};
    spec.freq=rate; spec.format=AUDIO_S16SYS; spec.channels=2; spec.samples=512;
    spec.callback=Mixer::render; spec.userdata=&mix;
    auto device=SDL_OpenAudioDevice(nullptr,0,&spec,nullptr,0);
    if (!device) { std::fprintf(stderr,"%s\n",SDL_GetError()); return 1; }
    SDL_PauseAudioDevice(device,0);
    GameOffsets offsets{};
    double chart=0;
    bool quit=false, fullscreen=false;
    auto start=[&] {
        auto song=game.SelectedSong();
        if (song.chart.empty()) return;
        game.SetLoading();
        game.Draw(true);
        SDL_GL_SwapWindow(window);
        std::vector<float> music,vocals;
        error.clear();
        if (!game.Start(song,offsets,error) || !DecodeOgg(song.audio,rate,music,&vocals)) {
            game.Stop();
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,"Cannot play song",
                error.empty() ? song.audio.c_str() : error.c_str(),window);
            return;
        }
        game.SetSongAudioDuration(std::max(0.,music.size()/(2.*rate)-offsets.song));
        game.EndLoading();
        game.Draw(false);
        SDL_LockAudioDevice(device);
        mix.music.swap(music); mix.vocals.swap(vocals);
        mix.frame=std::llround(offsets.song*rate);
        mix.active=true;
        SDL_UnlockAudioDevice(device);
        chart=0;
    };
    auto last=SDL_GetPerformanceCounter();
    const double freq=SDL_GetPerformanceFrequency();
    int w=0,h=0;
    while (!quit) {
        auto now=SDL_GetPerformanceCounter();
        double dt=std::min(.1,(now-last)/freq);
        last=now;
        int width,height;
        SDL_GL_GetDrawableSize(window,&width,&height);
        if (width>0 && height>0 && (width!=w || height!=h)) {
            w=width; h=height; game.Resize(w,h);
        }
        SDL_LockAudioDevice(device);
        if (game.Playing()) chart=std::max(0.,double(mix.frame)/rate-offsets.song+game.TimingOffsetSeconds());
        SDL_UnlockAudioDevice(device);
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type==SDL_QUIT) quit=true;
            if (event.type==SDL_MOUSEBUTTONDOWN || event.type==SDL_MOUSEBUTTONUP) {
                int ww,wh; SDL_GetWindowSize(window,&ww,&wh);
                auto vp=PortableDsc::AdaptiveViewport::FromFramebuffer(ww,wh);
                float x=vp.left+event.button.x*vp.width()/std::max(ww,1);
                float y=vp.top+event.button.y*vp.height()/std::max(wh,1);
                bool down=event.type==SDL_MOUSEBUTTONDOWN;
                if (game.Playing()) game.Touch(x,y,700,down,chart);
                else if (down && game.MenuTouch(x,y)==1) start();
            }
            if (event.type==SDL_MOUSEWHEEL && !game.Playing()) game.MenuScroll(-event.wheel.y);
            if (event.type!=SDL_KEYDOWN && event.type!=SDL_KEYUP) continue;
            if (event.key.repeat) continue;
            auto key=event.key.keysym.sym;
            bool down=event.type==SDL_KEYDOWN;
            if (key==SDLK_F11 && down) {
                fullscreen=!fullscreen;
                SDL_SetWindowFullscreen(window,fullscreen?SDL_WINDOW_FULLSCREEN_DESKTOP:0);
            } else if (game.Playing()) {
                if (key==SDLK_ESCAPE && down) {
                    if (game.Finished()) game.Stop();
                    else if (game.Paused()) game.Resume();
                    else game.Pause();
                } else if (key==SDLK_r && down && game.Finished()) game.Retry();
                else {
                    const int keys[]={SDLK_d,SDLK_f,SDLK_j,SDLK_k,SDLK_s,SDLK_l};
                    for(int i=0;i<6;++i) if(key==keys[i]) {
                        if (!down) game.Release(i+1,chart);
                        else if (i>=4) game.Slide(i+1,i==5,chart);
                        else game.Press(i+1,1<<i,chart);
                    }
                }
            } else if (down) {
                if (key==SDLK_RETURN && game.Screen()==2) start();
                else if (key==SDLK_ESCAPE && game.Screen()==0) quit=true;
                else {
                    const int keys[]={SDLK_UP,SDLK_DOWN,SDLK_LEFT,SDLK_RIGHT,SDLK_RETURN,SDLK_ESCAPE,SDLK_t};
                    for(int i=0;i<7;++i) if(key==keys[i]) game.MenuAction(i);
                }
            }
        }
        game.Update(chart,dt);
        if (game.ExitRequest()) game.Stop();
        auto commands=game.Commands();
        auto events=game.TakeSoundEvents();
        SDL_LockAudioDevice(device);
        for (auto cmd:commands) {
            if (cmd.type==2) mix.frame=std::llround((cmd.time+offsets.song)*rate);
            if (cmd.type==1) mix.active=cmd.flag;
        }
        mix.active=game.Playing() && !game.Paused() && !game.Finished();
        mix.sing=game.VocalsActive();
        mix.effects.SetVolumes(game.ButtonVolume(),game.SeVolume());
        for (auto& e:events) mix.effects.Handle(e,now/freq);
        SDL_UnlockAudioDevice(device);
        game.Draw(!game.Playing() || !game.Using3DPv());
        SDL_GL_SwapWindow(window);
        if (int cap=game.FpsLimit(); cap>0) {
            double remaining=1./cap-(SDL_GetPerformanceCounter()-now)/freq;
            if(remaining>.001) SDL_Delay(Uint32(remaining*1000));
        }
    }
    SDL_CloseAudioDevice(device);
    return 0;
}
}

int main(int argc,char** argv) {
    if (argc>1 && std::string(argv[1])=="--version") {
        std::puts("Project Diva FT Linux x86_64"); return 0;
    }
    fs::current_path(fs::canonical("/proc/self/exe").parent_path());
    if (SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO)) return 1;
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,0);
    auto* window=SDL_CreateWindow("Project Diva FT",SDL_WINDOWPOS_CENTERED,SDL_WINDOWPOS_CENTERED,
        1280,720,SDL_WINDOW_OPENGL|SDL_WINDOW_RESIZABLE);
    auto context=window ? SDL_GL_CreateContext(window) : nullptr;
    if (!context) { std::fprintf(stderr,"%s\n",SDL_GetError()); return 1; }
    SDL_GL_SetSwapInterval(0);
    int status=run(window);
    SDL_GL_DeleteContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return status;
}
