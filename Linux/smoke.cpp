#include "Audio.h"
#include "Controls.h"
#include "Video.h"
#include "VorbisDecode.h"
#include "MobileStageVideo.h"
#include <cstdio>
#include <cstdlib>
#include <set>

using namespace Comfy;

static void check(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr,"Failed: %s (%s)\n",what,SDL_GetError());
    std::exit(1);
}

static void controls() {
    using namespace LinuxInput;
    std::set<int> ids;
    int expected=0;
    for (auto row : {std::array<SDL_Scancode,3>{SDL_SCANCODE_W,SDL_SCANCODE_I,SDL_SCANCODE_UP},
                     {SDL_SCANCODE_A,SDL_SCANCODE_J,SDL_SCANCODE_LEFT},
                     {SDL_SCANCODE_S,SDL_SCANCODE_K,SDL_SCANCODE_DOWN},
                     {SDL_SCANCODE_D,SDL_SCANCODE_L,SDL_SCANCODE_RIGHT}}) {
        for (auto key:row) {
            auto bind=keyboard(key);
            check(bind.note==expected && ids.insert(bind.id).second,"independent note keys");
        }
        ++expected;
    }
    check(keyboard(SDL_SCANCODE_Q).note==4 && keyboard(SDL_SCANCODE_O).note==5,"slides");
    check(button(SDL_CONTROLLER_BUTTON_A).id==40002 && button(SDL_CONTROLLER_BUTTON_A).menu==Confirm,
          "gamepad A");
    check(button(SDL_CONTROLLER_BUTTON_DPAD_LEFT).id==40005,"D-pad");
    Axes axes;
    int edges=0;
    for (int x:{0,18000,19000,9800,0})
        axes.change(SDL_CONTROLLER_AXIS_LEFTX,x,[&](Binding b,bool down) {
            check(b.note==5 && down==(edges==0),"stick direction");
            ++edges;
        });
    check(edges==2 && std::abs(inputTime(1.,100,80)-.98)<1e-6,"stick hysteresis and timestamps");
    check(keyboard(SDL_SCANCODE_S).id==106 && keyboard(SDL_SCANCODE_K).id==108 &&
          keyboard(SDL_SCANCODE_C).id==0,"Classic clusters and independent key releases");
    const int index=SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER,
                                             SDL_CONTROLLER_AXIS_MAX,SDL_CONTROLLER_BUTTON_MAX,0);
    check(index>=0 && SDL_IsGameController(index),"SDL virtual controller");
    auto* pad=SDL_GameControllerOpen(index);
    check(pad,"open controller");
    auto* joystick=SDL_GameControllerGetJoystick(pad);
    const auto instance=SDL_JoystickInstanceID(joystick);
    for (bool down:{true,false}) {
        SDL_JoystickSetVirtualButton(joystick,SDL_CONTROLLER_BUTTON_A,down);
        SDL_JoystickSetVirtualButton(joystick,SDL_CONTROLLER_BUTTON_DPAD_UP,down);
        SDL_JoystickSetVirtualAxis(joystick,SDL_CONTROLLER_AXIS_RIGHTX,down ? -22500 : 0);
        SDL_JoystickUpdate();
        std::set<int> changed;
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if ((event.type==SDL_CONTROLLERBUTTONDOWN || event.type==SDL_CONTROLLERBUTTONUP) &&
                event.cbutton.which==instance && (event.type==SDL_CONTROLLERBUTTONDOWN)==down)
                changed.insert(button(event.cbutton.button).id);
            if (event.type==SDL_CONTROLLERAXISMOTION && event.caxis.which==instance)
                axes.change(event.caxis.axis,event.caxis.value,[&](Binding b,bool state) {
                    if (state==down) changed.insert(b.id);
                });
        }
        check(changed.count(40002) && changed.count(40004) && changed.count(802),
              "simultaneous SDL face, D-pad and right stick input");
    }
    SDL_GameControllerClose(pad);
    check(SDL_JoystickDetachVirtual(index)==0,"disconnect controller");
    std::puts("Input passed");
}

