#include "PortableComfyPlatform.h"
#include "PortableRenderSession.h"
#include "PortableRenderer2D.h"
#include "PortableChrome.h"
#include "SoftwareRender2DBackend.h"
#include "Editor/Chart/RenderWindow/TargetRenderHelper.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>

// Renders the iPad 4:3 composition (2160x1620 framebuffer, 1920x1440 scene)
// through the same portable renderer the app uses, so the centred stage, the
// band above/below it and the in-game chrome can be inspected before a build
// ever reaches the device.
int main(int argc, char** argv)
{
	using namespace Comfy;
	using namespace Comfy::PortableDsc;

	if (argc < 4)
	{
		std::fprintf(stderr, "usage: chrome-test <dev_rom> <classic_dir> <out_prefix>\n");
		return 2;
	}
	const std::string devRom = argv[1];
	const std::string classicDir = argv[2];
	const std::string prefix = argv[3];
	const int fbWidth = argc > 4 ? std::max(320, std::atoi(argv[4])) : 2160;
	const int fbHeight = fbWidth * 3 / 4;

	SetDevRomRoot(devRom);
	SetAssetLanguage(AssetLanguage::English);

	auto software = std::make_shared<SoftwareRender2DBackend>();
	Render::Renderer2D renderer;
	SetRenderer2DBackend(renderer, software);
	Studio::Editor::TargetRenderHelper helper;
	helper.SetGameTheme(Studio::Editor::GameTheme::PS4FutureTone);
	if (!WaitTargetRenderHelperLoaded(helper, renderer))
	{
		std::fprintf(stderr, "renderer assets failed to load\n");
		return 1;
	}

	auto rt = Render::Renderer2D::CreateRenderTarget();
	rt->Param.Resolution = ivec2(fbWidth, fbHeight);
	rt->Param.Clear = true;
	rt->Param.ClearColor = vec4(0.004f, 0.035f, 0.075f, 1.0f);

	// Identical camera maths to GameRuntime::Resize + GameRuntime::Draw.
	Render::Camera2D camera;
	camera.ProjectionSize = vec2(static_cast<f32>(fbWidth), static_cast<f32>(fbHeight));
	camera.CenterAndZoomToFit(vec2(TabletScene::Width, TabletScene::Height));
	// Camera2D applies Position in framebuffer pixels (translate happens after
	// the zoom scale), so the world-space band has to be scaled explicitly.
	camera.Position.y -= TabletScene::BandHeight * camera.Zoom;
	std::printf("camera pos=%.2f,%.2f zoom=%.4f proj=%.0fx%.0f fb=%dx%d\n", camera.Position.x, camera.Position.y, camera.Zoom, camera.ProjectionSize.x, camera.ProjectionSize.y, fbWidth, fbHeight);

	ChromeAssets assets;
	std::string error;
	if (!LoadChromeAssets(classicDir, renderer, assets, error))
	{
		std::fprintf(stderr, "%s\n", error.c_str());
		return 1;
	}

	RenderFrontendData data;
	SongSelectorEntry song;
	song.pvId = 96;
	song.difficulty = 3;
	song.displayTitle = "The Secret Garden";
	song.hasOgg = true;
	song.hasVocal = true;
	song.hasMp4 = true;
	song.ratings[3] = 7.0f;
	data.songs.push_back(song);
	data.selectedDifficulty = 3;
	data.animElapsed = 1.0;
	data.selectionElapsed = 1.0;

	ChromeState chrome;
	chrome.ShowBack = true;

	for (int mode = 0; mode < 4; ++mode)
	{
		data.mode = static_cast<FrontendMode>(mode);
		chrome.ShowStart = data.mode == FrontendMode::SongSelect;
		chrome.ShowCover = data.mode == FrontendMode::SongSelect;
		chrome.ShowPause = false;
		chrome.CoverEnabled = true;
		chrome.CoverLabel = "VOCAL: Miku";
		renderer.Begin(camera, *rt);
		DrawFrontendUI(renderer, helper, data);
		DrawChrome(renderer, helper, chrome, assets, true);
		if (mode == static_cast<int>(FrontendMode::MainMenu))
			DrawMenuBgmPlate(renderer, assets);
		renderer.End();
		const std::string path = prefix + "_fe" + std::to_string(mode) + ".png";
		if (!software->SavePNG(path))
			return 1;
		std::printf("wrote %s\n", path.c_str());
	}

	// Gameplay: the stage placeholder stands in for the PV + chart so the HUD
	// and the pause plate can be checked against the real chrome.
	ArcadeHUDData hud {};
	hud.SongTitle = "The Secret Garden";
	hud.PlaybackTime = TimeSpan::FromSeconds(42.0);
	hud.Duration = TimeSpan::FromSeconds(180.0);
	hud.Life = 200;
	hud.MaxLife = 255;
	hud.TotalScore = 1234500;
	hud.CompletionPercent = 82.45;
	hud.ClearBorderPercent = 70.0;
	hud.GreatBorderPercent = 85.0;
	hud.ExcellentBorderPercent = 95.0;
	hud.EvaluatedPercent = 85.0;
	hud.OnClearPace = true;
	hud.Modifiers.tapMode = true;
	hud.CurrentLyric = "Test lyric line in standard PS4 HUD";

	ChromeState gameplay;
	gameplay.ShowPause = true;
	// Pass 1: centred stage, no HUD (matches RenderPlaySessionFrame's HUD split).
	renderer.Begin(camera, *rt);
	renderer.Draw(Render::RenderCommand2D(vec2(0.0f, 0.0f), vec2(1920.0f, 1080.0f),
		vec4(0.10f, 0.13f, 0.19f, 1.0f)));
	renderer.End();
	// Pass 2: HUD + PAUSE pinned to the physical top with an unshifted camera.
	const vec2 savedCamera = camera.Position;
	camera.Position = vec2(0.0f, 0.0f);
	rt->Param.Clear = false;
	renderer.Begin(camera, *rt);
	DrawArcadeHUD(renderer, helper, hud);
	DrawChrome(renderer, helper, gameplay, assets, false);
	renderer.End();
	camera.Position = savedCamera;
	rt->Param.Clear = true;
	if (!software->SavePNG(prefix + "_game.png"))
		return 1;
	std::printf("wrote %s_game.png\n", prefix.c_str());

	// Chrome only, on a flat background: exact sprite extents for the probe.
	ChromeState solo;
	solo.ShowBack = true;
	solo.ShowStart = true;
	solo.ShowCover = true;
	solo.ShowPause = true;
	solo.CoverLabel = "VOCAL: Miku";
	renderer.Begin(camera, *rt);
	renderer.Draw(Render::RenderCommand2D(vec2(-1920.0f, -1080.0f), vec2(7680.0f, 4320.0f),
		vec4(0.0f, 0.0f, 0.0f, 1.0f)));
	DrawChrome(renderer, helper, solo, assets, true);
	renderer.End();
	if (!software->SavePNG(prefix + "_chrome.png"))
		return 1;
	std::printf("wrote %s_chrome.png\n", prefix.c_str());

	// Solid debug rects: exact world->framebuffer mapping for the probe.
	{
		const ChromeRects r = GetChromeRects(solo, true);
		std::printf("rects pass: pos=%.2f,%.2f zoom=%.4f world(0,0)->%.2f,%.2f world(0,1080)->%.2f,%.2f\n", camera.Position.x, camera.Position.y, camera.Zoom, camera.WorldToScreenSpace(vec2(0.0f,0.0f)).x, camera.WorldToScreenSpace(vec2(0.0f,0.0f)).y, camera.WorldToScreenSpace(vec2(0.0f,1080.0f)).x, camera.WorldToScreenSpace(vec2(0.0f,1080.0f)).y);
		renderer.Begin(camera, *rt);
		renderer.Draw(Render::RenderCommand2D(vec2(-1920.0f, -1080.0f), vec2(7680.0f, 4320.0f),
			vec4(0.0f, 0.0f, 0.0f, 1.0f)));
		const auto quad = [&](const vec4& q, const vec4& c)
		{
			renderer.Draw(Render::RenderCommand2D(vec2(q.x, q.y), vec2(q.z - q.x, q.w - q.y), c));
		};
		quad(r.Back, vec4(1.0f, 0.0f, 1.0f, 1.0f));
		quad(r.Start, vec4(0.0f, 1.0f, 1.0f, 1.0f));
		quad(r.Cover, vec4(1.0f, 1.0f, 0.0f, 1.0f));
		quad(r.Pause, vec4(1.0f, 0.0f, 0.0f, 1.0f));
		renderer.End();
		if (!software->SavePNG(prefix + "_rects.png"))
			return 1;
		std::printf("wrote %s_rects.png\n", prefix.c_str());
	}

	assets.Reset();
	std::puts("chrome-test: OK");
	return 0;
}