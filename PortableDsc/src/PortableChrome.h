#pragma once
#include "PortableRenderer2D.h"
#include "Editor/Chart/RenderWindow/TargetRenderHelper.h"
#include <memory>
#include <string>

namespace Comfy::PortableDsc
{
	// 4:3 tablet scene. The game keeps its own 1920x1080 stage; the 4:3 surface
	// adds bands above and below. Y grows downwards, world (0, 0) is the top-left
	// of the stage.
	struct TabletScene
	{
		static constexpr f32 Width = 1920.0f;
		static constexpr f32 StageHeight = 1080.0f;
		// (1440 - 1080) / 2 for a 4:3 framebuffer.
		static constexpr f32 BandHeight = 180.0f;
		static constexpr f32 Height = StageHeight + BandHeight * 2.0f;
		static constexpr f32 Top = -BandHeight;
		static constexpr f32 Bottom = StageHeight + BandHeight;
	};

	enum class ChromeButton { None, Back, Start, Cover, Pause };

	// Only the four actions an iPad actually needs: back, start song, cover
	// (vocal) selection and pause. Everything else is handled by the game's own
	// frontend, which already draws its menu plates and list rows.
	struct ChromeState
	{
		bool ShowBack = false;
		bool BackAtBottom = false;
		bool ShowStart = false;
		bool ShowCover = false;
		bool ShowPause = false;
		bool CoverEnabled = true;
		std::string CoverLabel;
	};

	// World-space rects in the game's own coordinate space (y down).
	struct ChromeRects
	{
		vec4 Back {};
		vec4 Start {};
		vec4 StartLabel {};
		vec4 Cover {};
		vec4 Pause {};
	};

	// When the stage is centered the chrome sits in the top/bottom bands;
	// when the stage is top-anchored (menus) it sits inside the 1920x1440 area.
	ChromeRects GetChromeRects(const ChromeState& state, bool stageCentered);
	ChromeButton HitTestChrome(const ChromeState& state, vec2 point, bool stageCentered);

	struct ChromeAssets
	{
		std::unique_ptr<Graphics::Tex> Back;
		std::unique_ptr<Graphics::Tex> StartPlate;
		std::unique_ptr<Graphics::Tex> StartLabel;
		std::unique_ptr<Graphics::Tex> Cover;
		// Main-menu BGM name plate (BGM_C_LIGHT_FIRST.png), optional.
		std::unique_ptr<Graphics::Tex> MenuPlate;

		bool Loaded() const { return Back && StartPlate && StartLabel && Cover; }
		void Reset()
		{
			Back.reset(); StartPlate.reset(); StartLabel.reset(); Cover.reset();
			MenuPlate.reset();
		}
	};

	// Decodes a PNG from raw memory bytes (bottom-up TXP layout) and uploads to GPU.
	bool LoadPngTextureFromMemory(Render::Renderer2D& renderer, const std::string& name,
		const u8* bytes, size_t size, std::unique_ptr<Graphics::Tex>& out);

	// Decodes the PNGs shipped in <classicDirectory> and uploads them. The
	// textures have to be released while the GL context is still current.
	bool LoadChromeAssets(const std::string& classicDirectory, Render::Renderer2D& renderer,
		ChromeAssets& assets, std::string& error);

	void DrawChrome(Render::Renderer2D& renderer,
		Studio::Editor::TargetRenderHelper& renderHelper,
		const ChromeState& state, const ChromeAssets& assets, bool stageCentered);

	// Main-menu BGM name plate in the lower-left of the game's own UI.
	void DrawMenuBgmPlate(Render::Renderer2D& renderer, const ChromeAssets& assets);
}
