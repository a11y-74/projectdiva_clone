#pragma once
#include "PortableRenderer2D.h"
#include "TextureDecode.h"
#include <unordered_map>
#include <vector>

namespace Comfy::PortableDsc
{
	class DesktopGlRender2DBackend final : public IRender2DBackend
	{
	public:
		DesktopGlRender2DBackend() = default;
		~DesktopGlRender2DBackend() override;

		bool InitGL();
		void DestroyGL();
		void SetViewport(i32 width, i32 height) override;

		void DrawVideoBackground(const Render::Camera2D& camera, const u8* bgraPixels, i32 width, i32 height, bool flipY, bool fresh = true, int scaling = 0);
		void DrawVideoBackgroundNv12(const Render::Camera2D& camera, const u8* nv12Bytes, i32 width, i32 height, bool bt709, bool fullRange, bool flipY, bool fresh = true, int scaling = 0);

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

	private:
		struct GlTexture
		{
			u32 mainTex = 0;
			u32 cbCrTex = 0;
			bool isYCbCr = false;
			ivec2 size {};
			DecodedRG8 pendingYA;
			DecodedRG8 pendingCbCr;
			DecodedRGBA8 pendingRGBA;
			bool uploaded = false;
			mutable bool samplerInit = false;
			mutable Graphics::TextureAddressMode cachedAddrU = Graphics::TextureAddressMode::ClampBorder;
			mutable Graphics::TextureAddressMode cachedAddrV = Graphics::TextureAddressMode::ClampBorder;
			mutable Graphics::TextureFilter cachedFilter = Graphics::TextureFilter::Linear;
		};

		const GlTexture* GetOrUpload(const Graphics::Tex* tex);
		void UploadPendingToGL(GlTexture& entry);
		void BindTexSampler(int unit, u32 texId, const GlTexture& entry, Graphics::TextureAddressMode addrU, Graphics::TextureAddressMode addrV, Graphics::TextureFilter filter, u32 boundTex[4]);
		void SetBlendMode(Graphics::AetBlendMode mode);

		static constexpr int kVboRingSlots = 3;
		static constexpr size_t kMaxStaticQuads = 8192;

		u32 program = 0;
		u32 vaoRing[kVboRingSlots] = {};
		u32 vboRing[kVboRingSlots] = {};
		size_t vboSlotCap[kVboRingSlots] = {};
		int vboRingSlot = 0;
		u32 ebo = 0;
		i32 uViewProj = -1;
		i32 uTex = -1;
		i32 uCbCrTex = -1;
		i32 uMaskTex = -1;
		i32 uMaskCbCrTex = -1;
		i32 uIsYCbCr = -1;
		i32 uVideoBt709 = -1;
		i32 uVideoFullRange = -1;
		i32 uHasMask = -1;
		i32 uMaskIsYCbCr = -1;
		i32 uDrawTextBorder = -1;
		i32 uMultiplyBlend = -1;
		i32 uClampBorderU = -1;
		i32 uClampBorderV = -1;
		i32 uTexSize = -1;

		u32 videoTex = 0;
		u32 videoCbCrTex = 0;
		i32 videoTexW = 0;
		i32 videoTexH = 0;
		bool videoTexIsNv12 = false;

		i32 viewportWidth = 1280;
		i32 viewportHeight = 720;
		bool glInitialized = false;

		std::unordered_map<const Graphics::Tex*, GlTexture> textures;
	};
}
