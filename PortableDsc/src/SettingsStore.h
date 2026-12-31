#pragma once
#include "PlaySession.h"
#include "GameTheme.h"
#include "PortablePath.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

namespace Comfy::PortableDsc
{
    struct PersistedSettings
    {
        UiLanguage language = UiLanguage::English;
        Studio::Editor::GameTheme theme = Studio::Editor::GameTheme::PS4FutureTone;
        PauseSettings pause {};
        bool autoplay = false;
        bool noFail = false;
        bool enable3d = true;
        i32 quality3d = 1;
        i32 textureQuality = 1; // 0=Low(512), 1=Medium(1024), 2=High(2048), 3=Max(4096)
        i32 renderHeight = -1; // -1 = quality preset, 0 = native, >0 = fixed height
        i32 videoScaling = 1;  // 0 = Fit (16:9), 1 = Fill proportionally, 2 = Stretch
        bool captureSafeAudio = true;
    };

    class SettingsStore
    {
    public:
        explicit SettingsStore(std::string filePath = {}) : path(std::move(filePath)) {}

        void SetPath(std::string filePath)
        {
            path = std::move(filePath);
        }

        const std::string& Path() const { return path; }

        bool Load(PersistedSettings& out) const
        {
            if (path.empty()) return false;
            std::ifstream in(PathFromUtf8(path), std::ios::binary);
            if (!in) return false;
            std::string line;
            bool any = false;
            while (std::getline(in, line))
            {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                const auto eq = line.find('=');
                if (eq == std::string::npos || eq == 0) continue;
                const std::string_view key(line.data(), eq);
                const std::string val = line.substr(eq + 1);
                const int iv = std::atoi(val.c_str());
                if (key == "language")
                    out.language = static_cast<UiLanguage>(std::clamp(iv, 0, 2));
                else if (key == "theme")
                    out.theme = static_cast<Studio::Editor::GameTheme>(std::clamp(iv, 0, 2));
                else if (key == "bgmVolume")
                    out.pause.bgmVolume = std::clamp(iv, 0, 100);
                else if (key == "buttonVolume")
                    out.pause.buttonVolume = std::clamp(iv, 0, 100);
                else if (key == "seVolume")
                    out.pause.seVolume = std::clamp(iv, 0, 100);
                else if (key == "vibration")
                    out.pause.vibration = (iv != 0);
                else if (key == "controllerSpeaker")
                    out.pause.controllerSpeaker = (iv != 0);
                else if (key == "tapMode")
                    out.pause.tapMode = (iv != 0);
                else if (key == "classicControls")
                    out.pause.classicControls = (iv != 0);
                else if (key == "tapPadOpacity")
                    out.pause.tapPadOpacity = std::clamp(iv, 0, 100);
                else if (key == "timingCommonMs")
                    out.pause.timingCommonMs = std::clamp(iv, -50, 50);
                else if (key == "noteIconStyle")
                    out.pause.noteIconStyle = static_cast<NoteIconStyle>(std::clamp(iv, 0, 3));
                else if (key == "hitSoundIndex")
                    out.pause.hitSoundIndex = std::max(0, iv);
                else if (key == "slideSoundIndex")
                    out.pause.slideSoundIndex = std::max(0, iv);
                else if (key == "chainSlideSoundIndex")
                    out.pause.chainSlideSoundIndex = std::max(0, iv);
                else if (key == "autoplay")
                    out.autoplay = (iv != 0);
                else if (key == "noFail")
                    out.noFail = (iv != 0);
                else if (key.size()==10 && key.substr(0,9)=="padButton" && key[9]>='0' && key[9]<='7')
                    out.pause.padButtons[key[9]-'0'] = static_cast<TriggerBind>(std::clamp(iv,0,static_cast<int>(TriggerBind::Count)-1));
                else if (key == "bindL1")
                    out.pause.bindL1 = static_cast<TriggerBind>(std::clamp(iv, 0, static_cast<int>(TriggerBind::Count) - 1));
                else if (key == "bindR1")
                    out.pause.bindR1 = static_cast<TriggerBind>(std::clamp(iv, 0, static_cast<int>(TriggerBind::Count) - 1));
                else if (key == "bindL2")
                    out.pause.bindL2 = static_cast<TriggerBind>(std::clamp(iv, 0, static_cast<int>(TriggerBind::Count) - 1));
                else if (key == "bindR2")
                    out.pause.bindR2 = static_cast<TriggerBind>(std::clamp(iv, 0, static_cast<int>(TriggerBind::Count) - 1));
                else if (key == "enable3d")
                    out.enable3d = (iv != 0);
                else if (key == "quality3d")
                    out.quality3d = std::clamp(iv, 0, 2);
                else if (key == "textureQuality")
                    out.textureQuality = std::clamp(iv, 0, 3);
                else if (key == "renderHeight")
                    out.renderHeight = std::clamp(iv, -1, 2160);
                else if (key == "soundTheme") out.pause.soundTheme = std::clamp(iv, 0, 2);
                else if (key == "playStyle") out.pause.playStyle = static_cast<PlayStyleMode>(std::clamp(iv, 0, 2));
                else if (key == "megaMix") out.pause.megaMix = iv == 1;
                else if (key == "fpsLimit")
                    {
                    for(int limit:PauseSettings::fpsOptions) if(limit==iv) out.pause.fpsLimit=limit;
                }
                else if (key=="antiAliasing") out.pause.antiAliasing=std::clamp(iv,0,3);
                else if (key=="fullscreen") out.pause.fullscreen=iv!=0;
                else if (key == "videoScaling")
                    out.videoScaling = std::clamp(iv, 0, 2);
                else if (key == "captureSafeAudio")
                    out.captureSafeAudio = (iv != 0);
                else
                    continue;
                any = true;
            }
            out.pause.language = out.language;
            return any;
        }

