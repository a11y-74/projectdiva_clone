#pragma once
#include "Render/Core/Renderer2D/Renderer2D.h"
#include "Render/Core/Renderer2D/Detail/SpriteBatchData.h"
#include <memory>
#include <vector>

namespace Comfy::PortableDsc
{
	class IRender2DBackend
	{
	public:
		virtual ~IRender2DBackend() = default;

		virtual void SetViewport(i32 width, i32 height) {}

		virtual void UploadTexture(const Graphics::Tex& tex) = 0;
		virtual void FreeTexture(const Graphics::Tex* tex) = 0;

		virtual void BeginFrame(const Render::Camera2D& camera, const Render::RenderTarget2D::RenderParam& param) = 0;
		virtual void DrawBatches(
			const Render::Camera2D& camera,
			const std::vector<Render::Detail::SpriteDrawCallBatch>& batches,
			const std::vector<Render::Detail::SpriteBatchItem>& items,
			const std::vector<Render::Detail::SpriteQuadVertices>& quadVertices,
			const std::vector<Render::Detail::SpriteVertex>& shapeVertices) = 0;
		virtual void EndFrame(const Render::RenderTarget2D::RenderParam& param) = 0;

		virtual std::unique_ptr<u8[]> TakeScreenshot(ivec2& outResolution) = 0;
	};

	void SetRenderer2DBackend(Render::Renderer2D& renderer, std::shared_ptr<IRender2DBackend> backend);
	std::shared_ptr<IRender2DBackend> GetRenderer2DBackend(const Render::Renderer2D& renderer);
}
