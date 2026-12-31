#include <atomic>
#include "Diva3DPvPlayer.h"
#include "MobileStageVideo.h"
#include "AndroidGl.h"
#include "PlaySession.h"
#include "ChartImport.h"
#include "PortableComfyPlatform.h"
#include "PortableRenderer2D.h"
#include "PortableRenderSession.h"
#include "MobileCustomization.h"
#include "RecordStore.h"
#include "SettingsStore.h"
#include "NativeAudio.h"
#include "AngleEgl.h"
#include "ModSongPack.h"
#include "UsmDemux.h"
#include "Gles3Render2DBackend.h"
#include "AssetStore.h"
#include "Graphics/TexSet.h"
#include "Editor/Chart/RenderWindow/TargetRenderHelper.h"
#include "Editor/Chart/RenderWindow/TargetRenderHelperEx.h"
#include <android/log.h>
#include <chrono>
#include <jni.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <memory>
#include <mutex>
#include <filesystem>
#include <string>
#include <vector>

namespace
{
    std::mutex gameMutex;
    std::unique_ptr<Comfy::PortableDsc::PlaySession> game;
    bool vocalActive = true;

    std::shared_ptr<Comfy::Android::Gles3Render2DBackend> renderBackend;
    Comfy::Diva3D::Diva3DPvPlayer pv3d;
    std::string pv3dRoot, pv3dChart;
    int pendingPv3d = -1;
    bool pv3dHasVideo = false;
    bool pv3dMovieOnly = false;
    bool pv3dAttempted = false;
    uint64_t pv3dGeneration = 0;
    std::unique_ptr<Comfy::Diva3D::MobileStageVideo> wmvBgVideo;
    std::string pendingWmvBgPath;
    double wmvBgOffset = 0.0;
    bool wmvBgAttempted = false;
    GLuint wmvQuadProg = 0, wmvQuadVao = 0, wmvQuadVbo = 0;
    GLint wmvQuadTexLoc = -1, wmvQuadScaleLoc = -1;
    GLuint bgOesTex = 0, bgOesProg = 0, bgOesVao = 0, bgOesVbo = 0;
    GLint bgOesTexLoc = -1, bgOesScaleLoc = -1, bgOesMatLoc = -1;
    bool bgOesFailed = false;

#ifndef GL_TEXTURE_EXTERNAL_OES
#define GL_TEXTURE_EXTERNAL_OES 0x8D65
#endif

