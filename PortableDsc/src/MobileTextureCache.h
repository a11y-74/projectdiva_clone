#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace Comfy::Diva3D
{
    using u8 = std::uint8_t;
    using u16 = std::uint16_t;
    using u32 = std::uint32_t;
    // Khronos GLES 3.0 core compressed ETC2/EAC texture formats (mandatory on Android, iOS, and ANGLE)
    constexpr u32 kGlCompressedRgb8Etc2 = 0x9274;
    constexpr u32 kGlCompressedRgba8Etc2Eac = 0x9278;

    namespace Etc2Detail
    {
        // OpenGL ES 3.0 Spec Table C.3 (ETC1/ETC2 intensity modifier tables)
        // 2-bit selector (msb, lsb): 00 -> +small, 01 -> +large, 10 -> -small, 11 -> -large
        constexpr int kRgbMod[8][4] = {
            {  2,   8,  -2,   -8 },
            {  5,  17,  -5,  -17 },
            {  9,  29,  -9,  -29 },
            { 13,  42, -13,  -42 },
            { 18,  60, -18,  -60 },
            { 24,  80, -24,  -80 },
            { 33, 106, -33, -106 },
            { 47, 183, -47, -183 },
        };

        // OpenGL ES 3.0 Spec Table C.12 (EAC alpha modifier tables)
        constexpr int kEacMod[16][8] = {
            { -3, -6,  -9, -15, 2, 5, 8, 14 },
            { -3, -7, -10, -13, 2, 6, 9, 12 },
            { -2, -5,  -8, -13, 1, 4, 7, 12 },
            { -2, -4,  -6, -13, 1, 3, 5, 12 },
            { -3, -6,  -8, -12, 2, 5, 7, 11 },
            { -3, -7,  -9, -11, 2, 6, 8, 10 },
            { -4, -7,  -8, -11, 3, 6, 7, 10 },
            { -3, -5,  -8, -11, 2, 4, 7, 10 },
            { -2, -6,  -8, -10, 1, 5, 7,  9 },
            { -2, -5,  -8, -10, 1, 4, 7,  9 },
            { -2, -4,  -8, -10, 1, 3, 7,  9 },
            { -2, -5,  -7, -10, 1, 4, 6,  9 },
            { -3, -4,  -7, -10, 2, 3, 6,  9 },
            { -1, -2,  -3, -10, 0, 1, 2,  9 },
            { -4, -6,  -8,  -9, 3, 5, 7,  8 },
            { -3, -5,  -7,  -9, 2, 4, 6,  8 },
        };

        inline int Clamp255(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

        // Encodes an 8-pixel subblock with either 4-bit (Individual) or 5-bit (Differential) base RGB
        struct SubblockResult
        {
            int r = 0, g = 0, b = 0; // 4-bit (0..15) or 5-bit (0..31)
            int table = 0;
            int err = std::numeric_limits<int>::max();
            u8 idx[8] = {};
        };

        inline SubblockResult FitRgbSubblockBits(const u8 pixels[8][3], int bits)
        {
            int sr = 0, sg = 0, sb = 0;
            int minL = 255 * 3, maxL = 0;
            for (int i = 0; i < 8; ++i)
            {
                const int r = pixels[i][0], g = pixels[i][1], b = pixels[i][2];
                sr += r; sg += g; sb += b;
                const int l = r + g + b;
                if (l < minL) minL = l;
                if (l > maxL) maxL = l;
            }
            SubblockResult best;
            int br, bg, bb;
            if (bits == 5)
            {
                best.r = std::clamp((sr * 31 + 1020) / 2040, 0, 31);
                best.g = std::clamp((sg * 31 + 1020) / 2040, 0, 31);
                best.b = std::clamp((sb * 31 + 1020) / 2040, 0, 31);
                br = (best.r << 3) | (best.r >> 2);
                bg = (best.g << 3) | (best.g >> 2);
                bb = (best.b << 3) | (best.b >> 2);
            }
            else
            {
                best.r = std::clamp((sr * 15 + 1020) / 2040, 0, 15);
                best.g = std::clamp((sg * 15 + 1020) / 2040, 0, 15);
                best.b = std::clamp((sb * 15 + 1020) / 2040, 0, 15);
                br = (best.r << 4) | best.r;
                bg = (best.g << 4) | best.g;
                bb = (best.b << 4) | best.b;
            }

            if (minL == maxL)
            {
                const int d3 = (pixels[0][0] - br) + (pixels[0][1] - bg) + (pixels[0][2] - bb);
                const u8 sel = (d3 >= 0) ? 0u : 2u;
                const int mod = kRgbMod[0][sel];
                const int dr = pixels[0][0] - Clamp255(br + mod);
                const int dg = pixels[0][1] - Clamp255(bg + mod);
                const int db = pixels[0][2] - Clamp255(bb + mod);
                best.table = 0;
                best.err = (dr * dr + dg * dg + db * db) * 8;
                std::memset(best.idx, sel, 8);
                return best;
            }

            int delta3[8];
            int maxAbsD3 = 0;
            for (int i = 0; i < 8; ++i)
            {
                const int d3 = (pixels[i][0] - br) + (pixels[i][1] - bg) + (pixels[i][2] - bb);
                delta3[i] = d3;
                const int a = d3 < 0 ? -d3 : d3;
                if (a > maxAbsD3) maxAbsD3 = a;
            }
            const int targetLarge = (maxAbsD3 + 1) / 3;
            int tCenter = 0;
            static constexpr int kLargeMod[8] = { 8, 17, 29, 42, 60, 80, 106, 183 };
            while (tCenter < 7 && kLargeMod[tCenter] < targetLarge) ++tCenter;
            const int tFirst = (tCenter > 0) ? (tCenter - 1) : 0;
            const int tLast = (tCenter < 7) ? (tCenter + 1) : 7;

            for (int t = tFirst; t <= tLast; ++t)
            {
                const int sm = kRgbMod[t][0];
                const int lg = kRgbMod[t][1];
                const int thresh3 = ((sm + lg) * 3) >> 1;
                int cand[4][3];
                for (int m = 0; m < 4; ++m)
                {
                    const int d = kRgbMod[t][m];
                    cand[m][0] = Clamp255(br + d);
                    cand[m][1] = Clamp255(bg + d);
                    cand[m][2] = Clamp255(bb + d);
                }
                int totalErr = 0;
                u8 curIdx[8];
                for (int i = 0; i < 8; ++i)
                {
                    const int d3 = delta3[i];
                    const u8 pm = (d3 >= 0) ? ((d3 > thresh3) ? 1u : 0u) : ((-d3 > thresh3) ? 3u : 2u);
                    curIdx[i] = pm;
                    const int dr = pixels[i][0] - cand[pm][0];
                    const int dg = pixels[i][1] - cand[pm][1];
                    const int db = pixels[i][2] - cand[pm][2];
                    totalErr += dr * dr + dg * dg + db * db;
                    if (totalErr >= best.err) break;
                }
                if (totalErr < best.err)
                {
                    best.err = totalErr;
                    best.table = t;
                    std::memcpy(best.idx, curIdx, 8);
                }
            }
            return best;
        }

        // Encodes a 4x4 block (rgba[16][4], row-major y*4+x) into 8 bytes of ETC2 RGB8
        // Uses 5-bit Differential Mode (2x color precision!) whenever subblock deltas fit in [-4, +3],
        // falling back to 4-bit Individual Mode for sharp high-contrast edges.
        inline void EncodeEtc2RgbBlock(const u8 rgba[16][4], u8 out[8])
        {
            const u8 r0 = rgba[0][0], g0 = rgba[0][1], b0 = rgba[0][2];
            bool allSame = true;
            for (int i = 1; i < 16; ++i)
            {
                if (rgba[i][0] != r0 || rgba[i][1] != g0 || rgba[i][2] != b0) { allSame = false; break; }
            }
            if (allSame)
            {
                // 5-bit Differential solid block: delta=(0,0,0), diff=1 -> 2x finer color accuracy!
                const int r5 = (r0 * 31 + 127) / 255;
                const int g5 = (g0 * 31 + 127) / 255;
                const int b5 = (b0 * 31 + 127) / 255;
                const int br = (r5 << 3) | (r5 >> 2);
                const int bg = (g5 << 3) | (g5 >> 2);
                const int bb = (b5 << 3) | (b5 >> 2);
                const int d3 = (r0 - br) + (g0 - bg) + (b0 - bb);
                const u8 msb = (d3 < 0) ? 0xFFu : 0x00u;
                out[0] = static_cast<u8>(r5 << 3);
                out[1] = static_cast<u8>(g5 << 3);
                out[2] = static_cast<u8>(b5 << 3);
                out[3] = 2; // table 0, table 0, diff=1, flip=0
                out[4] = msb; out[5] = msb;
                out[6] = 0;   out[7] = 0;
                return;
            }

            u8 v0[8][3], v1[8][3], h0[8][3], h1[8][3];
            int vi0 = 0, vi1 = 0, hi0 = 0, hi1 = 0;
            for (int x = 0; x < 4; ++x)
            {
                for (int y = 0; y < 4; ++y)
                {
                    const u8* px = rgba[y * 4 + x];
                    if (x < 2) { v0[vi0][0] = px[0]; v0[vi0][1] = px[1]; v0[vi0][2] = px[2]; ++vi0; }
                    else       { v1[vi1][0] = px[0]; v1[vi1][1] = px[1]; v1[vi1][2] = px[2]; ++vi1; }
                    if (y < 2) { h0[hi0][0] = px[0]; h0[hi0][1] = px[1]; h0[hi0][2] = px[2]; ++hi0; }
                    else       { h1[hi1][0] = px[0]; h1[hi1][1] = px[1]; h1[hi1][2] = px[2]; ++hi1; }
                }
            }

            auto trySplit = [](const u8 a[8][3], const u8 b[8][3], SubblockResult& out0, SubblockResult& out1, bool& outDiff) -> int {
                // Fast check whether 5-bit differential mode is valid (|dR|,|dG|,|dB| in [-4, 3] without ETC2 overflow)
                int sr0 = 0, sg0 = 0, sb0 = 0, sr1 = 0, sg1 = 0, sb1 = 0;
                for (int i = 0; i < 8; ++i)
                {
                    sr0 += a[i][0]; sg0 += a[i][1]; sb0 += a[i][2];
                    sr1 += b[i][0]; sg1 += b[i][1]; sb1 += b[i][2];
                }
                const int r0_5 = std::clamp((sr0 * 31 + 1020) / 2040, 0, 31);
                const int g0_5 = std::clamp((sg0 * 31 + 1020) / 2040, 0, 31);
                const int b0_5 = std::clamp((sb0 * 31 + 1020) / 2040, 0, 31);
                const int r1_5 = std::clamp((sr1 * 31 + 1020) / 2040, 0, 31);
                const int g1_5 = std::clamp((sg1 * 31 + 1020) / 2040, 0, 31);
                const int b1_5 = std::clamp((sb1 * 31 + 1020) / 2040, 0, 31);
                const int dr = r1_5 - r0_5, dg = g1_5 - g0_5, db = b1_5 - b0_5;
                if (dr >= -4 && dr <= 3 && dg >= -4 && dg <= 3 && db >= -4 && db <= 3)
                {
                    out0 = FitRgbSubblockBits(a, 5);
                    out1 = FitRgbSubblockBits(b, 5);
                    outDiff = true;
                    return out0.err + out1.err;
                }
                out0 = FitRgbSubblockBits(a, 4);
                out1 = FitRgbSubblockBits(b, 4);
                outDiff = false;
                return out0.err + out1.err;
            };

            SubblockResult rv0, rv1, rh0, rh1;
            bool vDiff = false, hDiff = false;
            const int vErr = trySplit(v0, v1, rv0, rv1, vDiff);
            const int hErr = trySplit(h0, h1, rh0, rh1, hDiff);

            const bool flip = hErr < vErr;
            const bool diff = flip ? hDiff : vDiff;
            const SubblockResult& s0 = flip ? rh0 : rv0;
            const SubblockResult& s1 = flip ? rh1 : rv1;

            if (diff)
            {
                const int dr = (s1.r - s0.r) & 7;
                const int dg = (s1.g - s0.g) & 7;
                const int db = (s1.b - s0.b) & 7;
                out[0] = static_cast<u8>((s0.r << 3) | dr);
                out[1] = static_cast<u8>((s0.g << 3) | dg);
                out[2] = static_cast<u8>((s0.b << 3) | db);
                out[3] = static_cast<u8>((s0.table << 5) | (s1.table << 2) | 2 | (flip ? 1 : 0)); // diff=1
            }
            else
            {
                out[0] = static_cast<u8>((s0.r << 4) | s1.r);
                out[1] = static_cast<u8>((s0.g << 4) | s1.g);
                out[2] = static_cast<u8>((s0.b << 4) | s1.b);
                out[3] = static_cast<u8>((s0.table << 5) | (s1.table << 2) | (flip ? 1 : 0)); // diff=0
            }

            u16 msbBits = 0;
            u16 lsbBits = 0;
            int i0 = 0, i1 = 0;
            for (int x = 0; x < 4; ++x)
            {
                for (int y = 0; y < 4; ++y)
                {
                    const int bitIdx = x * 4 + y; // ETC2 column-major pixel index
                    const bool inSub0 = flip ? (y < 2) : (x < 2);
                    const u8 sel = inSub0 ? s0.idx[i0++] : s1.idx[i1++];
                    // sel: 0=(0,0), 1=(0,1), 2=(1,0), 3=(1,1) -> msb=(sel>>1), lsb=(sel&1)
                    if (sel & 2) msbBits |= static_cast<u16>(1u << bitIdx);
                    if (sel & 1) lsbBits |= static_cast<u16>(1u << bitIdx);
                }
            }
            out[4] = static_cast<u8>(msbBits >> 8);
            out[5] = static_cast<u8>(msbBits & 0xFF);
            out[6] = static_cast<u8>(lsbBits >> 8);
            out[7] = static_cast<u8>(lsbBits & 0xFF);
        }

        // Encodes 4x4 alpha values into 8 bytes of EAC 8-bit alpha
        inline void EncodeEacAlphaBlock(const u8 rgba[16][4], u8 out[8])
        {
            u8 alphaCol[16]; // Column-major: idx = x * 4 + y
            int minA = 255, maxA = 0;
            for (int x = 0; x < 4; ++x)
            {
                for (int y = 0; y < 4; ++y)
                {
                    const u8 a = rgba[y * 4 + x][3];
                    alphaCol[x * 4 + y] = a;
                    if (a < minA) minA = a;
                    if (a > maxA) maxA = a;
                }
            }
            if (minA == maxA)
            {
                out[0] = static_cast<u8>(minA);
                out[1] = 0; // multiplier=0, table=0 -> constant alpha = base_codeword
                std::memset(out + 2, 0, 6);
                return;
            }
            const int base = std::clamp((minA + maxA + 1) / 2, 0, 255);
            const int range = maxA - minA;
            static constexpr int kCandidateTables[2] = { 0, 8 };
            static constexpr int kTableSpan[2] = { 29, 19 };

            int bestErr = std::numeric_limits<int>::max();
            int bestTable = 0;
            int bestMul = 1;
            u8 bestIdx[16] = {};

            for (int ti = 0; ti < 2; ++ti)
            {
                const int tbl = kCandidateTables[ti];
                const int mul = std::clamp((range + kTableSpan[ti] / 2) / kTableSpan[ti], 1, 15);
                // Ordered: vals[3] <= vals[2] <= vals[1] <= vals[0] <= vals[4] <= vals[5] <= vals[6] <= vals[7]
                int v[8];
                for (int k = 0; k < 8; ++k)
                    v[k] = Clamp255(base + kEacMod[tbl][k] * mul);
                const int mMid = v[0] + v[4];
                const int mNeg01 = v[0] + v[1], mNeg12 = v[1] + v[2], mNeg23 = v[2] + v[3];
                const int mPos45 = v[4] + v[5], mPos56 = v[5] + v[6], mPos67 = v[6] + v[7];
                int err = 0;
                u8 curIdx[16];
                for (int p = 0; p < 16; ++p)
                {
                    const int a = alphaCol[p];
                    const int a2 = a * 2;
                    u8 pk;
                    if (a2 < mMid)
                        pk = (a2 < mNeg12) ? ((a2 < mNeg23) ? 3u : 2u) : ((a2 < mNeg01) ? 1u : 0u);
                    else
                        pk = (a2 >= mPos56) ? ((a2 >= mPos67) ? 7u : 6u) : ((a2 >= mPos45) ? 5u : 4u);
                    curIdx[p] = pk;
                    const int d = a - v[pk];
                    err += d * d;
                    if (err >= bestErr) break;
                }
                if (err < bestErr)
                {
                    bestErr = err;
                    bestTable = tbl;
                    bestMul = mul;
                    std::memcpy(bestIdx, curIdx, 16);
                }
            }

            out[0] = static_cast<u8>(base);
            out[1] = static_cast<u8>((bestMul << 4) | (bestTable & 0x0F));
            // Pack 16 x 3-bit indices big-endian: pixel 0 in bits 47..45, ..., pixel 15 in bits 2..0
            uint64_t packed = 0;
            for (int p = 0; p < 16; ++p)
                packed = (packed << 3) | (bestIdx[p] & 7u);
            out[2] = static_cast<u8>((packed >> 40) & 0xFF);
            out[3] = static_cast<u8>((packed >> 32) & 0xFF);
            out[4] = static_cast<u8>((packed >> 24) & 0xFF);
            out[5] = static_cast<u8>((packed >> 16) & 0xFF);
            out[6] = static_cast<u8>((packed >> 8) & 0xFF);
            out[7] = static_cast<u8>(packed & 0xFF);
        }
    }

    inline void EncodeRGBA8ToETC2(const u8* rgba, int w, int h, bool withAlpha, std::vector<u8>& outBytes)
    {
        const int bx = std::max(1, (w + 3) / 4);
        const int by = std::max(1, (h + 3) / 4);
        const size_t blockSize = withAlpha ? 16 : 8;
        outBytes.resize(static_cast<size_t>(bx) * by * blockSize);
        u8 block[16][4];
        for (int ty = 0; ty < by; ++ty)
        {
            for (int tx = 0; tx < bx; ++tx)
            {
                for (int py = 0; py < 4; ++py)
                {
                    const int sy = std::min(h - 1, ty * 4 + py);
                    for (int px = 0; px < 4; ++px)
                    {
                        const int sx = std::min(w - 1, tx * 4 + px);
                        const u8* src = rgba + (static_cast<size_t>(sy) * w + sx) * 4;
                        std::memcpy(block[py * 4 + px], src, 4);
                    }
                }
                u8* dst = outBytes.data() + (static_cast<size_t>(ty) * bx + tx) * blockSize;
                if (withAlpha)
                {
                    Etc2Detail::EncodeEacAlphaBlock(block, dst);
                    Etc2Detail::EncodeEtc2RgbBlock(block, dst + 8);
                }
                else
                {
                    Etc2Detail::EncodeEtc2RgbBlock(block, dst);
                }
            }
        }
    }

    inline uint64_t HashTextureMipBytes(u32 tag, int w, int h, const u8* data, size_t size)
    {
        // v2 salt: invalidates old 4-bit-only ETC2 cache entries so upgraded 5-bit Differential ETC2 regenerates cleanly
        uint64_t hash = 14695981039346656037ull ^ 0x4554433256320002ull;
        auto mix = [&](uint64_t v) { hash = (hash ^ v) * 1099511628211ull; };
        mix(tag);
        mix(static_cast<uint64_t>(w));
        mix(static_cast<uint64_t>(h));
        mix(static_cast<uint64_t>(size));
        // Sample full small textures or strided chunks for large textures (>64KB) for instant hashing
        const size_t step = (size > 65536) ? (size / 4096) : 1;
        for (size_t i = 0; i < size; i += step)
            hash = (hash ^ data[i]) * 1099511628211ull;
        if (size > 0) hash = (hash ^ data[size - 1]) * 1099511628211ull;
        return hash;
    }

    inline bool LoadCachedEtc2Mip(const std::filesystem::path& cacheRoot, uint64_t hash,
        u32 expectedGlFmt, int expectedW, int expectedH, std::vector<u8>& outBytes)
    {
        if (cacheRoot.empty()) return false;
        std::ostringstream fn;
        fn << std::hex << hash << ".dtex";
        std::ifstream in(cacheRoot / fn.str(), std::ios::binary);
        if (!in) return false;
        u32 hdr[5] = {};
        if (!in.read(reinterpret_cast<char*>(hdr), sizeof(hdr))) return false;
        if (hdr[0] != 0x58545644u /* 'DVTX' */ || hdr[1] != expectedGlFmt ||
            static_cast<int>(hdr[2]) != expectedW || static_cast<int>(hdr[3]) != expectedH ||
            hdr[4] == 0 || hdr[4] > 64 * 1024 * 1024)
            return false;
        outBytes.resize(hdr[4]);
        return static_cast<bool>(in.read(reinterpret_cast<char*>(outBytes.data()), hdr[4]));
    }

    inline void SaveCachedEtc2Mip(const std::filesystem::path& cacheRoot, uint64_t hash,
        u32 glFmt, int w, int h, const std::vector<u8>& bytes)
    {
        if (cacheRoot.empty() || bytes.empty()) return;
        std::error_code ec;
        std::filesystem::create_directories(cacheRoot, ec);
        std::ostringstream fn;
        fn << std::hex << hash << ".dtex";
        const auto finalPath = cacheRoot / fn.str();
        const auto tmpPath = cacheRoot / (fn.str() + ".tmp");
        std::ofstream out(tmpPath, std::ios::binary | std::ios::trunc);
        if (!out) return;
        const u32 hdr[5] = {
            0x58545644u, glFmt, static_cast<u32>(w), static_cast<u32>(h),
            static_cast<u32>(bytes.size())
        };
        if (out.write(reinterpret_cast<const char*>(hdr), sizeof(hdr)) &&
            out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
        {
            out.close();
            std::filesystem::rename(tmpPath, finalPath, ec);
        }
    }
}
