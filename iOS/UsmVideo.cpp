#include "UsmVideo.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
namespace Comfy::IOS {
namespace {
uint16_t BE16(const unsigned char* b) { return uint16_t(b[0]) << 8 | b[1]; }
uint32_t BE32(const unsigned char* b) {
    return uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | b[3];
}
uint16_t LE16(const unsigned char* b) { return uint16_t(b[0]) | uint16_t(b[1]) << 8; }
uint32_t LE32(const unsigned char* b) {
    return uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
}
uint64_t LE64(const unsigned char* b) { return uint64_t(LE32(b)) | uint64_t(LE32(b + 4)) << 32; }
bool Skip(std::istream& stream, uint64_t bytes, uint64_t available) {
    if (bytes > available || bytes > uint64_t(std::numeric_limits<std::streamoff>::max())) return false;
    stream.seekg(static_cast<std::streamoff>(bytes), std::ios::cur);
    return bool(stream);
}
}
bool IndexIvf(const std::string& path, IvfIndex& index, std::string& error) {
    index = {};
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in) { error = "Cannot open IVF"; return false; }
    const uint64_t length = static_cast<uint64_t>(in.tellg());
    if (length < 44) { error = "Truncated IVF"; return false; }
    in.seekg(0);
    std::array<unsigned char, 32> h {};
    in.read(reinterpret_cast<char*>(h.data()), h.size());
    if (std::memcmp(h.data(), "DKIF", 4) || std::memcmp(h.data() + 8, "VP90", 4) ||
        LE16(h.data() + 4) != 0 || LE16(h.data() + 6) != 32) {
        error = "Only clear VP9 IVF is supported"; return false;
    }
    index.width = LE16(h.data() + 12);
    index.height = LE16(h.data() + 14);
    const uint32_t rate = LE32(h.data() + 16), scale = LE32(h.data() + 20);
    if (index.width < 1 || index.width > 4096 || index.height < 1 || index.height > 2304 ||
        !rate || !scale) { error = "Invalid IVF dimensions/timescale"; return false; }
    uint64_t offset = 32;
    while (offset + 12 <= length) {
        std::array<unsigned char, 12> frame {};
        in.read(reinterpret_cast<char*>(frame.data()), frame.size());
        const uint32_t size = LE32(frame.data());
        if (!in || !size || size > 16u * 1024u * 1024u || size > length - offset - 12) {
            error = "Invalid IVF frame length"; return false;
        }
        const uint64_t timestamp = LE64(frame.data() + 4);
        const double seconds = static_cast<double>(timestamp) * scale / rate;
        if (seconds > 24.0 * 3600.0 || (!index.frames.empty() &&
            seconds < index.frames.back().seconds)) {
            error = "Invalid IVF timestamps"; return false;
        }
        const uint64_t payload = offset + 12;
        unsigned char first = 0;
        in.read(reinterpret_cast<char*>(&first), 1);
        index.frames.push_back({payload, size, seconds, (first & 0x04) == 0});
        offset = payload + size;
        if (index.frames.size() > 2'000'000 || !Skip(in, size - 1, length - payload - 1)) {
            error = "IVF contains too many frames"; return false;
        }
    }
    if (offset != length || index.frames.empty()) { error = "Truncated or empty IVF"; return false; }
    return true;
}
bool ExtractUsmIvf(const std::string& source, const std::string& output,
                   IvfIndex& index, std::string& error) {
    index = {};
    std::ifstream in(source, std::ios::binary | std::ios::ate);
    if (!in) { error = "Cannot open USM"; return false; }
    const uint64_t length = static_cast<uint64_t>(in.tellg());
    if (length < 32) { error = "Truncated USM"; return false; }
    in.seekg(0);
    const auto partial = output + ".partial";
    std::ofstream out(partial, std::ios::binary | std::ios::trunc);
    if (!out) { error = "Cannot create IVF cache"; return false; }
    bool valid = true, found = false;
    uint64_t offset = 0, written = 0;
    std::array<char, 256 * 1024> buffer {};
    while (offset < length && valid) {
        std::array<unsigned char, 32> h {};
        if (length - offset < h.size() ||
            !in.read(reinterpret_cast<char*>(h.data()), h.size())) { valid = false; break; }
        if (!offset && std::memcmp(h.data(), "CRID", 4)) {
            error = "Not a CRI USM"; valid = false; break;
        }
        const uint64_t size = BE32(h.data() + 4);
        const uint64_t dataOffset = BE16(h.data() + 8);
        const uint64_t padding = BE16(h.data() + 10);
        const uint64_t consumed = 8 + size;
        if (size < 24 || size > 64u * 1024u * 1024u || dataOffset < 24 ||
            dataOffset + padding > size || consumed > length - offset) {
            error = "Damaged USM block"; valid = false; break;
        }
        const uint64_t payload = size - dataOffset - padding;
        if (!Skip(in, dataOffset - 24, length - offset - 32)) { valid = false; break; }
        const bool video = !std::memcmp(h.data(), "@SFV", 4) &&
            (BE16(h.data() + 14) & 3) == 0 && h[12] == 0;
        if (video) {
            found = true;
            if (written + payload > 2ull * 1024 * 1024 * 1024) { valid = false; break; }
            uint64_t left = payload;
            while (left) {
                const auto n = static_cast<std::streamsize>(std::min<uint64_t>(left, buffer.size()));
                if (!in.read(buffer.data(), n) || !out.write(buffer.data(), n)) {
                    valid = false; break;
                }
                left -= static_cast<uint64_t>(n);
            }
            written += payload;
        } else if (!Skip(in, payload, length - offset - 8 - dataOffset)) {
            valid = false; break;
        }
        if (!valid || !Skip(in, padding, length - offset - 8 - dataOffset - payload)) {
            valid = false; break;
        }
        offset += consumed;
    }
    out.close();
    if (!valid || !found || !written || offset != length) {
        std::filesystem::remove(partial);
        if (error.empty()) error = "Truncated or unsupported USM";
        return false;
    }
    if (!IndexIvf(partial, index, error)) {
        std::filesystem::remove(partial); return false;
    }
    std::error_code ec;
    std::filesystem::rename(partial, output, ec);
    if (ec) { std::filesystem::remove(partial); error = ec.message(); return false; }
    return true;
}
}
