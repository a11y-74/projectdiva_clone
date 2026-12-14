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
                else if (key == "bindL1")
                    out.pause.bindL1 = static_cast<TriggerBind>(std::clamp(iv, 0, static_cast<int>(TriggerBind::Count) - 1));
                else if (key == "bindR1")
                    out.pause.bindR1 = static_cast<TriggerBind>(std::clamp(iv, 0, static_cast<int>(TriggerBind::Count) - 1));
                else if (key == "bindL2")
                    out.pause.bindL2 = static_cast<TriggerBind>(std::clamp(iv, 0, static_cast<int>(TriggerBind::Count) - 1));
                else if (key == "bindR2")
                    out.pause.bindR2 = static_cast<TriggerBind>(std::clamp(iv, 0, static_cast<int>(TriggerBind::Count) - 1));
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