    void EnsureBgOesTexGL()
    {
        if (bgOesTex != 0) return;
        glGenTextures(1, &bgOesTex);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, bgOesTex);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, 0);
    }

    void DestroyBgOesGL()
    {
        if (bgOesProg) { glDeleteProgram(bgOesProg); bgOesProg = 0; }
        if (bgOesVbo) { glDeleteBuffers(1, &bgOesVbo); bgOesVbo = 0; }
        if (bgOesVao) { glDeleteVertexArrays(1, &bgOesVao); bgOesVao = 0; }
        if (bgOesTex) { glDeleteTextures(1, &bgOesTex); bgOesTex = 0; }
        bgOesTexLoc = bgOesScaleLoc = bgOesMatLoc = -1;
        bgOesFailed = false;
    }

    bool DrawOesBgQuad(GLuint tex, const float* mat4x4, i32 vw, i32 vh, i32 sw, i32 sh, int scaleMode)
    {
        if (!tex || sw <= 0 || sh <= 0 || bgOesFailed) return false;
        if (!bgOesProg)
        {
            auto compileProgram = [](const char* vsSrc, const char* fsSrc, const char* tag) -> GLuint {
                auto compile = [&](GLenum type, const char* src) -> GLuint {
                    GLuint s = glCreateShader(type);
                    glShaderSource(s, 1, &src, nullptr);
                    glCompileShader(s);
                    GLint ok = 0;
                    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
                    if (!ok) {
                        char log[512] {};
                        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
                        __android_log_print(ANDROID_LOG_WARN, "ComfyVideo", "OES %s shader compile failed: %s", tag, log);
                        glDeleteShader(s);
                        return 0;
                    }
                    return s;
                };
                GLuint vs = compile(GL_VERTEX_SHADER, vsSrc);
                GLuint fs = compile(GL_FRAGMENT_SHADER, fsSrc);
                if (!vs || !fs) {
                    if (vs) glDeleteShader(vs);
                    if (fs) glDeleteShader(fs);
                    return 0;
                }
                GLuint p = glCreateProgram();
                glAttachShader(p, vs);
                glAttachShader(p, fs);
                glBindAttribLocation(p, 0, "aPos");
                glBindAttribLocation(p, 1, "aUv");
                glLinkProgram(p);
                glDeleteShader(vs);
                glDeleteShader(fs);
                GLint linked = 0;
                glGetProgramiv(p, GL_LINK_STATUS, &linked);
                if (!linked) {
                    char log[512] {};
                    glGetProgramInfoLog(p, sizeof(log), nullptr, log);
                    __android_log_print(ANDROID_LOG_WARN, "ComfyVideo", "OES %s program link failed: %s", tag, log);
                    glDeleteProgram(p);
                    return 0;
                }
                return p;
            };
            const char* vs300 = R"(#version 300 es
                layout(location = 0) in vec2 aPos;
                layout(location = 1) in vec2 aUv;
                uniform vec2 uScale;
                uniform mat4 uTexMat;
                out vec2 vUv;
                void main() {
                    gl_Position = vec4(aPos * uScale, 0.0, 1.0);
                    vUv = (uTexMat * vec4(aUv, 0.0, 1.0)).xy;
                })";
            const char* fs300 = R"(#version 300 es
                #extension GL_OES_EGL_image_external_essl3 : require
                precision highp float;
                uniform samplerExternalOES uTex;
                in vec2 vUv;
                out vec4 oColor;
                void main() { oColor = vec4(texture(uTex, vUv).rgb, 1.0); })";
            bgOesProg = compileProgram(vs300, fs300, "ESSL300");
            if (!bgOesProg)
            {
                // Valid ESSL 1.00 fallback for GPUs that expose GL_OES_EGL_image_external without essl3
                const char* vs100 = R"(#version 100
                    attribute vec2 aPos;
                    attribute vec2 aUv;
                    uniform vec2 uScale;
                    uniform mat4 uTexMat;
                    varying vec2 vUv;
                    void main() {
                        gl_Position = vec4(aPos * uScale, 0.0, 1.0);
                        vUv = (uTexMat * vec4(aUv, 0.0, 1.0)).xy;
                    })";
                const char* fs100 = R"(#version 100
                    #extension GL_OES_EGL_image_external : require
                    precision highp float;
                    uniform samplerExternalOES uTex;
                    varying vec2 vUv;
                    void main() { gl_FragColor = vec4(texture2D(uTex, vUv).rgb, 1.0); })";
                bgOesProg = compileProgram(vs100, fs100, "ESSL100_EXT");
            }
            if (!bgOesProg)
            {
                bgOesFailed = true;
                return false;
            }
            bgOesTexLoc = glGetUniformLocation(bgOesProg, "uTex");
            bgOesScaleLoc = glGetUniformLocation(bgOesProg, "uScale");
            bgOesMatLoc = glGetUniformLocation(bgOesProg, "uTexMat");
            static constexpr float kQuadVerts[16] = {
                -1.0f, -1.0f,  0.0f, 0.0f,
                 1.0f, -1.0f,  1.0f, 0.0f,
                -1.0f,  1.0f,  0.0f, 1.0f,
                 1.0f,  1.0f,  1.0f, 1.0f,
            };
            glGenVertexArrays(1, &bgOesVao);
            glGenBuffers(1, &bgOesVbo);
            glBindVertexArray(bgOesVao);
            glBindBuffer(GL_ARRAY_BUFFER, bgOesVbo);
            glBufferData(GL_ARRAY_BUFFER, sizeof(kQuadVerts), kQuadVerts, GL_STATIC_DRAW);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(0));
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
            glBindVertexArray(0);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
        }
        const float screenAspect = static_cast<float>(sw) / static_cast<float>(sh);
        const float videoAspect = (vw > 0 && vh > 0) ? (static_cast<float>(vw) / static_cast<float>(vh)) : (16.0f / 9.0f);
        float sx = 1.0f, sy = 1.0f;
        if (scaleMode == 0) // Fit
        {
            if (screenAspect > videoAspect) sx = videoAspect / screenAspect;
            else sy = screenAspect / videoAspect;
        }
        else if (scaleMode == 1) // Fill
        {
            if (screenAspect > videoAspect) sy = screenAspect / videoAspect;
            else sx = videoAspect / screenAspect;
        }
        static constexpr float kIdentity[16] = {
            1, 0, 0, 0,
            0, 1, 0, 0,
            0, 0, 1, 0,
            0, 0, 0, 1
        };
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, sw, sh);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glUseProgram(bgOesProg);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, tex);
        glUniform1i(bgOesTexLoc, 0);
        glUniform2f(bgOesScaleLoc, sx, sy);
        glUniformMatrix4fv(bgOesMatLoc, 1, GL_FALSE, mat4x4 ? mat4x4 : kIdentity);
        glBindVertexArray(bgOesVao);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glBindVertexArray(0);
        glUseProgram(0);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, 0);
        return true;
    }

    void DestroyWmvQuadGL()
    {
        if (wmvQuadProg) { glDeleteProgram(wmvQuadProg); wmvQuadProg = 0; }
        if (wmvQuadVbo) { glDeleteBuffers(1, &wmvQuadVbo); wmvQuadVbo = 0; }
        if (wmvQuadVao) { glDeleteVertexArrays(1, &wmvQuadVao); wmvQuadVao = 0; }
        wmvQuadTexLoc = wmvQuadScaleLoc = -1;
    }

    bool DrawWmvBgQuad(GLuint tex, i32 sw, i32 sh, int scaleMode)
    {
        if (!tex || sw <= 0 || sh <= 0) return false;
        if (!wmvQuadProg)
        {
            auto compile = [](GLenum type, const char* src) -> GLuint {
                GLuint s = glCreateShader(type);
                glShaderSource(s, 1, &src, nullptr);
                glCompileShader(s);
                GLint ok = 0;
                glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
                if (!ok) {
                    glDeleteShader(s);
                    return 0;
                }
                return s;
            };
            const char* vsSrc = R"(#version 300 es
                layout(location = 0) in vec2 aPos;
                layout(location = 1) in vec2 aUv;
                uniform vec2 uScale;
                out vec2 vUv;
                void main() {
                    gl_Position = vec4(aPos * uScale, 0.0, 1.0);
                    vUv = aUv;
                })";
            const char* fsSrc = R"(#version 300 es
                precision highp float;
                uniform sampler2D uTex;
                in vec2 vUv;
                out vec4 oColor;
                void main() { oColor = vec4(texture(uTex, vUv).rgb, 1.0); })";
            GLuint vs = compile(GL_VERTEX_SHADER, vsSrc);
            GLuint fs = compile(GL_FRAGMENT_SHADER, fsSrc);
            if (!vs || !fs) {
                if (vs) glDeleteShader(vs);
                if (fs) glDeleteShader(fs);
                return false;
            }
            wmvQuadProg = glCreateProgram();
            glAttachShader(wmvQuadProg, vs);
            glAttachShader(wmvQuadProg, fs);
            glLinkProgram(wmvQuadProg);
            glDeleteShader(vs);
            glDeleteShader(fs);
            GLint linked = 0;
            glGetProgramiv(wmvQuadProg, GL_LINK_STATUS, &linked);
            if (!linked) {
                glDeleteProgram(wmvQuadProg);
                wmvQuadProg = 0;
                return false;
            }
            wmvQuadTexLoc = glGetUniformLocation(wmvQuadProg, "uTex");
            wmvQuadScaleLoc = glGetUniformLocation(wmvQuadProg, "uScale");
            static constexpr float kQuadVerts[16] = {
                -1.0f, -1.0f,  0.0f, 1.0f,
                 1.0f, -1.0f,  1.0f, 1.0f,
                -1.0f,  1.0f,  0.0f, 0.0f,
                 1.0f,  1.0f,  1.0f, 0.0f,
            };
            glGenVertexArrays(1, &wmvQuadVao);
            glGenBuffers(1, &wmvQuadVbo);
            glBindVertexArray(wmvQuadVao);
            glBindBuffer(GL_ARRAY_BUFFER, wmvQuadVbo);
            glBufferData(GL_ARRAY_BUFFER, sizeof(kQuadVerts), kQuadVerts, GL_STATIC_DRAW);
            glEnableVertexAttribArray(0);
            glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(0));
            glEnableVertexAttribArray(1);
            glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
            glBindVertexArray(0);
            glBindBuffer(GL_ARRAY_BUFFER, 0);
        }
        const float screenAspect = static_cast<float>(sw) / static_cast<float>(sh);
        constexpr float videoAspect = 16.0f / 9.0f;
        float sx = 1.0f, sy = 1.0f;
        if (scaleMode == 0) // Fit (16:9)
        {
            if (screenAspect > videoAspect) sx = videoAspect / screenAspect;
            else sy = screenAspect / videoAspect;
        }
        else if (scaleMode == 1) // Fill
        {
            if (screenAspect > videoAspect) sy = screenAspect / videoAspect;
            else sx = videoAspect / screenAspect;
        }
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, sw, sh);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_BLEND);
        glDisable(GL_CULL_FACE);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glUseProgram(wmvQuadProg);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, tex);
        glUniform1i(wmvQuadTexLoc, 0);
        glUniform2f(wmvQuadScaleLoc, sx, sy);
        glBindVertexArray(wmvQuadVao);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
        glBindVertexArray(0);
        glUseProgram(0);
        return true;
    }
    std::atomic<bool> pv3dPrepared{true};
    std::atomic<bool> pv3dSettingsDirty{true};
    std::atomic<int> atomicMenuScreen{0};
    std::unique_ptr<Comfy::Render::Renderer2D> renderer;
    std::unique_ptr<Comfy::Studio::Editor::TargetRenderHelper> renderHelper;
    std::unique_ptr<Comfy::Studio::Editor::TargetRenderHelperEx> renderHelperEx;
    std::shared_ptr<Comfy::Render::RenderTarget2D> renderTarget;
    std::array<std::unique_ptr<Comfy::Graphics::Tex>, 5> classicIcons;
    Comfy::Render::Camera2D renderCamera;
    i32 surfaceWidth = 1920;
    i32 surfaceHeight = 1080;
    struct ActiveTouchLane { int pointerId = -1; int lane = -1; float startX = 0.0f; float lastX = 0.0f; int slideDir = 0; };
    std::vector<ActiveTouchLane> activeTouchLanes;
    std::array<bool, 4> tapLanePressed {};

    void RebuildTapLanePressed()
    {
        tapLanePressed.fill(false);
        for (const auto& t : activeTouchLanes)
            if (t.lane >= 0 && t.lane < 4) tapLanePressed[t.lane] = true;
    }

    double currentChartSongOffset = 0.0;
    std::chrono::steady_clock::time_point lastPauseTapTime {};
    bool pauseTapArmed = false;

    vec2 ScreenNormToWorld(float nx, float ny)
    {
        const auto vp = Comfy::PortableDsc::AdaptiveViewport::FromFramebuffer(surfaceWidth, surfaceHeight);
        return vec2(vp.left + nx * vp.width(), vp.top + ny * vp.height());
    }
    void FreeClassicIcons()
    {
        for (auto& icon : classicIcons)
        {
            if (icon && renderBackend) renderBackend->FreeTexture(icon.get());
            icon.reset();
        }
    }

    void LoadClassicIcons()
    {
        constexpr std::array<const char*, 5> names {
            "triangle", "square", "cross", "circle", "combo"
        };
        for (size_t i = 0; i < names.size(); ++i)
        {
            std::vector<std::uint8_t> bytes;
            const std::string path = std::string("classic/") + names[i] + ".rgba";
            if (!Comfy::Android::ReadAsset(path, bytes) || bytes.size() != 244 * 244 * 4)
            {
                __android_log_print(ANDROID_LOG_ERROR, "ComfyGame", "Missing pad art: %s", path.c_str());
                continue;
            }
            auto tex = std::make_unique<Comfy::Graphics::Tex>();
            tex->Name = path;
            tex->MipMapsArray.resize(1);
            auto& mip = tex->MipMapsArray.front().emplace_back();
            mip.Size = ivec2(244, 244);
            mip.Format = Comfy::Graphics::TextureFormat::RGBA8;
            mip.DataSize = static_cast<u32>(bytes.size());
            mip.Data = std::make_unique<u8[]>(bytes.size());
            std::memcpy(mip.Data.get(), bytes.data(), bytes.size());
            renderer->UploadToGPUFreeCPUMemory(*tex);
            classicIcons[i] = std::move(tex);
        }
    }

    void DrawClassicIcons(Comfy::Render::Renderer2D& target)
    {
        constexpr std::array<vec2, 10> centers {{
            {390, 575}, {230, 735}, {390, 895}, {550, 735},
            {1530, 575}, {1370, 735}, {1530, 895}, {1690, 735},
            {930, 940}, {1110, 940}
        }};
        for (size_t i = 0; i < centers.size(); ++i)
        {
            const auto* icon = classicIcons[i < 8 ? i % 4 : 4].get();
            if (!icon) continue;
            const float size = i < 8 ? 208.0f : 190.0f;
            target.Draw(Comfy::Render::RenderCommand2D(
                Comfy::Render::TexSamplerView(icon), vec2(122.0f), centers[i],
                0.0f, vec2(size / 244.0f), vec4(0.0f, 0.0f, 244.0f, 244.0f),
                Comfy::Graphics::AetBlendMode::Normal, 0.85f));
        }
    }
    std::vector<Comfy::PortableDsc::ModSong> packSongs;
    Comfy::PortableDsc::RecordStore recordStore;
    Comfy::PortableDsc::FavoriteStore favoriteStore;
    Comfy::PortableDsc::SongModuleStore songModuleStore;
    Comfy::PortableDsc::SettingsStore settingsStore;
    bool resultRecorded = false;
    bool sharedMediaPack = false;
    bool captureSafeAudio = true;
    std::string packRootPath;
    Comfy::PortableDsc::RenderFrontendData frontend;
    Comfy::PortableDsc::MenuTouchState menuInput;
    Comfy::PortableDsc::MobileCustomization custom;

    void RefreshModLabels()
    {
        frontend.mountLabels.clear();
        if (packRootPath.empty()) return;
        std::vector<std::string> installed;
        std::error_code ec;
        const auto modsDir = std::filesystem::u8path(packRootPath) / "mods";
        if (std::filesystem::is_directory(modsDir, ec))
        {
            for (const auto& entry : std::filesystem::directory_iterator(modsDir, ec))
                if (entry.is_directory())
                    installed.push_back(entry.path().filename().u8string());
        }
        std::sort(installed.begin(), installed.end());
        std::vector<std::string> ordered;
        const auto modsOrderPath = modsDir / "order.txt";
        const auto rootOrderPath = std::filesystem::u8path(packRootPath) / "order.txt";
        std::ifstream orderIn(std::filesystem::is_regular_file(modsOrderPath, ec) ? modsOrderPath : rootOrderPath);
        std::string line;
        while (std::getline(orderIn, line))
        {
            while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
            if (line.empty()) continue;
            if (std::find(installed.begin(), installed.end(), line) != installed.end() &&
                std::find(ordered.begin(), ordered.end(), line) == ordered.end())
                ordered.push_back(line);
        }
        for (const auto& name : installed)
            if (std::find(ordered.begin(), ordered.end(), name) == ordered.end())
                ordered.push_back(name);
        frontend.mountLabels = std::move(ordered);
    }

    void SaveModOrder()
    {
        if (packRootPath.empty() || frontend.mountLabels.empty()) return;
        std::error_code ec;
        const auto modsDir = std::filesystem::u8path(packRootPath) / "mods";
        std::filesystem::create_directories(modsDir, ec);
        {
            std::ofstream out(modsDir / "order.txt", std::ios::binary | std::ios::trunc);
            for (const auto& name : frontend.mountLabels)
                out << name << "\n";
        }
        {
            std::ofstream out(std::filesystem::u8path(packRootPath) / "order.txt", std::ios::binary | std::ios::trunc);
            for (const auto& name : frontend.mountLabels)
                out << name << "\n";
        }
    }

    bool MoveModItem(int fromIdx, int toIdx)
    {
        const int n = static_cast<int>(frontend.mountLabels.size());
        if (fromIdx < 0 || fromIdx >= n || toIdx < 0 || toIdx >= n || fromIdx == toIdx)
            return false;
        std::string moved = std::move(frontend.mountLabels[fromIdx]);
        frontend.mountLabels.erase(frontend.mountLabels.begin() + fromIdx);
        frontend.mountLabels.insert(frontend.mountLabels.begin() + toIdx, std::move(moved));
        frontend.modSelectedIndex = toIdx;
        using ML = Comfy::PortableDsc::RenderFrontendData::ModListLayout;
        if (toIdx < frontend.modScrollOffset)
            frontend.modScrollOffset = toIdx;
        else if (toIdx >= frontend.modScrollOffset + ML::kVisibleRows)
            frontend.modScrollOffset = toIdx - ML::kVisibleRows + 1;
        frontend.modScrollOffset = ML::ClampScroll(frontend.modScrollOffset, n);
        SaveModOrder();
        return true;
    }

    std::vector<std::string> CollectRomRoots(const std::string& songRoot)
    {
        std::vector<std::string> roots;
        auto addRoot = [&](const std::string& path) {
            if (path.empty()) return;
            std::error_code ec;
            const auto p = std::filesystem::u8path(path);
            if (!std::filesystem::is_directory(p, ec)) return;
            auto pushIfNew = [&](const std::filesystem::path& dir) {
                std::error_code dec;
                for (const auto& ex : roots)
                    if (std::filesystem::equivalent(std::filesystem::u8path(ex), dir, dec) && !dec) return;
                roots.push_back(dir.u8string());
            };
            pushIfNew(p);
            const auto nestedRom = p / "rom";
            if (std::filesystem::is_directory(nestedRom, ec))
                pushIfNew(nestedRom);
            else
            {
                for (const auto& sub : std::filesystem::directory_iterator(p, ec))
                {
                    if (!sub.is_directory(ec)) continue;
                    std::string low = sub.path().filename().u8string();
                    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (low == "2d" || low == "2d_en" || low == "script" || low == "script_nc" || low == "sound" ||
                        low == "movie" || low == "objset" || low == "auth_3d" || low == "rob" || low == "mods" ||
                        low == "rom_steam" || low == "rom_steam_en" || low == "rom_switch" || low == "rom_switch_en" ||
                        low == "rom_ps4" || low == "rom_ps4_en")
                        continue;
                    const auto subRom = sub.path() / "rom";
                    if (std::filesystem::is_directory(subRom, ec))
                    {
                        pushIfNew(sub.path());
                        pushIfNew(subRom);
                    }
                    else if (std::filesystem::is_regular_file(sub.path() / "nc_db.toml", ec) ||
                             std::filesystem::is_regular_file(sub.path() / "mod_pv_db.txt", ec) ||
                             std::filesystem::is_regular_file(sub.path() / "config.toml", ec) ||
                             std::filesystem::is_directory(sub.path() / "rom_steam_en", ec) ||
                             std::filesystem::is_directory(sub.path() / "rom_steam", ec) ||
                             std::filesystem::is_directory(sub.path() / "rom_switch_en", ec) ||
                             std::filesystem::is_directory(sub.path() / "rom_switch", ec) ||
                             std::filesystem::is_directory(sub.path() / "rom_ps4_en", ec) ||
                             std::filesystem::is_directory(sub.path() / "rom_ps4", ec) ||
                             std::filesystem::is_directory(sub.path() / "2d", ec))
                    {
                        pushIfNew(sub.path());
                    }
                }
            }
        };
        addRoot(songRoot);
        if (!packRootPath.empty())
        {
            const auto base = std::filesystem::u8path(packRootPath);
            const auto modsDir = base / "mods";
            for (const auto& name : frontend.mountLabels)
            {
                addRoot((modsDir / std::filesystem::u8path(name)).u8string());
                addRoot((base / std::filesystem::u8path(name)).u8string());
            }
            std::error_code ec;
            if (std::filesystem::is_directory(modsDir, ec))
            {
                for (const auto& ent : std::filesystem::directory_iterator(modsDir, ec))
                    if (ent.is_directory(ec))
                        addRoot(ent.path().u8string());
            }
            for (const auto& ent : std::filesystem::directory_iterator(base, ec))
                if (ent.is_directory(ec))
                    addRoot(ent.path().u8string());
            addRoot(modsDir.u8string());
            addRoot(packRootPath);
        }
        const std::string extAssets = Comfy::Android::GetExternalAssetsDir();
        if (!extAssets.empty())
        {
            addRoot(extAssets);
            const auto extPath = std::filesystem::u8path(extAssets);
            addRoot((extPath / "dev_rom").u8string());
            addRoot((extPath / "rom").u8string());
            addRoot((extPath / "MEGA").u8string());
            addRoot((extPath.parent_path() / "assets" / "rom").u8string());
            addRoot((extPath.parent_path() / "assets" / "MEGA").u8string());
        }
        return roots;
    }

    void SyncMobileOptionLabels()
    {
        frontend.rendererOptions = true;
        frontend.optionSlot10Label = "Audio capture";
        frontend.optionSlot10Value = captureSafeAudio ? "Record-safe" : "Low latency";
    }

    void SaveSettings()
    {
        Comfy::PortableDsc::PersistedSettings ps {};
        ps.language = frontend.language;
        ps.theme = frontend.theme;
        ps.pause = frontend.settings;
        ps.pause.language = frontend.language;
        ps.autoplay = frontend.autoplay;
        ps.noFail = frontend.modifiers.noFail;
        ps.enable3d = frontend.enable3d;
        ps.quality3d = frontend.quality3d;
        ps.textureQuality = frontend.textureQuality;
        ps.renderHeight = frontend.renderHeight;
        ps.videoScaling = frontend.videoScaling;
        ps.captureSafeAudio = captureSafeAudio;
        settingsStore.Save(ps);
    }

    void ApplyCustomizationSettings()
    {
        const auto& btnNames = Comfy::Android::ButtonSfxPresetNames();
        const auto& sldNames = Comfy::Android::SlideSfxPresetNames();
        const auto& chnNames = Comfy::Android::ChainSfxPresetNames();
        if (!btnNames.empty())
        {
            frontend.settings.hitSoundIndex = std::clamp(
                frontend.settings.hitSoundIndex, 0, static_cast<int>(btnNames.size()) - 1);
            frontend.hitSoundLabel = btnNames[frontend.settings.hitSoundIndex];
        }
        if (!sldNames.empty())
        {
            frontend.settings.slideSoundIndex = std::clamp(
                frontend.settings.slideSoundIndex, 0, static_cast<int>(sldNames.size()) - 1);
            frontend.slideSoundLabel = sldNames[frontend.settings.slideSoundIndex];
        }
        if (!chnNames.empty())
        {
            frontend.settings.chainSlideSoundIndex = std::clamp(
                frontend.settings.chainSlideSoundIndex, 0, static_cast<int>(chnNames.size()) - 1);
            frontend.chainSlideSoundLabel = chnNames[frontend.settings.chainSlideSoundIndex];
        }
        Comfy::Android::SetCustomSfxPreset(
            frontend.settings.hitSoundIndex,
            frontend.settings.slideSoundIndex,
            frontend.settings.chainSlideSoundIndex);
        if (renderHelper)
        {
            renderHelper->SetGameTheme(frontend.theme);
            Comfy::PortableDsc::SetTargetRenderHelperIconStyle(*renderHelper, frontend.settings.noteIconStyle);
        }
    }

    void LoadSavedSettings()
    {
        Comfy::PortableDsc::PersistedSettings ps {};
        ps.language = frontend.language;
        ps.theme = frontend.theme;
        ps.pause = frontend.settings;
        ps.autoplay = frontend.autoplay;
        ps.noFail = frontend.modifiers.noFail;
        ps.enable3d = frontend.enable3d;
        ps.quality3d = frontend.quality3d;
        ps.textureQuality = frontend.textureQuality;
        ps.renderHeight = frontend.renderHeight;
        ps.videoScaling = frontend.videoScaling;
        ps.captureSafeAudio = captureSafeAudio;
        if (settingsStore.Load(ps))
        {
            frontend.language = Comfy::PortableDsc::UiLanguage::English;
            frontend.theme = ps.theme;
            frontend.settings = ps.pause;
            frontend.settings.language = Comfy::PortableDsc::UiLanguage::English;
            frontend.modifiers.tapMode = frontend.settings.tapMode;
            frontend.modifiers.noFail = ps.noFail;
            frontend.autoplay = ps.autoplay;
            frontend.enable3d = ps.enable3d;
            frontend.quality3d = std::clamp(ps.quality3d, 0, 2);
            frontend.textureQuality = std::clamp(ps.textureQuality, 0, 3);
            frontend.renderHeight = ps.renderHeight;
            frontend.videoScaling = std::clamp(ps.videoScaling, 0, 2);
            captureSafeAudio = ps.captureSafeAudio;
            pv3dSettingsDirty.store(true, std::memory_order_release);
            Comfy::PortableDsc::SetAssetLanguage(Comfy::PortableDsc::AssetLanguage::English);
        }
        SyncMobileOptionLabels();
        ApplyCustomizationSettings();
    }
    int menuScreen = 0; // title, main menu, song select, options, playing
    int optionsReturnScreen = 1;
    int alternateIndex = 0;
    int alternatePv = -1;
    std::string alternateRoot;

    const Comfy::PortableDsc::ModSong* CurrentSong()
    {
        if (frontend.songCursor < 0 ||
            frontend.songCursor >= static_cast<int>(frontend.songs.size())) return nullptr;
        const auto& row = frontend.songs[frontend.songCursor];
        const auto it = std::find_if(packSongs.begin(), packSongs.end(), [&](const auto& song) {
            return song.id == row.pvId && song.romRoot == row.artworkRoot;
        });
        return it == packSongs.end() ? nullptr : &*it;
    }

    void RefreshAlternate()
    {
        const auto* cur = CurrentSong();
        frontend.selectedFavorite = cur != nullptr && favoriteStore.Contains(cur->id, cur->romRoot);
        if (!cur) { frontend.alternateSongLabel.clear(); alternateIndex = 0; return; }
        if (alternatePv != cur->id || alternateRoot != cur->romRoot)
        { alternatePv = cur->id; alternateRoot = cur->romRoot; alternateIndex = 0; }
        if (cur->alternateSongs.empty()) { frontend.alternateSongLabel.clear(); return; }
        const int total = static_cast<int>(cur->alternateSongs.size()) + 1;
        alternateIndex = ((alternateIndex % total) + total) % total;
        const bool useEn = (frontend.language != Comfy::PortableDsc::UiLanguage::Japanese);
        if (alternateIndex == 0)
        {
            const auto& v = useEn && !cur->defaultVocalNameEnglish.empty()
                ? cur->defaultVocalNameEnglish : cur->defaultVocalName;
            frontend.alternateSongLabel = v.empty() ? "Original" : v;
        }
        else
        {
            const auto& alt = cur->alternateSongs[alternateIndex - 1];
            const auto& v = useEn && !alt.vocalNameEnglish.empty() ? alt.vocalNameEnglish : alt.vocalName;
            const auto& n = useEn && !alt.nameEnglish.empty() ? alt.nameEnglish : alt.name;
            frontend.alternateSongLabel = !v.empty() ? v : (!n.empty() ? n : ("Cover " + std::to_string(alternateIndex)));
        }
    }

    void SyncCurrentSongModules();

    void RefreshSongs()
    {
        const auto oldIndex = frontend.songCursor;
        const auto oldId = oldIndex >= 0 && oldIndex < static_cast<int>(frontend.songs.size())
            ? frontend.songs[oldIndex].pvId : -1;
        const auto oldRoot = oldId >= 0 ? frontend.songs[oldIndex].artworkRoot : std::string();
        frontend.availablePlayStyles = { false, false, false };
        for (const auto& song : packSongs)
        {
            for (int d = 0; d < 5; ++d)
                for (int st = 0; st < 3; ++st)
                    if (song.styleCharts[d][st].enabled)
                        frontend.availablePlayStyles[st] = true;
        }
        int availStyleCount = 0;
        for (bool av : frontend.availablePlayStyles) if (av) ++availStyleCount;
        if (availStyleCount == 0) { frontend.availablePlayStyles[0] = true; availStyleCount = 1; }
        frontend.playStyleToggleable = (availStyleCount > 1);
        int activeStyle = std::clamp(static_cast<int>(frontend.settings.playStyle), 0, 2);
        if (!frontend.availablePlayStyles[activeStyle])
        {
            for (int st = 0; st < 3; ++st)
            {
                if (frontend.availablePlayStyles[st])
                {
                    activeStyle = st;
                    frontend.settings.playStyle = static_cast<Comfy::PortableDsc::PlayStyleMode>(st);
                    break;
                }
            }
        }
        frontend.songs.clear();
        frontend.showAlphabetTabs = true;
        for (const auto& song : packSongs)
        {
            if (!song.styleCharts[frontend.selectedDifficulty][activeStyle].enabled) continue;
            const std::string& title = frontend.language != Comfy::PortableDsc::UiLanguage::Japanese &&
                !song.titleEnglish.empty() ? song.titleEnglish : song.title;
            const bool isFav = favoriteStore.Contains(song.id, song.romRoot);
            if (frontend.sortMode == 0 && frontend.alphabetGroup == 11 && !isFav)
                continue;
            if (frontend.sortMode == 0 && frontend.alphabetGroup >= 1 && frontend.alphabetGroup <= 10 &&
                Comfy::PortableDsc::AlphabetGroupForTitle(title) != frontend.alphabetGroup)
                continue;
            Comfy::PortableDsc::SongSelectorEntry row;
            row.pvId = song.id;
            row.artworkRoot = song.romRoot;
            row.displayTitle = title;
            row.isFavorite = isFav;
            row.difficulty = frontend.selectedDifficulty;
            for (int d = 0; d < 5; ++d)
            {
                row.availableDifficulties[d] = song.styleCharts[d][activeStyle].enabled;
                row.ratings[d] = song.styleCharts[d][activeStyle].rating;
            }
            row.hasOgg = sharedMediaPack ? !song.audio.empty() :
                std::filesystem::is_regular_file(song.audio);
            row.hasVocal = row.hasOgg;
            row.hasMp4 = sharedMediaPack ? !song.movie.empty() :
                std::filesystem::is_regular_file(song.movie);
            if (const auto* rec = recordStore.Find(row.pvId, row.difficulty, row.artworkRoot))
            {
                row.hasRecord = true;
                row.bestScore = rec->bestScore;
                row.bestPercent = rec->bestPercent;
                row.clearRank = rec->clearRank;
            }
            frontend.songs.push_back(std::move(row));
        }
        std::stable_sort(frontend.songs.begin(), frontend.songs.end(), [](const auto& a, const auto& b)
        {
            return a.displayTitle < b.displayTitle;
        });
        if (frontend.sortMode == 1)
            std::stable_sort(frontend.songs.begin(), frontend.songs.end(), [](const auto& a, const auto& b)
            {
                return a.ratings[a.difficulty] < b.ratings[b.difficulty];
            });
        if (frontend.sortMode == 2)
            std::stable_sort(frontend.songs.begin(), frontend.songs.end(), [](const auto& a, const auto& b)
            {
                return a.pvId < b.pvId;
            });
        frontend.songCursor = frontend.songs.empty() ? 0 :
            std::clamp(oldIndex, 0, static_cast<int>(frontend.songs.size()) - 1);
        for (size_t i = 0; i < frontend.songs.size(); ++i)
            if (frontend.songs[i].pvId == oldId && frontend.songs[i].artworkRoot == oldRoot)
            { frontend.songCursor = static_cast<int>(i); break; }
        SyncCurrentSongModules();
    }

    void SetMenuScreen(int screen)
    {
        if(menuScreen==6 && screen!=6) Comfy::Android::PreviewPreset(0,-1);
        if(screen==6) {
            frontend.customPage=frontend.soundCategory=frontend.customCursor=0;
            custom.banks[0]=Comfy::Android::ButtonSfxPresetNames();
            custom.banks[1]=Comfy::Android::SlideSfxPresetNames();
            custom.banks[2]=Comfy::Android::ChainSfxPresetNames();
            custom.Labels(frontend);
        }
        menuScreen = screen;
        if (screen == 3)
        {
            frontend.optionCursor = Comfy::PortableDsc::OptionMenu::Sound;
            frontend.modDragIndex = frontend.modDragTarget = -1;
        }
        atomicMenuScreen.store(screen, std::memory_order_release);
        frontend.mode = screen == 1 ? Comfy::PortableDsc::FrontendMode::MainMenu :
            screen == 2 ? Comfy::PortableDsc::FrontendMode::SongSelect :
            screen == 3 ? Comfy::PortableDsc::FrontendMode::Options :
            screen == 5 ? Comfy::PortableDsc::FrontendMode::Loading :
            screen == 6 ? Comfy::PortableDsc::FrontendMode::Customization :
            screen == 7 ? Comfy::PortableDsc::FrontendMode::ModuleSelect :
            Comfy::PortableDsc::FrontendMode::Title;
        frontend.animElapsed = 0.0;
        frontend.selectionElapsed = 0.0;
    }

    void RebuildFilteredModules()
    {
        frontend.filteredModuleIndices.clear();
        static constexpr const char* kCharaCodes[8] = { "", "MIK", "RIN", "LEN", "LUK", "KAI", "MEI", "EXTRA" };
        const int flt = std::clamp(frontend.moduleCharaFilter, 0, 7);
        for (i32 i = 0; i < static_cast<i32>(frontend.moduleCatalog.size()); ++i)
        {
            const auto& ch = frontend.moduleCatalog[i].chara;
            bool ok = (flt == 0);
            if (flt >= 1 && flt <= 6) ok = (ch == kCharaCodes[flt]);
            else if (flt == 7) ok = (ch != "MIK" && ch != "RIN" && ch != "LEN" && ch != "LUK" && ch != "KAI" && ch != "MEI");
            if (ok) frontend.filteredModuleIndices.push_back(i);
        }
        const int total = 1 + static_cast<int>(frontend.filteredModuleIndices.size());
        frontend.moduleCursor = std::clamp(frontend.moduleCursor, 0, std::max(0, total - 1));
    }

    void EnsureModuleCatalogLoaded()
    {
        if (!frontend.moduleCatalog.empty()) return;
        const auto roots = CollectRomRoots(CurrentSong() ? CurrentSong()->romRoot : std::string());
        frontend.moduleRomRoots = roots;
        const auto loaded = Comfy::Diva3D::Diva3DPvPlayer::LoadModuleCatalog(roots);
        frontend.moduleCatalog.clear();
        frontend.moduleCatalog.reserve(loaded.size());
        for (const auto& m : loaded)
            frontend.moduleCatalog.push_back({ m.id, m.cosId, m.chara, m.name });
        RebuildFilteredModules();
    }

    Comfy::PortableDsc::ModuleUiSlot ResolveRecommendedSlot(const std::string& rawChara, int cosId)
    {
        Comfy::PortableDsc::ModuleUiSlot out {};
        out.chara = rawChara.empty() ? "MIK" : rawChara;
        out.cosId = std::max(1, cosId);
        for (const auto& m : frontend.moduleCatalog)
            if (m.chara == out.chara && m.cosId == out.cosId)
            { out.moduleId = m.id; out.name = m.name; return out; }
        for (const auto& m : frontend.moduleCatalog)
            if (m.chara == out.chara && m.cosId == 1)
            { out.moduleId = m.id; out.name = m.name; return out; }
        out.name = out.chara + " Recommended";
        return out;
    }

    void SyncCurrentSongModules()
    {
        EnsureModuleCatalogLoaded();
        const auto* song = CurrentSong();
        frontend.selectedModules = {};
        frontend.recommendedModules = {};
        frontend.moduleCustomFlags = {};
        frontend.modulePerformerCount = 1;
        frontend.moduleSongTitle = song ? (frontend.language != Comfy::PortableDsc::UiLanguage::Japanese && !song->titleEnglish.empty() ? song->titleEnglish : song->title) : std::string();
        if (!song) return;
        frontend.modulePerformerCount = std::clamp(song->performerCount, 1, 3);
        const auto* saved = songModuleStore.Find(song->id, song->romRoot);
        for (int s = 0; s < frontend.modulePerformerCount; ++s)
        {
            frontend.recommendedModules[s] = ResolveRecommendedSlot(song->performerChara[s], song->performerCostume[s]);
            if (saved && (*saved)[s].cosId > 0 && !(*saved)[s].chara.empty())
            {
                const auto& ov = (*saved)[s];
                frontend.selectedModules[s] = { ov.chara, ov.cosId, ov.moduleId, ov.name };
                frontend.moduleCustomFlags[s] = true;
            }
            else
            {
                frontend.selectedModules[s] = frontend.recommendedModules[s];
                frontend.moduleCustomFlags[s] = false;
            }
        }
        if (frontend.modulePerformerSlot >= frontend.modulePerformerCount)
            frontend.modulePerformerSlot = 0;
    }

    void SyncModuleCursorToSlot()
    {
        const int slot = std::clamp(frontend.modulePerformerSlot, 0, std::max(0, frontend.modulePerformerCount - 1));
        if (!frontend.moduleCustomFlags[slot]) { frontend.moduleCursor = 0; return; }
        const auto& eq = frontend.selectedModules[slot];
        for (size_t i = 0; i < frontend.filteredModuleIndices.size(); ++i)
        {
            const auto& m = frontend.moduleCatalog[frontend.filteredModuleIndices[i]];
            if (m.chara == eq.chara && m.cosId == eq.cosId) { frontend.moduleCursor = static_cast<i32>(i + 1); return; }
        }
        frontend.moduleCursor = 0;
    }

    void EquipHighlightedModule()
    {
        const int slot = std::clamp(frontend.modulePerformerSlot, 0, 2);
        const auto* song = CurrentSong();
        if (frontend.moduleCursor <= 0 || (frontend.moduleCursor - 1) >= static_cast<int>(frontend.filteredModuleIndices.size()))
        {
            frontend.selectedModules[slot] = frontend.recommendedModules[slot];
            frontend.moduleCustomFlags[slot] = false;
            if (song) songModuleStore.SetSlot(song->id, song->romRoot, slot, {});
        }
        else
        {
            const auto& m = frontend.moduleCatalog[frontend.filteredModuleIndices[frontend.moduleCursor - 1]];
            frontend.selectedModules[slot] = { m.chara, m.cosId, m.id, m.name };
            frontend.moduleCustomFlags[slot] = true;
            if (song) songModuleStore.SetSlot(song->id, song->romRoot, slot, { m.chara, m.cosId, m.id, m.name });
        }
    }

    void MenuAction(int action)
    {
        // 0/1 = up/down, 2/3 = left/right, 4 = accept, 5 = back,
        // 6 = sort, 7 = options.
        if (menuScreen == 0)
        {
            if (action == 4) SetMenuScreen(1);
            return;
        }
        if (menuScreen == 1)
        {
            if (action <= 1)
            {
                const int next = (frontend.mainMenuCursor + (action == 0 ? 5 : 1)) % 6;
                if (next != frontend.mainMenuCursor)
                {
                    frontend.mainMenuCursor = next;
                    frontend.selectionElapsed = 0.0;
                }
            }
            else if (action == 5) SetMenuScreen(0);
            else if (action == 4)
            {
                if (frontend.mainMenuCursor == 0) SetMenuScreen(2);
                else if (frontend.mainMenuCursor == 1) { frontend.customCursor = 0; SetMenuScreen(6); }
                else if (frontend.mainMenuCursor == 5)
                { optionsReturnScreen = 1; SetMenuScreen(3); }
                // Tabs 2..4 are visible Future Tone stubs (no-op on confirm).
            }
            RefreshAlternate();
            return;
        }
        else if (menuScreen == 2)
        {
            if (action == 8) {
                RefreshAlternate();
                if (const auto* song = CurrentSong(); song && !song->alternateSongs.empty())
                    alternateIndex = (alternateIndex + 1) % (song->alternateSongs.size() + 1);
                RefreshAlternate();
            }
            if (action <= 1 && !frontend.songs.empty())
            {
                const int size = static_cast<int>(frontend.songs.size());
                frontend.songCursor = (frontend.songCursor + (action == 0 ? size - 1 : 1)) % size;
                frontend.selectionDirection = action == 0 ? -1 : 1;
                SyncCurrentSongModules();
            }
            else if (action == 2 || action == 3)
            {
                frontend.selectedDifficulty = (frontend.selectedDifficulty + (action == 2 ? 4 : 1)) % 5;
                RefreshSongs();
                frontend.animElapsed = 0.0;
            }
            else if (action == 5) {
                if (frontend.modifiersOpen) { frontend.modifiersOpen = false; return; }
                SetMenuScreen(1);
            }
            else if (action == 6) { frontend.sortMode = (frontend.sortMode + 1) % 3; RefreshSongs(); }
            else if (action == 7) { optionsReturnScreen = 2; SetMenuScreen(3); }
            else if (action == 9 || action == 10) {
                frontend.sortMode = 0;
                frontend.alphabetGroup = (frontend.alphabetGroup + (action == 9 ? 11 : 1)) % 12;
                RefreshSongs();
                frontend.animElapsed = 0.0;
                frontend.selectionDirection = 0;
            }
        }
        else if (menuScreen == 3)
        {
            using Options = Comfy::PortableDsc::OptionMenu;
            if (frontend.optionCursor == Options::ModsList)
            {
                using ML = Comfy::PortableDsc::RenderFrontendData::ModListLayout;
                const int n = static_cast<int>(frontend.mountLabels.size());
                if (action == 5)
                {
                    frontend.modDragIndex = frontend.modDragTarget = -1;
                    Options::Back(frontend.optionCursor);
                }
                else if (n > 0 && action <= 1)
                {
                    frontend.modSelectedIndex = std::clamp(frontend.modSelectedIndex + (action == 0 ? -1 : 1), 0, n - 1);
                    if (frontend.modSelectedIndex < frontend.modScrollOffset) frontend.modScrollOffset = frontend.modSelectedIndex;
                    else if (frontend.modSelectedIndex >= frontend.modScrollOffset + ML::kVisibleRows)
                        frontend.modScrollOffset = frontend.modSelectedIndex - ML::kVisibleRows + 1;
                    frontend.modScrollOffset = ML::ClampScroll(frontend.modScrollOffset, n);
                }
                else if (n > 1 && (action == 2 || action == 3))
                {
                    const int target = std::clamp(frontend.modSelectedIndex + (action == 2 ? -1 : 1), 0, n - 1);
                    MoveModItem(frontend.modSelectedIndex, target);
                }
                frontend.selectionElapsed = 0.0;
                return;
            }
        if (action <= 1) frontend.optionCursor = Options::Move(frontend.optionCursor, action == 0 ? -1 : 1);
        else if (action == 5) {
            if (!Options::Back(frontend.optionCursor)) SetMenuScreen(optionsReturnScreen);
        } else if (action >= 2 && action <= 4) {
            const int direction = action == 2 ? -1 : 1;
            auto& s = frontend.settings;
            if (Options::Adjust(frontend.optionCursor, direction, s)) {
                if (frontend.optionCursor == Options::ModsList)
                {
                    RefreshModLabels();
                    frontend.modDragIndex = frontend.modDragTarget = -1;
                    frontend.modSelectedIndex = std::clamp(frontend.modSelectedIndex, 0,
                        std::max(0, static_cast<int>(frontend.mountLabels.size()) - 1));
                    frontend.modScrollOffset = Comfy::PortableDsc::RenderFrontendData::ModListLayout::ClampScroll(
                        frontend.modScrollOffset, static_cast<int>(frontend.mountLabels.size()));
                }
                frontend.selectionElapsed = 0;
            } else if (frontend.optionCursor == 0)
                {
                    frontend.textureQuality = (frontend.textureQuality + (direction < 0 ? 3 : 1)) % 4;
                    pv3dSettingsDirty.store(true, std::memory_order_release);
                }
                else if (frontend.optionCursor == 1)
                {
                    int mode = !frontend.settings.tapMode ? 0 : (frontend.settings.classicControls ? 2 : 1);
                    mode = (mode + (direction < 0 ? 2 : 1)) % 3;
                    frontend.settings.tapMode = (mode != 0);
                    frontend.settings.classicControls = (mode == 2);
                }
                else if (frontend.optionCursor == 2)
                {
                    frontend.theme = static_cast<Comfy::Studio::Editor::GameTheme>(
                        (static_cast<int>(frontend.theme) + (direction < 0 ? 2 : 1)) % 3);
                    if (renderHelper) renderHelper->SetGameTheme(frontend.theme);
                }
                else if (frontend.optionCursor == 3)
                    frontend.settings.bgmVolume = std::clamp(frontend.settings.bgmVolume + direction * 10, 0, 100);
                else if (frontend.optionCursor == 4)
                    frontend.settings.buttonVolume = std::clamp(frontend.settings.buttonVolume + direction * 10, 0, 100);
                else if (frontend.optionCursor == 5)
                    frontend.settings.seVolume = std::clamp(frontend.settings.seVolume + direction * 10, 0, 100);
                else if (frontend.optionCursor == 6)
                    frontend.settings.timingCommonMs = std::clamp(frontend.settings.timingCommonMs + direction, -50, 50);
                else if (frontend.optionCursor == 7)
                    frontend.enable3d = !frontend.enable3d;
                else if (frontend.optionCursor == 8)
                {
                    frontend.quality3d = (frontend.quality3d + (direction < 0 ? 2 : 1)) % 3;
                    pv3dSettingsDirty.store(true, std::memory_order_release);
                }
                else if (frontend.optionCursor == 9)
                {
                    static constexpr int kHeights[] = { -1, 0, 540, 720, 900, 1080 };
                    const int count = static_cast<int>(std::size(kHeights));
                    const auto it = std::find(std::begin(kHeights), std::end(kHeights), frontend.renderHeight);
                    const int idx = (it == std::end(kHeights)) ? 0 : static_cast<int>(it - std::begin(kHeights));
                    frontend.renderHeight = kHeights[(idx + count + (direction < 0 ? -1 : 1)) % count];
                    pv3dSettingsDirty.store(true, std::memory_order_release);
                }
                else if (frontend.optionCursor == 10)
                {
                    captureSafeAudio = !captureSafeAudio;
                    SyncMobileOptionLabels();
                }
                else if (frontend.optionCursor == 11)
                    frontend.videoScaling = (frontend.videoScaling + (direction < 0 ? 2 : 1)) % 3;
                SaveSettings();
            }
        }
        else if (menuScreen == 7)
        {
            const int total = 1 + static_cast<int>(frontend.filteredModuleIndices.size());
            if (action <= 1 && total > 0)
            {
                frontend.moduleCursor = (frontend.moduleCursor + (action == 0 ? total - 1 : 1)) % total;
                frontend.selectionElapsed = 0.0;
            }
            else if (action == 2 || action == 3)
            {
                frontend.moduleCharaFilter = (frontend.moduleCharaFilter + (action == 2 ? 7 : 1)) % 8;
                frontend.moduleCursor = 0;
                RebuildFilteredModules();
                frontend.selectionElapsed = 0.0;
            }
            else if (action == 4)
            {
                EquipHighlightedModule();
                SetMenuScreen(2);
            }
            else if (action == 5)
            {
                SetMenuScreen(2);
            }
        }
        else if (menuScreen == 6)
        {
            if(!custom.Action(frontend,action)) SetMenuScreen(1);
            else {
                if(renderHelper) Comfy::PortableDsc::SetTargetRenderHelperIconStyle(*renderHelper,frontend.settings.noteIconStyle);
                const auto& cfg=frontend.settings;
                Comfy::Android::SetCustomSfxPreset(cfg.hitSoundIndex,cfg.slideSoundIndex,cfg.chainSlideSoundIndex);
                if(custom.previewChanged) {
                    Comfy::Android::PreviewPreset(custom.previewCategory,custom.previewId);
                    custom.previewChanged=false;
                }
                SaveSettings();
            }
        }
        frontend.selectionElapsed = 0.0;
        RefreshAlternate();
    }

    void Push(std::vector<float>& out, const std::initializer_list<float>& values)
    {
        out.insert(out.end(), values);
    }

    std::string SoundEventString(const Comfy::PortableDsc::SoundEvent& event)
    {
        char buffer[512];
        std::snprintf(buffer, sizeof(buffer), "%d|%d|%d|%.5f|%s",
            static_cast<int>(event.type), static_cast<int>(event.slot),
            event.sliderTouchIndex, event.volume, event.oneShotName.c_str());
        return buffer;
    }
}

