#pragma once
#include "PortableRenderer2D.h"
#include "TextureDecode.h"
#include <unordered_map>

namespace Comfy::PortableDsc
{
	struct RenderStats
	{
		u32 drawCalls = 0;
		u32 quads = 0;
		u32 shapeTriangles = 0;
		u32 maskedDraws = 0;
		u32 fontBorderDraws = 0;
	};

	class SoftwareRender2DBackend final : public IRender2DBackend
	{
	public:
		SoftwareRender2DBackend() = default;

		void UploadTexture(const Graphics::Tex& tex) override;
		void FreeTexture(const Graphics::Tex* tex) override;

		void BeginFrame(const Render::Camera2D& camera, const Render::RenderTarget2D::RenderParam& param) override;
		void DrawBatches(
			const Render::Camera2D& camera,
			const std::vector<Render::Detail::SpriteDrawCallBatch>& batches,
			const std::vector<Render::Detail::SpriteBatchItem>& items,
			const std::vector<Render::Detail::SpriteQuadVertices>& quadVertices,
			const std::vector<Render::Detail::SpriteVertex>& shapeVertices) override;
		void EndFrame(const Render::RenderTarget2D::RenderParam& param) override;

		std::unique_ptr<u8[]> TakeScreenshot(ivec2& outResolution) override;

		bool SavePNG(const std::string& path) const;
		const RenderStats& Stats() const { return stats; }
		ivec2 Resolution() const { return resolution; }
		const std::vector<u8>& Framebuffer() const { return framebuffer; }

	private:
		struct TextureEntry
		{
			DecodedRGBA8 rgba;
		};

		const TextureEntry* GetOrUpload(const Graphics::Tex* tex);
		vec4 SampleTexture(const TextureEntry& entry, Render::TexSamplerView view, float u, float v) const;
		vec4 SampleFontBorder(const TextureEntry& entry, Render::TexSamplerView view, float u, float v, const vec4& inputColor) const;
		void RasterizeTriangle(
			const Render::Detail::SpriteVertex& v0,
			const Render::Detail::SpriteVertex& v1,
			const Render::Detail::SpriteVertex& v2,
			const Render::Detail::SpriteDrawCallBatch& batch,
			const Render::Detail::SpriteBatchItem& item,
			const mat4& viewProj);

		std::unordered_map<const Graphics::Tex*, TextureEntry> textures;
		std::vector<u8> framebuffer;
		ivec2 resolution { 1920, 1080 };
		RenderStats stats {};
	};
}
