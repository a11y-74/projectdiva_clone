#import <Foundation/Foundation.h>
#include "FileSystem_iOS.h"
#include <zlib.h>
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

namespace Comfy::IOS {
namespace {
uint16_t ReadLE16(const uint8_t* p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}
uint32_t ReadLE32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

bool ExtractZipArchive(const std::string& zipPath, const std::string& destDir) {
    std::ifstream in(zipPath, std::ios::binary | std::ios::ate);
    if (!in.is_open()) return false;
    const auto fileSize = static_cast<size_t>(in.tellg());
    if (fileSize < 22) return false;

    const size_t tailSize = std::min<size_t>(fileSize, 65557);
    std::vector<uint8_t> tail(tailSize);
    in.seekg(static_cast<std::streamoff>(fileSize - tailSize), std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(tail.data()), static_cast<std::streamsize>(tailSize)))
        return false;

    size_t eocdOffset = tailSize;
    for (size_t i = tailSize - 22 + 1; i-- > 0;) {
        if (ReadLE32(tail.data() + i) == 0x06054b50u) {
            eocdOffset = i;
            break;
        }
    }
    if (eocdOffset == tailSize) return false;

    const uint16_t totalEntries = ReadLE16(tail.data() + eocdOffset + 10);
    const uint32_t cdSize = ReadLE32(tail.data() + eocdOffset + 12);
    const uint32_t cdOffset = ReadLE32(tail.data() + eocdOffset + 16);
    if (static_cast<uint64_t>(cdOffset) + cdSize > fileSize) return false;

    std::vector<uint8_t> cd(cdSize);
    in.seekg(static_cast<std::streamoff>(cdOffset), std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(cd.data()), static_cast<std::streamsize>(cdSize)))
        return false;

    struct ZipEntry {
        std::string name;
        uint16_t method = 0;
        uint32_t compSize = 0;
        uint32_t uncompSize = 0;
        uint32_t localHeaderOffset = 0;
    };
    std::vector<ZipEntry> entries;
    entries.reserve(totalEntries);
    std::string stripPrefix;

    size_t pos = 0;
    while (pos + 46 <= cd.size()) {
        if (ReadLE32(cd.data() + pos) != 0x02014b50u) break;
        ZipEntry e;
        e.method = ReadLE16(cd.data() + pos + 10);
        e.compSize = ReadLE32(cd.data() + pos + 20);
        e.uncompSize = ReadLE32(cd.data() + pos + 24);
        const uint16_t nameLen = ReadLE16(cd.data() + pos + 28);
        const uint16_t extraLen = ReadLE16(cd.data() + pos + 30);
        const uint16_t commentLen = ReadLE16(cd.data() + pos + 32);
        e.localHeaderOffset = ReadLE32(cd.data() + pos + 42);
        if (pos + 46 + nameLen + extraLen + commentLen > cd.size()) break;
        e.name.assign(reinterpret_cast<const char*>(cd.data() + pos + 46), nameLen);
        std::replace(e.name.begin(), e.name.end(), '\\', '/');
        if (stripPrefix.empty()) {
            const auto idx = e.name.find("/dev_rom/");
            if (idx != std::string::npos && idx > 0 && e.name.find('/') == idx)
                stripPrefix = e.name.substr(0, idx + 1);
        }
        entries.push_back(std::move(e));
        pos += 46 + nameLen + extraLen + commentLen;
    }

    if (entries.empty()) return false;
    std::error_code ec;
    std::filesystem::create_directories(destDir, ec);
    const std::filesystem::path basePath = std::filesystem::weakly_canonical(destDir, ec);

    std::vector<uint8_t> compBuf;
    std::vector<uint8_t> outBuf;
    size_t extractedCount = 0;

