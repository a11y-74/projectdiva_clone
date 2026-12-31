#pragma once
#include "PortableRenderer2D.h"
#include "TextureDecode.h"
#if defined(__APPLE__)
#include <OpenGLES/ES3/gl.h>
#else
#include <GLES3/gl3.h>
#endif
#include <filesystem>
#include <string>
#include <unordered_map>

namespace Comfy::Android
{
	class Gles3Render2DBackend final : public PortableDsc::IRender2DBackend
	{
	public:
		Gles3Render2DBackend() = default;
		~Gles3Render2DBackend() override;

		void InitGL();
		void DestroyGL();
		void SetTextureCacheDirectory(const std::string& dir) { textureCacheRoot = std::filesystem::u8path(dir); }
		void SetViewport(i32 width, i32 height) override;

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
			GLuint mainTex = 0;
			GLuint cbCrTex = 0;
			bool isYCbCr = false;
			bool isCompressed = false;
			GLenum compressedFormat = 0;
			ivec2 size {};
			PortableDsc::DecodedRG8 pendingYA;
			PortableDsc::DecodedRG8 pendingCbCr;
			PortableDsc::DecodedRGBA8 pendingRGBA;
			std::vector<u8> pendingCompressed;
			bool uploaded = false;
			mutable bool samplerInit = false;
			mutable Graphics::TextureAddressMode cachedAddrU = Graphics::TextureAddressMode::ClampBorder;
			mutable Graphics::TextureAddressMode cachedAddrV = Graphics::TextureAddressMode::ClampBorder;
			mutable Graphics::TextureFilter cachedFilter = Graphics::TextureFilter::Linear;
		};

		const GlTexture* GetOrUpload(const Graphics::Tex* tex);
		void UploadPendingToGL(GlTexture& entry);
		void BindTexSampler(int unit, GLuint texId, const GlTexture& entry, Graphics::TextureAddressMode addrU, Graphics::TextureAddressMode addrV, Graphics::TextureFilter filter, GLuint boundTex[4]);
		void SetBlendMode(Graphics::AetBlendMode mode);

		static constexpr int kVboRingSlots = 8;
		static constexpr size_t kMaxStaticQuads = 8192;
		struct ShaderUniforms
		{
			GLuint prog = 0;
			GLint uViewProj = -1;
			GLint uTex = -1;
			GLint uCbCrTex = -1;
			GLint uMaskTex = -1;
			GLint uMaskCbCrTex = -1;
			GLint uIsYCbCr = -1;
			GLint uHasMask = -1;
			GLint uMaskIsYCbCr = -1;
			GLint uMultiplyBlend = -1;
			GLint uClampBorderU = -1;
			GLint uClampBorderV = -1;
			GLint uTexSize = -1;
		};
		ShaderUniforms spriteProg {};
		ShaderUniforms borderProg {};
		GLuint vaoRing[kVboRingSlots] = {};
		GLuint vboRing[kVboRingSlots] = {};
		size_t vboSlotCap[kVboRingSlots] = {};
		int vboRingSlot = 0;
		GLuint ebo = 0;

		i32 viewportWidth = 1920;
		i32 viewportHeight = 1080;
		bool glInitialized = false;

		std::filesystem::path textureCacheRoot;
		std::unordered_map<const Graphics::Tex*, GlTexture> textures;
	};
}
