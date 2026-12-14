#include "SoftwareRender2DBackend.h"
#include <algorithm>
#include <cmath>
#include <cstring>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace Comfy::PortableDsc
{
	namespace
	{
		vec4 UnpackU32Color(u32 c)
		{
			return vec4(
				((c >> 0) & 0xFF) / 255.0f,
				((c >> 8) & 0xFF) / 255.0f,
				((c >> 16) & 0xFF) / 255.0f,
				((c >> 24) & 0xFF) / 255.0f);
		}

		bool ApplyAddressMode(Graphics::TextureAddressMode mode, float& coord)
		{
			using M = Graphics::TextureAddressMode;
			switch (mode)
			{
			case M::WrapRepeat:
				coord = coord - std::floor(coord);
				return true;
			case M::ClampEdge:
				coord = std::clamp(coord, 0.0f, 1.0f);
				return true;
			case M::ClampBorder:
				if (coord < 0.0f || coord > 1.0f)
					return false;
				return true;
			case M::WrapRepeatMirror:
			case M::WrapRepeatMirrorOnce:
			default:
				coord = std::clamp(coord, 0.0f, 1.0f);
				return true;
			}
		}

		vec4 BlendPixel(Graphics::AetBlendMode mode, vec4 src, vec4 dst)
		{
			if (mode == Graphics::AetBlendMode::Multiply)
			{
				// BlendModes.hlsl: AdjustMultiplyBlending
				src.r = (src.r - 1.0f) * src.a + 1.0f;
				src.g = (src.g - 1.0f) * src.a + 1.0f;
				src.b = (src.b - 1.0f) * src.a + 1.0f;
				return vec4(
					std::clamp(src.r * dst.r, 0.0f, 1.0f),
					std::clamp(src.g * dst.g, 0.0f, 1.0f),
					std::clamp(src.b * dst.b, 0.0f, 1.0f),
					dst.a);
			}
			if (mode == Graphics::AetBlendMode::Add)
			{
				return vec4(
					std::clamp(src.r * src.a + dst.r, 0.0f, 1.0f),
					std::clamp(src.g * src.a + dst.g, 0.0f, 1.0f),
					std::clamp(src.b * src.a + dst.b, 0.0f, 1.0f),
					std::clamp(src.a + dst.a, 0.0f, 1.0f));
			}
			if (mode == Graphics::AetBlendMode::LinearDodge)
			{
				return vec4(
					std::clamp(src.r * src.a + dst.r * (1.0f - src.r), 0.0f, 1.0f),
					std::clamp(src.g * src.a + dst.g * (1.0f - src.g), 0.0f, 1.0f),
					std::clamp(src.b * src.a + dst.b * (1.0f - src.b), 0.0f, 1.0f),
					std::clamp(src.a + dst.a * (1.0f - src.a), 0.0f, 1.0f));
			}
			// Normal / Overlay fallback (D3D11State.cpp)
			const float invA = 1.0f - src.a;
			return vec4(
				std::clamp(src.r * src.a + dst.r * invA, 0.0f, 1.0f),
				std::clamp(src.g * src.a + dst.g * invA, 0.0f, 1.0f),
				std::clamp(src.b * src.a + dst.b * invA, 0.0f, 1.0f),
				std::clamp(src.a + dst.a * invA, 0.0f, 1.0f));
		}
	}

	void SoftwareRender2DBackend::UploadTexture(const Graphics::Tex& tex)
	{
		if (textures.find(&tex) != textures.end())
			return;
		TextureEntry entry;
		if (DecodeTexToRGBA8(tex, entry.rgba))
			textures.emplace(&tex, std::move(entry));
	}

	void SoftwareRender2DBackend::FreeTexture(const Graphics::Tex* tex)
	{
		textures.erase(tex);
	}

	const SoftwareRender2DBackend::TextureEntry* SoftwareRender2DBackend::GetOrUpload(const Graphics::Tex* tex)
	{
		if (!tex) return nullptr;
		if (auto it = textures.find(tex); it != textures.end())
			return &it->second;
		UploadTexture(*tex);
		if (auto it = textures.find(tex); it != textures.end())
			return &it->second;
		return nullptr;
	}

	vec4 SoftwareRender2DBackend::SampleTexture(const TextureEntry& entry, Render::TexSamplerView view, float u, float v) const
	{
		const i32 w = entry.rgba.width;
		const i32 h = entry.rgba.height;
		if (w <= 0 || h <= 0 || entry.rgba.rgba.empty())
			return vec4(0.0f);

		if (!ApplyAddressMode(view.AddressU, u) || !ApplyAddressMode(view.AddressV, v))
			return vec4(0.0f);

		const u8* px = entry.rgba.rgba.data();
		if (view.Filter == Graphics::TextureFilter::Point)
		{
			const i32 ix = std::clamp(static_cast<i32>(u * w), 0, w - 1);
			const i32 iy = std::clamp(static_cast<i32>(v * h), 0, h - 1);
			const size_t idx = (static_cast<size_t>(iy) * w + ix) * 4;
			return vec4(px[idx] / 255.0f, px[idx + 1] / 255.0f, px[idx + 2] / 255.0f, px[idx + 3] / 255.0f);
		}

		const float fxCoord = u * w - 0.5f;
		const float fyCoord = v * h - 0.5f;
		const i32 x0 = static_cast<i32>(std::floor(fxCoord));
		const i32 y0 = static_cast<i32>(std::floor(fyCoord));
		const float fx = fxCoord - x0;
		const float fy = fyCoord - y0;

		auto fetch = [&](i32 sx, i32 sy) -> vec4
		{
			if (view.AddressU == Graphics::TextureAddressMode::WrapRepeat) sx = ((sx % w) + w) % w;
			else sx = std::clamp(sx, 0, w - 1);
			if (view.AddressV == Graphics::TextureAddressMode::WrapRepeat) sy = ((sy % h) + h) % h;
			else sy = std::clamp(sy, 0, h - 1);
			const size_t idx = (static_cast<size_t>(sy) * w + sx) * 4;
			return vec4(px[idx] / 255.0f, px[idx + 1] / 255.0f, px[idx + 2] / 255.0f, px[idx + 3] / 255.0f);
		};

		const vec4 c00 = fetch(x0, y0);
		const vec4 c10 = fetch(x0 + 1, y0);
		const vec4 c01 = fetch(x0, y0 + 1);
		const vec4 c11 = fetch(x0 + 1, y0 + 1);
		const vec4 top = c00 + (c10 - c00) * fx;
		const vec4 bot = c01 + (c11 - c01) * fx;
		return top + (bot - top) * fy;
	}

	vec4 SoftwareRender2DBackend::SampleFontBorder(const TextureEntry& entry, Render::TexSamplerView view, float u, float v, const vec4& inputColor) const
	{
		// Exact Font.hlsl: SampleFontWithBorder
		const float w = static_cast<float>(std::max(1, entry.rgba.width));
		const float h = static_cast<float>(std::max(1, entry.rgba.height));
		const vec2 t1(1.0f / w, 1.0f / h);
		const vec2 t2(2.0f / w, 2.0f / h);

		const float textureAlpha = SampleTexture(entry, view, u, v).a;
		float sx = 0.0f, sy = 0.0f, sz = 0.0f;
		sx = std::max(sx, SampleTexture(entry, view, u - t1.x, v).a);
		sx = std::max(sx, SampleTexture(entry, view, u + t1.x, v).a);
		sx = std::max(sx, SampleTexture(entry, view, u, v - t1.y).a);
		sx = std::max(sx, SampleTexture(entry, view, u, v + t1.y).a);

		sy = std::max(sy, SampleTexture(entry, view, u - t2.x, v).a);
		sy = std::max(sy, SampleTexture(entry, view, u + t2.x, v).a);
		sy = std::max(sy, SampleTexture(entry, view, u, v - t2.y).a);
		sy = std::max(sy, SampleTexture(entry, view, u, v + t2.y).a);

		sz = std::max(sz, SampleTexture(entry, view, u - t1.x, v - t1.y).a);
		sz = std::max(sz, SampleTexture(entry, view, u + t1.x, v - t1.y).a);
		sz = std::max(sz, SampleTexture(entry, view, u - t1.x, v + t1.y).a);
		sz = std::max(sz, SampleTexture(entry, view, u + t1.x, v + t1.y).a);

		float shadowA = textureAlpha;
		shadowA = std::max(shadowA, sx * 0.9f);
		shadowA = std::max(shadowA, sy * 0.6f);
		shadowA = std::max(shadowA, sz * 0.8f);
		if (shadowA <= 0.0001f)
			return vec4(0.0f);

		const vec3 color = vec3(inputColor.r, inputColor.g, inputColor.b) * textureAlpha * inputColor.a;
		const float invSqrt = 1.0f / std::sqrt(shadowA);
		return vec4(color.r * invSqrt, color.g * invSqrt, color.b * invSqrt, shadowA * inputColor.a);
	}

	void SoftwareRender2DBackend::BeginFrame(const Render::Camera2D&, const Render::RenderTarget2D::RenderParam& param)
	{
		stats = {};
		resolution = ivec2(std::max(1, param.Resolution.x), std::max(1, param.Resolution.y));
		framebuffer.resize(static_cast<size_t>(resolution.x) * static_cast<size_t>(resolution.y) * 4);
		if (param.Clear)
		{
			const u8 r = static_cast<u8>(std::clamp(param.ClearColor.r * 255.0f + 0.5f, 0.0f, 255.0f));
			const u8 g = static_cast<u8>(std::clamp(param.ClearColor.g * 255.0f + 0.5f, 0.0f, 255.0f));
			const u8 b = static_cast<u8>(std::clamp(param.ClearColor.b * 255.0f + 0.5f, 0.0f, 255.0f));
			const u8 a = static_cast<u8>(std::clamp(param.ClearColor.a * 255.0f + 0.5f, 0.0f, 255.0f));
			for (size_t i = 0; i < framebuffer.size(); i += 4)
			{
				framebuffer[i + 0] = r;
				framebuffer[i + 1] = g;
				framebuffer[i + 2] = b;
				framebuffer[i + 3] = a;
			}
		}
	}

	void SoftwareRender2DBackend::RasterizeTriangle(
		const Render::Detail::SpriteVertex& v0,
		const Render::Detail::SpriteVertex& v1,
		const Render::Detail::SpriteVertex& v2,
		const Render::Detail::SpriteDrawCallBatch& batch,
		const Render::Detail::SpriteBatchItem& item,
		const mat4& viewProj)
	{
		auto toScreen = [&](const vec2& pos) -> vec2
		{
			const vec4 clip = viewProj * vec4(pos.x, pos.y, 0.0f, 1.0f);
			return vec2(
				(clip.x * 0.5f + 0.5f) * resolution.x,
				(0.5f - clip.y * 0.5f) * resolution.y);
		};

		const vec2 p0 = toScreen(v0.Position);
		const vec2 p1 = toScreen(v1.Position);
		const vec2 p2 = toScreen(v2.Position);

		const float area = (p1.x - p0.x) * (p2.y - p0.y) - (p1.y - p0.y) * (p2.x - p0.x);
		if (std::abs(area) < 1e-5f)
			return;
		const float invArea = 1.0f / area;

		const i32 minX = std::max<i32>(0, static_cast<i32>(std::floor(std::min({ p0.x, p1.x, p2.x }))));
		const i32 maxX = std::min<i32>(resolution.x - 1, static_cast<i32>(std::ceil(std::max({ p0.x, p1.x, p2.x }))));
		const i32 minY = std::max<i32>(0, static_cast<i32>(std::floor(std::min({ p0.y, p1.y, p2.y }))));
		const i32 maxY = std::min<i32>(resolution.y - 1, static_cast<i32>(std::ceil(std::max({ p0.y, p1.y, p2.y }))));

		const vec4 c0 = UnpackU32Color(v0.Color);
		const vec4 c1 = UnpackU32Color(v1.Color);
		const vec4 c2 = UnpackU32Color(v2.Color);

		const TextureEntry* tex = nullptr;
		Render::TexSamplerView texView = item.TexView;
		if (item.MaskTexView == nullptr && !item.DrawTextBorder && !item.DrawCheckerboard)
		{
			texView = batch.TexViews[v0.TextureIndex % Render::MaxSpriteTextureSlots];
			if (!texView) texView = item.TexView;
		}
		tex = GetOrUpload(texView.Texture);
		const TextureEntry* maskTex = item.MaskTexView ? GetOrUpload(item.MaskTexView.Texture) : nullptr;

		for (i32 y = minY; y <= maxY; ++y)
		{
			const float py = y + 0.5f;
			for (i32 x = minX; x <= maxX; ++x)
			{
				const float px = x + 0.5f;
				const float w0 = ((p1.x - px) * (p2.y - py) - (p1.y - py) * (p2.x - px)) * invArea;
				const float w1 = ((p2.x - px) * (p0.y - py) - (p2.y - py) * (p0.x - px)) * invArea;
				const float w2 = 1.0f - w0 - w1;
				if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f)
					continue;

				const vec4 vertColor = c0 * w0 + c1 * w1 + c2 * w2;
				// SpriteMultiTexture_VS.hlsl / SpriteSingleTexture_VS.hlsl flips V!
				const float u = v0.TextureCoordinates.x * w0 + v1.TextureCoordinates.x * w1 + v2.TextureCoordinates.x * w2;
				const float v = 1.0f - (v0.TextureCoordinates.y * w0 + v1.TextureCoordinates.y * w1 + v2.TextureCoordinates.y * w2);

				vec4 outColor = vertColor;
				if (item.DrawTextBorder && tex)
				{
					outColor = SampleFontBorder(*tex, texView, u, v, vertColor);
				}
				else if (item.MaskTexView && tex && maskTex)
				{
					const float mu = v0.TextureMaskCoordinates.x * w0 + v1.TextureMaskCoordinates.x * w1 + v2.TextureMaskCoordinates.x * w2;
					const float mv = 1.0f - (v0.TextureMaskCoordinates.y * w0 + v1.TextureMaskCoordinates.y * w1 + v2.TextureMaskCoordinates.y * w2);
					outColor *= SampleTexture(*tex, texView, mu, mv);
					outColor.a *= SampleTexture(*maskTex, item.MaskTexView, u, v).a;
				}
				else
				{
					if (item.DrawCheckerboard)
					{
						const float cy = 1.0f - v;
						const float cx = std::floor(u * item.CheckerboardSize.x);
						const float cyf = std::floor(cy * item.CheckerboardSize.y);
						outColor *= std::fmod(cx + cyf, 2.0f);
					}
					if (tex && item.TexView.Texture != nullptr)
						outColor *= SampleTexture(*tex, texView, u, v);
				}

				if (outColor.a <= 0.0f && item.BlendMode != Graphics::AetBlendMode::Multiply)
					continue;

				const size_t dstIdx = (static_cast<size_t>(y) * resolution.x + x) * 4;
				const vec4 dst(
					framebuffer[dstIdx + 0] / 255.0f,
					framebuffer[dstIdx + 1] / 255.0f,
					framebuffer[dstIdx + 2] / 255.0f,
					framebuffer[dstIdx + 3] / 255.0f);
				const vec4 blended = BlendPixel(item.BlendMode, outColor, dst);
				framebuffer[dstIdx + 0] = static_cast<u8>(std::clamp(blended.r * 255.0f + 0.5f, 0.0f, 255.0f));
				framebuffer[dstIdx + 1] = static_cast<u8>(std::clamp(blended.g * 255.0f + 0.5f, 0.0f, 255.0f));
				framebuffer[dstIdx + 2] = static_cast<u8>(std::clamp(blended.b * 255.0f + 0.5f, 0.0f, 255.0f));
				framebuffer[dstIdx + 3] = static_cast<u8>(std::clamp(blended.a * 255.0f + 0.5f, 0.0f, 255.0f));
			}
		}
	}

	void SoftwareRender2DBackend::DrawBatches(
		const Render::Camera2D& camera,
		const std::vector<Render::Detail::SpriteDrawCallBatch>& batches,
		const std::vector<Render::Detail::SpriteBatchItem>& items,
		const std::vector<Render::Detail::SpriteQuadVertices>& quadVertices,
		const std::vector<Render::Detail::SpriteVertex>& shapeVertices)
	{
		const mat4 viewProj = camera.GetViewProjection();
		for (const auto& batch : batches)
		{
			stats.drawCalls++;
			const auto& firstItem = items[batch.ItemIndex];
			if (firstItem.ShapeVertexCount > 0)
			{
				for (u16 k = 0; k < batch.ItemCount; ++k)
				{
					const auto& item = items[batch.ItemIndex + k];
					if (item.Primitive == Graphics::PrimitiveType::TriangleStrip && item.ShapeVertexCount >= 3)
					{
						for (u16 v = 0; v + 2 < item.ShapeVertexCount; ++v)
						{
							const auto& a = shapeVertices[item.ShapeVertexIndex + v + (v & 1)];
							const auto& b = shapeVertices[item.ShapeVertexIndex + v + 1 - (v & 1)];
							const auto& c = shapeVertices[item.ShapeVertexIndex + v + 2];
							RasterizeTriangle(a, b, c, batch, item, viewProj);
							stats.shapeTriangles++;
						}
					}
					else if (item.Primitive == Graphics::PrimitiveType::Triangles)
					{
						for (u16 v = 0; v + 2 < item.ShapeVertexCount; v += 3)
						{
							RasterizeTriangle(
								shapeVertices[item.ShapeVertexIndex + v + 0],
								shapeVertices[item.ShapeVertexIndex + v + 1],
								shapeVertices[item.ShapeVertexIndex + v + 2],
								batch, item, viewProj);
							stats.shapeTriangles++;
						}
					}
				}
			}
			else
			{
				for (u16 k = 0; k < batch.ItemCount; ++k)
				{
					const auto& item = items[batch.ItemIndex + k];
					const auto& q = quadVertices[batch.QuadIndex + k];
					if (item.MaskTexView) stats.maskedDraws++;
					if (item.DrawTextBorder) stats.fontBorderDraws++;
					RasterizeTriangle(q.TopLeft, q.TopRight, q.BottomRight, batch, item, viewProj);
					RasterizeTriangle(q.BottomRight, q.BottomLeft, q.TopLeft, batch, item, viewProj);
					stats.quads++;
				}
			}
		}
	}

	void SoftwareRender2DBackend::EndFrame(const Render::RenderTarget2D::RenderParam&)
	{
	}

	std::unique_ptr<u8[]> SoftwareRender2DBackend::TakeScreenshot(ivec2& outResolution)
	{
		outResolution = resolution;
		if (framebuffer.empty()) return nullptr;
		auto out = std::make_unique<u8[]>(framebuffer.size());
		std::memcpy(out.get(), framebuffer.data(), framebuffer.size());
		return out;
	}

	bool SoftwareRender2DBackend::SavePNG(const std::string& path) const
	{
		if (framebuffer.empty() || resolution.x <= 0 || resolution.y <= 0)
			return false;
		return stbi_write_png(path.c_str(), resolution.x, resolution.y, 4, framebuffer.data(), resolution.x * 4) != 0;
	}
}
