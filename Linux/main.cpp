#include "GameRuntime.h"
#include "Audio.h"
#include "Controls.h"
#include "FileSystem_iOS.h"
#include "Video.h"
#include "PortableRenderSession.h"
#include "PortableSfxEngine.h"
#include "VorbisDecode.h"
#include <SDL2/SDL.h>
#include <filesystem>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>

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

namespace {
using namespace Comfy;
using namespace Comfy::IOS;
using namespace Comfy::LinuxAudio;
using namespace Comfy::LinuxInput;

int run(SDL_Window* window) {
    GameRuntime game;
    std::string error;
    if (!game.Initialize(ResolveAssetsRoot(), DocumentsPath(), error)) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,"Project Diva FT",error.c_str(),window);
        return 1;
    }
    Mixer mix;
    Background background;
    const auto assets = ResolveAssetsRoot();
    PortableDsc::DevRomSfxBank bank;
    bank.LoadFromDevRom(mix.effects);
    loadEffects(mix.effects, assets);
    std::vector<std::string> buttons, chains;
    for (auto& name : bank.buttonNames)
        if (mix.effects.HasSource(name) && (buttons.empty() || buttons.back()!=name))
            buttons.push_back(name);
    for (auto& chain : bank.chainSlideNames) chains.push_back(chain[0]);
    game.SetHitSoundNames(buttons);
    game.SetSlideNames(bank.slideNames, chains);
    std::array<int,3> soundIds{-1,-1,-1};
    mix.effects.SetVolumes(game.ButtonVolume(),game.SeVolume());
    auto device=mix.open();
    if (!device) {
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,"Audio output unavailable",SDL_GetError(),window);
        return 1;
    }
    GameOffsets offsets{};
    std::unique_ptr<LinuxVideo::Player> video;
    double chart=0;
    bool quit=false, fullscreen=false;
    auto uiSound=[&](int action) {
        SDL_LockAudioDevice(device);
        menuSound(mix.effects,action,SDL_GetTicks()/1000.);
        SDL_UnlockAudioDevice(device);
    };
    auto start=[&] {
        auto song=game.SelectedSong();
        if (song.chart.empty()) return;
        background.update(mix,device,assets,Scene::Silent,0,{},0);
        uiSound(1);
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
        if (!song.video.empty() && !game.WillPlay3DPv(song))
            video=LinuxVideo::open(song.video);
        game.SetExternalVideoActive(bool(video));
        if (video) {
            video->Seek(std::max(0.,offsets.movie));
            video->Resume();
        }
        game.EndLoading();
        game.Draw(false);
        SDL_LockAudioDevice(device);
        mix.music.swap(music); mix.vocals.swap(vocals);
        mix.frame=std::llround(offsets.song*rate);
        mix.active=true;
        SDL_UnlockAudioDevice(device);
        chart=0;
    };
    std::unique_ptr<SDL_GameController,decltype(&SDL_GameControllerClose)> pad(nullptr,SDL_GameControllerClose);
    auto findPad=[&] {
        for (int i=0; !pad && i<SDL_NumJoysticks(); ++i)
            if (SDL_IsGameController(i)) pad.reset(SDL_GameControllerOpen(i));
    };
    findPad();
    Axes axes;
    std::set<int> held;
    bool dragging=false;
    float dragX=0;
    auto releaseAll=[&] {
        for (int key:held) game.Release(key,chart);
        held.clear();
        game.Release(700,chart);
        dragging=false;
        axes={};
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
        const Uint32 ticks=SDL_GetTicks();
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            const double at=inputTime(chart,ticks,event.common.timestamp);
            auto handle=[&](Binding bind,bool down,bool pause=false) {
                if (!down) {
                    if (held.erase(bind.id)) game.Release(bind.id,at);
                    return;
                }
                if (!game.Playing()) {
                    if (bind.menu==None) return;
                    if (bind.menu==Confirm && game.Screen()==2) { start(); return; }
                    if (bind.menu==Back && game.Screen()==0) { quit=true; return; }
                    if (game.Screen()==0 && bind.menu!=Confirm) return;
                    uiSound(game.Screen()==0 ? 7 : bind.menu==Back ? 5 :
                            bind.menu==Confirm ? 4 : bind.menu==Left || bind.menu==Right ? 3 : 2);
                    game.MenuAction(bind.menu);
                } else if (game.Finished() || game.Paused()) {
                    if (pause && game.Paused() && bind.menu==Confirm) game.Resume();
                    else game.PlayMenuAction(bind.menu);
                } else if (pause) {
                    game.Pause();
                } else if (bind.note>=0 || bind.id>=40000) {
                    if (!held.insert(bind.id).second) return;
                    if (bind.trigger>=0) game.TriggerBindInput(bind.trigger,true,at);
                    else if (bind.id>=40000) game.Press(bind.id,0,at);
                    else if (bind.note>=4) game.Slide(bind.id,bind.note==5,at);
                    else game.Press(bind.id,1<<bind.note,at);
                }
            };
            switch (event.type) {
            case SDL_QUIT: quit=true; break;
            case SDL_WINDOWEVENT:
                if (event.window.event==SDL_WINDOWEVENT_FOCUS_LOST) {
                    releaseAll();
                    if (game.Playing()) game.Pause();
                }
                break;
            case SDL_AUDIODEVICEREMOVED:
                if (!event.adevice.iscapture && event.adevice.which==device) {
                    SDL_CloseAudioDevice(device);
                    device=mix.open();
                    if (!device) {
                        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR,"Audio disconnected",SDL_GetError(),window);
                        return 1;
                    }
                }
                break;
            case SDL_CONTROLLERDEVICEADDED: findPad(); break;
            case SDL_CONTROLLERDEVICEREMOVED:
                if (pad && !SDL_GameControllerGetAttached(pad.get())) {
                    releaseAll();
                    pad.reset();
                    findPad();
                }
                break;
            case SDL_CONTROLLERBUTTONDOWN: case SDL_CONTROLLERBUTTONUP:
                if (pad && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad.get()))==event.cbutton.which)
                    handle(button(event.cbutton.button),event.type==SDL_CONTROLLERBUTTONDOWN,
                           event.cbutton.button==SDL_CONTROLLER_BUTTON_START);
                break;
            case SDL_CONTROLLERAXISMOTION:
                if (pad && SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad.get()))==event.caxis.which)
                    axes.change(event.caxis.axis,event.caxis.value,handle);
                break;
            case SDL_MOUSEBUTTONDOWN: case SDL_MOUSEBUTTONUP: case SDL_MOUSEMOTION: {
                const bool motion=event.type==SDL_MOUSEMOTION;
                if (motion ? !dragging : event.button.button!=SDL_BUTTON_LEFT) break;
                int ww,wh; SDL_GetWindowSize(window,&ww,&wh);
                const auto vp=PortableDsc::AdaptiveViewport::FromFramebuffer(w,h);
                const float x=vp.left+(motion?event.motion.x:event.button.x)*vp.width()/std::max(ww,1);
                const float y=vp.top+(motion?event.motion.y:event.button.y)*vp.height()/std::max(wh,1);
                if (motion) {
                    if (!game.Playing() && game.IsModDragging()) {
                        game.MenuPointerMove(x, y);
                    } else if (game.Playing() && !game.Paused() && !game.Finished() && std::abs(x-dragX)>=40.f) {
                        game.Slide(700,x>dragX,at);
                        dragX=x;
                    }
                } else if (event.type==SDL_MOUSEBUTTONUP) {
                    if (!game.Playing() && game.IsModDragging()) {
                        game.MenuPointerUp();
                        uiSound(4);
                    } else {
                        game.Release(700,at);
                    }
                    dragging=false;
                } else if (game.Playing()) {
                    dragging=game.Touch(x,y,700,true,at)==2;
                    dragX=x;
                } else if (game.MenuPointerDown(x, y)) {
                    dragging=true;
                    uiSound(2);
                } else {
                    const int action=game.MenuTouch(x,y);
                    if (action==1) start();
                    else uiSound(action);
                }
                break;
            }
            case SDL_MOUSEWHEEL:
                if (!game.Playing() && event.wheel.y) {
                    game.MenuScroll(event.wheel.y*(event.wheel.direction==SDL_MOUSEWHEEL_FLIPPED?1:-1));
                    uiSound(2);
                }
                break;
            case SDL_KEYDOWN: case SDL_KEYUP: {
                const auto key=event.key.keysym.scancode;
                const bool down=event.type==SDL_KEYDOWN;
                const Binding bind=keyboard(key);
                if (event.key.repeat && ((game.Playing() && !game.Paused() && !game.Finished()) ||
                    bind.menu<Up || bind.menu>Right)) break;
                if (down && (key==SDL_SCANCODE_F11 ||
                    (key==SDL_SCANCODE_RETURN && (event.key.keysym.mod & KMOD_ALT)))) {
                    fullscreen=!fullscreen;
                    SDL_SetWindowFullscreen(window,fullscreen?SDL_WINDOW_FULLSCREEN_DESKTOP:0);
                } else if (down && key==SDL_SCANCODE_R && game.Finished()) game.Retry();
                else handle(bind,down,key==SDL_SCANCODE_ESCAPE || key==SDL_SCANCODE_SPACE);
                break;
            }
            }
        }
        // A retry can seek during input dispatch. Never judge the restarted
        // chart against the last audio timestamp of the previous song.
        auto commands=game.Commands();
        for (const auto& cmd:commands) {
            if (cmd.type==int(PortableDsc::SessionCommandType::SeekSong)) {
                chart=std::max(0.,cmd.time);
                held.clear();
                dragging=false;
            }
        }
        game.Update(chart,dt);
        if (game.ExitRequest()) {
            releaseAll();
            video.reset();
            game.Stop();
        }
        auto updates=game.Commands();
        commands.insert(commands.end(),updates.begin(),updates.end());
        if (video) {
            for (auto cmd:commands)
                if (cmd.type==int(PortableDsc::SessionCommandType::SeekMovie))
                    video->Seek(std::max(0.,cmd.time+offsets.movie));
            if (game.Paused() || game.Finished()) video->Pause();
            else video->Resume();
            if (video->Failed()) {
                SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,"%s",video->Error().c_str());
                video.reset();
                game.SetExternalVideoActive(false);
            }
        }
        auto events=game.TakeSoundEvents();
        PortableDsc::SoundEvent preview{};
        if (game.TakePreview(preview)) events.push_back(preview);
        Scene scene=Scene::Silent;
        if (game.Finished()) scene=game.ResultFailed()?Scene::Fail:Scene::Clear;
        else if (!game.Playing()) {
            if (game.Screen()==2) scene=Scene::Preview;
            else if (game.Screen()!=0 && game.Screen()!=4) scene=Scene::Menu;
        }
        background.update(mix,device,assets,scene,game.SoundTheme(),
                          scene==Scene::Preview?game.PreviewAudio():std::string{},now/freq);
        SDL_LockAudioDevice(device);
        const std::array<int,3> ids{game.HitSoundIndex(),game.SlideIndex(),game.ChainIndex()};
        if (soundIds!=ids) {
            soundIds=ids;
            const auto& fx=mix.effects;
            mix.effects.SetResolvedNames(
                size_t(ids[0])<buttons.size()?buttons[ids[0]]:fx.ButtonName(),
                size_t(ids[1])<bank.slideNames.size() && !bank.slideNames[ids[1]].empty()
                    ?bank.slideNames[ids[1]]:fx.SlideName(),
                size_t(ids[2])<chains.size() && !chains[ids[2]].empty()
                    ?bank.chainSlideNames[ids[2]]:fx.ChainNames(),fx.TouchNames());
        }
        for (auto cmd:commands) {
            if (cmd.type==int(PortableDsc::SessionCommandType::SeekSong))
                mix.frame=std::llround((cmd.time+offsets.song)*rate);
        }
        mix.active=game.Playing() && !game.Paused() && !game.Finished();
        mix.sing=game.VocalsActive();
        mix.effects.SetVolumes(game.ButtonVolume(),game.SeVolume());
        for (auto& e:events) mix.effects.Handle(e,now/freq);
        SDL_UnlockAudioDevice(device);
        bool visible=false;
        if (video && game.Playing() && !game.Finished()) {
            const double seconds=chart-game.TimingOffsetSeconds()+offsets.movie;
            if (seconds>=0 && video->Frame(seconds)) {
                glClearColor(0,0,0,1);
                glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
                video->Draw(w,h,game.VideoScaling());
                glActiveTexture(GL_TEXTURE0);
                visible=true;
            }
        }
        game.Draw(!visible && !game.Using3DPv());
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
    if (SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO|SDL_INIT_GAMECONTROLLER)) {
        std::fprintf(stderr,"%s\n",SDL_GetError());
        return 1;
    }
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
