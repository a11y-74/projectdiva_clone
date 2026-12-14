#include "PortableChrome.h"
#include "Graphics/TexSet.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <iterator>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

namespace Comfy::PortableDsc
{
	namespace
	{
		// All chrome lives inside the game's own 1920x1080 interface. The host
		// centres that stage on a 4:3 tablet with a camera shift, so these rects
		// stay in stage coordinates and are never placed in an auxiliary band.
		// The start plate encloses the game's native start hit rect and the
		// cover icon sits inside the native alternate-vocal hit rect.
		constexpr vec4 kBackRect { 36.0f, 36.0f, 148.0f, 137.0f };
		constexpr vec4 kSongBackRect { 36.0f, 935.0f, 148.0f, 1036.0f };
		constexpr vec4 kStartPlateRect { 905.0f, 800.0f, 1345.0f, 940.0f };
		constexpr vec4 kStartLabelRect { 985.0f, 848.0f, 1265.0f, 892.0f };
		constexpr vec4 kCoverRect { 1680.0f, 752.0f, 1780.0f, 852.0f };
		// PAUSE is part of the HUD, drawn in the unshifted top pass and
		// centred horizontally like the original arcade HUD reference.
		constexpr vec4 kPauseRectHud { 800.0f, 8.0f, 1120.0f, 96.0f };

		bool Inside(const vec4& r, vec2 p)
		{
			return p.x >= r.x && p.x <= r.z && p.y >= r.y && p.y <= r.w;
		}

		// The engine stores textures bottom-up (TXP layout) and the sprite
		// shaders flip V, so a decoded top-down PNG has to be flipped on upload.
		void FlipRows(const u8* source, i32 width, i32 height, std::vector<u8>& out)
		{
			const size_t stride = static_cast<size_t>(width) * 4;
			out.resize(stride * static_cast<size_t>(height));
			for (i32 y = 0; y < height; ++y)
				std::copy_n(source + stride * static_cast<size_t>(y), stride,
					out.begin() + stride * static_cast<size_t>(height - 1 - y));
		}

		bool LoadTexture(Render::Renderer2D& renderer, const std::string& path,
			std::unique_ptr<Graphics::Tex>& out, std::string& error)
		{
			std::ifstream file(path, std::ios::binary);
			if (!file) { error = "Missing " + path; return false; }
			std::vector<u8> bytes((std::istreambuf_iterator<char>(file)),
				std::istreambuf_iterator<char>());
			if (bytes.empty()) { error = "Empty " + path; return false; }

			int width = 0, height = 0, channels = 0;
			stbi_uc* pixels = stbi_load_from_memory(bytes.data(),
				static_cast<int>(bytes.size()), &width, &height, &channels, 4);
			if (pixels == nullptr || width <= 0 || height <= 0)
			{
				error = "Cannot decode " + path;
				stbi_image_free(pixels);
				return false;
			}

			std::vector<u8> flipped;
			FlipRows(pixels, width, height, flipped);
			stbi_image_free(pixels);

			auto tex = std::make_unique<Graphics::Tex>();
			tex->Name = path;
			auto& mip = tex->MipMapsArray.emplace_back().emplace_back();
			mip.Size = ivec2(width, height);
			mip.Format = Graphics::TextureFormat::RGBA8;
			mip.DataSize = static_cast<u32>(flipped.size());
			mip.Data = std::make_unique<u8[]>(flipped.size());
			std::copy(flipped.begin(), flipped.end(), mip.Data.get());
			renderer.UploadToGPUFreeCPUMemory(*tex);
			out = std::move(tex);
			return true;
		}

