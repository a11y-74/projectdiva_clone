#pragma once
#include "Types.h"
#include "Graphics/TexSet.h"
#include "IO/File.h"
#include "PortableRenderer2D.h"
#include "PortableComfyPlatform.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#ifndef STBTT_STATIC
#define STBTT_STATIC
#endif
#ifndef STB_TRUETYPE_IMPLEMENTATION
#define STB_TRUETYPE_IMPLEMENTATION
#endif
#include "ImGui/Core/imstb_truetype.h"

namespace Comfy::PortableDsc
{
    // Real proportional TrueType/OpenType (.otf / .ttf) font renderer using stb_truetype.
    // Loads the font binary via IO::File (works on PC, Android AAssetManager, and iOS bundle)
    // and dynamically shelf-packs rasterized glyphs into a GPU RGBA8 atlas with true
    // proportional advances, kerning, and baseline metrics.
    class PortableTrueTypeFont
    {
    public:
        static constexpr i32 kAtlasW = 1024;
        static constexpr i32 kAtlasH = 1024;
        static constexpr f32 kBakePx = 48.0f;

        bool Load(const char* virtualPath)
        {
            loaded = false;
            fontBytes.clear();
            glyphs.clear();
            atlasRgba.clear();
            shelfX = 2;
            shelfY = 2;
            shelfH = 0;
            atlasDirty = false;
            if (!IO::File::ReadAllBytes(virtualPath, fontBytes) || fontBytes.empty())
                return false;
            if (!stbtt_InitFont(&info, fontBytes.data(), 0))
            {
                fontBytes.clear();
                return false;
            }
            bakeScale = stbtt_ScaleForPixelHeight(&info, kBakePx);
            int a = 0, d = 0, lg = 0;
            stbtt_GetFontVMetrics(&info, &a, &d, &lg);
            ascentPx = static_cast<f32>(a) * bakeScale;
            descentPx = static_cast<f32>(d) * bakeScale;
            lineHeightPx = (static_cast<f32>(a - d) * bakeScale);
            atlasRgba.assign(static_cast<size_t>(kAtlasW * kAtlasH * 4), 0);
            loaded = true;
            // Pre-bake ASCII, Cyrillic, and PlayStation symbols up front so the atlas
            // uploads once cleanly without mid-frame reallocations.
            for (u32 cp = 0x20; cp <= 0x7E; ++cp) EnsureGlyph(cp);
            for (u32 cp = 0x0410; cp <= 0x044F; ++cp) EnsureGlyph(cp);
            EnsureGlyph(0x0401); EnsureGlyph(0x0451); // Ё ё
            EnsureGlyph(0x00D7); // ×
            EnsureGlyph(0x25B3); // △
            EnsureGlyph(0x25A1); // □
            EnsureGlyph(0x25CB); // ○
            EnsureGlyph(0x2661); // ♡
            EnsureGlyph(0x2605); // ★
            return true;
        }

        void ReleaseGpu(Render::Renderer2D& renderer)
        {
            auto backend = GetRenderer2DBackend(renderer);
            if (gpuTex)
            {
                if (backend) backend->FreeTexture(gpuTex.get());
                gpuTex.reset();
            }
            for (auto& oldTex : retiredTexes)
            {
                if (oldTex && backend) backend->FreeTexture(oldTex.get());
            }
            retiredTexes.clear();
            atlasDirty = !glyphs.empty();
        }

        bool IsLoaded() const { return loaded; }

        vec2 Measure(std::string_view text, f32 pixelHeight) const
        {
            if (!loaded || text.empty() || pixelHeight <= 0.0f)
                return vec2(0.0f);
            const f32 sc = pixelHeight / kBakePx;
            f32 x = 0.0f;
            u32 prevCp = 0;
            size_t i = 0;
            while (i < text.size())
            {
                const u32 cp = DecodeUtf8(text, i);
                if (cp == 0) break;
                if (prevCp != 0)
                    x += static_cast<f32>(stbtt_GetCodepointKernAdvance(&info, static_cast<int>(prevCp), static_cast<int>(cp))) * bakeScale * sc;
                int adv = 0, lsb = 0;
                stbtt_GetCodepointHMetrics(&info, static_cast<int>(cp), &adv, &lsb);
                x += static_cast<f32>(adv) * bakeScale * sc;
                prevCp = cp;
            }
            return vec2(x, pixelHeight);
        }

