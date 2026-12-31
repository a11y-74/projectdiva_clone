#pragma once
#include "PlaySession.h"

namespace Comfy::PortableDsc
{
    // Preserve existing setting IDs. Slot 10 is platform-specific.
    struct OptionMenu {
        enum { Sound = 100, Display, Graphics, Visual, Mods, ModsList, SoundTheme = 20, FrameRate, AntiAliasing, Fullscreen };
        struct Page {
            int parent, count, ids[7];
            const char* title;
            int Index(int id) const {
                for (int i=0; i<count; ++i) if (ids[i]==id) return i;
                return 0;
            }
        };
        static Page For(int id) {
            static constexpr Page pages[] = {
                {-1, 6, {Sound, Display, Graphics, Visual, 1, Mods}, "Options"},
                {Sound, 5, {SoundTheme,3,4,5,6}, "Sound Config"},
#ifdef _WIN32
                {Display, 5, {FrameRate,9,11,10,Fullscreen}, "Display Config"},
#else
                {Display, 3, {FrameRate,9,11}, "Display Config"},
#endif
#ifdef __APPLE__
                {Graphics, 6, {7,8,0,2,10,AntiAliasing}, "Graphic Settings"},
#else
                {Graphics, 5, {7,8,0,2,AntiAliasing}, "Graphic Settings"},
#endif
                {Mods, 1, {ModsList}, "Mod Priority"}
            };
            for (const auto& p : pages)
                if (p.ids[p.Index(id)] == id) return p;
            return pages[0];
        }
        static int Move(int id, int dir) {
            const auto page = For(id);
            return page.ids[(page.Index(id)+page.count+dir)%page.count];
        }
        static bool Back(int& id) {
            const int parent = For(id).parent;
            if (parent < 0) return false;
            id = parent;
            return true;
        }
        static bool Direct(int id) { return id == Visual || id == 1; }
        static bool Group(int id) { return (id >= Sound && id <= Graphics) || id == Mods; }
        static bool Adjust(int& id, int dir, PauseSettings& settings) {
            switch (id) {
                case Sound: id = SoundTheme; break;
                case Display: id = FrameRate; break;
                case Graphics: id = 7; break;
                case Mods: id = ModsList; break;
                case Visual: settings.megaMix = !settings.megaMix; break;
                case SoundTheme: settings.soundTheme = (settings.soundTheme+dir+3)%3; break;
                case AntiAliasing: settings.antiAliasing=(settings.antiAliasing+dir+4)%4; break;
                case Fullscreen: settings.fullscreen=!settings.fullscreen; break;
                case FrameRate: {
                    constexpr int count=sizeof(settings.fpsOptions)/sizeof(int);
                    int i=0;
                    while(i<count && settings.fpsOptions[i]!=settings.fpsLimit) ++i;
                    settings.fpsLimit=settings.fpsOptions[(i+dir+count)%count];
                    break;
                }
                default: return false;
            }
            return true;
        }
    };
}
