#pragma once
#include "Misc/UTF8.h"
#include <filesystem>

namespace Comfy::PortableDsc
{
    inline std::filesystem::path PathFromUtf8(std::string_view text)
    {
#ifdef _WIN32
        return std::filesystem::path(UTF8::Widen(text));
#else
        return std::filesystem::u8path(text);
#endif
    }

    inline std::string PathToUtf8(const std::filesystem::path& path)
    {
#ifdef _WIN32
        return UTF8::Narrow(path.wstring());
#else
        return path.u8string();
#endif
    }
}