        void Draw(
            Render::Renderer2D& renderer,
            std::string_view text,
            vec2 pos,
            f32 pixelHeight,
            vec3 color,
            f32 alpha = 1.0f,
            bool centered = false,
            f32 maxWidth = 0.0f) const
        {
            if (!loaded || text.empty() || pixelHeight <= 0.0f || alpha <= 0.001f)
                return;

            // Ensure all glyphs in this string are cached before uploading once
            std::vector<u32> cps;
            cps.reserve(text.size());
            size_t idx = 0;
            while (idx < text.size())
            {
                const u32 cp = DecodeUtf8(text, idx);
                if (cp == 0) break;
                cps.push_back(cp);
                EnsureGlyph(cp);
            }
            if (cps.empty()) return;
            SyncGpuAtlas(renderer);
            if (!gpuTex) return;

            const vec2 measured = Measure(text, pixelHeight);
            f32 effPx = pixelHeight;
            if (maxWidth > 1.0f && measured.x > maxWidth)
                effPx = pixelHeight * (maxWidth / measured.x);
            const f32 sc = effPx / kBakePx;
            const f32 totalW = measured.x * (effPx / pixelHeight);

            f32 penX = centered ? (pos.x - totalW * 0.5f) : pos.x;
            // Visually center cap/x-height box around pos.y when centered, or place top at pos.y
            const f32 baselineY = centered
                ? (pos.y + (ascentPx + descentPx) * 0.5f * sc)
                : (pos.y + ascentPx * sc);

            u32 prevCp = 0;
            for (u32 cp : cps)
            {
                if (prevCp != 0)
                    penX += static_cast<f32>(stbtt_GetCodepointKernAdvance(&info, static_cast<int>(prevCp), static_cast<int>(cp))) * bakeScale * sc;
                const auto it = glyphs.find(cp);
                if (it != glyphs.end())
                {
                    const Glyph& g = it->second;
                    if (g.w > 0 && g.h > 0)
                    {
                        const f32 gx = penX + static_cast<f32>(g.xOff) * sc;
                        const f32 gy = baselineY + static_cast<f32>(g.yOff) * sc;
                        Render::RenderCommand2D cmd(
                            Render::TexSamplerView(gpuTex.get()),
                            vec2(0.0f),
                            vec2(gx, gy),
                            0.0f,
                            vec2(sc, sc),
                            vec4(static_cast<f32>(g.atlasX), static_cast<f32>(g.atlasY), static_cast<f32>(g.w), static_cast<f32>(g.h)),
                            Graphics::AetBlendMode::Normal,
                            alpha);
                        cmd.SetColor(vec4(color, alpha));
                        renderer.Draw(cmd);
                    }
                    penX += g.advancePx * sc;
                }
                prevCp = cp;
            }
        }

    private:
        struct Glyph
        {
            i32 atlasX = 0, atlasY = 0, w = 0, h = 0;
            i32 xOff = 0, yOff = 0;
            f32 advancePx = 0.0f;
        };

        static u32 DecodeUtf8(std::string_view s, size_t& i)
        {
            if (i >= s.size()) return 0;
            const u8 c0 = static_cast<u8>(s[i++]);
            if (c0 < 0x80) return c0;
            if ((c0 & 0xE0) == 0xC0 && i < s.size())
            {
                const u8 c1 = static_cast<u8>(s[i++]);
                return ((c0 & 0x1Fu) << 6) | (c1 & 0x3Fu);
            }
            if ((c0 & 0xF0) == 0xE0 && i + 1 < s.size())
            {
                const u8 c1 = static_cast<u8>(s[i++]);
                const u8 c2 = static_cast<u8>(s[i++]);
                return ((c0 & 0x0Fu) << 12) | ((c1 & 0x3Fu) << 6) | (c2 & 0x3Fu);
            }
            if ((c0 & 0xF8) == 0xF0 && i + 2 < s.size())
            {
                const u8 c1 = static_cast<u8>(s[i++]);
                const u8 c2 = static_cast<u8>(s[i++]);
                const u8 c3 = static_cast<u8>(s[i++]);
                return ((c0 & 0x07u) << 18) | ((c1 & 0x3Fu) << 12) | ((c2 & 0x3Fu) << 6) | (c3 & 0x3Fu);
            }
            return '?';
        }

