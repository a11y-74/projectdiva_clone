#include "GameRuntime.h"
#include "Layout.h"
#include "PlaySession.h"
#include "Dsc.h"
#include "ChartImport.h"
#include "PlayPairs.h"
#include "PortableComfyPlatform.h"
#include "PortableRenderer2D.h"
#include "PortableRenderSession.h"
#include "ModSongPack.h"
#include "Gles3Render2DBackend.h"
#include "Editor/Chart/RenderWindow/TargetRenderHelper.h"
#include "Editor/Chart/RenderWindow/TargetRenderHelperEx.h"
#include "Graphics/TexSet.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
namespace Comfy::IOS {
struct GameRuntime::Impl {
    std::vector<SongChoice> songs;
    std::unique_ptr<PortableDsc::PlaySession> game;
    std::shared_ptr<Android::Gles3Render2DBackend> backend;
    std::unique_ptr<Render::Renderer2D> renderer;
    std::unique_ptr<Studio::Editor::TargetRenderHelper> helper;
    std::unique_ptr<Studio::Editor::TargetRenderHelperEx> helperEx;
    std::shared_ptr<Render::RenderTarget2D> target;
    std::array<std::unique_ptr<Graphics::Tex>, 4> pads;
    Render::Camera2D camera;
    Layout layout = Layout::FromFramebuffer(2160, 1620);
    int width = 2160, height = 1620;
};
GameRuntime::GameRuntime() : impl_(std::make_unique<Impl>()) {}
GameRuntime::~GameRuntime() {
    // Must be destroyed while the EAGLContext is current on the foreground GL thread.
    for (auto& pad : impl_->pads) {
        if (pad && impl_->backend) impl_->backend->FreeTexture(pad.get());
        pad.reset();
    }
    impl_->helperEx.reset(); impl_->helper.reset();
    impl_->target.reset(); impl_->renderer.reset();
    if (impl_->backend) impl_->backend->DestroyGL();
}
bool GameRuntime::Initialize(const std::string& bundle, const std::string& documents, std::string& error) {
    auto& p = *impl_;
    PortableDsc::SetDevRomRoot(bundle + "/dev_rom");
    PortableDsc::SetAssetLanguage(PortableDsc::AssetLanguage::English);
    std::vector<PortableDsc::ModSong> songs;
    if (PortableDsc::LoadModSongPack(documents, songs, error)) {
        for (const auto& song : songs)
            for (int difficulty = 0; difficulty < 5; ++difficulty)
                if (song.charts[difficulty].enabled &&
                    std::filesystem::is_regular_file(song.charts[difficulty].path))
                    p.songs.push_back({song.titleEnglish.empty() ? song.title : song.titleEnglish,
                        song.charts[difficulty].path, song.audio, song.movie, difficulty,
                        song.id, song.romRoot});
    }
    std::vector<PortableDsc::ModSong> songPacks;
    std::string songError;
    if (PortableDsc::LoadModSongPack(documents + "/songs", songPacks, songError))
        for (const auto& song : songPacks)
            for (int difficulty = 0; difficulty < 5; ++difficulty)
                if (song.charts[difficulty].enabled &&
                    std::filesystem::is_regular_file(song.charts[difficulty].path))
                    p.songs.push_back({song.titleEnglish.empty() ? song.title : song.titleEnglish,
                        song.charts[difficulty].path, song.audio, song.movie, difficulty,
                        song.id, song.romRoot});
    std::error_code scanError;
    for (std::filesystem::directory_iterator it(documents + "/songs", scanError), end;
         !scanError && it != end; it.increment(scanError)) {
        if (!it->is_regular_file(scanError) || it->path().extension() != ".dsc") continue;
        const auto chart = it->path();
        const auto stem = chart.stem().string();
        const auto base = stem.substr(0, stem.rfind('_'));
        const auto audio = chart.parent_path() / (base + ".ogg");
        const auto video = chart.parent_path() / (base + ".mp4");
        const auto usm = chart.parent_path() / (base + ".usm");
        if (std::filesystem::is_regular_file(audio, scanError))
            p.songs.push_back({stem, chart.string(), audio.string(),
                std::filesystem::is_regular_file(video, scanError) ? video.string() :
                    std::filesystem::is_regular_file(usm, scanError) ? usm.string() : "", 3});
    }
    // The sample chart is usable even before importing a user-owned mod pack.
    const std::string sample = bundle + "/pv_096_extreme.dsc";
    if (std::filesystem::is_regular_file(sample))
        p.songs.insert(p.songs.begin(), {"Bundled sample 096", sample,
            bundle + "/pv_096.ogg", bundle + "/pv_096.mp4", 3, 96});
    p.backend = std::make_shared<Android::Gles3Render2DBackend>();
    p.renderer = std::make_unique<Render::Renderer2D>();
    PortableDsc::SetRenderer2DBackend(*p.renderer, p.backend);
    p.helper = std::make_unique<Studio::Editor::TargetRenderHelper>();
    p.helper->SetGameTheme(Studio::Editor::GameTheme::PS4FutureTone);
    p.helperEx = std::make_unique<Studio::Editor::TargetRenderHelperEx>();
    p.target = Render::Renderer2D::CreateRenderTarget();
    p.backend->InitGL();
    const std::array<const char*, 4> names = {"triangle", "square", "cross", "circle"};
    for (size_t i = 0; i < names.size(); ++i) {
        std::ifstream input(bundle + "/classic/" + names[i] + ".rgba", std::ios::binary);
        std::vector<u8> rgba((std::istreambuf_iterator<char>(input)),
                             std::istreambuf_iterator<char>());
        if (rgba.size() != 244 * 244 * 4) continue;
        auto tex = std::make_unique<Graphics::Tex>();
        tex->Name = names[i];
        auto& mip = tex->MipMapsArray.emplace_back().emplace_back();
        mip.Size = ivec2(244);
        mip.Format = Graphics::TextureFormat::RGBA8;
        mip.DataSize = static_cast<u32>(rgba.size());
        mip.Data = std::make_unique<u8[]>(rgba.size());
        std::memcpy(mip.Data.get(), rgba.data(), rgba.size());
        p.renderer->UploadToGPUFreeCPUMemory(*tex);
        p.pads[i] = std::move(tex);
    }
    Resize(p.width, p.height);
    if (!Studio::Editor::WaitTargetRenderHelperLoaded(*p.helper, *p.renderer)) {
        error = "Missing renderer resources (dev_rom)";
        return false;
    }
    if (p.songs.empty()) { error = "No charts found in Documents or bundle"; return false; }
    error.clear();
    return true;
}
void GameRuntime::Resize(int w, int h, float safeLeft, float safeRight,
                         float safeTop, float safeBottom) {
    auto& p = *impl_;
    p.width = std::max(w, 1); p.height = std::max(h, 1);
    p.layout = Layout::FromFramebuffer(p.width, p.height,
        safeLeft, safeRight, safeTop, safeBottom);
    if (p.backend) p.backend->SetViewport(p.width, p.height);
    if (p.target) p.target->Param.Resolution = ivec2(p.width, p.height);
    p.camera.ProjectionSize = vec2(p.width, p.height);
    p.camera.CenterAndZoomToFit(vec2(p.layout.width, p.layout.height));
}
std::vector<SongChoice> GameRuntime::Songs() const { return impl_->songs; }
bool GameRuntime::Start(const SongChoice& choice, GameOffsets& offsets, std::string& error) {
    std::ifstream file(choice.chart, std::ios::binary);
    if (!file) { error = "Cannot open .dsc"; return false; }
    std::vector<u8> bytes((std::istreambuf_iterator<char>(file)),
                          std::istreambuf_iterator<char>());
    PortableDsc::Chart script;
    PortableDsc::ImportedGameChart imported;
    std::vector<PortableDsc::PlayPair> pairs;
    if (!PortableDsc::Parse(bytes.data(), bytes.size(), script, error) ||
        !PortableDsc::ImportChart(script, imported, error) ||
        !PortableDsc::BuildPlayPairs(imported, pairs, error)) return false;
    offsets.song = imported.songOffset.TotalSeconds();
    offsets.movie = imported.movieOffset.TotalSeconds();
    offsets.duration = imported.duration.TotalSeconds();
    impl_->game = std::make_unique<PortableDsc::PlaySession>(
        std::move(pairs), choice.title, choice.difficulty, offsets.duration);
    if (choice.pvId >= 0)
        impl_->game->SetArtworkInfo(choice.pvId, choice.artworkRoot);
    PortableDsc::PauseSettings settings;
    settings.tapMode = true;
    settings.classicControls = true;
    impl_->game->SetSettings(settings);
    impl_->game->Update(0, 0);
    return true;
}
void GameRuntime::Update(double time, double dt) {
    if (impl_->game) impl_->game->Update(time, std::clamp(dt, 0.0, 0.25));
}
void GameRuntime::Draw(bool drawBackground) {
    auto& p = *impl_;
    if (!p.backend || !p.renderer || !p.target) return;
    p.target->Param.Clear = drawBackground;
    p.target->Param.ClearColor = vec4(0, 0, 0, 1);
    p.renderer->Begin(p.camera, *p.target);
    if (p.game)
        PortableDsc::RenderPlaySessionFrame(*p.game, *p.renderer, *p.helper, *p.helperEx,
            drawBackground, [&](Render::Renderer2D& target) {
                for (int i = 0; i < 4; ++i) {
                    if (!p.pads[i]) continue;
                    const float size = std::min(p.layout.width / 4.0f - 28.0f, 182.0f);
                    target.Draw(Render::RenderCommand2D(
                        Graphics::TexSamplerView(p.pads[i].get()), vec2(122),
                        vec2(p.layout.PadCenterX(i, 4), p.layout.height - 155.0f),
                        0.0f, vec2(size / 244.0f), vec4(0, 0, 244, 244),
                        Graphics::AetBlendMode::Normal, 0.88f));
                }
            }, p.layout.width);
    p.renderer->End();
}
void GameRuntime::Pause() {
    if (impl_->game && !impl_->game->Frame().pauseMenu.active &&
        !impl_->game->Frame().resultMenu.active) impl_->game->TogglePause();
}
void GameRuntime::Resume() {
    if (impl_->game && impl_->game->Frame().pauseMenu.active)
        impl_->game->TogglePause();
}
void GameRuntime::Retry() { if (impl_->game) impl_->game->Restart(0); }
void GameRuntime::Stop() { impl_->game.reset(); }
void GameRuntime::Press(int id, int flags, double time) {
    if (impl_->game) impl_->game->Press(
        {id, static_cast<u8>(flags), PortableDsc::SlidePosition::None}, time);
}
void GameRuntime::Release(int id, double time) {
    if (impl_->game) {
        impl_->game->Release(id, time);
        impl_->game->Release(id + 10000, time);
    }
}
void GameRuntime::Slide(int id, bool right, double time) {
    if (!impl_->game) return;
    const int slideId = id + 10000;
    impl_->game->Release(slideId, time);
    impl_->game->Press({slideId, static_cast<u8>(1 << (right ? 5 : 4)),
        right ? PortableDsc::SlidePosition::Right : PortableDsc::SlidePosition::Left}, time);
}
void GameRuntime::Touch(float x, float y, int id, bool began, double time) {
    if (!impl_->game) return;
    if (!began) { Release(id, time); return; }
    if (impl_->game->Frame().pauseMenu.active) {
        impl_->game->ClickPauseMenu(x, y); return;
    }
    if (impl_->game->Frame().resultMenu.active) {
        impl_->game->ClickResultMenu(x, y); return;
    }
    if (y < 110 && x > impl_->layout.width - 170) { Pause(); return; }
    if (y >= impl_->layout.height - 310.0f) {
        const int lane = std::clamp(static_cast<int>(x * 4 / impl_->layout.width), 0, 3);
        Press(id, 1 << lane, time);
        return;
    }
    float best = 95.0f * 95.0f;
    int type = -1;
    for (const auto& item : impl_->game->Frame().targets) {
        const float dx = x - impl_->layout.ChartX(item.target.x);
        const float dy = y - item.target.y;
        const float squared = dx * dx + dy * dy;
        if (squared < best) { best = squared; type = static_cast<int>(item.target.type); }
    }
    if (type >= 0 && type <= 5) Press(id, 1 << type, time);
}
std::vector<RuntimeCommand> GameRuntime::Commands() {
    std::vector<RuntimeCommand> out;
    if (impl_->game) {
        for (const auto& c : impl_->game->Commands())
            out.push_back({static_cast<int>(c.type), c.flag, c.time});
        impl_->game->ClearCommands();
    }
    return out;
}
std::vector<RuntimeSound> GameRuntime::Sounds() {
    std::vector<RuntimeSound> sounds;
    if (!impl_->game) return sounds;
    for (const auto& event : impl_->game->TakeSoundEvents()) {
        std::string name;
        using Type = PortableDsc::SoundEventType;
        switch (event.type) {
        case Type::Button: name = "01_button1"; break;
        case Type::Slide: name = "slide_button08"; break;
        case Type::ChainStart: name = "slide_long02a"; break;
        case Type::ChainSuccess: name = "slide_ok03"; break;
        case Type::ChainFailure: name = "slide_ng03"; break;
        case Type::SliderTouch: {
            char file[32];
            std::snprintf(file, sizeof(file), "slide_windchime_%02d",
                std::clamp(event.sliderTouchIndex, 1, 32));
            name = file;
            break;
        }
        case Type::OneShot: name = event.oneShotName; break;
        default: break;
        }
        if (!name.empty()) sounds.push_back({std::move(name), event.volume});
    }
    return sounds;
}
int GameRuntime::ExitRequest() { return impl_->game ? static_cast<int>(impl_->game->TakeExitRequest()) : 0; }
bool GameRuntime::Playing() const { return impl_->game != nullptr; }
bool GameRuntime::Paused() const {
    return impl_->game && impl_->game->Frame().pauseMenu.active;
}
bool GameRuntime::Finished() const {
    return impl_->game && impl_->game->Frame().resultMenu.active;
}
}
