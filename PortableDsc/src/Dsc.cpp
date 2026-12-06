#include "Dsc.h"
#include "Misc/UTF8.h"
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
    }

    bool Parse(const u8* bytes, std::size_t size, Chart& out, std::string& error)
    {
        error.clear();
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
