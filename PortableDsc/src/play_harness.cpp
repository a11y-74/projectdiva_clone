#include "PlayPairs.h"
#include "PlaySession.h"
#include "ButtonAudio.h"
#include "PortableComfyPlatform.h"
#include "PortableSfxEngine.h"
#include "PortableRenderer2D.h"
#include "PortableRenderSession.h"
#include "SoftwareRender2DBackend.h"
#include "Editor/Chart/RenderWindow/TargetRenderHelper.h"
#include "Editor/Chart/RenderWindow/TargetRenderHelperEx.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <string>
#include <fstream>
#include <iterator>

// Full PlaySession smoke test over a real chart. Runs the original autoplay
// path and records every render/sound output the platform backends consume.
int main(int argc, char** argv)
{
    if (argc < 2 || argc > 4)
    {
        std::fprintf(stderr, "Usage: dsc-play <existing-chart.dsc> [dev_rom-or-sfx-dir [output.wav]]\n");
        return 2;
    }
    using namespace Comfy;
    using namespace Comfy::PortableDsc;
    Chart chart;
    ImportedGameChart imported;
    std::vector<PlayPair> pairs;
    std::string error;
    if (!LoadFile(argv[1], chart, error) || !ImportChart(chart, imported, error) ||
        !BuildPlayPairs(imported, pairs, error))
    {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 1;
    }
    const auto nameInfo = DecomposeScriptFileName(argv[1]);
    const double duration = imported.duration > TimeSpan::Zero()
        ? imported.duration.TotalSeconds()
        : (pairs.empty() ? 0.0 : pairs.back().buttonTime + 1.0);
    PlaySession game(pairs, nameInfo.title, static_cast<i32>(nameInfo.difficulty), duration);
    game.SetAutoplay(true);
    ButtonAudio audio;
    DevRomSfxBank devRomSfx;
    bool hasAudioBank = false;
    bool hasDevRomRender = false;
    std::shared_ptr<SoftwareRender2DBackend> software;
    Render::Renderer2D renderer;
    std::unique_ptr<Studio::Editor::TargetRenderHelper> renderHelper;
    Studio::Editor::TargetRenderHelperEx renderHelperEx;
    std::shared_ptr<Render::RenderTarget2D> rt;
    Render::Camera2D cam;
    std::ofstream wave;
    const u32 rate = 48000;
    u32 pcmBytes = 0;
    u64 mixedNonZeroSamples = 0;
    auto word = [&](u32 value, int bytes) {
        for (int i = 0; i < bytes; ++i) wave.put(static_cast<char>(value >> (i * 8)));
    };
    if (argc >= 3)
    {
        SetDevRomRoot(argv[2]);
        if (devRomSfx.LoadFromDevRom(audio))
        {
            hasAudioBank = true;
            software = std::make_shared<SoftwareRender2DBackend>();
            SetRenderer2DBackend(renderer, software);
            renderHelper = std::make_unique<Studio::Editor::TargetRenderHelper>();
            hasDevRomRender = WaitTargetRenderHelperLoaded(*renderHelper, renderer);
            if (!hasDevRomRender)
            {
                std::fprintf(stderr, "Failed to load TargetRenderHelper from dev_rom: %s\n", argv[2]);
                return 1;
            }
            rt = Render::Renderer2D::CreateRenderTarget();
            rt->Param.Resolution = ivec2(1920, 1080);
            rt->Param.Clear = true;
            rt->Param.ClearColor = vec4(0.08f, 0.09f, 0.12f, 1.0f);
            cam.ProjectionSize = vec2(1920.0f, 1080.0f);
        }
        else
        {
            std::ifstream manifest(std::string(argv[2]) + "/sources.tsv");
            if (!manifest) { std::fprintf(stderr, "Missing dev_rom sound/*.farc or sources.tsv in %s\n", argv[2]); return 1; }
            std::string name;
            float volume;
            while (manifest >> name >> volume)
            {
                std::ifstream file(std::string(argv[2]) + "/" + name + ".wav", std::ios::binary);
                std::vector<u8> bytes((std::istreambuf_iterator<char>(file)), {});
                if (!audio.LoadWav(name, bytes.data(), bytes.size(), volume))
                {
                    std::fprintf(stderr, "Invalid source: %s\n", name.c_str());
                    return 1;
                }
            }
            hasAudioBank = true;
        }
    }
    if (argc == 4)
    {
        wave.open(argv[3], std::ios::binary);
        if (!wave) { std::fprintf(stderr, "Cannot write WAV\n"); return 1; }
        wave.write("RIFF", 4); word(0, 4); wave.write("WAVEfmt ", 8);
        word(16, 4); word(1, 2); word(2, 2); word(rate, 4);
        word(rate * 4, 4); word(4, 2); word(16, 2);
        wave.write("data", 4); word(0, 4);
    }

    std::array<std::size_t, 8> soundCounts {};
    std::size_t frames = 0, framesWithTargets = 0, framesWithSync = 0, framesWithTrails = 0;
    std::size_t maxTargets = 0, maxButtons = 0, maxHits = 0, maxTrails = 0, maxSync = 0;
    i32 maxCombo = 0, maxChain = 0;
    int chainStarts = 0, chainSuccesses = 0, chainFailures = 0;
    int pausedFrames = 0;
    bool renderedSample = false;
    u32 sampleDrawCalls = 0, sampleQuads = 0, sampleShapeTris = 0;

    for (double time = 0.0; time <= duration; time += 1.0 / 60.0)
    {
        game.Update(time, 1.0 / 60.0);
        const auto& frame = game.Frame();
        ++frames;
        framesWithTargets += !frame.targets.empty();
        framesWithSync += !frame.syncLines.empty();
        framesWithTrails += !frame.trails.empty();
        maxTargets = std::max(maxTargets, frame.targets.size());
        maxButtons = std::max(maxButtons, frame.buttons.size());
        maxHits = std::max(maxHits, frame.targetHits.size());
        maxTrails = std::max(maxTrails, frame.trails.size());
        maxSync = std::max(maxSync, frame.syncLines.size());
        maxCombo = std::max(maxCombo, game.Score().comboCount);
        maxChain = std::max(maxChain, game.Score().chainSlideScore);
        pausedFrames += frame.paused ? 1 : 0;
        if (hasDevRomRender && !renderedSample && !frame.trails.empty() && !frame.targetHits.empty())
        {
            renderedSample = true;
            renderer.Begin(cam, *rt);
            RenderPlaySessionFrame(game, renderer, *renderHelper, renderHelperEx, true);
            renderer.End();
            const auto& stats = software->Stats();
            sampleDrawCalls = stats.drawCalls;
            sampleQuads = stats.quads;
            sampleShapeTris = stats.shapeTriangles;
        }
        for (const auto& sound : game.TakeSoundEvents())
        {
            if (hasAudioBank) audio.Handle(sound, 1.0 + time);
            soundCounts[static_cast<std::size_t>(sound.type)]++;
            chainStarts += sound.type == SoundEventType::ChainStart;
            chainSuccesses += sound.type == SoundEventType::ChainSuccess;
            chainFailures += sound.type == SoundEventType::ChainFailure;
        }
        if (hasAudioBank)
        {
            std::array<i16, (rate / 60) * 2> pcm;
            audio.Mix(pcm.data(), rate / 60, rate);
            for (i16 s : pcm)
                if (s != 0) ++mixedNonZeroSamples;
            pcmBytes += sizeof(pcm);
            if (wave.is_open())
                wave.write(reinterpret_cast<const char*>(pcm.data()), sizeof(pcm));
        }
    }

    std::size_t hits = 0, timedOut = 0;
    for (const auto& pair : game.Pairs())
        for (std::size_t i = 0; i < pair.targetCount; ++i)
        {
            hits += pair.targets[i].hit;
            timedOut += pair.targets[i].timedOut;
        }

    std::printf("frames=%zu targets=%zu syncFrames=%zu trailFrames=%zu pausedFrames=%d\n",
                frames, framesWithTargets, framesWithSync, framesWithTrails, pausedFrames);
    std::printf("maxTargets=%zu maxButtons=%zu maxHits=%zu maxTrails=%zu maxSyncLines=%zu\n",
                maxTargets, maxButtons, maxHits, maxTrails, maxSync);
    std::printf("combo=%d chain=%d hits=%zu timeouts=%zu\n", maxCombo, maxChain, hits, timedOut);
    std::printf("sounds button=%zu slide=%zu chainStart=%zu chainSuccess=%zu chainFailure=%zu chainFade=%zu sliderTouch=%zu oneShot=%zu\n",
                soundCounts[0], soundCounts[1], soundCounts[2], soundCounts[3], soundCounts[4],
                soundCounts[5], soundCounts[6], soundCounts[7]);
    std::printf("chain starts=%d successes=%d failures=%d\n", chainStarts, chainSuccesses, chainFailures);
    if (hasAudioBank)
        std::printf("devRomSfx archives=%zu decoded=%zu nonZeroSamples=%llu pcmBytes=%u\n",
                    devRomSfx.loadedArchiveCount, devRomSfx.decodedSfxCount,
                    static_cast<unsigned long long>(mixedNonZeroSamples), pcmBytes);
    if (hasDevRomRender)
        std::printf("sampleRender rendered=%d drawCalls=%u quads=%u shapeTris=%u\n",
                    renderedSample ? 1 : 0, sampleDrawCalls, sampleQuads, sampleShapeTris);
    if (wave.is_open())
    {
        wave.seekp(4); word(36 + pcmBytes, 4);
        wave.seekp(40); word(pcmBytes, 4);
        if (!wave) return 1;
        std::printf("Original SFX mix: %s (%u PCM bytes, 48000 Hz stereo)\n", argv[3], pcmBytes);
    }
    if (hasAudioBank && mixedNonZeroSamples == 0) return 1;
    if (hasDevRomRender && (!renderedSample || sampleDrawCalls == 0 || sampleQuads == 0 || sampleShapeTris == 0)) return 1;
    return (hits == 0 || maxCombo == 0) ? 1 : 0;
}