        void EnsureGlyph(u32 cp) const
        {
            if (glyphs.find(cp) != glyphs.end())
                return;

            Glyph g {};
            int adv = 0, lsb = 0;
            stbtt_GetCodepointHMetrics(&info, static_cast<int>(cp), &adv, &lsb);
            g.advancePx = static_cast<f32>(adv) * bakeScale;

            int bw = 0, bh = 0, xoff = 0, yoff = 0;
            unsigned char* bitmap = stbtt_GetCodepointBitmap(&info, bakeScale, bakeScale, static_cast<int>(cp), &bw, &bh, &xoff, &yoff);
            if (bitmap && bw > 0 && bh > 0)
            {
                if (shelfX + bw + 2 >= kAtlasW)
                {
                    shelfX = 2;
                    shelfY += shelfH + 2;
                    shelfH = 0;
                }
                if (shelfY + bh + 2 < kAtlasH)
                {
                    g.atlasX = shelfX;
                    g.atlasY = shelfY;
                    g.w = bw;
                    g.h = bh;
                    g.xOff = xoff;
                    g.yOff = yoff;
                    for (int row = 0; row < bh; ++row)
                    {
                        // Store bottom-up for Comfy TXP GPU layout (y=0 in SourceRegion samples top of atlas)
                        const int dstY = (kAtlasH - 1) - (shelfY + row);
                        u8* dstRow = atlasRgba.data() + static_cast<size_t>((dstY * kAtlasW + shelfX) * 4);
                        const unsigned char* srcRow = bitmap + static_cast<size_t>(row * bw);
                        for (int col = 0; col < bw; ++col)
                        {
                            dstRow[col * 4 + 0] = 255;
                            dstRow[col * 4 + 1] = 255;
                            dstRow[col * 4 + 2] = 255;
                            dstRow[col * 4 + 3] = srcRow[col];
                        }
                    }
                    shelfX += bw + 2;
                    shelfH = std::max(shelfH, bh);
                    atlasDirty = true;
                }
            }
            if (bitmap)
                stbtt_FreeBitmap(bitmap, nullptr);
            glyphs[cp] = g;
        }

        void SyncGpuAtlas(Render::Renderer2D& renderer) const
        {
            if (!atlasDirty && gpuTex) return;
            // Never destroy an active Graphics::Tex mid-frame while earlier RenderCommand2D
            // entries in the same frame still reference its raw pointer; retire it safely
            // until ReleaseGpu().
            if (gpuTex)
                retiredTexes.push_back(std::move(gpuTex));
            auto tex = std::make_unique<Graphics::Tex>();
            tex->Name = "rodin_wanpaku_otf_atlas";
            Graphics::TexMipMap mip {};
            mip.Size = ivec2(kAtlasW, kAtlasH);
            mip.Format = Graphics::TextureFormat::RGBA8;
            mip.DataSize = static_cast<u32>(atlasRgba.size());
            mip.Data = std::make_unique<u8[]>(mip.DataSize);
            std::memcpy(mip.Data.get(), atlasRgba.data(), mip.DataSize);
            tex->MipMapsArray.emplace_back().push_back(std::move(mip));
            renderer.UploadToGPUFreeCPUMemory(*tex);
            gpuTex = std::move(tex);
            atlasDirty = false;
        }

        bool loaded = false;
        std::vector<u8> fontBytes;
        stbtt_fontinfo info {};
        f32 bakeScale = 1.0f;
        f32 ascentPx = 36.0f;
        f32 descentPx = -10.0f;
        f32 lineHeightPx = 46.0f;
        mutable std::unordered_map<u32, Glyph> glyphs;
        mutable std::vector<u8> atlasRgba;
        mutable i32 shelfX = 2, shelfY = 2, shelfH = 0;
        mutable bool atlasDirty = false;
        mutable std::unique_ptr<Graphics::Tex> gpuTex;
        mutable std::vector<std::unique_ptr<Graphics::Tex>> retiredTexes;
    };
}