static void audio() {
    using namespace LinuxAudio;
    Mixer mix;
    loadEffects(mix.effects,".");
    check(mix.effects.HasSource("se_ft_main_enter_01"),"WAV name");
    auto device=mix.open();
    check(device,"open audio");
    SDL_PauseAudioDevice(device,1);
    auto audible=[&] {
        int16_t samples[2048]{};
        Mixer::render(&mix,reinterpret_cast<Uint8*>(samples),sizeof(samples));
        for (auto s:samples) if (s>10 || s< -10) return true;
        return false;
    };
    menuSound(mix.effects,7,1.);
    check(audible(),"menu sound");
    mix.effects.StopAll();
    Background bg;
    for (auto scene:{Scene::Menu,Scene::Preview,Scene::Clear,Scene::Fail,Scene::Silent}) {
        bool heard=false;
        for (int i=0;i<300 && !heard;++i) {
            bg.update(mix,device,".",scene,0,scene==Scene::Preview?"tone.ogg":"",i*.01);
            heard=audible();
            if (scene==Scene::Silent) break;
            SDL_Delay(4);
        }
        check(heard==(scene!=Scene::Silent),"menu, preview or result transition");
        check(mix.frame==0,"background advanced chart clock");
    }
    check(IOS::DecodeOgg("tone.ogg",rate,mix.music,&mix.vocals),"gameplay Vorbis");
    mix.active=true;
    check(audible() && mix.frame==1024,"gameplay audio clock");
    mix.active=false;
    check(!audible() && mix.frame==1024,"pause");
    mix.active=true;
    SDL_PauseAudioDevice(device,0);
    SDL_Delay(250);
    SDL_CloseAudioDevice(device);
    check(mix.frame>1024,"SDL audio callback");
    std::puts("Audio passed");
}

static void video() {
    auto video=LinuxVideo::open("test.usm");
    check(bool(video),"open USM");
    video->Resume();
    for (double t:{0.,.6,0.}) {
        video->Seek(t);
        for (int i=0;i<500 && !video->Frame(t);++i) SDL_Delay(4);
        check(video->Ready() && !video->Failed(),"VP9 frame after seek");
        video->Draw(64,64,0);
        unsigned char pixel[4]{};
        glReadPixels(32,32,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
        const bool red=t==0.;
        check(pixel[red?0:2]>150 && pixel[1]<55 && pixel[red?2:0]<55,"USM seek color");
    }
    auto stage=Diva3D::CreateMobileStageVideo();
    check(stage->Open("test.usm"),"stage USM");
    GLuint fbo;
    glGenFramebuffers(1,&fbo);
    glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    unsigned char pixel[4]{};
    for (int i=0;i<300 && pixel[0]<150;++i) {
        auto tex=stage->Frame(i*.003);
        glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,tex,0);
        glReadPixels(0,0,1,1,GL_RGBA,GL_UNSIGNED_BYTE,pixel);
        SDL_Delay(4);
    }
    glDeleteFramebuffers(1,&fbo);
    check(pixel[0]>150 && pixel[1]<55 && pixel[2]<55,"stage test frame");
    std::puts("USM passed");
}

int main() {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS,"1");
    check(SDL_Init(SDL_INIT_VIDEO|SDL_INIT_AUDIO|SDL_INIT_GAMECONTROLLER)==0,"SDL init");
    controls();
    audio();
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK,SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION,3);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION,0);
    auto* window=SDL_CreateWindow("test",0,0,64,64,SDL_WINDOW_OPENGL|SDL_WINDOW_HIDDEN);
    check(window,"window");
    auto context=SDL_GL_CreateContext(window);
    check(context,"GLES");
    video();
    SDL_GL_DeleteContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
}
