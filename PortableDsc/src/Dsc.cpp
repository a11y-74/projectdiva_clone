#include "Dsc.h"
#include "Misc/UTF8.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

namespace Comfy::PortableDsc
{
    namespace
    {
        u32 ReadLE32(const u8* p)
        {
            return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24);
        }

        float ReadLEFloat(const u8* p)
        {
            const u32 bits = ReadLE32(p);
            float v = 0.0f;
            std::memcpy(&v, &bits, sizeof(v));
            return v;
        }

        // Official Project DIVA PPD (KHCmaster/PPD PPDReader.cs) binary chart parser -> native DSC Chart!
        bool ParsePpd(const u8* bytes, std::size_t size, Chart& out, std::string& error)
        {
            struct PpdMark { float time, x, y, rot, endTime; u8 type; bool hold; };
            std::vector<PpdMark> marks;
            std::size_t offset = 3; // skip "PPD"
            while (offset + 4 <= size)
            {
                const float time = ReadLEFloat(bytes + offset);
                offset += 4;
                if (std::isnan(time)) break; // XML parameter section begins after NaN sentinel
                if (offset + 13 > size) break;
                const float x = ReadLEFloat(bytes + offset); offset += 4;
                const float y = ReadLEFloat(bytes + offset); offset += 4;
                const float rot = ReadLEFloat(bytes + offset); offset += 4;
                u8 rawType = bytes[offset++];
                const bool withId = rawType >= 40;
                if (withId) rawType = static_cast<u8>(rawType - 40);
                const bool isEx = rawType >= 20;
                if (isEx) rawType = static_cast<u8>(rawType - 20);
                float endTime = 0.0f;
                if (isEx)
                {
                    if (offset + 4 > size) break;
                    endTime = ReadLEFloat(bytes + offset);
                    offset += 4;
                }
                if (withId)
                {
                    if (offset + 4 > size) break;
                    offset += 4;
                }
                if (!std::isfinite(time) || time < 0.0f || rawType > 9) continue;
                marks.push_back({ time, x, y, rot, endTime, rawType, isEx && endTime > time + 0.05f });
            }
            if (marks.empty())
            {
                error = "PPD chart contains no playable notes";
                return false;
            }
            std::stable_sort(marks.begin(), marks.end(), [](const PpdMark& a, const PpdMark& b) {
                return a.time < b.time;
            });

            Chart parsed;
            parsed.version = 0x15021718u;
            constexpr double kFlySec = 1.0;
            const double preDelay = (marks.front().time < 1.0f) ? 1.5 : 0.0;

            auto emitTime = [&](double sec) {
                PVCommand c(PVCommandType::Time);
                c.Param[0] = static_cast<u32>(std::max<i64>(0, static_cast<i64>(std::llround(sec * 100000.0))));
                parsed.commands.push_back(c);
            };
            {
                emitTime(0.0);
                PVCommand ft(PVCommandType::TargetFlyingTime);
                ft.Param[0] = 1000u; // 1.0s flying time (240 BPM / 4-beat)
                parsed.commands.push_back(ft);
                if (preDelay > 0.0) emitTime(preDelay);
                parsed.commands.emplace_back(PVCommandType::MusicPlay);
                parsed.commands.emplace_back(PVCommandType::MoviePlay);
            }

            using T = PVCommandLayout::TargetType;
            double maxEnd = 0.0;
            for (const auto& m : marks)
            {
                T tType = T::Triangle;
                switch (m.type)
                {
                case 0: case 4: tType = m.hold ? T::SquareHold : T::Square; break;
                case 1: case 5: tType = m.hold ? T::CrossHold : T::Cross; break;
                case 2: case 6: tType = m.hold ? T::CircleHold : T::Circle; break;
                case 3: case 7: tType = m.hold ? T::TriangleHold : T::Triangle; break;
                case 8: tType = T::SlideR; break;
                case 9: tType = T::SlideL; break;
                default: continue;
                }
                const double hitSec = static_cast<double>(m.time) + preDelay;
                const double spawnSec = std::max(0.0, hitSec - kFlySec);
                maxEnd = std::max(maxEnd, std::max(hitSec, static_cast<double>(m.endTime) + preDelay));

                // Map PPD 800x450 canvas -> Future Tone 1920x1080 (x2.4) in 1/250th target units
                const float ftX = std::clamp(m.x, 24.0f, 776.0f) * 2.4f;
                const float ftY = std::clamp(m.y, 24.0f, 426.0f) * 2.4f;
                float deg = m.rot * (180.0f / 3.14159265f) - 90.0f;
                while (deg > 180.0f) deg -= 360.0f;
                while (deg < -180.0f) deg += 360.0f;

                emitTime(spawnSec);
                PVCommand cmd(PVCommandType::Target);
                decltype(Note::target) td {};
                td.Type = tType;
                td.PositionX = static_cast<i32>(std::lround(ftX * 250.0f));
                td.PositionY = static_cast<i32>(std::lround(ftY * 250.0f));
                td.Angle = static_cast<i32>(std::lround(deg * 1000.0f));
                td.Distance = 300000; // 1200 px
                td.Amplitude = 500;
                td.Frequency = 2;
                std::memcpy(cmd.Param.data(), &td, sizeof(td));
                parsed.commands.push_back(cmd);

                Note note {};
                note.targetSeconds = spawnSec;
                note.buttonSeconds = hitSec;
                note.flyingMilliseconds = 1000;
                note.target = td;
                parsed.notes.push_back(note);
            }
            emitTime(maxEnd + 3.0);
            parsed.commands.emplace_back(PVCommandType::PVEnd);
            out = std::move(parsed);
            return true;
        }
    }

    bool Parse(const u8* bytes, std::size_t size, Chart& out, std::string& error)
    {
        error.clear();
        if (bytes && size >= 3 && bytes[0] == 'P' && bytes[1] == 'P' && bytes[2] == 'D')
            return ParsePpd(bytes, size, out, error);
        if (!bytes || size < 4 || size % 4 != 0)
        {
            error = "DSC must contain a 4-byte version and whole 32-bit words";
            return false;
        }
        Chart parsed;
        parsed.version = ReadLE32(bytes);
        std::size_t offset = 4;
        double currentTime = 0.0;
        double flyingTime = 1.0; // PVScriptUtil.cpp:35
        while (offset < size)
        {
            const u32 id = ReadLE32(bytes + offset);
            if (id >= static_cast<u32>(PVCommandType::Count))
            {
                error = "Unknown DSC command at byte offset " + std::to_string(offset) + ": " + std::to_string(id);
                return false;
            }
            const auto type = static_cast<PVCommandType>(id);
            const std::size_t params = GetPVCommandParamCount(type);
            if (params > (size - offset - 4) / 4)
            {
                error = "Truncated DSC command at byte offset " + std::to_string(offset);
                return false;
            }
            PVCommand command(type);
            for (std::size_t i = 0; i < params; ++i)
                command.Param[i] = ReadLE32(bytes + offset + 4 + i * 4);
            parsed.commands.push_back(command);
            offset += (1 + params) * 4;

            if (type == PVCommandType::Time)
                currentTime = static_cast<i32>(command.Param[0]) / 100000.0;
            else if (type == PVCommandType::TargetFlyingTime)
                flyingTime = static_cast<i32>(command.Param[0]) / 1000.0;
            else if (type == PVCommandType::BarTimeSet)
            {
                const i32 bpm = static_cast<i32>(command.Param[0]);
                const i32 signature = static_cast<i32>(command.Param[1]);
                if (bpm == 0)
                {
                    error = "BAR_TIME_SET has zero BPM";
                    return false;
                }
                flyingTime = (60.0 * (static_cast<double>(signature) + 1.0)) / bpm;
            }
            else if (type == PVCommandType::Target)
            {
                Note note {};
                note.targetSeconds = currentTime;
                note.buttonSeconds = currentTime + flyingTime; // PVScriptUtil.cpp:69-72
                note.flyingMilliseconds = static_cast<i32>(flyingTime * 1000.0);
                static_assert(sizeof(note.target) == 7 * sizeof(u32));
                std::memcpy(&note.target, command.Param.data(), sizeof(note.target));
                parsed.notes.push_back(note);
            }
        }
        out = std::move(parsed);
        return true;
    }

    bool LoadFile(const std::string& path, Chart& out, std::string& error)
    {
        std::FILE* file = nullptr;
#ifdef _WIN32
        file = _wfopen(UTF8::WideArg(path).c_str(), L"rb");
        if (!file)
            file = std::fopen(path.c_str(), "rb");
#else
        file = std::fopen(path.c_str(), "rb");
#endif
        if (!file)
        {
            error = "Cannot open: " + path;
            return false;
        }
        std::fseek(file, 0, SEEK_END);
        const long size = std::ftell(file);
        std::fseek(file, 0, SEEK_SET);
        std::vector<u8> data(size > 0 ? static_cast<std::size_t>(size) : 0);
        const std::size_t read = data.empty() ? 0 : std::fread(data.data(), 1, data.size(), file);
        const bool bad = std::ferror(file) != 0 || read != data.size();
        std::fclose(file);
        if (bad)
        {
            error = "Cannot read: " + path;
            return false;
        }
        return Parse(data.data(), data.size(), out, error);
    }
}