        void Save(const PersistedSettings& s) const
        {
            if (path.empty()) return;
            std::error_code ec;
            const auto target = PathFromUtf8(path);
            if (target.has_parent_path())
                std::filesystem::create_directories(target.parent_path(), ec);
            const auto tmp = PathFromUtf8(path + ".tmp");
            {
                std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
                if (!out) return;
                out << "language=" << static_cast<int>(s.language) << "\n"
                    << "theme=" << static_cast<int>(s.theme) << "\n"
                    << "bgmVolume=" << s.pause.bgmVolume << "\n"
                    << "buttonVolume=" << s.pause.buttonVolume << "\n"
                    << "seVolume=" << s.pause.seVolume << "\n"
                    << "vibration=" << (s.pause.vibration ? 1 : 0) << "\n"
                    << "controllerSpeaker=" << (s.pause.controllerSpeaker ? 1 : 0) << "\n"
                    << "tapMode=" << (s.pause.tapMode ? 1 : 0) << "\n"
                    << "classicControls=" << (s.pause.classicControls ? 1 : 0) << "\n"
                    << "tapPadOpacity=" << s.pause.tapPadOpacity << "\n"
                    << "timingCommonMs=" << s.pause.timingCommonMs << "\n"
                    << "noteIconStyle=" << static_cast<int>(s.pause.noteIconStyle) << "\n"
                    << "hitSoundIndex=" << s.pause.hitSoundIndex << "\n"
                    << "slideSoundIndex=" << s.pause.slideSoundIndex << "\n"
                    << "chainSlideSoundIndex=" << s.pause.chainSlideSoundIndex << "\n"
                    << "autoplay=" << (s.autoplay ? 1 : 0) << "\n"
                    << "noFail=" << (s.noFail ? 1 : 0) << "\n"
                    << "bindL1=" << static_cast<int>(s.pause.bindL1) << "\n"
                    << "bindR1=" << static_cast<int>(s.pause.bindR1) << "\n"
                    << "bindL2=" << static_cast<int>(s.pause.bindL2) << "\n"
                    << "bindR2=" << static_cast<int>(s.pause.bindR2) << "\n";
                for (int i=0;i<8;i++)
                    out << "padButton" << i << "=" << static_cast<int>(s.pause.padButtons[i]) << "\n";
                out
                    << "enable3d=" << (s.enable3d ? 1 : 0) << "\n"
                    << "quality3d=" << std::clamp(s.quality3d, 0, 2) << "\n"
                    << "textureQuality=" << std::clamp(s.textureQuality, 0, 3) << "\n"
                    << "renderHeight=" << s.renderHeight << "\n"
                    << "soundTheme=" << s.pause.soundTheme << "\n"
                    << "playStyle=" << static_cast<int>(s.pause.playStyle) << "\n"
                    << "megaMix=" << int(s.pause.megaMix) << "\n"
                    << "antiAliasing=" << s.pause.antiAliasing << "\n"
                    << "fullscreen=" << int(s.pause.fullscreen) << "\n"
                    << "fpsLimit=" << s.pause.fpsLimit << "\n"
                    << "videoScaling=" << std::clamp(s.videoScaling, 0, 2) << "\n"
                    << "captureSafeAudio=" << (s.captureSafeAudio ? 1 : 0) << "\n";
                out.flush();
                if (!out.good()) return;
            }
            std::filesystem::rename(tmp, target, ec);
            if (ec)
            {
                std::filesystem::remove(target, ec);
                ec.clear();
                std::filesystem::rename(tmp, target, ec);
            }
        }

    private:
        std::string path;
    };
}