    for (const auto& e : entries) {
        std::string rel = e.name;
        while (!rel.empty() && rel.front() == '/') rel.erase(rel.begin());
        if (!stripPrefix.empty() && rel.rfind(stripPrefix, 0) == 0)
            rel.erase(0, stripPrefix.size());
        if (rel.empty() || rel.rfind("__MACOSX/", 0) == 0 || rel.find("..") != std::string::npos)
            continue;

        const std::filesystem::path dstPath = basePath / rel;
        if (rel.back() == '/') {
            std::filesystem::create_directories(dstPath, ec);
            continue;
        }
        if (static_cast<uint64_t>(e.localHeaderOffset) + 30 > fileSize) continue;

        uint8_t lh[30];
        in.seekg(static_cast<std::streamoff>(e.localHeaderOffset), std::ios::beg);
        if (!in.read(reinterpret_cast<char*>(lh), 30) || ReadLE32(lh) != 0x04034b50u) continue;
        const uint16_t lhNameLen = ReadLE16(lh + 26);
        const uint16_t lhExtraLen = ReadLE16(lh + 28);
        const uint64_t dataOff = static_cast<uint64_t>(e.localHeaderOffset) + 30 + lhNameLen + lhExtraLen;
        if (dataOff + e.compSize > fileSize) continue;

        compBuf.resize(e.compSize);
        in.seekg(static_cast<std::streamoff>(dataOff), std::ios::beg);
        if (e.compSize > 0 && !in.read(reinterpret_cast<char*>(compBuf.data()), static_cast<std::streamsize>(e.compSize)))
            continue;

        const uint8_t* writePtr = nullptr;
        size_t writeLen = 0;
        if (e.method == 0) {
            writePtr = compBuf.data();
            writeLen = compBuf.size();
        } else if (e.method == 8) {
            outBuf.resize(e.uncompSize);
            z_stream zs {};
            zs.next_in = compBuf.data();
            zs.avail_in = static_cast<uInt>(compBuf.size());
            zs.next_out = outBuf.data();
            zs.avail_out = static_cast<uInt>(outBuf.size());
            if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) continue;
            const int rc = inflate(&zs, Z_FINISH);
            inflateEnd(&zs);
            if (rc != Z_STREAM_END && rc != Z_OK) continue;
            writePtr = outBuf.data();
            writeLen = zs.total_out;
        } else {
            continue;
        }

        std::filesystem::create_directories(dstPath.parent_path(), ec);
        std::ofstream out(dstPath, std::ios::binary | std::ios::trunc);
        if (out.is_open()) {
            if (writeLen > 0 && writePtr)
                out.write(reinterpret_cast<const char*>(writePtr), static_cast<std::streamsize>(writeLen));
            ++extractedCount;
        }
    }
    return extractedCount > 0;
}

bool TryAutoExtractAssetsZip(const std::string& documentsRoot, const std::string& assetsDir) {
    const std::string scanDirs[2] = { assetsDir, documentsRoot };
    for (const auto& dir : scanDirs) {
        std::error_code ec;
        for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
            if (!it->is_regular_file(ec)) continue;
            auto ext = it->path().extension().string();
            std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (ext != ".zip") continue;
            if (ExtractZipArchive(it->path().string(), assetsDir) && HasRequiredAssets(assetsDir))
                return true;
        }
    }
    return false;
}
} // namespace

std::string DocumentsPath() {
    NSURL* url = [[[NSFileManager defaultManager] URLsForDirectory:NSDocumentDirectory
        inDomains:NSUserDomainMask] firstObject];
    return url ? url.fileSystemRepresentation : "";
}

std::string BundledPath(const char* relative) {
    if (!relative || relative[0] == '/' || strstr(relative, "..")) return "";
    NSString* path = [[[NSBundle mainBundle] resourcePath]
        stringByAppendingPathComponent:[NSString stringWithUTF8String:relative]];
    return path ? path.fileSystemRepresentation : "";
}

