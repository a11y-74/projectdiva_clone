#include "UsmDemux.h"
#include "PortablePath.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace Comfy::PortableDsc
{
    namespace
    {
        inline uint16_t BE16(const uint8_t* b) { return uint16_t(b[0]) << 8 | b[1]; }
        inline uint32_t BE32(const uint8_t* b) {
            return (uint32_t(b[0]) << 24) | (uint32_t(b[1]) << 16) | (uint32_t(b[2]) << 8) | b[3];
        }
        inline uint16_t LE16(const uint8_t* b) { return uint16_t(b[0]) | (uint16_t(b[1]) << 8); }
        inline uint32_t LE32(const uint8_t* b) {
            return uint32_t(b[0]) | (uint32_t(b[1]) << 8) | (uint32_t(b[2]) << 16) | (uint32_t(b[3]) << 24);
        }
        inline uint64_t LE64(const uint8_t* b) { return uint64_t(LE32(b)) | (uint64_t(LE32(b + 4)) << 32); }

        bool IsVp9Keyframe(const uint8_t* data, size_t size)
        {
            if (!data || size < 1) return false;
            const uint8_t b = data[0];
            if ((b & 0xC0u) != 0x80u) return false; // frame_marker == 2
            const int profile = ((b >> 5) & 1) | (((b >> 4) & 1) << 1);
            if (profile == 3)
                return ((b & 0x04u) == 0) && ((b & 0x02u) == 0);
            return ((b & 0x08u) == 0) && ((b & 0x04u) == 0);
        }

        bool IsVp8Keyframe(const uint8_t* data, size_t size)
        {
            if (!data || size < 1) return false;
            return (data[0] & 0x01u) == 0;
        }

        // Minimal EBML / WebM writer helpers
        void PutBE(std::vector<uint8_t>& out, uint64_t val, int bytes)
        {
            for (int i = bytes - 1; i >= 0; --i)
                out.push_back(static_cast<uint8_t>((val >> (i * 8)) & 0xFFu));
        }

        void PutId(std::vector<uint8_t>& out, uint32_t id)
        {
            if (id <= 0xFFu) PutBE(out, id, 1);
            else if (id <= 0xFFFFu) PutBE(out, id, 2);
            else if (id <= 0xFFFFFFu) PutBE(out, id, 3);
            else PutBE(out, id, 4);
        }

        void PutVint(std::vector<uint8_t>& out, uint64_t size)
        {
            if (size < 0x7Fu) { out.push_back(static_cast<uint8_t>(0x80u | size)); return; }
            if (size < 0x3FFFu) { PutBE(out, 0x4000u | size, 2); return; }
            if (size < 0x1FFFFFu) { PutBE(out, 0x200000u | size, 3); return; }
            if (size < 0x0FFFFFFFu) { PutBE(out, 0x10000000u | size, 4); return; }
            PutBE(out, 0x0100000000000000ull | size, 8);
        }

        void PutVint8(std::vector<uint8_t>& out, uint64_t size)
        {
            PutBE(out, 0x0100000000000000ull | (size & 0x00FFFFFFFFFFFFFFull), 8);
        }

        int UintByteLen(uint64_t v)
        {
            if (v <= 0xFFull) return 1;
            if (v <= 0xFFFFull) return 2;
            if (v <= 0xFFFFFFull) return 3;
            if (v <= 0xFFFFFFFFull) return 4;
            if (v <= 0xFFFFFFFFFFull) return 5;
            if (v <= 0xFFFFFFFFFFFFull) return 6;
            if (v <= 0xFFFFFFFFFFFFFFull) return 7;
            return 8;
        }

        void PutUintElem(std::vector<uint8_t>& out, uint32_t id, uint64_t v)
        {
            const int len = UintByteLen(v);
            PutId(out, id);
            PutVint(out, static_cast<uint64_t>(len));
            PutBE(out, v, len);
        }

        void PutFloat64Elem(std::vector<uint8_t>& out, uint32_t id, double v)
        {
            uint64_t bits = 0;
            std::memcpy(&bits, &v, sizeof(bits));
            PutId(out, id);
            PutVint(out, 8);
            PutBE(out, bits, 8);
        }

        void PutStrElem(std::vector<uint8_t>& out, uint32_t id, const char* s)
        {
            const size_t n = std::strlen(s);
            PutId(out, id);
            PutVint(out, n);
            out.insert(out.end(), reinterpret_cast<const uint8_t*>(s), reinterpret_cast<const uint8_t*>(s) + n);
        }

        void PutBytesElem(std::vector<uint8_t>& out, uint32_t id, const std::vector<uint8_t>& body)
        {
            PutId(out, id);
            PutVint(out, body.size());
            out.insert(out.end(), body.begin(), body.end());
        }

        struct TsWriter
        {
            std::ofstream& out;
            uint8_t codec = 0x1B;
            int videoCounter = 0;
            int tables = 0;
            std::array<uint8_t, 188> pkt {};

            void WriteSection(int pid, const uint8_t* bytes, size_t len)
            {
                pkt.fill(0xFF);
                const uint32_t hdr = 0x47400010u | (static_cast<uint32_t>(pid) << 8) | static_cast<uint32_t>(tables & 15);
                pkt[0] = static_cast<uint8_t>((hdr >> 24) & 0xFF);
                pkt[1] = static_cast<uint8_t>((hdr >> 16) & 0xFF);
                pkt[2] = static_cast<uint8_t>((hdr >> 8) & 0xFF);
                pkt[3] = static_cast<uint8_t>(hdr & 0xFF);
                pkt[4] = 0;
                uint32_t crc = 0xFFFFFFFFu;
                for (size_t i = 0; i < len; ++i)
                {
                    pkt[5 + i] = bytes[i];
                    crc ^= static_cast<uint32_t>(bytes[i]) << 24;
                    for (int b = 0; b < 8; ++b)
                        crc = (crc & 0x80000000u) ? ((crc << 1) ^ 0x04C11DB7u) : (crc << 1);
                }
                const size_t p = 5 + len;
                pkt[p + 0] = static_cast<uint8_t>((crc >> 24) & 0xFF);
                pkt[p + 1] = static_cast<uint8_t>((crc >> 16) & 0xFF);
                pkt[p + 2] = static_cast<uint8_t>((crc >> 8) & 0xFF);
                pkt[p + 3] = static_cast<uint8_t>(crc & 0xFF);
                out.write(reinterpret_cast<const char*>(pkt.data()), 188);
            }

            void WriteFrame(const uint8_t* data, size_t size, uint64_t pts90k, bool refresh)
            {
                if (refresh)
                {
                    const uint8_t pat[13] = { 0, 0xB0, 13, 0, 1, 0xC1, 0, 0, 0, 1, 0xE1, 0, 0 };
                    WriteSection(0, pat, 12);
                    const uint8_t pmt[17] = { 2, 0xB0, 18, 0, 1, 0xC1, 0, 0, 0xE1, 1, 0xF0, 0, codec, 0xE1, 1, 0xF0, 0 };
                    WriteSection(256, pmt, 17);
                    ++tables;
                }
                size_t pos = 0;
                while (pos < size)
                {
                    const bool first = (pos == 0);
                    const size_t chunk = std::min<size_t>(first ? 162 : 184, size - pos);
                    const size_t pad = 184 - chunk - (first ? 14 : 0);
                    pkt[0] = 0x47;
                    pkt[1] = first ? 0x41 : 0x01;
                    pkt[2] = 0x01;
                    pkt[3] = static_cast<uint8_t>((pad > 0 ? 0x30 : 0x10) | (videoCounter++ & 15));
                    if (pad > 0) pkt[4] = static_cast<uint8_t>(pad - 1);
                    if (pad > 1)
                    {
                        pkt[5] = first ? 0x10 : 0x00;
                        std::memset(pkt.data() + 6, 0xFF, pad - 2);
                    }
                    if (first)
                    {
                        const uint32_t pcrHi = static_cast<uint32_t>((pts90k >> 1) & 0xFFFFFFFFull);
                        pkt[6] = static_cast<uint8_t>((pcrHi >> 24) & 0xFF);
                        pkt[7] = static_cast<uint8_t>((pcrHi >> 16) & 0xFF);
                        pkt[8] = static_cast<uint8_t>((pcrHi >> 8) & 0xFF);
                        pkt[9] = static_cast<uint8_t>(pcrHi & 0xFF);
                        pkt[10] = static_cast<uint8_t>(((pts90k & 1u) << 7) | 0x7Eu);
                        pkt[11] = 0;
                        const size_t pes = 4 + pad;
                        pkt[pes + 0] = 0x00; pkt[pes + 1] = 0x00; pkt[pes + 2] = 0x01; pkt[pes + 3] = 0xE0;
                        pkt[pes + 4] = 0x00; pkt[pes + 5] = 0x00;
                        pkt[pes + 6] = 0x80; pkt[pes + 7] = 0x80; pkt[pes + 8] = 5;
                        pkt[pes + 9] = static_cast<uint8_t>(0x21u | ((pts90k >> 29) & 0x0Eu));
                        const uint16_t p1 = static_cast<uint16_t>(((pts90k >> 14) & 0xFFFEu) | 1u);
                        const uint16_t p2 = static_cast<uint16_t>(((pts90k << 1) & 0xFFFEu) | 1u);
                        pkt[pes + 10] = static_cast<uint8_t>((p1 >> 8) & 0xFF);
                        pkt[pes + 11] = static_cast<uint8_t>(p1 & 0xFF);
                        pkt[pes + 12] = static_cast<uint8_t>((p2 >> 8) & 0xFF);
                        pkt[pes + 13] = static_cast<uint8_t>(p2 & 0xFF);
                    }
                    std::memcpy(pkt.data() + (188 - chunk), data + pos, chunk);
                    out.write(reinterpret_cast<const char*>(pkt.data()), 188);
                    pos += chunk;
                }
            }
        };

        struct IvfFrameMeta
        {
            uint64_t fileOffset = 0;
            uint32_t size = 0;
            uint64_t ptsMs = 0;
            bool keyframe = false;
        };

        bool MuxIvfToWebm(const std::filesystem::path& ivfPath, const std::filesystem::path& webmPartial, std::string& err)
        {
            std::ifstream in(ivfPath, std::ios::binary | std::ios::ate);
            if (!in) { err = "Cannot open extracted IVF"; return false; }
            const uint64_t ivfLen = static_cast<uint64_t>(in.tellg());
            if (ivfLen < 44) { err = "Truncated IVF"; return false; }
            in.seekg(0);

            uint8_t h[32] {};
            if (!in.read(reinterpret_cast<char*>(h), 32)) { err = "Cannot read IVF header"; return false; }
            if (std::memcmp(h, "DKIF", 4) != 0) { err = "Not an IVF stream"; return false; }
            const bool isVp9 = (std::memcmp(h + 8, "VP90", 4) == 0);
            const bool isVp8 = (std::memcmp(h + 8, "VP80", 4) == 0);
            if (!isVp9 && !isVp8) { err = "Unsupported IVF codec"; return false; }

            const uint16_t width = LE16(h + 12);
            const uint16_t height = LE16(h + 14);
            const uint32_t rate = LE32(h + 16);
            const uint32_t scale = LE32(h + 20);
            if (!width || !height || !rate || !scale) { err = "Invalid IVF dimensions or timescale"; return false; }

            std::vector<IvfFrameMeta> frames;
            frames.reserve(4096);
            uint64_t off = 32;
            uint64_t lastPtsMs = 0;
            const double fallbackStepMs = (rate > 0 && scale > 0)
                ? std::clamp(static_cast<double>(scale) * 1000.0 / static_cast<double>(rate), 4.0, 250.0)
                : (1000.0 / 30.0);
            bool anyNonZeroTs = false;
            while (off + 12 <= ivfLen)
            {
                uint8_t fh[12] {};
                in.seekg(static_cast<std::streamoff>(off));
                if (!in.read(reinterpret_cast<char*>(fh), 12)) break;
                const uint32_t fsz = LE32(fh);
                if (fsz == 0 || fsz > 16u * 1024u * 1024u || fsz > ivfLen - off - 12)
                    break;
                const uint64_t ts = LE64(fh + 4);
                if (ts > 0) anyNonZeroTs = true;
                const double sec = static_cast<double>(ts) * static_cast<double>(scale) / static_cast<double>(rate);
                uint64_t ms = static_cast<uint64_t>(std::llround(std::max(0.0, sec) * 1000.0));
                if (!frames.empty() && ms < lastPtsMs)
                    ms = lastPtsMs;
                lastPtsMs = ms;

                uint8_t firstByte = 0;
                if (!in.read(reinterpret_cast<char*>(&firstByte), 1)) break;
                const bool kf = isVp9 ? IsVp9Keyframe(&firstByte, 1) : IsVp8Keyframe(&firstByte, 1);
                frames.push_back({ off + 12, fsz, ms, kf || frames.empty() });
                off += 12 + fsz;
            }
            if (frames.empty()) { err = "IVF has no frames"; return false; }
            if (!anyNonZeroTs && frames.size() >= 2)
            {
                for (size_t i = 0; i < frames.size(); ++i)
                    frames[i].ptsMs = static_cast<uint64_t>(std::llround(static_cast<double>(i) * fallbackStepMs));
            }

            // Compute median frame delta for DefaultDuration and total Duration
            uint64_t defDurNs = 16666667ull;
            if (frames.size() >= 2)
            {
                std::vector<uint64_t> deltas;
                const size_t sampleCount = std::min<size_t>(frames.size() - 1, 64);
                for (size_t i = 0; i < sampleCount; ++i)
                {
                    if (frames[i + 1].ptsMs > frames[i].ptsMs)
                        deltas.push_back(frames[i + 1].ptsMs - frames[i].ptsMs);
                }
                if (!deltas.empty())
                {
                    std::sort(deltas.begin(), deltas.end());
                    const uint64_t medMs = std::clamp<uint64_t>(deltas[deltas.size() / 2], 4, 250);
                    defDurNs = medMs * 1000000ull;
                }
            }
            const double totalDurationMs = static_cast<double>(frames.back().ptsMs) + static_cast<double>(defDurNs) / 1000000.0;

            // Build EBML header
            std::vector<uint8_t> ebmlBody;
            PutUintElem(ebmlBody, 0x4286, 1); // EBMLVersion
            PutUintElem(ebmlBody, 0x42F7, 1); // EBMLReadVersion
            PutUintElem(ebmlBody, 0x42F2, 4); // EBMLMaxIDLength
            PutUintElem(ebmlBody, 0x42F3, 8); // EBMLMaxSizeLength
            PutStrElem(ebmlBody, 0x4282, "webm");
            PutUintElem(ebmlBody, 0x4287, 4); // DocTypeVersion
            PutUintElem(ebmlBody, 0x4285, 2); // DocTypeReadVersion
            std::vector<uint8_t> ebmlHeader;
            PutBytesElem(ebmlHeader, 0x1A45DFA3, ebmlBody);

            // Build Info
            std::vector<uint8_t> infoBody;
            PutUintElem(infoBody, 0x2AD7B1, 1000000ull); // TimestampScale = 1ms
            PutFloat64Elem(infoBody, 0x4489, totalDurationMs);
            PutStrElem(infoBody, 0x4D80, "ProjectDivaFT");
            PutStrElem(infoBody, 0x5741, "ProjectDivaFT");
            std::vector<uint8_t> infoElem;
            PutBytesElem(infoElem, 0x1549A966, infoBody);

            // Build Tracks
            std::vector<uint8_t> videoBody;
            PutUintElem(videoBody, 0xB0, width);
            PutUintElem(videoBody, 0xBA, height);
            PutUintElem(videoBody, 0x54B0, width);
            PutUintElem(videoBody, 0x54BA, height);

            std::vector<uint8_t> trackEntryBody;
            PutUintElem(trackEntryBody, 0xD7, 1); // TrackNumber
            PutUintElem(trackEntryBody, 0x73C5, 1); // TrackUID
            PutUintElem(trackEntryBody, 0x83, 1); // Video
            PutUintElem(trackEntryBody, 0x9C, 0); // FlagLacing = 0
            PutStrElem(trackEntryBody, 0x86, isVp9 ? "V_VP9" : "V_VP8");
            PutUintElem(trackEntryBody, 0x23E383, defDurNs);
            PutBytesElem(trackEntryBody, 0xE0, videoBody);

            std::vector<uint8_t> tracksBody;
            PutBytesElem(tracksBody, 0xAE, trackEntryBody);
            std::vector<uint8_t> tracksElem;
            PutBytesElem(tracksElem, 0x1654AE6B, tracksBody);

            std::ofstream out(webmPartial, std::ios::binary | std::ios::trunc);
            if (!out) { err = "Cannot create WebM cache file"; return false; }

            out.write(reinterpret_cast<const char*>(ebmlHeader.data()), static_cast<std::streamsize>(ebmlHeader.size()));

            // Segment header with 8-byte VINT placeholder
            const uint8_t segId[4] = { 0x18, 0x53, 0x80, 0x67 };
            out.write(reinterpret_cast<const char*>(segId), 4);
            const uint64_t segSizePos = static_cast<uint64_t>(out.tellp());
            std::vector<uint8_t> segSizePlaceholder;
            PutVint8(segSizePlaceholder, 0);
            out.write(reinterpret_cast<const char*>(segSizePlaceholder.data()), 8);
            const uint64_t segDataStart = static_cast<uint64_t>(out.tellp());

            // Build fixed-size SeekHead helper (entries for Info, Tracks, and optionally Cues)
            // so Android ExoPlayer MatroskaExtractor & Windows MF can jump straight to Cues.
            auto buildSeekEntry = [](uint32_t targetId, uint64_t relPos) -> std::vector<uint8_t> {
                std::vector<uint8_t> idBytes;
                PutId(idBytes, targetId);
                std::vector<uint8_t> entryBody;
                PutBytesElem(entryBody, 0x53AB, idBytes); // SeekID
                PutId(entryBody, 0x53AC);                 // SeekPosition (fixed 8-byte uint)
                PutVint(entryBody, 8);
                PutBE(entryBody, relPos, 8);
                std::vector<uint8_t> seekElem;
                PutBytesElem(seekElem, 0x4DBB, entryBody);
                return seekElem;
            };
            auto buildSeekHead = [&](uint64_t infoRel, uint64_t tracksRel, uint64_t cuesRel, bool hasCues) -> std::vector<uint8_t> {
                std::vector<uint8_t> body;
                auto append = [&](const std::vector<uint8_t>& e) { body.insert(body.end(), e.begin(), e.end()); };
                append(buildSeekEntry(0x1549A966, infoRel));
                append(buildSeekEntry(0x1654AE6B, tracksRel));
                if (hasCues)
                    append(buildSeekEntry(0x1C53BB6B, cuesRel));
                std::vector<uint8_t> sh;
                PutBytesElem(sh, 0x114D9B74, body);
                return sh;
            };
            const std::vector<uint8_t> seekHeadPlaceholder = buildSeekHead(0, 0, 0, true);

            // Reserve SeekHead at start of Segment, then write Info and Tracks
            const uint64_t seekHeadPos = static_cast<uint64_t>(out.tellp());
            out.write(reinterpret_cast<const char*>(seekHeadPlaceholder.data()),
                static_cast<std::streamsize>(seekHeadPlaceholder.size()));
            const uint64_t infoRelPos = static_cast<uint64_t>(out.tellp()) - segDataStart;
            out.write(reinterpret_cast<const char*>(infoElem.data()), static_cast<std::streamsize>(infoElem.size()));
            const uint64_t tracksRelPos = static_cast<uint64_t>(out.tellp()) - segDataStart;
            out.write(reinterpret_cast<const char*>(tracksElem.data()), static_cast<std::streamsize>(tracksElem.size()));

            // Group frames into clusters (split on keyframes or every 25 seconds)
            struct CueEntry { uint64_t timeMs; uint64_t clusterRelPos; };
            std::vector<CueEntry> cues;
            std::vector<uint8_t> frameBuf;
            std::vector<uint8_t> clusterBody;
            clusterBody.reserve(512 * 1024);

            size_t idx = 0;
            while (idx < frames.size())
            {
                const uint64_t clusterStartMs = frames[idx].ptsMs;
                const uint64_t clusterRelPos = static_cast<uint64_t>(out.tellp()) - segDataStart;
                if (frames[idx].keyframe)
                    cues.push_back({ clusterStartMs, clusterRelPos });

                clusterBody.clear();
                PutUintElem(clusterBody, 0xE7, clusterStartMs); // Cluster Timestamp

                while (idx < frames.size())
                {
                    const auto& f = frames[idx];
                    const uint64_t relMs = (f.ptsMs >= clusterStartMs) ? (f.ptsMs - clusterStartMs) : 0;
                    if (clusterBody.size() > 16 && (relMs > 30000 || (f.keyframe && relMs >= 1000)))
                        break;

                    frameBuf.resize(f.size);
                    in.clear();
                    in.seekg(static_cast<std::streamoff>(f.fileOffset));
                    if (!in.read(reinterpret_cast<char*>(frameBuf.data()), static_cast<std::streamsize>(f.size)))
                    {
                        err = "Failed reading IVF frame";
                        return false;
                    }

                    // SimpleBlock: ID 0xA3, size = 4 + f.size
                    PutId(clusterBody, 0xA3);
                    PutVint(clusterBody, 4ull + f.size);
                    clusterBody.push_back(0x81); // track 1 VINT
                    const int16_t rel16 = static_cast<int16_t>(std::min<uint64_t>(relMs, 32767));
                    clusterBody.push_back(static_cast<uint8_t>((static_cast<uint16_t>(rel16) >> 8) & 0xFF));
                    clusterBody.push_back(static_cast<uint8_t>(static_cast<uint16_t>(rel16) & 0xFF));
                    clusterBody.push_back(f.keyframe ? 0x80 : 0x00);
                    clusterBody.insert(clusterBody.end(), frameBuf.begin(), frameBuf.end());
                    ++idx;
                }

                // Emit Cluster header + body
                std::vector<uint8_t> clusterHdr;
                PutId(clusterHdr, 0x1F43B675);
                PutVint(clusterHdr, clusterBody.size());
                out.write(reinterpret_cast<const char*>(clusterHdr.data()), static_cast<std::streamsize>(clusterHdr.size()));
                out.write(reinterpret_cast<const char*>(clusterBody.data()), static_cast<std::streamsize>(clusterBody.size()));
                if (!out) { err = "Failed writing WebM cluster"; return false; }
            }

            // Write Cues for fast/accurate seeking
            uint64_t cuesRelPos = 0;
            const bool hasCues = !cues.empty();
            if (hasCues)
            {
                cuesRelPos = static_cast<uint64_t>(out.tellp()) - segDataStart;
                std::vector<uint8_t> cuesBody;
                for (const auto& c : cues)
                {
                    std::vector<uint8_t> posBody;
                    PutUintElem(posBody, 0xF7, 1); // CueTrack
                    PutUintElem(posBody, 0xF1, c.clusterRelPos); // CueClusterPosition
                    std::vector<uint8_t> pointBody;
                    PutUintElem(pointBody, 0xB3, c.timeMs); // CueTime
                    PutBytesElem(pointBody, 0xB7, posBody);
                    PutBytesElem(cuesBody, 0xBB, pointBody);
                }
                std::vector<uint8_t> cuesElem;
                PutBytesElem(cuesElem, 0x1C53BB6B, cuesBody);
                out.write(reinterpret_cast<const char*>(cuesElem.data()), static_cast<std::streamsize>(cuesElem.size()));
            }

            const uint64_t segEnd = static_cast<uint64_t>(out.tellp());
            // Patch SeekHead with final Info/Tracks/Cues relative positions
            std::vector<uint8_t> finalSeekHead = buildSeekHead(infoRelPos, tracksRelPos, cuesRelPos, hasCues);
            if (finalSeekHead.size() < seekHeadPlaceholder.size())
            {
                const size_t pad = seekHeadPlaceholder.size() - finalSeekHead.size();
                if (pad >= 2)
                {
                    finalSeekHead.push_back(0xEC); // EBML Void
                    PutVint(finalSeekHead, pad - 2);
                    finalSeekHead.resize(seekHeadPlaceholder.size(), 0);
                }
            }
            if (finalSeekHead.size() == seekHeadPlaceholder.size())
            {
                out.seekp(static_cast<std::streamoff>(seekHeadPos));
                out.write(reinterpret_cast<const char*>(finalSeekHead.data()),
                    static_cast<std::streamsize>(finalSeekHead.size()));
            }

            const uint64_t segPayloadSize = segEnd - segDataStart;
            std::vector<uint8_t> segSizeBytes;
            PutVint8(segSizeBytes, segPayloadSize);
            out.seekp(static_cast<std::streamoff>(segSizePos));
            out.write(reinterpret_cast<const char*>(segSizeBytes.data()), 8);
            out.close();
            return bool(out);
        }

        // Standard CRI USM video payload XOR unmasking (used by encrypted SEGA/CRI USM streams)
        struct CriUsmVideoMask
        {
            std::array<uint8_t, 0x20> mask1 {};
            std::array<uint8_t, 0x20> mask2 {};
            bool enabled = false;

            void Init(uint64_t key)
            {
                enabled = (key != 0);
                if (!enabled) return;
                uint8_t t[0x20] {};
                t[0x00] = static_cast<uint8_t>(key & 0xFFu);
                t[0x01] = static_cast<uint8_t>((key >> 8) & 0xFFu);
                t[0x02] = static_cast<uint8_t>((key >> 16) & 0xFFu);
                t[0x03] = static_cast<uint8_t>(((key >> 24) & 0xFFu) - 0x34u);
                t[0x04] = static_cast<uint8_t>(((key >> 32) & 0xFFu) + 0xF9u);
                t[0x05] = static_cast<uint8_t>(((key >> 40) & 0xFFu) ^ 0x13u);
                t[0x06] = static_cast<uint8_t>(((key >> 48) & 0xFFu) + 0x61u);
                t[0x07] = static_cast<uint8_t>(t[0x00] ^ 0xFFu);
                t[0x08] = static_cast<uint8_t>(t[0x02] + t[0x01]);
                t[0x09] = static_cast<uint8_t>(t[0x01] - t[0x07]);
                t[0x0A] = static_cast<uint8_t>(t[0x02] ^ 0xFFu);
                t[0x0B] = static_cast<uint8_t>(t[0x01] ^ 0xFFu);
                t[0x0C] = static_cast<uint8_t>(t[0x0B] + t[0x09]);
                t[0x0D] = static_cast<uint8_t>(t[0x08] - t[0x03]);
                t[0x0E] = static_cast<uint8_t>(t[0x0D] ^ 0xFFu);
                t[0x0F] = static_cast<uint8_t>(t[0x0A] - t[0x0B]);
                t[0x10] = static_cast<uint8_t>(t[0x08] - t[0x0F]);
                t[0x11] = static_cast<uint8_t>(t[0x10] ^ t[0x07]);
                t[0x12] = static_cast<uint8_t>(t[0x0F] ^ 0xFFu);
                t[0x13] = static_cast<uint8_t>(t[0x03] ^ 0x10u);
                t[0x14] = static_cast<uint8_t>(t[0x04] - 0x32u);
                t[0x15] = static_cast<uint8_t>(t[0x05] + 0xEDu);
                t[0x16] = static_cast<uint8_t>(t[0x06] ^ 0xF3u);
                t[0x17] = static_cast<uint8_t>(t[0x13] - t[0x0F]);
                t[0x18] = static_cast<uint8_t>(t[0x15] + t[0x07]);
                t[0x19] = static_cast<uint8_t>(0x21u - t[0x13]);
                t[0x1A] = static_cast<uint8_t>(t[0x14] ^ t[0x17]);
                t[0x1B] = static_cast<uint8_t>(t[0x16] + t[0x16]);
                t[0x1C] = static_cast<uint8_t>(t[0x17] + 0x44u);
                t[0x1D] = static_cast<uint8_t>(t[0x03] + t[0x04]);
                t[0x1E] = static_cast<uint8_t>(t[0x05] - t[0x16]);
                t[0x1F] = static_cast<uint8_t>(t[0x1D] ^ t[0x13]);
                for (int i = 0; i < 0x20; ++i)
                {
                    mask1[i] = t[i];
                    mask2[i] = static_cast<uint8_t>(t[i] ^ 0xFFu);
                }
            }

            void DecryptInPlace(uint8_t* data, size_t size) const
            {
                if (!enabled || !data || size < 0x240u) return;
                std::array<uint8_t, 0x20> m1 = mask1;
                std::array<uint8_t, 0x20> m2 = mask2;
                const size_t bodySize = size - 0x40u;
                uint8_t* body = data + 0x40u;
                for (size_t i = 0x100u; i < bodySize; ++i)
                {
                    body[i] ^= m2[i & 0x1Fu];
                    m2[i & 0x1Fu] = static_cast<uint8_t>(body[i] ^ m2[i & 0x1Fu]);
                }
                for (size_t i = 0; i < 0x100u; ++i)
                {
                    m1[i & 0x1Fu] = static_cast<uint8_t>(m1[i & 0x1Fu] ^ body[0x100u + i]);
                    body[i] ^= m1[i & 0x1Fu];
                }
            }
        };

        // Detect raw ES codec from first @SFV video packet: 0=unknown, 1=IVF(VP8/VP9), 2=MPEG2, 3=H264
        int DetectVideoPayloadCodec(const uint8_t* data, size_t size)
        {
            if (!data || size < 4) return 0;
            // Some USM files carry an ISO-BMFF/H.264 movie stream directly in
            // @SFV payloads. Keep that container intact for Media Foundation.
            if (size >= 12 && std::memcmp(data + 4, "ftyp", 4) == 0)
                return 4;
            if (size >= 12 && std::memcmp(data, "DKIF", 4) == 0 &&
                (std::memcmp(data + 8, "VP90", 4) == 0 || std::memcmp(data + 8, "VP80", 4) == 0))
                return 1;
            const size_t scanMax = std::min<size_t>(size, 128);
            for (size_t i = 0; i + 4 <= scanMax; ++i)
            {
                int code = -1;
                if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 0 && data[i + 3] == 1 && i + 4 < size)
                    code = data[i + 4];
                else if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1)
                    code = data[i + 3];
                if (code < 0) continue;
                if (code == 0xB3 || code == 0x00 || code == 0xB8) return 2; // MPEG-2 sequence/picture/GOP
                if (code <= 127)
                {
                    const int nal = code & 31;
                    if (nal == 1 || nal == 5 || (nal >= 6 && nal <= 9)) return 3; // H.264 Annex-B
                }
            }
            return 0;
        }

        bool HasValidHeaderMagic(const std::filesystem::path& path, const uint8_t* magic, size_t magicLen)
        {
            std::ifstream f(path, std::ios::binary);
            if (!f) return false;
            std::vector<uint8_t> buf(magicLen, 0);
            if (!f.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(magicLen)))
                return false;
            return std::memcmp(buf.data(), magic, magicLen) == 0;
        }

        uint64_t Fnv1a64(const std::string& s)
        {
            uint64_t h = 14695981039346656037ull;
            for (unsigned char c : s) { h ^= c; h *= 1099511628211ull; }
            return h;
        }
        std::string NormKeyPath(std::string s)
        {
            std::replace(s.begin(), s.end(), '\\', '/');
            return s;
        }

        bool IsCacheDirWritable(const std::filesystem::path& dir, const char* keyBuf)
        {
            namespace fs = std::filesystem;
            std::error_code ec;
            fs::create_directories(dir, ec);
            if (ec || !fs::is_directory(dir, ec))
                return false;
            const fs::path probe = dir / (std::string(".wprobe_") + keyBuf);
            {
                std::ofstream f(probe, std::ios::binary | std::ios::trunc);
                if (!f)
                    return false;
                const char b = 1;
                f.write(&b, 1);
                f.flush();
                if (!f)
                    return false;
            }
            fs::remove(probe, ec);
            return true;
        }

        std::vector<std::filesystem::path> BuildUsmCacheCandidates(
            const std::filesystem::path& srcPath, const std::string& cacheDir)
        {
            namespace fs = std::filesystem;
            std::vector<fs::path> out;
            auto addUnique = [&](const fs::path& p) {
                if (p.empty()) return;
                for (const auto& ex : out)
                    if (ex == p) return;
                out.push_back(p);
            };
            if (!cacheDir.empty())
                addUnique(PathFromUtf8(cacheDir));
            std::error_code ec;
            fs::path tmpDir = fs::temp_directory_path(ec);
            if (!ec && !tmpDir.empty())
                addUnique(tmpDir / "ProjectDivaFT_usm");
#ifdef _WIN32
            wchar_t exeBuf[MAX_PATH] = {};
            const DWORD exeLen = GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
            if (exeLen > 0 && exeLen < MAX_PATH)
                addUnique(fs::path(exeBuf).parent_path() / ".usm_cache");
#endif
            addUnique(srcPath.parent_path() / ".usm_cache");
            return out;
        }
    }

    bool IsUsmVideoPath(const std::string& path)
    {
        if (path.size() < 4) return false;
        std::string ext = path.substr(path.size() - 4);
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return ext == ".usm";
    }

    bool PrepareUsmVideoFile(const std::string& usmPath, const std::string& cacheDir,
                             std::string& outPreparedPath, std::string& outError)
    {
        namespace fs = std::filesystem;
        outPreparedPath.clear();
        outError.clear();

        std::error_code ec;
        const fs::path srcPath = PathFromUtf8(usmPath);
        if (!fs::is_regular_file(srcPath, ec))
        {
            outError = "USM file not found";
            return false;
        }
        const uint64_t fileSize = static_cast<uint64_t>(fs::file_size(srcPath, ec));
        if (ec || fileSize < 32)
        {
            outError = "Truncated USM file";
            return false;
        }
        const int64_t mtime = static_cast<int64_t>(fs::last_write_time(srcPath, ec).time_since_epoch().count());

        const std::string normKeyPath = NormKeyPath(usmPath);
        char keyBuf[64];
        const uint64_t hash = Fnv1a64(normKeyPath + ":" + std::to_string(fileSize) + ":" + std::to_string(mtime));
        std::snprintf(keyBuf, sizeof(keyBuf), "usm3_%016llx", static_cast<unsigned long long>(hash));

        const uint8_t ebmlMagic[4] = { 0x1A, 0x45, 0xDF, 0xA3 };
        const uint8_t tsMagic[1] = { 0x47 };
        const uint8_t mp4Magic[4] = { 'f', 't', 'y', 'p' };

        const auto candidates = BuildUsmCacheCandidates(srcPath, cacheDir);
        // Check cache across all candidate locations first (avoids re-demuxing if already cached anywhere).
        for (const auto& dir : candidates)
        {
            const fs::path cw = dir / (std::string(keyBuf) + ".webm");
            const fs::path ct = dir / (std::string(keyBuf) + ".ts");
            const fs::path cm = dir / (std::string(keyBuf) + ".mp4");
            if (fs::is_regular_file(cw, ec) && fs::file_size(cw, ec) > 64 &&
                HasValidHeaderMagic(cw, ebmlMagic, sizeof(ebmlMagic)))
            {
                outPreparedPath = PathToUtf8(cw);
                return true;
            }
            if (fs::is_regular_file(ct, ec) && fs::file_size(ct, ec) > 188 &&
                HasValidHeaderMagic(ct, tsMagic, sizeof(tsMagic)))
            {
                outPreparedPath = PathToUtf8(ct);
                return true;
            }
            if (fs::is_regular_file(cm, ec) && fs::file_size(cm, ec) > 16 &&
                HasValidHeaderMagic(cm, mp4Magic, sizeof(mp4Magic)))
            {
                outPreparedPath = PathToUtf8(cm);
                return true;
            }
        }

        // Pick the first truly writable cache directory (handles sandboxed/low-integrity TEMP or read-only mod dirs).
        fs::path cacheRoot;
        for (const auto& dir : candidates)
        {
            if (IsCacheDirWritable(dir, keyBuf))
            {
                cacheRoot = dir;
                break;
            }
        }
        if (cacheRoot.empty())
        {
            outError = "No writable USM cache directory";
            return false;
        }

        const fs::path webmPath = cacheRoot / (std::string(keyBuf) + ".webm");
        const fs::path tsPath = cacheRoot / (std::string(keyBuf) + ".ts");
        const fs::path mp4Path = cacheRoot / (std::string(keyBuf) + ".mp4");

        std::ifstream in(srcPath, std::ios::binary);
        if (!in)
        {
            outError = "Cannot open USM file";
            return false;
        }

        const fs::path ivfPartial = cacheRoot / (std::string(keyBuf) + ".ivf.partial");
        const fs::path tsPartial = cacheRoot / (std::string(keyBuf) + ".ts.partial");
        const fs::path mp4Partial = cacheRoot / (std::string(keyBuf) + ".mp4.partial");
        const fs::path webmPartial = cacheRoot / (std::string(keyBuf) + ".webm.partial");

        std::ofstream rawOut;
        std::unique_ptr<TsWriter> tsWriter;
        CriUsmVideoMask videoMask;
        bool isTs = false;
        bool isMp4 = false;
        int chosenChannel = -1;
        uint64_t packets = 0;
        uint64_t offset = 0;
        std::vector<uint8_t> payloadBuf;

        while (offset + 32 <= fileSize)
        {
            uint8_t h[32] {};
            if (!in.read(reinterpret_cast<char*>(h), 32)) break;
            if (offset == 0 && std::memcmp(h, "CRID", 4) != 0)
            {
                outError = "Not a CRI USM file";
                break;
            }
            // Allow trailing zero padding after last chunk
            if (h[0] == 0 && h[1] == 0 && h[2] == 0 && h[3] == 0)
                break;

            const uint64_t size = BE32(h + 4);
            const uint64_t dataOffset = BE16(h + 8);
            const uint64_t padding = BE16(h + 10);
            const uint8_t chno = h[12];
            const uint16_t dtype = BE16(h + 14);
            const uint64_t consumed = 8 + size;
            if (size < 24 || size > 64ull * 1024 * 1024 || dataOffset < 24 ||
                dataOffset + padding > size || consumed > fileSize - offset)
            {
                if (packets > 0) break; // tolerate trailing garbage after valid stream
                outError = "Corrupted USM chunk";
                break;
            }

            const uint64_t payload = size - dataOffset - padding;
            if (dataOffset > 24)
                in.seekg(static_cast<std::streamoff>(dataOffset - 24), std::ios::cur);

            const bool isVideo = (std::memcmp(h, "@SFV", 4) == 0) &&
                ((dtype & 3u) == 0) && payload > 0 &&
                (chosenChannel < 0 || chosenChannel == chno);

            if (isVideo)
            {
                chosenChannel = chno;
                if (payload > 16ull * 1024 * 1024)
                {
                    outError = "Oversized USM video payload";
                    break;
                }
                payloadBuf.resize(static_cast<size_t>(payload));
                if (!in.read(reinterpret_cast<char*>(payloadBuf.data()), static_cast<std::streamsize>(payload)))
                {
                    outError = "Truncated USM payload";
                    break;
                }

                if (packets == 0)
                {
                    int detected = DetectVideoPayloadCodec(payloadBuf.data(), payloadBuf.size());
                    if (detected == 0 && payloadBuf.size() >= 0x240u)
                    {
                        // Probe common CRI/SEGA USM video XOR keys when packet 0 is encrypted
                        // CRI uses several well-known 64-bit masks in shipped
                        // Future Tone/Project DIVA USMs. Keep legacy short keys
                        // too because older packs use those variants.
                        static constexpr uint64_t kCandidateKeys[] = {
                            0x0000000000000001ull,
                            0x00B8F21B207DFFFFull,
                            0x000044C500000000ull,
                            0x0000000000004445ull,
                            0x000000000013F11Full,
                            0x00000000207DFFFFull
                        };
                        for (uint64_t key : kCandidateKeys)
                        {
                            CriUsmVideoMask probeMask;
                            probeMask.Init(key);
                            std::vector<uint8_t> trial = payloadBuf;
                            probeMask.DecryptInPlace(trial.data(), trial.size());
                            const int d2 = DetectVideoPayloadCodec(trial.data(), trial.size());
                            if (d2 != 0)
                            {
                                videoMask = probeMask;
                                payloadBuf.swap(trial);
                                detected = d2;
                                break;
                            }
                        }
                    }

                    if (detected == 1)
                    {
                        isTs = false;
                        rawOut.open(ivfPartial, std::ios::binary | std::ios::trunc);
                        if (!rawOut)
                        {
                            outError = "Cannot create IVF temp file '" + PathToUtf8(ivfPartial) + "' errno=" + std::to_string(errno) + " (" + std::strerror(errno) + ")";
                            break;
                        }
                    }
                    else if (detected == 4)
                    {
                        isMp4 = true;
                        rawOut.open(mp4Partial, std::ios::binary | std::ios::trunc);
                        if (!rawOut) { outError = "Cannot create MP4 temp file"; break; }
                    }
                    else if (detected == 2 || detected == 3)
                    {
                        const uint8_t tsCodec = (detected == 2) ? 0x02 : 0x1B;
                        isTs = true;
                        rawOut.open(tsPartial, std::ios::binary | std::ios::trunc);
                        if (!rawOut) { outError = "Cannot create TS temp file"; break; }
                        tsWriter = std::make_unique<TsWriter>(TsWriter{ rawOut, tsCodec, 0, 0, {} });
                    }
                    else
                    {
                        outError = "Unsupported or encrypted USM video codec";
                        break;
                    }
                }
                else if (videoMask.enabled)
                {
                    videoMask.DecryptInPlace(payloadBuf.data(), payloadBuf.size());
                }

                if (!isTs || isMp4)
                {
                    rawOut.write(reinterpret_cast<const char*>(payloadBuf.data()), static_cast<std::streamsize>(payload));
                }
                else if (tsWriter)
                {
                    const uint64_t ticks = BE32(h + 16);
                    const uint64_t clockRate = BE32(h + 20);
                    const uint64_t pts90k = clockRate > 0 ? (ticks * 90000ull / clockRate) : (packets * 3000ull);
                    tsWriter->WriteFrame(payloadBuf.data(), payloadBuf.size(), pts90k, (packets % 10) == 0);
                }
                ++packets;
            }
            else if (payload > 0)
            {
                in.seekg(static_cast<std::streamoff>(payload), std::ios::cur);
            }

            if (padding > 0)
                in.seekg(static_cast<std::streamoff>(padding), std::ios::cur);
            offset += consumed;
        }

        if (rawOut.is_open()) rawOut.close();

        if (!outError.empty() || packets == 0)
        {
            fs::remove(ivfPartial, ec);
            fs::remove(tsPartial, ec);
            fs::remove(mp4Partial, ec);
            if (outError.empty()) outError = "USM contains no playable video stream";
            return false;
        }

        if (isTs)
        {
            fs::remove(tsPath, ec);
            ec.clear();
            fs::rename(tsPartial, tsPath, ec);
            if (ec) { fs::remove(tsPartial, ec); outError = ec.message(); return false; }
            outPreparedPath = PathToUtf8(tsPath);
            return true;
        }

        if (isMp4)
        {
            fs::remove(mp4Path, ec);
            ec.clear();
            fs::rename(mp4Partial, mp4Path, ec);
            if (ec) { fs::remove(mp4Partial, ec); outError = ec.message(); return false; }
            outPreparedPath = PathToUtf8(mp4Path);
            return true;
        }

        const bool muxOk = MuxIvfToWebm(ivfPartial, webmPartial, outError);
        fs::remove(ivfPartial, ec);
        if (!muxOk)
        {
            fs::remove(webmPartial, ec);
            return false;
        }
        fs::remove(webmPath, ec);
        ec.clear();
        fs::rename(webmPartial, webmPath, ec);
        if (ec) { fs::remove(webmPartial, ec); outError = ec.message(); return false; }
        outPreparedPath = PathToUtf8(webmPath);
        return true;
    }
}