static std::vector<std::string> CollectPackRoots(const std::string& path)
{
    // Collect global mod/ROM roots BEFORE LoadModSongPack so cross-pack audio/chart/artwork/stage/module
    // resources are immediately visible globally by pv_id across ALL mounted packs!
    std::vector<std::string> preRoots;
    {
        auto addPre = [&](const std::string& p) {
            if (p.empty()) return;
            std::error_code ec;
            const auto fp = std::filesystem::u8path(p);
            if (!std::filesystem::is_directory(fp, ec)) return;
            auto pushIfNew = [&](const std::filesystem::path& dir) {
                std::error_code dec;
                for (const auto& ex : preRoots)
                    if (std::filesystem::equivalent(std::filesystem::u8path(ex), dir, dec) && !dec) return;
                preRoots.push_back(dir.u8string());
            };
            pushIfNew(fp);
            const auto nr = fp / "rom";
            if (std::filesystem::is_directory(nr, ec))
                pushIfNew(nr);
            else
            {
                for (const auto& sub : std::filesystem::directory_iterator(fp, ec))
                {
                    if (!sub.is_directory(ec)) continue;
                    std::string low = sub.path().filename().u8string();
                    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (low == "2d" || low == "2d_en" || low == "script" || low == "script_nc" || low == "sound" ||
                        low == "movie" || low == "objset" || low == "auth_3d" || low == "rob" || low == "mods" ||
                        low == "rom_steam" || low == "rom_steam_en" || low == "rom_switch" || low == "rom_switch_en" ||
                        low == "rom_ps4" || low == "rom_ps4_en")
                        continue;
                    const auto subRom = sub.path() / "rom";
                    if (std::filesystem::is_directory(subRom, ec))
                    {
                        pushIfNew(sub.path());
                        pushIfNew(subRom);
                    }
                    else if (std::filesystem::is_regular_file(sub.path() / "nc_db.toml", ec) ||
                             std::filesystem::is_regular_file(sub.path() / "mod_pv_db.txt", ec) ||
                             std::filesystem::is_regular_file(sub.path() / "config.toml", ec) ||
                             std::filesystem::is_directory(sub.path() / "rom_steam_en", ec) ||
                             std::filesystem::is_directory(sub.path() / "rom_steam", ec) ||
                             std::filesystem::is_directory(sub.path() / "rom_switch_en", ec) ||
                             std::filesystem::is_directory(sub.path() / "rom_switch", ec) ||
                             std::filesystem::is_directory(sub.path() / "rom_ps4_en", ec) ||
                             std::filesystem::is_directory(sub.path() / "rom_ps4", ec) ||
                             std::filesystem::is_directory(sub.path() / "2d", ec))
                    {
                        pushIfNew(sub.path());
                    }
                }
            }
        };
        const auto base = std::filesystem::u8path(path);
        const auto modsDir = base / "mods";
        std::error_code ec;
        {
            const auto modsOrderPath = modsDir / "order.txt";
            const auto rootOrderPath = base / "order.txt";
            std::ifstream orderIn(std::filesystem::is_regular_file(modsOrderPath, ec) ? modsOrderPath : rootOrderPath);
            std::string line;
            while (std::getline(orderIn, line)) {
                while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
                if (line.empty()) continue;
                addPre((modsDir / std::filesystem::u8path(line)).u8string());
                addPre((base / std::filesystem::u8path(line)).u8string());
            }
        }
        if (std::filesystem::is_directory(modsDir, ec))
            for (const auto& ent : std::filesystem::directory_iterator(modsDir, ec))
                if (ent.is_directory(ec)) addPre(ent.path().u8string());
        for (const auto& ent : std::filesystem::directory_iterator(base, ec))
            if (ent.is_directory(ec)) addPre(ent.path().u8string());
        addPre(modsDir.u8string());
        addPre(path);
        const std::string extAssets = Comfy::Android::GetExternalAssetsDir();
        if (!extAssets.empty()) {
            addPre(extAssets);
            addPre((std::filesystem::u8path(extAssets) / "dev_rom").u8string());
            const auto ext = std::filesystem::u8path(extAssets);
            for (const auto& dir : {ext, ext.parent_path() / "assets"})
                for (const auto* name : {"rom", "MEGA"}) addPre((dir / name).u8string());
        }
    }
    return preRoots;

}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_prepareSoundMods(JNIEnv* env,jobject,jstring root)
{
    const char* chars=env->GetStringUTFChars(root,nullptr);
    if(!chars) return;
    const std::string path(chars);
    env->ReleaseStringUTFChars(root,chars);
    Comfy::PortableDsc::SetGlobalModRoots(CollectPackRoots(path));
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_comfy_port_MainActivity_openSongPack(JNIEnv* env, jobject, jstring root, jboolean sharedMedia)
{
    if (!root) return JNI_FALSE;
    const char* chars = env->GetStringUTFChars(root, nullptr);
    if (!chars) return JNI_FALSE;
    const std::string path(chars);
    env->ReleaseStringUTFChars(root, chars);
    auto preRoots=CollectPackRoots(path);
    Comfy::PortableDsc::SetGlobalModRoots(preRoots);

    std::vector<Comfy::PortableDsc::ModSong> songs;
    std::string error;
    std::vector<std::string> assetPacks;
    const auto ext = std::filesystem::u8path(Comfy::Android::GetExternalAssetsDir());
    if (!ext.empty()) {
        for (const auto* name : {"rom", "MEGA"}) {
            std::error_code ec;
            auto folder = ext.parent_path() / "assets" / name;
            if (!std::filesystem::is_directory(folder, ec)) folder = ext / name;
            if (!std::filesystem::is_directory(folder, ec)) continue;
            assetPacks.push_back(folder.u8string());
        }
    }
    const bool packLoaded = Comfy::PortableDsc::LoadModSongPack(path, songs, error, assetPacks);
    if (!packLoaded)
        __android_log_print(ANDROID_LOG_WARN, "ComfyGame", "Pack load notice: %s", error.c_str());
    for (auto& song : songs)
    {
        for (auto& chart : song.charts)
            chart.enabled = chart.enabled && std::filesystem::is_regular_file(chart.path);
    }
    Comfy::PortableDsc::ApplyNewClassicsDbToSongs(songs, preRoots);
    const auto preloadedModules = Comfy::Diva3D::Diva3DPvPlayer::LoadModuleCatalog(preRoots);

    std::lock_guard<std::mutex> lock(gameMutex);
    packRootPath = path;
    recordStore.SetPath(path + "/records.tsv");
    favoriteStore.SetPath(path + "/favorites.txt");
    songModuleStore.SetPath(path + "/song_modules.tsv");
    settingsStore.SetPath(path + "/settings.cfg");
    packSongs = std::move(songs);
    alternateIndex = 0;
    alternatePv = -1;
    alternateRoot.clear();
    sharedMediaPack = sharedMedia == JNI_TRUE;
    frontend = {};
    frontend.settings.classicControls = false;
    frontend.rendererOptions = true;
    frontend.moduleRomRoots = std::move(preRoots);
    frontend.moduleCatalog.reserve(preloadedModules.size());
    for (const auto& m : preloadedModules)
        frontend.moduleCatalog.push_back({ m.id, m.cosId, m.chara, m.name });
    RebuildFilteredModules();
    RefreshModLabels();
    LoadSavedSettings();
    frontend.selectedDifficulty = 3;
    const int initStyle = std::clamp(static_cast<int>(frontend.settings.playStyle), 0, 2);
    if (std::none_of(packSongs.begin(), packSongs.end(), [initStyle](const auto& song) { return song.styleCharts[3][initStyle].enabled; }))
        for (int d : { 2, 4, 1, 0 })
            if (std::any_of(packSongs.begin(), packSongs.end(), [d, initStyle](const auto& song) { return song.styleCharts[d][initStyle].enabled; }))
            { frontend.selectedDifficulty = d; break; }
    RefreshSongs();
    __android_log_print(ANDROID_LOG_INFO, "ComfyGame",
        "Song pack: %zu records, %zu at selected difficulty; sample mod pv3538=%d",
        packSongs.size(), frontend.songs.size(),
        std::any_of(packSongs.begin(), packSongs.end(),
            [](const auto& song) { return song.id == 3538; }) ? 1 : 0);
    SetMenuScreen(0);
    return packLoaded ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jint JNICALL
Java_org_comfy_port_MainActivity_menuScreen(JNIEnv*, jobject)
{
    return atomicMenuScreen.load(std::memory_order_acquire);
}

extern "C" JNIEXPORT jint JNICALL
Java_org_comfy_port_MainActivity_menuMainCursor(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    return frontend.mainMenuCursor;
}

extern "C" JNIEXPORT jint JNICALL
Java_org_comfy_port_MainActivity_menuVideoScaling(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    return frontend.videoScaling;
}

extern "C" JNIEXPORT jint JNICALL
Java_org_comfy_port_MainActivity_menuPresentation(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    return (frontend.settings.fpsLimit << 2) | frontend.settings.soundTheme;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_comfy_port_MainActivity_menuCaptureSafeAudio(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    return captureSafeAudio ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jintArray JNICALL
Java_org_comfy_port_MainActivity_menuVolumes(JNIEnv* env, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    const jint values[] = { frontend.settings.bgmVolume,
        frontend.settings.buttonVolume, frontend.settings.seVolume };
    jintArray result = env->NewIntArray(3);
    env->SetIntArrayRegion(result, 0, 3, values);
    return result;
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_menuUpdate(JNIEnv*, jobject, jdouble dt)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (menuScreen != 4)
    {
        const double clamped = std::clamp(static_cast<double>(dt), 0.0, 0.1);
        frontend.animElapsed += clamped;
        frontend.selectionElapsed += clamped;
        frontend.playStyleElapsed += clamped;
        menuInput.Update(frontend,clamped);
        const float targetOpen = (menuScreen == 2 && frontend.modifiersOpen) ? 1.0f : 0.0f;
        const float step = static_cast<float>(clamped) * 5.5f;
        if (frontend.modifiersOpenAnim < targetOpen) frontend.modifiersOpenAnim = std::min(targetOpen, frontend.modifiersOpenAnim + step);
        else if (frontend.modifiersOpenAnim > targetOpen) frontend.modifiersOpenAnim = std::max(targetOpen, frontend.modifiersOpenAnim - step);
    }
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_menuInput(JNIEnv*, jobject, jint action)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    MenuAction(action);
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_menuScroll(JNIEnv*, jobject, jint steps)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (menuScreen != 2 || frontend.songs.empty() || !steps) return;
    const int count = static_cast<int>(frontend.songs.size());
    const int offset = steps % count;
    frontend.songCursor = (frontend.songCursor + offset + count) % count;
    RefreshAlternate();
    SyncCurrentSongModules();
    frontend.selectionDirection = steps < 0 ? -1 : 1;
    frontend.selectionElapsed = 0.0;
}

extern "C" JNIEXPORT jint JNICALL
Java_org_comfy_port_MainActivity_menuTouch(JNIEnv*, jobject, jfloat x, jfloat y)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (!renderHelper || menuScreen == 4) return 0;
    if (menuScreen == 0) { MenuAction(4); return 7; }
    const auto vp = Comfy::PortableDsc::AdaptiveViewport::FromFramebuffer(surfaceWidth, surfaceHeight);
    frontend.viewportLeft = vp.left;
    frontend.viewportRight = vp.right;
    frontend.viewportTop = vp.top;
    frontend.viewportBottom = vp.bottom;
    frontend.showMobileNav = true;
    auto hit = Comfy::PortableDsc::HitTestFrontendUI(
        *renderHelper, frontend, vec2(x, y));
    using Comfy::PortableDsc::FrontendHitKind;
    if (!menuInput.Activate(frontend,hit)) {
        if(hit.kind==FrontendHitKind::CustomOption && hit.index>=1000) MenuAction(8);
        return hit.kind==FrontendHitKind::None ? 0 : 2;
    }
    switch (hit.kind)
    {
    case FrontendHitKind::Back:
        MenuAction(5);
        return 5;
    case FrontendHitKind::Menu:
        if (hit.index >= 0 && hit.index <= 5)
        {
            if (frontend.mainMenuCursor != hit.index)
            {
                frontend.mainMenuCursor = hit.index;
                frontend.selectionElapsed = 0.0;
                return 2;
            }
            if (hit.index == 4)
                return 8;
            if (hit.index == 0 || hit.index == 1 || hit.index == 5)
            {
                MenuAction(4);
                return 4;
            }
            return 5;
        }
        return 0;
    case FrontendHitKind::Song:
        if (hit.index != frontend.songCursor)
        {
            const int count = std::max(1, static_cast<int>(frontend.songs.size()));
            frontend.selectionDirection = (hit.index - frontend.songCursor + count) % count <= count / 2 ? 1 : -1;
            frontend.songCursor = hit.index;
            frontend.selectionElapsed = 0.0;
            RefreshAlternate();
            SyncCurrentSongModules();
            return 2;
        }
        return 0;
    case FrontendHitKind::ModifiersToggle:
        frontend.modifiersOpen = !frontend.modifiersOpen;
        return 4;
    case FrontendHitKind::ModifierAutoplay:
        frontend.autoplay = !frontend.autoplay;
        SaveSettings();
        return 4;
    case FrontendHitKind::ModifierNoFail:
        frontend.modifiers.noFail = !frontend.modifiers.noFail;
        SaveSettings();
        return 4;
    case FrontendHitKind::ModuleCard:
    {
        SyncCurrentSongModules();
        const std::string& ch = frontend.selectedModules[std::clamp(frontend.modulePerformerSlot, 0, 2)].chara;
        frontend.moduleCharaFilter = (ch == "MIK") ? 1 : (ch == "RIN") ? 2 : (ch == "LEN") ? 3
            : (ch == "LUK") ? 4 : (ch == "KAI") ? 5 : (ch == "MEI") ? 6 : 0;
        RebuildFilteredModules();
        SyncModuleCursorToSlot();
        SetMenuScreen(7);
        return 4;
    }
    case FrontendHitKind::ModuleCharaTab:
        frontend.moduleCharaFilter = std::clamp(hit.index, 0, 7);
        RebuildFilteredModules();
        SyncModuleCursorToSlot();
        frontend.selectionElapsed = 0.0;
        return 3;
    case FrontendHitKind::ModuleSlotTab:
    {
        frontend.modulePerformerSlot = std::clamp(hit.index, 0, std::max(0, frontend.modulePerformerCount - 1));
        const std::string& ch = frontend.selectedModules[frontend.modulePerformerSlot].chara;
        frontend.moduleCharaFilter = (ch == "MIK") ? 1 : (ch == "RIN") ? 2 : (ch == "LEN") ? 3
            : (ch == "LUK") ? 4 : (ch == "KAI") ? 5 : (ch == "MEI") ? 6 : 0;
        RebuildFilteredModules();
        SyncModuleCursorToSlot();
        frontend.selectionElapsed = 0.0;
        return 3;
    }
    case FrontendHitKind::ModuleRow:
    {
        const int total = 1 + static_cast<int>(frontend.filteredModuleIndices.size());
        frontend.moduleCursor = std::clamp(hit.index, 0, std::max(0, total - 1));
        EquipHighlightedModule();
        frontend.selectionElapsed = 0.0;
        return 2;
    }
    case FrontendHitKind::ModuleScroll:
    {
        const int total = 1 + static_cast<int>(frontend.filteredModuleIndices.size());
        if (total > 0)
        {
            frontend.moduleCursor = std::clamp(frontend.moduleCursor + hit.direction, 0, total - 1);
            frontend.selectionElapsed = 0.0;
        }
        return 2;
    }
    case FrontendHitKind::ModuleConfirm:
        EquipHighlightedModule();
        SetMenuScreen(2);
        return 4;
    case FrontendHitKind::AlternateSong:
        RefreshAlternate();
        if (const auto* song = CurrentSong(); song && !song->alternateSongs.empty()) {
            const int total = static_cast<int>(song->alternateSongs.size()) + 1;
            alternateIndex = ((alternateIndex + (hit.direction < 0 ? -1 : 1)) % total + total) % total;
        }
        RefreshAlternate();
        return 6;
    case FrontendHitKind::Start:
        return 1;
    case FrontendHitKind::Difficulty:
        frontend.selectedDifficulty = std::clamp(hit.index, 0, 4);
        RefreshSongs();
        frontend.animElapsed = 0.0;
        return 3;
    case FrontendHitKind::Option:
        frontend.optionCursor = hit.index;
        frontend.selectionElapsed = 0;
        MenuAction(hit.direction < 0 ? 2 : 3);
        return 4;
    case FrontendHitKind::CustomOption: {
        int action=custom.Tap(frontend,hit);
        if(action>=0) MenuAction(action);
        else if(frontend.soundCategory) MenuAction(8);
        return 4;
    }
    case FrontendHitKind::Favorite:
        if (const auto* song = CurrentSong())
        {
            frontend.selectedFavorite = favoriteStore.Toggle(song->id, song->romRoot);
            RefreshSongs();
            RefreshAlternate();
        }
        return 2;
    case FrontendHitKind::Category:
        if (hit.index >= 0 && hit.index <= 11 && (frontend.alphabetGroup != hit.index || frontend.sortMode != 0))
        {
            frontend.sortMode = 0;
            frontend.alphabetGroup = hit.index;
            RefreshSongs();
            frontend.animElapsed = 0.0;
            frontend.selectionElapsed = 0.0;
            frontend.selectionDirection = 0;
        }
        return 2;
    case FrontendHitKind::ModItem:
        if (hit.index >= 0 && hit.index < static_cast<int>(frontend.mountLabels.size()))
            frontend.modSelectedIndex = hit.index;
        return 2;
    case FrontendHitKind::ModScroll:
        frontend.modScrollOffset = Comfy::PortableDsc::RenderFrontendData::ModListLayout::ClampScroll(
            frontend.modScrollOffset + hit.direction, static_cast<int>(frontend.mountLabels.size()));
        return 2;
    case FrontendHitKind::Sort: MenuAction(6); return 4;
    case FrontendHitKind::PlayStyle:
    {
        if (!frontend.playStyleToggleable) return 0;
        const int cur = std::clamp(static_cast<int>(frontend.settings.playStyle), 0, 2);
        const int step = hit.direction < 0 ? 2 : 1;
        int next = cur;
        for (int tries = 1; tries <= 3; ++tries)
        {
            const int cand = (cur + step * tries) % 3;
            if (frontend.availablePlayStyles[cand]) { next = cand; break; }
        }
        if (next == cur) return 0;
        frontend.settings.playStyle = static_cast<Comfy::PortableDsc::PlayStyleMode>(next);
        frontend.playStyleElapsed = 0.0;
        RefreshSongs();
        if (frontend.songs.empty())
        {
            for (int fb : { 3, 2, 4, 1, 0 })
            {
                if (std::any_of(packSongs.begin(), packSongs.end(), [fb, next](const auto& s) { return s.styleCharts[fb][next].enabled; }))
                {
                    frontend.selectedDifficulty = fb;
                    RefreshSongs();
                    break;
                }
            }
        }
        SaveSettings();
        frontend.animElapsed = 0.0;
        frontend.selectionElapsed = 0.0;
        frontend.selectionDirection = 0;
        RefreshAlternate();
        SyncCurrentSongModules();
        return 3;
    }
    default: break;
    }
    return 0;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_comfy_port_MainActivity_menuPointerDown(JNIEnv*, jobject, jfloat x, jfloat y)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (!renderHelper || menuScreen != 3 ||
        frontend.optionCursor != Comfy::PortableDsc::OptionMenu::ModsList ||
        frontend.mountLabels.empty())
        return JNI_FALSE;
    const auto vp = Comfy::PortableDsc::AdaptiveViewport::FromFramebuffer(surfaceWidth, surfaceHeight);
    frontend.viewportLeft = vp.left;
    frontend.viewportRight = vp.right;
    frontend.viewportTop = vp.top;
    frontend.viewportBottom = vp.bottom;
    frontend.showMobileNav = true;
    const auto hit = Comfy::PortableDsc::HitTestFrontendUI(*renderHelper, frontend, vec2(x, y));
    if (hit.kind == Comfy::PortableDsc::FrontendHitKind::ModItem &&
        hit.index >= 0 && hit.index < static_cast<int>(frontend.mountLabels.size()))
    {
        using ML = Comfy::PortableDsc::RenderFrontendData::ModListLayout;
        frontend.modDragIndex = hit.index;
        frontend.modDragTarget = hit.index;
        frontend.modSelectedIndex = hit.index;
        frontend.modDragCursorY = y;
        const int visRow = hit.index - frontend.modScrollOffset;
        frontend.modDragGrabOffsetY = y - ML::RowCenterY(visRow);
        return JNI_TRUE;
    }
    return JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_menuPointerMove(JNIEnv*, jobject, jfloat, jfloat y)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (frontend.modDragIndex < 0) return;
    using ML = Comfy::PortableDsc::RenderFrontendData::ModListLayout;
    const int n = static_cast<int>(frontend.mountLabels.size());
    frontend.modDragCursorY = y;
    const float listBottom = ML::kTopY + static_cast<float>(ML::kVisibleRows) * ML::kStride;
    static auto lastAutoScroll = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration<double>(now - lastAutoScroll).count() >= 0.14)
    {
        if (y < ML::kTopY + 34.0f && frontend.modScrollOffset > 0)
        {
            frontend.modScrollOffset = ML::ClampScroll(frontend.modScrollOffset - 1, n);
            lastAutoScroll = now;
        }
        else if (y > listBottom - 34.0f)
        {
            frontend.modScrollOffset = ML::ClampScroll(frontend.modScrollOffset + 1, n);
            lastAutoScroll = now;
        }
    }
    frontend.modDragTarget = ML::TargetIndexForY(y - frontend.modDragGrabOffsetY, frontend.modScrollOffset, n);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_comfy_port_MainActivity_menuPointerUp(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (frontend.modDragIndex < 0) return JNI_FALSE;
    const int fromIdx = frontend.modDragIndex;
    const int toIdx = frontend.modDragTarget;
    frontend.modDragIndex = -1;
    frontend.modDragTarget = -1;
    if (fromIdx != toIdx)
        MoveModItem(fromIdx, toIdx);
    return JNI_TRUE;
}

extern "C" JNIEXPORT jobjectArray JNICALL
Java_org_comfy_port_MainActivity_selectedSong(JNIEnv* env, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (menuScreen != 2 || frontend.songCursor < 0 ||
        frontend.songCursor >= static_cast<int>(frontend.songs.size()))
        return nullptr;
    const auto id = frontend.songs[frontend.songCursor].pvId;
    const auto it = std::find_if(packSongs.begin(), packSongs.end(),
        [id, &row = frontend.songs[frontend.songCursor]](const auto& song)
        { return song.id == id && song.romRoot == row.artworkRoot; });
    if (it == packSongs.end()) return nullptr;
    const int activeStyle = std::clamp(static_cast<int>(frontend.settings.playStyle), 0, 2);
    const auto& chart = it->styleCharts[frontend.selectedDifficulty][activeStyle];
    if (!chart.enabled) return nullptr;
    RefreshAlternate();
    const std::string audio = alternateIndex > 0 &&
        alternateIndex <= static_cast<int>(it->alternateSongs.size())
        ? it->alternateSongs[alternateIndex - 1].audio : it->audio;
    const std::string paths[] = { chart.path, audio, it->movie };
    jobjectArray result = env->NewObjectArray(3, env->FindClass("java/lang/String"), nullptr);
    for (int i = 0; i < 3; ++i)
    {
        jstring value = env->NewStringUTF(paths[i].c_str());
        env->SetObjectArrayElement(result, i, value);
        env->DeleteLocalRef(value);
    }
    return result;
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_comfy_port_MainActivity_prepareUsmVideoNative(JNIEnv* env, jobject, jstring usmPath, jstring cacheDir)
{
    if (!usmPath) return nullptr;
    std::string src, cache;
    if (const char* utf = env->GetStringUTFChars(usmPath, nullptr))
    {
        src = utf;
        env->ReleaseStringUTFChars(usmPath, utf);
    }
    if (cacheDir)
    {
        if (const char* utf = env->GetStringUTFChars(cacheDir, nullptr))
        {
            cache = utf;
            env->ReleaseStringUTFChars(cacheDir, utf);
        }
    }
    std::string prepared, err;
    if (!Comfy::PortableDsc::PrepareUsmVideoFile(src, cache, prepared, err))
    {
        __android_log_print(ANDROID_LOG_WARN, "ComfyGame",
            "Native USM prepare failed for '%s': %s", src.c_str(), err.c_str());
        return nullptr;
    }
    return env->NewStringUTF(prepared.c_str());
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_gameSetWmvVideo(JNIEnv* env, jobject, jstring path, jdouble movieOffset)
{
    std::string p;
    if (path)
    {
        if (const char* utf = env->GetStringUTFChars(path, nullptr))
        {
            p = utf;
            env->ReleaseStringUTFChars(path, utf);
        }
    }
    std::lock_guard<std::mutex> lock(gameMutex);
    pendingWmvBgPath = std::move(p);
    wmvBgOffset = static_cast<double>(movieOffset);
    wmvBgAttempted = false;
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_menuSetPlaying(JNIEnv*, jobject, jboolean playing)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (playing == JNI_TRUE)
    {
        menuScreen = 4;
        atomicMenuScreen.store(4, std::memory_order_release);
        resultRecorded = false;
        if (game)
        {
            game->SetAutoplay(frontend.autoplay);
            frontend.settings.language = frontend.language;
            game->SetModifiers(frontend.modifiers);
            game->SetSettings(frontend.settings);
        }
    }
    else
    {
        ++pv3dGeneration;
        pendingPv3d = -1;
        pv3dAttempted = false;
        pendingWmvBgPath.clear();
        wmvBgAttempted = false;
        pv3dPrepared.store(true);
        game.reset();
        SetMenuScreen(2);
    }
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_menuSetLoading(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (frontend.songCursor >= 0 &&
        frontend.songCursor < static_cast<int>(frontend.songs.size()))
    {
        const auto& row = frontend.songs[frontend.songCursor];
        frontend.loadingPvId = row.pvId;
        frontend.loadingArtworkRoot = row.artworkRoot;
        frontend.loadingSongTitle = row.displayTitle;
        frontend.loadingDifficulty = row.difficulty;
    }
    SetMenuScreen(5);
}

extern "C" JNIEXPORT jdoubleArray JNICALL
Java_org_comfy_port_MainActivity_loadGame(JNIEnv* env, jobject, jbyteArray input, jstring fileName)
{
    const jsize length = env->GetArrayLength(input);
    std::vector<u8> bytes(static_cast<std::size_t>(length));
    if (length)
        env->GetByteArrayRegion(input, 0, length, reinterpret_cast<jbyte*>(bytes.data()));

    std::string scriptName = "pv_096_extreme.dsc";
    if (fileName)
    {
        if (const char* utf = env->GetStringUTFChars(fileName, nullptr))
        {
            if (*utf) scriptName = utf;
            env->ReleaseStringUTFChars(fileName, utf);
        }
    }

    Comfy::PortableDsc::Chart script;
    Comfy::PortableDsc::ImportedGameChart imported;
    std::vector<Comfy::PortableDsc::PlayPair> pairs;
    std::string error;
    if (!Comfy::PortableDsc::Parse(bytes.data(), bytes.size(), script, error))
    {
        std::lock_guard<std::mutex> lock(gameMutex);
        game.reset();
        __android_log_print(ANDROID_LOG_ERROR, "ComfyGame", "Chart parse error: %s", error.c_str());
        return nullptr;
    }
    std::string ncBasePvScript;
    {
        std::lock_guard<std::mutex> lock(gameMutex);
        const bool fromPack = menuScreen == 2 && frontend.songCursor >= 0 &&
            frontend.songCursor < static_cast<int>(frontend.songs.size());
        if (fromPack)
        {
            const auto& row = frontend.songs[frontend.songCursor];
            const auto it = std::find_if(packSongs.begin(), packSongs.end(),
                [&row](const auto& song) { return song.id == row.pvId && song.romRoot == row.artworkRoot; });
            const int st = std::clamp(static_cast<int>(frontend.settings.playStyle), 0, 2);
            if (it != packSongs.end() && frontend.selectedDifficulty >= 0 && frontend.selectedDifficulty < 5)
                ncBasePvScript = it->styleCharts[frontend.selectedDifficulty][st].basePvScriptPath;
        }
    }
    if (!ncBasePvScript.empty() && ncBasePvScript != scriptName)
    {
        Comfy::PortableDsc::Chart baseScript;
        std::string baseErr;
        if (Comfy::PortableDsc::LoadFile(ncBasePvScript, baseScript, baseErr))
            Comfy::PortableDsc::MergeBaseTimingIntoNcChart(script, baseScript);
    }
    if (!Comfy::PortableDsc::ImportChart(script, imported, error) ||
        !Comfy::PortableDsc::BuildPlayPairs(imported, pairs, error))
    {
        std::lock_guard<std::mutex> lock(gameMutex);
        game.reset();
        __android_log_print(ANDROID_LOG_ERROR, "ComfyGame", "Chart load error: %s", error.c_str());
        return nullptr;
    }

    const auto nameInfo = Comfy::PortableDsc::DecomposeScriptFileName(scriptName);
    const double duration = imported.duration > Comfy::TimeSpan::Zero()
        ? imported.duration.TotalSeconds()
        : (pairs.empty() ? 0.0 : pairs.back().buttonTime);

    std::lock_guard<std::mutex> lock(gameMutex);
    const bool fromPack = menuScreen == 2 && frontend.songCursor >= 0 &&
        frontend.songCursor < static_cast<int>(frontend.songs.size());
    const auto* selected = fromPack ? &frontend.songs[frontend.songCursor] : nullptr;
    game = std::make_unique<Comfy::PortableDsc::PlaySession>(
        std::move(pairs), selected ? selected->displayTitle : nameInfo.title,
        selected ? selected->difficulty : static_cast<i32>(nameInfo.difficulty), duration);
    const Comfy::PortableDsc::PlayStyleMode effectiveStyle =
        (frontend.settings.playStyle != Comfy::PortableDsc::PlayStyleMode::Arcade)
            ? frontend.settings.playStyle : imported.detectedStyle;
    game->ConfigureNewClassics(imported, effectiveStyle);
    currentChartSongOffset = imported.songOffset.TotalSeconds();
    ++pv3dGeneration;
    pv3dAttempted = false;
    pv3dPrepared.store(false);
    pendingPv3d = selected ? selected->pvId : -1;
    pv3dRoot = selected ? selected->artworkRoot : std::string();
    pv3dHasVideo = selected ? selected->hasMp4 : false;
    pv3dMovieOnly = false;
    pv3dChart = scriptName;
    pauseTapArmed = false;
    const double installedAudioDur = Comfy::Android::LastInstalledSongDurationSeconds();
    if (installedAudioDur > 0.0)
        game->SetSongAudioDuration(std::max(0.0, installedAudioDur - currentChartSongOffset));
    game->SetSettings(frontend.settings);
    vocalActive = true;
    if (selected)
    {
        game->SetArtworkInfo(selected->pvId, selected->artworkRoot);
        const auto it = std::find_if(packSongs.begin(), packSongs.end(),
            [selected](const auto& song) {
                return song.id == selected->pvId && song.romRoot == selected->artworkRoot;
            });
        if (it != packSongs.end())
        {
            pv3dMovieOnly = it->movieOnly;
            if (!it->movie.empty())
                pv3dHasVideo = true;
            if (!ncBasePvScript.empty())
                pv3dChart = ncBasePvScript;
            else if (frontend.selectedDifficulty >= 0 && frontend.selectedDifficulty < 5 &&
                !it->charts[frontend.selectedDifficulty].path.empty())
                pv3dChart = it->charts[frontend.selectedDifficulty].path;
            const auto& lyrics = frontend.language != Comfy::PortableDsc::UiLanguage::Japanese &&
                !it->lyricsEnglish.empty() ? it->lyricsEnglish : it->lyrics;
            std::vector<std::pair<double, std::string>> cues;
            for (const auto& cue : imported.lyrics)
                if (const auto text = lyrics.find(cue.index); text != lyrics.end())
                    cues.emplace_back(cue.time, text->second);
            game->SetLyrics(std::move(cues));
        }
    }

    const jdouble values[] = {
        imported.songOffset.TotalSeconds(),
        imported.movieOffset.TotalSeconds(),
        game->Pairs().empty() ? 0.0 : game->Pairs().back().buttonTime
    };
    jdoubleArray result = env->NewDoubleArray(3);
    env->SetDoubleArrayRegion(result, 0, 3, values);
    return result;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_comfy_port_MainActivity_gameUpdate(JNIEnv*, jobject, jdouble time, jdouble delta)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (game)
    {
        game->Update(time, delta);
        const auto& frame = game->Frame();
		if (frame.resultMenu.active && !resultRecorded && !frame.autoplay)
		{
			resultRecorded = true;
			recordStore.RecordResult(frame.resultMenu.pvId, frame.resultMenu.difficulty,
				frame.resultMenu.score, frame.resultMenu.cleared, frame.resultMenu.artworkRoot);
			RefreshSongs();
		}
		else if (!frame.resultMenu.active)
		{
			resultRecorded = false;
		}
        if (frame.autoplay) vocalActive = true;
        else if (frame.hasComboText)
        {
            using Eval = Comfy::Studio::Editor::HitEvaluation;
            const auto evaluation = frame.comboText.evaluation;
            if (evaluation == Eval::Cool || evaluation == Eval::Fine || evaluation == Eval::Safe)
                vocalActive = true;
            else if (evaluation != Eval::None)
                vocalActive = false;
        }
    }
    return vocalActive ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jint JNICALL
Java_org_comfy_port_MainActivity_gameHitTestTarget(JNIEnv*, jobject, jfloat x, jfloat y)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (!game) return -1;
    float bestDistSq = 95.0f * 95.0f;
    jint bestType = -1;
    for (const auto& item : game->Frame().targets)
    {
        const float dx = x - item.target.x;
        const float dy = y - item.target.y;
        const float d2 = dx * dx + dy * dy;
        if (d2 < bestDistSq)
        {
            bestDistSq = d2;
            bestType = static_cast<jint>(item.target.type);
        }
    }
    for (const auto& button : game->Frame().buttons)
    {
        const float dx = x - button.x;
        const float dy = y - button.y;
        const float d2 = dx * dx + dy * dy;
        if (d2 < bestDistSq)
        {
            bestDistSq = d2;
            bestType = static_cast<jint>(button.type);
        }
    }
    return bestType;
}

extern "C" JNIEXPORT jobjectArray JNICALL
Java_org_comfy_port_MainActivity_gameSoundEvents(JNIEnv* env, jobject)
{
    std::vector<Comfy::PortableDsc::SoundEvent> events;
    {
        std::lock_guard<std::mutex> lock(gameMutex);
        if (game) events = game->TakeSoundEvents();
    }
    jobjectArray result = env->NewObjectArray(static_cast<jsize>(events.size()), env->FindClass("java/lang/String"), nullptr);
    for (std::size_t i = 0; i < events.size(); ++i)
    {
        const auto text = SoundEventString(events[i]);
        auto value = env->NewStringUTF(text.c_str());
        env->SetObjectArrayElement(result, static_cast<jsize>(i), value);
        env->DeleteLocalRef(value);
    }
    return result;
}

extern "C" JNIEXPORT jfloatArray JNICALL
Java_org_comfy_port_MainActivity_gameCommands(JNIEnv* env, jobject)
{
    std::vector<float> out;
    {
        std::lock_guard<std::mutex> lock(gameMutex);
        if (game)
        {
            for (const auto& command : game->Commands())
            {
                if (command.type == Comfy::PortableDsc::SessionCommandType::SeekSong)
                    vocalActive = true;
                Push(out, { static_cast<float>(command.type), command.flag ? 1.0f : 0.0f, static_cast<float>(command.time) });
            }
            game->ClearCommands();
        }
    }
    jfloatArray result = env->NewFloatArray(static_cast<jsize>(out.size()));
    if (!out.empty())
        env->SetFloatArrayRegion(result, 0, static_cast<jsize>(out.size()), out.data());
    return result;
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_gamePress(JNIEnv*, jobject, jint id, jint flags, jint position, jdouble time)
{
    const auto waitingSince = std::chrono::steady_clock::now();
    std::lock_guard<std::mutex> lock(gameMutex);
    const auto lockWaitMs = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - waitingSince).count();
    if (lockWaitMs > 20)
        __android_log_print(ANDROID_LOG_WARN, "ComfyGame",
            "Input waited %lld ms for render/game lock", static_cast<long long>(lockWaitMs));
    if (game && position >= 0 && position <= 2)
    {
        // Configurable controller triggers: L1=20102, R1=20103, L2=30004, R2=30005
        if (id == 20102 || id == 20103 || id == 30004 || id == 30005)
        {
            const auto& curSet = game->Settings();
            const Comfy::PortableDsc::TriggerBind bind =
                (id == 20102) ? curSet.bindL1 :
                (id == 20103) ? curSet.bindR1 :
                (id == 30004) ? curSet.bindL2 : curSet.bindR2;
            const bool rightSide = (id == 20103 || id == 30005);
            Comfy::PortableDsc::ButtonFlags bf = 0;
            Comfy::PortableDsc::SlidePosition sp = Comfy::PortableDsc::SlidePosition::None;
            u16 cm = 0;
            if (Comfy::PortableDsc::ResolveTriggerBind(bind, bf, sp, cm, rightSide))
                game->Press({ id, bf, sp, cm }, time);
            return;
        }
        const bool face=id>=20096 && id<=20100;
        if(face || (id>=20019 && id<=20022) || id==30003) {
            for(int k=0;k<4;k++) if(flags==(1<<k)) {
                Comfy::PortableDsc::ButtonFlags bf=0;
                Comfy::PortableDsc::SlidePosition sp {};
                u16 cm=0;
                if(Comfy::PortableDsc::ResolveTriggerBind(game->Settings().padButtons[k+(face?0:4)],bf,sp,cm,face))
                    game->Press({id,bf,sp,cm},time);
                return;
            }
        }
        // Map Android gamepad right-side face buttons (KEYCODE_BUTTON_A/B/X/Y = 96..100) to right Classic cluster,
        // D-pad/HAT to left Classic cluster!
        u16 classicMask = 0;
        if (id >= 20096 && id <= 20100)
        {
            for (int bit = 0; bit < 4; ++bit)
                if (flags & (1 << bit)) classicMask |= static_cast<u16>(1u << (4 + bit));
        }
        else if (flags & 0x0F)
        {
            for (int bit = 0; bit < 4; ++bit)
                if (flags & (1 << bit)) classicMask |= static_cast<u16>(1u << bit);
        }
        game->Press({ id, static_cast<u8>(flags), static_cast<Comfy::PortableDsc::SlidePosition>(position), classicMask }, time);
    }
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_menuSetDefaultStandardForGamepad(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    frontend.settings.tapMode = false;
    frontend.settings.classicControls = false;
    frontend.modifiers.tapMode = false;
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_gameRelease(JNIEnv*, jobject, jint id, jdouble time)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (game) game->Release(id, time);
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_gameRestart(JNIEnv*, jobject, jdouble startTime)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (game) game->Restart(startTime);
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_gameRestartFromReset(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (game) game->RestartFromResetPoint();
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_gameMoveResetBackward(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (game) game->MoveResetPointBackward();
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_gameMoveResetToPlayback(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (game) game->MoveResetPointToPlaybackTime();
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_gameTogglePause(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (game) game->TogglePause();
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_comfy_port_MainActivity_gameMenuAction(JNIEnv*, jobject, jint action)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (!game) return JNI_FALSE;
    if (game->Frame().resultMenu.active)
    {
        switch (action)
        {
        case 0: game->ResultMenuUp(); break;
        case 1: game->ResultMenuDown(); break;
        case 4: game->ResultMenuConfirm(); break;
        case 5: game->ResultMenuCancel(); break;
        default: break;
        }
        return JNI_TRUE;
    }
    if (game->Frame().pauseMenu.active)
    {
        switch (action)
        {
        case 0: game->PauseMenuUp(); break;
        case 1: game->PauseMenuDown(); break;
        case 2: game->PauseMenuLeft(); break;
        case 3: game->PauseMenuRight(); break;
        case 4: game->PauseMenuConfirm(); break;
        case 5: game->PauseMenuCancel(); break;
        default: break;
        }
        return JNI_TRUE;
    }
    return JNI_FALSE;
}

extern "C" JNIEXPORT jint JNICALL
Java_org_comfy_port_MainActivity_gameMenuActive(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (!game) return 0;
    if (game->Frame().resultMenu.active) return 2;
    return game->Frame().pauseMenu.active ? 1 : 0;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_comfy_port_MainActivity_gameResultFailed(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (!game) return JNI_FALSE;
    const auto& rm = game->Frame().resultMenu;
    return (rm.active && (rm.failed || !rm.cleared)) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_comfy_port_MainActivity_gameClassicEnabled(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    const auto& settings = menuScreen == 4 && game ? game->Settings() : frontend.settings;
    return settings.classicControls ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT jdouble JNICALL
Java_org_comfy_port_MainActivity_gameTimingOffsetSeconds(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    const auto& s = (menuScreen == 4 && game) ? game->Settings() : frontend.settings;
    return static_cast<jdouble>(s.timingCommonMs + s.timingSongMs) * 0.001;
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_comfy_port_MainActivity_gameTouchDown(JNIEnv*, jobject, jint pointerId, jfloat normX, jfloat normY, jdouble time)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (!game) return JNI_FALSE;
    const auto vp = Comfy::PortableDsc::AdaptiveViewport::FromFramebuffer(surfaceWidth, surfaceHeight);
    const vec2 pt = ScreenNormToWorld(normX, normY);

    if (game->Frame().resultMenu.active) return game->ClickResultMenu(pt.x, pt.y) ? JNI_TRUE : JNI_FALSE;
    if (game->Frame().pauseMenu.active) return game->ClickPauseMenu(pt.x, pt.y) ? JNI_TRUE : JNI_FALSE;

    // Integrated top-center semi-transparent Pause notch (double-tap within 0.45s to pause)
    if (Comfy::PortableDsc::HitTestTopCenterPauseButton(vp, pt))
    {
        const auto now = std::chrono::steady_clock::now();
        const double elapsed = pauseTapArmed ? std::chrono::duration<double>(now - lastPauseTapTime).count() : 99.0;
        if (pauseTapArmed && elapsed <= 0.45)
        {
            pauseTapArmed = false;
            game->TogglePause();
        }
        else
        {
            pauseTapArmed = true;
            lastPauseTapTime = now;
        }
        return JNI_TRUE;
    }

    if (game->Settings().classicControls)
    {
        const auto gp = Comfy::PortableDsc::ClassicGamepadLayout::FromViewport(vp);
        const auto hit = gp.hitTest(pt.x, pt.y, game->HasActiveComboNoteOnScreen());
        if (hit.noteFlags != 0)
        {
            game->Press({ 10000 + pointerId, hit.noteFlags, Comfy::PortableDsc::SlidePosition::None, hit.classicMask }, time);
            return JNI_TRUE;
        }
        if (gp.isSlideZone(pt.x, pt.y))
        {
            activeTouchLanes.push_back({ pointerId, -1, pt.x, pt.x, 0 });
            return JNI_TRUE;
        }
        return JNI_FALSE;
    }

    // Full-width proportional Tap Mode (4 gapless lanes across vp.left..vp.right + upper/overlap slide zone)
    const auto tap = Comfy::PortableDsc::TapModeLayout::FromViewport(vp);
    const int lane = tap.hitTestLane(pt.x, pt.y);
    if (lane >= 0)
    {
        // Lane order: 0=Triangle, 1=Square, 2=Cross, 3=Circle (matches ButtonType enum)
        const u8 flag = static_cast<u8>(1u << lane);
        game->Press({ 10000 + pointerId, flag, Comfy::PortableDsc::SlidePosition::None }, time);
        activeTouchLanes.push_back({ pointerId, lane, pt.x, pt.x, 0 });
        RebuildTapLanePressed();
        return JNI_TRUE;
    }
    if (tap.isSlideZone(pt.x, pt.y))
    {
        activeTouchLanes.push_back({ pointerId, -1, pt.x, pt.x, 0 });
        return JNI_TRUE;
    }
    return JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_gameTouchMove(JNIEnv*, jobject, jint pointerId, jfloat normX, jfloat normY, jdouble time)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (!game || game->Frame().pauseMenu.active || game->Frame().resultMenu.active) return;
    const vec2 pt = ScreenNormToWorld(normX, normY);
    for (auto& t : activeTouchLanes)
    {
        if (t.pointerId != pointerId) continue;
        const float dx = pt.x - t.lastX;
        constexpr float kSlideThreshold = 24.0f;
        if (std::abs(dx) >= kSlideThreshold)
        {
            const int dir = dx < 0.0f ? -1 : 1;
            if (t.slideDir != dir)
            {
                if (t.slideDir != 0)
                    game->Release(15000 + pointerId, time);
                t.slideDir = dir;
                const u8 flag = (dir < 0) ? static_cast<u8>(1u << 4) : static_cast<u8>(1u << 5);
                const auto pos = (dir < 0) ? Comfy::PortableDsc::SlidePosition::Left : Comfy::PortableDsc::SlidePosition::Right;
                game->Press({ 15000 + pointerId, flag, pos }, time);
            }
            t.lastX = pt.x;
        }
        break;
    }
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_gameTouchUp(JNIEnv*, jobject, jint pointerId, jdouble time)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (game)
    {
        game->Release(10000 + pointerId, time);
        game->Release(15000 + pointerId, time);
    }
    activeTouchLanes.erase(std::remove_if(activeTouchLanes.begin(), activeTouchLanes.end(),
        [pointerId](const ActiveTouchLane& t) { return t.pointerId == pointerId; }), activeTouchLanes.end());
    RebuildTapLanePressed();
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_gameTouchCancel(JNIEnv*, jobject, jdouble time)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (game)
    {
        for (const auto& t : activeTouchLanes)
        {
            game->Release(10000 + t.pointerId, time);
            game->Release(15000 + t.pointerId, time);
        }
    }
    activeTouchLanes.clear();
    RebuildTapLanePressed();
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_comfy_port_MainActivity_gameMenuTouch(JNIEnv*, jobject, jfloat x, jfloat y)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (!game) return JNI_FALSE;
    if (game->Frame().resultMenu.active) return game->ClickResultMenu(x, y) ? JNI_TRUE : JNI_FALSE;
    if (game->Frame().pauseMenu.active) return game->ClickPauseMenu(x, y) ? JNI_TRUE : JNI_FALSE;
    return JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_gameSetAutoplay(JNIEnv*, jobject, jboolean enabled)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    if (game) game->SetAutoplay(enabled == JNI_TRUE);
}

extern "C" JNIEXPORT jint JNICALL
Java_org_comfy_port_MainActivity_gameTakeExit(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    return game ? static_cast<jint>(game->TakeExitRequest()) : 0;
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_renderSurfaceCreated(JNIEnv*, jobject)
{
    Comfy::Studio::Editor::GameTheme initTheme;
    i32 initW = 1920, initH = 1080;
    std::string cacheBase;
    std::shared_ptr<Comfy::Android::Gles3Render2DBackend> oldBackend;
    std::unique_ptr<Comfy::Render::Renderer2D> oldRenderer;
    std::unique_ptr<Comfy::Studio::Editor::TargetRenderHelper> oldHelper;
    std::unique_ptr<Comfy::Studio::Editor::TargetRenderHelperEx> oldHelperEx;
    std::shared_ptr<Comfy::Render::RenderTarget2D> oldTarget;
    {
        std::lock_guard<std::mutex> lock(gameMutex);
        initTheme = frontend.theme;
        initW = surfaceWidth;
        initH = surfaceHeight;
        cacheBase = !packRootPath.empty() ? packRootPath : Comfy::Android::GetExternalAssetsDir();
        oldHelper = std::move(renderHelper);
        oldHelperEx = std::move(renderHelperEx);
        oldTarget = std::move(renderTarget);
        oldRenderer = std::move(renderer);
        oldBackend = std::move(renderBackend);
    }

    // Perform all GL teardown, shader compilation, and 2D atlas loading/ETC2 caching
    // COMPLETELY OUTSIDE gameMutex so Android's main UI thread never blocks (prevents ANR)!
    for (auto& icon : classicIcons)
    {
        if (icon && oldBackend) oldBackend->FreeTexture(icon.get());
        icon.reset();
    }
    pv3d.DestroyGL();
    wmvBgVideo.reset();
    DestroyWmvQuadGL();
    DestroyBgOesGL();
    oldHelperEx.reset();
    oldHelper.reset();
    oldTarget.reset();
    oldRenderer.reset();
    if (oldBackend)
    {
        oldBackend->DestroyGL();
        oldBackend.reset();
    }

    auto newBackend = std::make_shared<Comfy::Android::Gles3Render2DBackend>();
    if (!cacheBase.empty())
        newBackend->SetTextureCacheDirectory(cacheBase + "/.tex_cache");
    auto newRenderer = std::make_unique<Comfy::Render::Renderer2D>();
    Comfy::PortableDsc::SetRenderer2DBackend(*newRenderer, newBackend);

    auto newHelper = std::make_unique<Comfy::Studio::Editor::TargetRenderHelper>();
    newHelper->SetGameTheme(initTheme);
    auto newHelperEx = std::make_unique<Comfy::Studio::Editor::TargetRenderHelperEx>();
    auto newTarget = Comfy::Render::Renderer2D::CreateRenderTarget();
    newTarget->Param.Clear = true;
    newTarget->Param.ClearColor = vec4(0.0f, 0.0f, 0.0f, 0.0f);

    newBackend->InitGL();
    Comfy::Android::InspectCurrentContext();
    newBackend->SetViewport(initW, initH);
    EnsureBgOesTexGL();

    // Load classic icons using newRenderer
    constexpr std::array<const char*, 5> names {
        "triangle", "square", "cross", "circle", "combo"
    };
    for (size_t i = 0; i < names.size(); ++i)
    {
        std::vector<std::uint8_t> bytes;
        const std::string path = std::string("classic/") + names[i] + ".rgba";
        if (!Comfy::Android::ReadAsset(path, bytes) || bytes.size() != 244 * 244 * 4)
            continue;
        auto tex = std::make_unique<Comfy::Graphics::Tex>();
        tex->Name = path;
        tex->MipMapsArray.resize(1);
        auto& mip = tex->MipMapsArray.front().emplace_back();
        mip.Size = ivec2(244, 244);
        mip.Format = Comfy::Graphics::TextureFormat::RGBA8;
        mip.DataSize = static_cast<u32>(bytes.size());
        mip.Data = std::make_unique<u8[]>(bytes.size());
        std::memcpy(mip.Data.get(), bytes.data(), bytes.size());
        newRenderer->UploadToGPUFreeCPUMemory(*tex);
        classicIcons[i] = std::move(tex);
    }

    const bool helperOk = Comfy::Studio::Editor::WaitTargetRenderHelperLoaded(*newHelper, *newRenderer);
    if (!helperOk)
        __android_log_print(ANDROID_LOG_ERROR, "ComfyGame", "Failed to load TargetRenderHelper dev_rom resources");
    else
        __android_log_print(ANDROID_LOG_INFO, "ComfyGame", "TargetRenderHelper loaded with GLES3 backend");

    {
        std::lock_guard<std::mutex> lock(gameMutex);
        renderBackend = std::move(newBackend);
        renderer = std::move(newRenderer);
        renderHelper = std::move(newHelper);
        renderHelperEx = std::move(newHelperEx);
        renderTarget = std::move(newTarget);
        if (helperOk) ApplyCustomizationSettings();
    }
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_renderSurfaceChanged(JNIEnv*, jobject, jint width, jint height)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    surfaceWidth = std::max<i32>(1, width);
    surfaceHeight = std::max<i32>(1, height);
    if (renderBackend)
        renderBackend->SetViewport(surfaceWidth, surfaceHeight);
    if (renderTarget)
        renderTarget->Param.Resolution = ivec2(surfaceWidth, surfaceHeight);
    renderCamera.ProjectionSize = vec2(static_cast<f32>(surfaceWidth), static_cast<f32>(surfaceHeight));
    renderCamera.CenterAndZoomToFit(vec2(1920.0f, 1080.0f));
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_renderSurfaceDestroyed(JNIEnv*, jobject)
{
    std::lock_guard<std::mutex> lock(gameMutex);
    FreeClassicIcons();
    renderHelperEx.reset();
    renderHelper.reset();
    renderTarget.reset();
    renderer.reset();
    pv3d.DestroyGL();
    wmvBgVideo.reset();
    DestroyWmvQuadGL();
    DestroyBgOesGL();
    if (renderBackend)
    {
        renderBackend->DestroyGL();
        renderBackend.reset();
    }
}

extern "C" JNIEXPORT jint JNICALL
Java_org_comfy_port_MainActivity_renderGetBgVideoTexture(JNIEnv*, jobject)
{
    EnsureBgOesTexGL();
    return static_cast<jint>(bgOesTex);
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_renderDrawFrame(JNIEnv* env, jobject, jboolean drawBackground,
    jboolean hasBgVideoFrame, jint bgVideoW, jint bgVideoH, jfloatArray bgVideoMatrix)
{
    // Phase 1: Snapshot 3D state under gameMutex (~10 us) so we NEVER hold gameMutex
    // during slow 3D InitGL / LoadPV / RenderAtSongTime (prevents Android ANR!).
    int curScreen = 0;
    i32 sw = 1920, sh = 1080;
    bool hasGame = false;
    bool resultActive = false;
    bool enable3dNow = true;
    i32 q3dNow = 1;
    i32 rhNow = -1;
    i32 texQNow = 1;
    int aaNow=0;
    bool megaMixNow = false;
    double songTimeNow = 0.0;
    bool needLoad3d = false;
    bool wantUnload3d = false;
    bool needOpenWmv = false;
    std::string loadWmvPath;
    double loadWmvOffset = 0.0;
    int videoScaleNow = 0;
    int loadPvId = -1;
    bool loadHasVideo = false;
    bool loadMovieOnly = false;
    uint64_t loadGen = 0;
    std::string loadRoot, loadChart, loadCacheBase;
    std::vector<std::string> loadRomRoots;
    std::vector<Comfy::Diva3D::ModuleOverride> loadOverrides;
    std::shared_ptr<Comfy::Android::Gles3Render2DBackend> localBackend;
    Comfy::Render::Renderer2D* localRenderer = nullptr;

    {
        std::lock_guard<std::mutex> lock(gameMutex);
        if (!renderBackend || !renderer || !renderHelper || !renderHelperEx || !renderTarget)
            return;
        localBackend = renderBackend;
        localRenderer = renderer.get();
        curScreen = menuScreen;
        sw = surfaceWidth;
        sh = surfaceHeight;
        hasGame = (game != nullptr);
        resultActive = hasGame && game->Frame().resultMenu.active;
        enable3dNow = frontend.enable3d;
        q3dNow = frontend.quality3d;
        rhNow = frontend.renderHeight;
        texQNow = frontend.textureQuality;
        aaNow=frontend.settings.antiAliasing;
        megaMixNow = frontend.settings.megaMix;
        videoScaleNow = frontend.videoScaling;
        loadWmvOffset = wmvBgOffset;
        if (hasGame)
            songTimeNow = game->PlaybackTime() + currentChartSongOffset;
        if (resultActive) pv3dAttempted = false;
        wantUnload3d = (!hasGame || resultActive || (curScreen != 4 && curScreen != 5));
        if ((curScreen == 4 || curScreen == 5) && hasGame && !resultActive && !pendingWmvBgPath.empty() && !wmvBgAttempted)
        {
            wmvBgAttempted = true;
            needOpenWmv = true;
            loadWmvPath = pendingWmvBgPath;
        }
        if ((curScreen == 4 || curScreen == 5) && hasGame && !resultActive && !pv3dAttempted)
        {
            pv3dAttempted = true;
            needLoad3d = true;
            loadPvId = pendingPv3d;
            loadHasVideo = pv3dHasVideo;
            loadMovieOnly = pv3dMovieOnly;
            loadGen = pv3dGeneration;
            loadRoot = pv3dRoot;
            loadChart = pv3dChart;
            loadCacheBase = !packRootPath.empty() ? packRootPath :
                (!pv3dRoot.empty() ? pv3dRoot : Comfy::Android::GetExternalAssetsDir());
            loadRomRoots = CollectRomRoots(pv3dRoot);
            loadOverrides.reserve(6);
            for (int s = 0; s < 6; ++s)
            {
                if (frontend.moduleCustomFlags[s])
                    loadOverrides.push_back({ frontend.selectedModules[s].chara, frontend.selectedModules[s].cosId, frontend.selectedModules[s].moduleId, frontend.selectedModules[s].name });
                else
                    loadOverrides.push_back({});
            }
        }
    }

    // Phase 2: All 3D PV loading & rendering runs lock-free on the GL thread!
    if (wantUnload3d)
    {
        if (pv3d.IsLoaded()) pv3d.UnloadPV();
        wmvBgVideo.reset();
    }

    if (pv3dSettingsDirty.exchange(false, std::memory_order_acq_rel))
    {
        pv3d.SetQuality(q3dNow, rhNow);
        pv3d.SetTextureQuality(texQNow);
    }

    if (needLoad3d)
    {
        pv3d.UnloadPV();
        if (!loadCacheBase.empty())
        {
            pv3d.SetShaderCacheDirectory(loadCacheBase + "/.shader_cache");
            pv3d.SetTextureCacheDirectory(loadCacheBase + "/.tex_cache");
        }
        pv3d.SetQuality(q3dNow, rhNow);
        pv3d.SetTextureQuality(texQNow);
        pv3d.SetRomRoots(loadRomRoots);
        const bool ownRootOnly = loadHasVideo;
        const bool has3d = enable3dNow && !loadMovieOnly && loadPvId >= 0 &&
            pv3d.Has3DPv(loadPvId, loadRoot, ownRootOnly, !loadHasVideo);
        __android_log_print(ANDROID_LOG_INFO, "ComfyGame",
            "3D probe pv=%d enable=%d movieOnly=%d has3d=%d ownOnly=%d roots=%zu root='%s'",
            loadPvId, enable3dNow ? 1 : 0, loadMovieOnly ? 1 : 0, has3d ? 1 : 0, ownRootOnly ? 1 : 0,
            loadRomRoots.size(), loadRoot.c_str());
        if (has3d)
        {
            if (pv3d.IsInitialized() || pv3d.InitGL(sw, sh, localBackend, localRenderer))
            {
                pv3d.SetQuality(q3dNow, rhNow);
                pv3d.SetTextureQuality(texQNow);
                pv3d.SetRomRoots(loadRomRoots);
                pv3d.SetModuleOverrides(loadOverrides);
                if (!pv3d.LoadPV(loadPvId, loadRoot, loadChart))
                    __android_log_print(ANDROID_LOG_WARN, "ComfyGame", "3D LoadPV(%d) failed: %s", loadPvId, pv3d.LastError().c_str());
                else
                    __android_log_print(ANDROID_LOG_INFO, "ComfyGame", "3D LoadPV(%d) succeeded (%dx%d)", loadPvId, sw, sh);
            }
            else
            {
                __android_log_print(ANDROID_LOG_WARN, "ComfyGame", "3D InitGL failed: %s", pv3d.LastError().c_str());
            }
        }
        bool stillCurrent = false;
        {
            std::lock_guard<std::mutex> lock(gameMutex);
            stillCurrent = (pv3dGeneration == loadGen);
        }
        if (!stillCurrent && pv3d.IsLoaded())
            pv3d.UnloadPV();
        pv3dPrepared.store(true);
    }

    bool rendered3d = false;
    if (curScreen == 4 && hasGame && !resultActive && enable3dNow && pv3d.IsLoaded())
    {
        pv3d.SetAntiAliasing(aaNow);
        pv3d.SetMegaMix(megaMixNow);
        pv3d.RenderAtSongTime(songTimeNow, sw, sh);
        localBackend->SetViewport(sw, sh);
        rendered3d = true;
    }
    if (needOpenWmv && !pv3d.IsLoaded())
    {
        wmvBgVideo = Comfy::Diva3D::CreateMobileStageVideo();
        if (!wmvBgVideo || !wmvBgVideo->Open(loadWmvPath))
            wmvBgVideo.reset();
    }
    if (!rendered3d && curScreen == 4 && hasGame && !resultActive && wmvBgVideo)
    {
        const double mediaTime = std::max(0.0, (songTimeNow - currentChartSongOffset) + loadWmvOffset);
        const GLuint wmvTex = wmvBgVideo->Frame(mediaTime);
        if (wmvTex && DrawWmvBgQuad(wmvTex, sw, sh, videoScaleNow))
        {
            localBackend->SetViewport(sw, sh);
            rendered3d = true;
        }
    }

    if (!rendered3d && curScreen == 4 && hasGame && !resultActive && hasBgVideoFrame == JNI_TRUE && bgOesTex != 0)
    {
        float mat[16] = {
            1, 0, 0, 0,
            0, 1, 0, 0,
            0, 0, 1, 0,
            0, 0, 0, 1
        };
        if (bgVideoMatrix != nullptr && env->GetArrayLength(bgVideoMatrix) >= 16)
            env->GetFloatArrayRegion(bgVideoMatrix, 0, 16, mat);
        if (DrawOesBgQuad(bgOesTex, mat, static_cast<i32>(bgVideoW), static_cast<i32>(bgVideoH), sw, sh, videoScaleNow))
        {
            localBackend->SetViewport(sw, sh);
            rendered3d = true;
        }
    }

    // Phase 3: Lock briefly for fast 2D UI / gameplay notes & HUD rendering.
    std::lock_guard<std::mutex> lock(gameMutex);
    if (!renderBackend || !renderer || !renderHelper || !renderHelperEx || !renderTarget)
        return;

    const auto vp = Comfy::PortableDsc::AdaptiveViewport::FromFramebuffer(surfaceWidth, surfaceHeight);
    frontend.viewportLeft = vp.left;
    frontend.viewportRight = vp.right;
    frontend.viewportTop = vp.top;
    frontend.viewportBottom = vp.bottom;
    frontend.showMobileNav = true;

    renderCamera.ProjectionSize = vec2(static_cast<f32>(surfaceWidth), static_cast<f32>(surfaceHeight));
    renderCamera.CenterAndZoomToFit(vec2(1920.0f, 1080.0f));
    renderTarget->Param.Clear = !rendered3d;
    renderTarget->Param.ClearColor = vec4(0.0f, 0.0f, 0.0f, 1.0f);

    renderer->Begin(renderCamera, *renderTarget);
    if (menuScreen != 4)
        Comfy::PortableDsc::DrawFrontendUI(*renderer, *renderHelper, frontend);
    else if (game)
    {
        const double installedAudioDur = Comfy::Android::LastInstalledSongDurationSeconds();
        if (installedAudioDur > 0.0)
            game->SetSongAudioDuration(std::max(0.0, installedAudioDur - currentChartSongOffset));
        auto hud = Comfy::PortableDsc::MakeArcadeHudData(*game, vp.bottom - 1080.0f);
        hud.ScreenLeft = vp.left;
        hud.ScreenRight = vp.right;
        hud.TopOffset = vp.top;
        hud.ShowTouchPauseButton = !game->Frame().pauseMenu.active;
        hud.PauseDoubleTapArmed = pauseTapArmed &&
            std::chrono::duration<double>(std::chrono::steady_clock::now() - lastPauseTapTime).count() <= 0.45;
        // Pass 1: Background -> Tap/Classic Touch Controls (UNDERNEATH chart notes!) -> Chart Notes/Trails/Buttons
        Comfy::PortableDsc::RenderPlaySessionFrame(
            *game, *renderer, *renderHelper, *renderHelperEx, !rendered3d && drawBackground == JNI_TRUE,
            [&](Comfy::Render::Renderer2D& target) {
                if (!game->Frame().resultMenu.active)
                    Comfy::PortableDsc::DrawGameplayTouchControls(target, *renderHelper, hud);
            },
            1920.0f, vp.bottom - 1080.0f, /*drawHud=*/false, /*drawPadsForAllControls=*/true);

        // Pass 2: Chance Time black backdrop UNDERNEATH HUD -> Arcade HUD -> NC overlays ON TOP
        if (!game->Frame().resultMenu.active)
        {
            hud.DrawTouchControls = false;
            const bool isMixUi = hud.Modifiers.tapMode || hud.ClassicControls;
            Comfy::PortableDsc::DrawNewClassicsChanceFrame(*renderer, *renderHelper, game->Frame(), &vp);
            Comfy::PortableDsc::DrawArcadeHUD(*renderer, *renderHelper, hud);
            Comfy::PortableDsc::DrawNewClassicsOverlay(*renderer, *renderHelper, game->Frame(), 1.0f, 0.0f, &vp, isMixUi);
        }
        // Pass 3: Pause Menu & full-viewport fade strictly ON TOP of gameplay, HUD, and Tap Mode pads
        Comfy::PortableDsc::RenderPlaySessionPauseOverlay(*game, *renderer, *renderHelper, vp);
    }
    renderer->End();
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_comfy_port_MainActivity_renderPrepared(JNIEnv*, jobject)
{
    return pv3dPrepared.load() ? JNI_TRUE : JNI_FALSE;
}