bool PrepareDocuments() {
    NSString* root = [NSString stringWithUTF8String:DocumentsPath().c_str()];
    if (!root.length) return false;
    NSFileManager* fm = [NSFileManager defaultManager];
    for (NSString* folder in @[@"Assets", @"Mods", @"songs", @"config"]) {
        NSError* error = nil;
        if (![fm createDirectoryAtPath:[root stringByAppendingPathComponent:folder]
            withIntermediateDirectories:YES attributes:nil error:&error]) return false;
    }
    NSString* readme = [root stringByAppendingPathComponent:@"README.txt"];
    if (![fm fileExistsAtPath:readme]) {
        NSString* contents =
            @"Project Diva FT — Files Guide\n"
            @"=============================\n\n"
            @"1. Assets/\n"
            @"   Place ProjectDivaFT_Assets.zip (it will be extracted automatically on launch)\n"
            @"   OR place the extracted folders directly here: dev_rom/, classic/, sfx/, menu_sfx/, *.mp3\n\n"
            @"2. Mods/\n"
            @"   Place your extracted song packs here (e.g. Mods/MyPack/rom/pv_db.txt + script/ + sound/ + movie/).\n\n"
            @"3. songs/\n"
            @"   Optional standalone .dsc + .ogg (+ .mp4/.usm) charts.\n\n"
            @"4. config/pv_aspect_fit.txt\n"
            @"   Write 'fill' for Aspect Fill PV scaling (default is Aspect Fit).\n\n"
            @"Credits:\n"
            @"  Game Development, Design & Ports: quwerix\n"
            @"  Gameplay Code & Core Mechanics: samyuu (GPLv3)\n"
            @"  Telegram: @qwrxw | YouTube: @qwrxw | TikTok: @_quwerix\n";
        [contents writeToFile:readme atomically:YES encoding:NSUTF8StringEncoding error:nil];
    }
    return true;
}

bool HasRequiredAssets(const std::string& assetsRoot) {
    if (assetsRoot.empty()) return false;
    static constexpr const char* kRequired[] = {
        "dev_rom/2d/aet_gam_cmn.bin",
        "dev_rom/2d/aet_ps4_game.bin",
        "dev_rom/2d/spr_gam_cmn.farc",
        "dev_rom/2d/spr_ps4_game.farc",
        "dev_rom/2d/spr_fnt_36.farc",
        "dev_rom/fontmap.farc",
        "dev_rom/gm_btn_se_tbl.farc",
        "dev_rom/sound/button.farc",
    };
    std::error_code ec;
    for (const char* rel : kRequired) {
        const auto p = std::filesystem::path(assetsRoot) / rel;
        if (!std::filesystem::is_regular_file(p, ec) || std::filesystem::file_size(p, ec) == 0)
            return false;
    }
    return true;
}

std::string ResolveAssetsRoot() {
    const std::string docs = DocumentsPath();
    if (docs.empty()) return "";
    const std::string assetsDir = docs + "/Assets";
    if (HasRequiredAssets(assetsDir)) return assetsDir;
    if (HasRequiredAssets(docs)) return docs;
    if (TryAutoExtractAssetsZip(docs, assetsDir)) return assetsDir;
    return assetsDir;
}

std::string MissingAssetsMessage() {
    return
        "Необходимые файлы игры отсутствуют / Required game files are missing.\n\n"
        "Откройте приложение «Файлы» → На iPhone/iPad → Project Diva FT:\n"
        "• Папка Assets/ — скопируйте сюда архив ProjectDivaFT_Assets.zip (распакуется сам) или распакованные dev_rom, classic, sfx, menu_sfx и *.mp3.\n"
        "• Папка Mods/ — скопируйте сюда паки песен / моды.\n\n"
        "Open Files → On My iPhone/iPad → Project Diva FT:\n"
        "• Put ProjectDivaFT_Assets.zip (or extracted assets) into Assets/\n"
        "• Put song packs into Mods/\n\n"
        "Нажмите «Проверить снова» после копирования файлов.";
}
}