		void DrawSprite(Render::Renderer2D& renderer, const Graphics::Tex* tex, const vec4& rect,
			f32 opacity = 1.0f)
		{
			if (tex == nullptr || tex->MipMapsArray.empty() || tex->MipMapsArray.front().empty())
				return;
			const auto& mip = tex->MipMapsArray.front().front();
			const vec2 native = vec2(mip.Size);
			if (native.x <= 0.0f || native.y <= 0.0f)
				return;
			const vec2 size = vec2(rect.z - rect.x, rect.w - rect.y);
			renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(tex), vec2(0.0f),
				vec2(rect.x, rect.y), 0.0f, size / native,
				vec4(0.0f, 0.0f, native.x, native.y), Graphics::AetBlendMode::Normal, opacity));
		}

		void DrawCenteredText(Render::Renderer2D& renderer,
			Studio::Editor::TargetRenderHelper& helper, const vec4& rect,
			std::string_view text, f32 scale, const vec3& color)
		{
			if (text.empty())
				return;
			helper.WithFont36([&](const auto& font)
			{
				const std::string label(text);
				const vec2 measured = renderer.Font().Measure(font, label) * scale;
				const vec2 center = vec2((rect.x + rect.z) * 0.5f, (rect.y + rect.w) * 0.5f);
				renderer.Font().DrawBorder(font, label,
					Graphics::Transform2D(vec2(0.0f), center - measured * 0.5f, 0.0f, vec2(scale), 1.0f),
					color);
			});
		}
	}

	ChromeRects GetChromeRects(const ChromeState& state, bool stageCentered)
	{
		(void)stageCentered;
		ChromeRects rects {};
		if (state.ShowBack) rects.Back = state.BackAtBottom ? kSongBackRect : kBackRect;
		if (state.ShowStart) { rects.Start = kStartPlateRect; rects.StartLabel = kStartLabelRect; }
		if (state.ShowCover) rects.Cover = kCoverRect;
		if (state.ShowPause) rects.Pause = kPauseRectHud;
		return rects;
	}

	ChromeButton HitTestChrome(const ChromeState& state, vec2 point, bool stageCentered)
	{
		const auto rects = GetChromeRects(state, stageCentered);
		if (state.ShowBack && Inside(rects.Back, point)) return ChromeButton::Back;
		if (state.ShowStart && Inside(rects.Start, point)) return ChromeButton::Start;
		if (state.ShowCover && Inside(rects.Cover, point)) return ChromeButton::Cover;
		if (state.ShowPause && Inside(rects.Pause, point)) return ChromeButton::Pause;
		return ChromeButton::None;
	}

	bool LoadPngTextureFromMemory(Render::Renderer2D& renderer, const std::string& name,
		const u8* bytes, size_t size, std::unique_ptr<Graphics::Tex>& out)
	{
		if (!bytes || size == 0) return false;
		int width = 0, height = 0, channels = 0;
		stbi_uc* pixels = stbi_load_from_memory(bytes, static_cast<int>(size), &width, &height, &channels, 4);
		if (pixels == nullptr || width <= 0 || height <= 0)
		{
			stbi_image_free(pixels);
			return false;
		}
		std::vector<u8> flipped;
		FlipRows(pixels, width, height, flipped);
		stbi_image_free(pixels);

		auto tex = std::make_unique<Graphics::Tex>();
		tex->Name = name;
		auto& mip = tex->MipMapsArray.emplace_back().emplace_back();
		mip.Size = ivec2(width, height);
		mip.Format = Graphics::TextureFormat::RGBA8;
		mip.DataSize = static_cast<u32>(flipped.size());
		mip.Data = std::make_unique<u8[]>(flipped.size());
		std::copy(flipped.begin(), flipped.end(), mip.Data.get());
		renderer.UploadToGPUFreeCPUMemory(*tex);
		out = std::move(tex);
		return true;
	}

	bool LoadChromeAssets(const std::string& classicDirectory, Render::Renderer2D& renderer,
		ChromeAssets& assets, std::string& error)
	{
		const std::string root = classicDirectory.empty() ? std::string() : classicDirectory + "/";
		if (!LoadTexture(renderer, root + "back.png", assets.Back, error)) return false;
		if (!LoadTexture(renderer, root + "start_plate.png", assets.StartPlate, error)) return false;
		if (!LoadTexture(renderer, root + "start_label.png", assets.StartLabel, error)) return false;
		if (!LoadTexture(renderer, root + "main_icon_game01.png", assets.Cover, error)) return false;
		// Main-menu BGM name plate; transparent RGBA, drawn at native size.
		LoadTexture(renderer, root + "BGM_C_LIGHT_FIRST.png", assets.MenuPlate, error);
		error.clear();
		return true;
	}

	void DrawChrome(Render::Renderer2D& renderer,
		Studio::Editor::TargetRenderHelper& renderHelper,
		const ChromeState& state, const ChromeAssets& assets, bool stageCentered)
	{
		const auto rects = GetChromeRects(state, stageCentered);
		if (state.ShowCover)
		{
			DrawSprite(renderer, assets.Cover.get(), rects.Cover, state.CoverEnabled ? 0.96f : 0.32f);
			if (!state.CoverLabel.empty())
				DrawCenteredText(renderer, renderHelper,
					vec4(rects.Cover.x - 420.0f, rects.Cover.y - 38.0f, rects.Cover.x - 20.0f, rects.Cover.y - 8.0f),
					state.CoverLabel, 0.72f, vec3(0.92f, 0.97f, 1.0f));
		}
		if (state.ShowStart)
		{
			DrawSprite(renderer, assets.StartPlate.get(), rects.Start);
			if (rects.StartLabel.z > rects.StartLabel.x)
				DrawSprite(renderer, assets.StartLabel.get(), rects.StartLabel);
		}
		if (state.ShowBack)
			DrawSprite(renderer, assets.Back.get(), rects.Back, 0.94f);
		if (state.ShowPause)
		{
			renderer.Draw(Render::RenderCommand2D(
				vec2(rects.Pause.x, rects.Pause.y),
				vec2(rects.Pause.z - rects.Pause.x, rects.Pause.w - rects.Pause.y),
				vec4(0.0f, 0.0f, 0.0f, 0.42f)));
			DrawCenteredText(renderer, renderHelper, rects.Pause, "PAUSE", 1.05f,
				vec3(0.94f, 0.98f, 1.0f));
		}
	}

	void DrawMenuBgmPlate(Render::Renderer2D& renderer, const ChromeAssets& assets)
	{
		if (!assets.MenuPlate) return;
		// 196x36 transparent plate, drawn at native size in the lower-left of
		// the 1920x1080 interface and scaled 1.5x for tablet legibility.
		const vec2 size(294.0f, 54.0f);
		const vec2 at(36.0f, 1080.0f - 54.0f - 24.0f);
		DrawSprite(renderer, assets.MenuPlate.get(), vec4(at.x, at.y, at.x + size.x, at.y + size.y));
	}
}
