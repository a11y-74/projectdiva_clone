#include "Gles3Render2DBackend.h"
#ifndef _WIN32
#include "MobileTextureCache.h"
#endif
#if !defined(__ANDROID__)
#include <cstdio>
#define __android_log_print(priority, tag, format, ...) std::fprintf(stderr, "%s: " format "\n", tag, ##__VA_ARGS__)
#define ANDROID_LOG_ERROR 6
#else
#include <android/log.h>
#endif
#include <algorithm>
#include <vector>
#ifdef __ANDROID__
#include "AndroidGl.h"
#endif

namespace Comfy::Android
{
	namespace
	{
		constexpr const char* kVertexShader = R"(#version 300 es
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec2 aTexMaskCoord;
layout(location = 3) in vec4 aColor;
uniform mat4 uViewProj;
out vec2 vTexCoord;
out vec2 vTexMaskCoord;
out vec4 vColor;
void main() {
	gl_Position = uViewProj * vec4(aPos, 0.0, 1.0);
	vColor = aColor;
	vTexCoord = vec2(aTexCoord.x, 1.0 - aTexCoord.y);
	vTexMaskCoord = vec2(aTexMaskCoord.x, 1.0 - aTexMaskCoord.y);
}
)";

		constexpr const char* kFragmentShader = R"(#version 300 es
precision highp float;
in vec2 vTexCoord;
in vec2 vTexMaskCoord;
in vec4 vColor;

uniform sampler2D uTex;
uniform sampler2D uCbCrTex;
uniform sampler2D uMaskTex;
uniform sampler2D uMaskCbCrTex;

uniform int uIsYCbCr;
uniform int uHasMask;
uniform int uMaskIsYCbCr;
uniform int uDrawTextBorder;
uniform int uMultiplyBlend;
uniform int uClampBorderU;
uniform int uClampBorderV;
uniform vec2 uTexSize;

out vec4 fragColor;

bool outsideBorder(vec2 uv) {
	return (uClampBorderU != 0 && (uv.x < 0.0 || uv.x > 1.0)) ||
	       (uClampBorderV != 0 && (uv.y < 0.0 || uv.y > 1.0));
}

vec4 sampleYACbCr(sampler2D yaTex, sampler2D cbcrTex, vec2 uv) {
	vec2 ya = texture(yaTex, uv).rg;
	vec2 cbcr = texture(cbcrTex, uv).rg * 1.003922 - 0.503929;
	vec3 mixed = vec3(cbcr.g, ya.r, cbcr.r);
	return vec4(
		dot(mixed, vec3(+1.5748, 1.0, 0.0)),
		dot(mixed, vec3(-0.4681, 1.0, -0.1873)),
		dot(mixed, vec3(0.0, 1.0, +1.8556)),
		ya.g);
}

vec4 sampleSpriteRGBA(vec2 uv) {
	if (outsideBorder(uv)) return vec4(0.0);
	if (uIsYCbCr != 0) return sampleYACbCr(uTex, uCbCrTex, uv);
	return texture(uTex, uv);
}

float sampleMaskAlpha(vec2 uv) {
	if (outsideBorder(uv)) return 0.0;
	if (uMaskIsYCbCr != 0) return texture(uMaskTex, uv).g;
	return texture(uMaskTex, uv).a;
}

vec4 sampleFontWithBorder(vec2 uv, vec4 inputColor) {
	vec2 texel = 1.0 / max(uTexSize, vec2(1.0));
	vec2 texel2 = 2.0 * texel;
	float textureAlpha = sampleSpriteRGBA(uv).a;
	vec4 shadow = vec4(0.0, 0.0, 0.0, textureAlpha);

	shadow.x = max(shadow.x, sampleSpriteRGBA(uv + vec2(-texel.x, 0.0)).a);
	shadow.x = max(shadow.x, sampleSpriteRGBA(uv + vec2(+texel.x, 0.0)).a);
	shadow.x = max(shadow.x, sampleSpriteRGBA(uv + vec2(0.0, -texel.y)).a);
	shadow.x = max(shadow.x, sampleSpriteRGBA(uv + vec2(0.0, +texel.y)).a);

	shadow.y = max(shadow.y, sampleSpriteRGBA(uv + vec2(-texel2.x, 0.0)).a);
	shadow.y = max(shadow.y, sampleSpriteRGBA(uv + vec2(+texel2.x, 0.0)).a);
	shadow.y = max(shadow.y, sampleSpriteRGBA(uv + vec2(0.0, -texel2.y)).a);
	shadow.y = max(shadow.y, sampleSpriteRGBA(uv + vec2(0.0, +texel2.y)).a);

	shadow.z = max(shadow.z, sampleSpriteRGBA(uv + vec2(-texel.x, -texel.y)).a);
	shadow.z = max(shadow.z, sampleSpriteRGBA(uv + vec2(+texel.x, -texel.y)).a);
	shadow.z = max(shadow.z, sampleSpriteRGBA(uv + vec2(-texel.x, +texel.y)).a);
	shadow.z = max(shadow.z, sampleSpriteRGBA(uv + vec2(+texel.x, +texel.y)).a);

	shadow.a = max(shadow.a, shadow.x * 0.9);
	shadow.a = max(shadow.a, shadow.y * 0.6);
	shadow.a = max(shadow.a, shadow.z * 0.8);
	if (shadow.a <= 0.0001) return vec4(0.0);

	vec3 color = (inputColor.rgb * textureAlpha) * inputColor.a;
	return vec4(color * (1.0 / sqrt(shadow.a)), shadow.a * inputColor.a);
}

void main() {
	vec4 outColor;
	if (uDrawTextBorder != 0) {
		outColor = sampleFontWithBorder(vTexCoord, vColor);
	} else if (uHasMask != 0) {
		outColor = vColor * sampleSpriteRGBA(vTexMaskCoord);
		outColor.a *= sampleMaskAlpha(vTexCoord);
	} else {
		outColor = vColor * sampleSpriteRGBA(vTexCoord);
	}
	if (uMultiplyBlend == 2) outColor.rgb *= outColor.a;
	else if (uMultiplyBlend == 1) {
		vec4 mask = vec4(1.0, 1.0, 1.0, 0.0);
		outColor = ((outColor - mask) * outColor.aaaa) + mask;
	}
	fragColor = outColor;
}
)";

		GLuint CompileShader(GLenum type, const char* src)
		{
			GLuint s = glCreateShader(type);
			glShaderSource(s, 1, &src, nullptr);
			glCompileShader(s);
			GLint ok = 0;
			glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
			if (!ok)
			{
				char log[1024] = {};
				glGetShaderInfoLog(s, sizeof(log), nullptr, log);
				__android_log_print(ANDROID_LOG_ERROR, "ComfyGL", "Shader error: %s", log);
				glDeleteShader(s);
				return 0;
			}
			return s;
		}
	}

	Gles3Render2DBackend::~Gles3Render2DBackend()
	{
		DestroyGL();
	}

	void Gles3Render2DBackend::InitGL()
	{
		if (glInitialized) return;
		const GLuint vs = CompileShader(GL_VERTEX_SHADER, kVertexShader);
		const GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kFragmentShader);
		program = glCreateProgram();
		glAttachShader(program, vs);
		glAttachShader(program, fs);
		glLinkProgram(program);
		glDeleteShader(vs);
		glDeleteShader(fs);

		uViewProj = glGetUniformLocation(program, "uViewProj");
		uTex = glGetUniformLocation(program, "uTex");
		uCbCrTex = glGetUniformLocation(program, "uCbCrTex");
		uMaskTex = glGetUniformLocation(program, "uMaskTex");
		uMaskCbCrTex = glGetUniformLocation(program, "uMaskCbCrTex");
		uIsYCbCr = glGetUniformLocation(program, "uIsYCbCr");
		uHasMask = glGetUniformLocation(program, "uHasMask");
		uMaskIsYCbCr = glGetUniformLocation(program, "uMaskIsYCbCr");
		uDrawTextBorder = glGetUniformLocation(program, "uDrawTextBorder");
		uMultiplyBlend = glGetUniformLocation(program, "uMultiplyBlend");
		uClampBorderU = glGetUniformLocation(program, "uClampBorderU");
		uClampBorderV = glGetUniformLocation(program, "uClampBorderV");
		uTexSize = glGetUniformLocation(program, "uTexSize");

		glGenVertexArrays(1, &vao);
		glGenBuffers(kVboRingSlots, vboRing);
		glGenBuffers(1, &ebo);
		glBindVertexArray(vao);
		glBindBuffer(GL_ARRAY_BUFFER, vboRing[0]);
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);

		// Pre-build static quad index buffer ONCE (eliminates ~100/frame CPU index builds & glBufferData allocations!)
		std::vector<u16> staticIdx(kMaxStaticQuads * 6);
		for (size_t q = 0; q < kMaxStaticQuads; ++q)
		{
			const u16 base = static_cast<u16>(q * 4);
			staticIdx[q * 6 + 0] = base + 0;
			staticIdx[q * 6 + 1] = base + 1;
			staticIdx[q * 6 + 2] = base + 3;
			staticIdx[q * 6 + 3] = base + 3;
			staticIdx[q * 6 + 4] = base + 2;
			staticIdx[q * 6 + 5] = base + 0;
		}
		glBufferData(GL_ELEMENT_ARRAY_BUFFER, staticIdx.size() * sizeof(u16), staticIdx.data(), GL_STATIC_DRAW);

		using V = Render::Detail::SpriteVertex;
		glEnableVertexAttribArray(0);
		glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, Position)));
		glEnableVertexAttribArray(1);
		glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, TextureCoordinates)));
		glEnableVertexAttribArray(2);
		glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, TextureMaskCoordinates)));
		glEnableVertexAttribArray(3);
		glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(V), reinterpret_cast<void*>(offsetof(V, Color)));
		glBindVertexArray(0);

		for (int i = 0; i < kVboRingSlots; ++i) vboSlotCap[i] = 0;
		vboRingSlot = 0;
		glInitialized = true;
	}

	void Gles3Render2DBackend::DestroyGL()
	{
		for (auto& [_, tex] : textures)
		{
			if (tex.mainTex) glDeleteTextures(1, &tex.mainTex);
			if (tex.cbCrTex) glDeleteTextures(1, &tex.cbCrTex);
		}
		textures.clear();
		if (ebo) { glDeleteBuffers(1, &ebo); ebo = 0; }
		if (vboRing[0]) { glDeleteBuffers(kVboRingSlots, vboRing); for (int i = 0; i < kVboRingSlots; ++i) { vboRing[i] = 0; vboSlotCap[i] = 0; } }
		if (vao) { glDeleteVertexArrays(1, &vao); vao = 0; }
		if (program) { glDeleteProgram(program); program = 0; }
		glInitialized = false;
	}

	void Gles3Render2DBackend::SetViewport(i32 width, i32 height)
	{
		viewportWidth = std::max(1, width);
		viewportHeight = std::max(1, height);
	}

	void Gles3Render2DBackend::UploadTexture(const Graphics::Tex& tex)
	{
		if (textures.find(&tex) != textures.end()) return;
		GlTexture entry;
		entry.size = tex.GetSize();
		if (tex.GetFormat() == Graphics::TextureFormat::RGTC2)
		{
			if (PortableDsc::DecodeRGTC2Planes(tex, entry.pendingYA, entry.pendingCbCr))
			{
				entry.isYCbCr = true;
				auto [it, inserted] = textures.emplace(&tex, std::move(entry));
				if (inserted && glInitialized)
					UploadPendingToGL(it->second);
			}
		}
		else if (PortableDsc::DecodeTexToRGBA8(tex, entry.pendingRGBA))
		{
			entry.isYCbCr = false;
#ifndef _WIN32
			// Compress large 2D DXT or RGBA8 sprite atlases to hardware ETC2/EAC on mobile:
			// cuts permanent 2D UI + Module Settings + PV overlay VRAM by 4x-8x (~300+ MB saved on iOS!).
			const auto fmt = tex.GetFormat();
			const bool isDxt = (fmt == Graphics::TextureFormat::DXT1 || fmt == Graphics::TextureFormat::DXT1a ||
				fmt == Graphics::TextureFormat::DXT3 || fmt == Graphics::TextureFormat::DXT5);
			const bool isLargeRgba = (fmt == Graphics::TextureFormat::RGBA8 &&
				std::max(entry.pendingRGBA.width, entry.pendingRGBA.height) >= 1024);
			if (((isDxt && entry.pendingRGBA.width >= 256 && entry.pendingRGBA.height >= 256) || isLargeRgba) &&
				!tex.MipMapsArray.empty() && !tex.MipMapsArray.front().empty() &&
				tex.MipMapsArray.front().front().Data)
			{
				const auto& baseMip = tex.MipMapsArray.front().front();
				const bool withAlpha = (fmt != Graphics::TextureFormat::DXT1);
				const u32 etcFmt = withAlpha ? Diva3D::kGlCompressedRgba8Etc2Eac : Diva3D::kGlCompressedRgb8Etc2;
				const uint64_t hash = Diva3D::HashTextureMipBytes(etcFmt ^ 0x2D2D0000u,
					entry.pendingRGBA.width, entry.pendingRGBA.height, baseMip.Data.get(), baseMip.DataSize);
				if (!Diva3D::LoadCachedEtc2Mip(textureCacheRoot, hash, etcFmt,
					entry.pendingRGBA.width, entry.pendingRGBA.height, entry.pendingCompressed))
				{
					Diva3D::EncodeRGBA8ToETC2(entry.pendingRGBA.rgba.data(),
						entry.pendingRGBA.width, entry.pendingRGBA.height, withAlpha, entry.pendingCompressed);
					Diva3D::SaveCachedEtc2Mip(textureCacheRoot, hash, etcFmt,
						entry.pendingRGBA.width, entry.pendingRGBA.height, entry.pendingCompressed);
				}
				entry.isCompressed = true;
				entry.compressedFormat = etcFmt;
				entry.pendingRGBA.rgba.clear();
				entry.pendingRGBA.rgba.shrink_to_fit();
			}
#endif
			auto [it, inserted] = textures.emplace(&tex, std::move(entry));
			if (inserted && glInitialized)
				UploadPendingToGL(it->second);
		}
	}

	void Gles3Render2DBackend::FreeTexture(const Graphics::Tex* tex)
	{
		if (auto it = textures.find(tex); it != textures.end())
		{
			if (it->second.mainTex) glDeleteTextures(1, &it->second.mainTex);
			if (it->second.cbCrTex) glDeleteTextures(1, &it->second.cbCrTex);
			textures.erase(it);
		}
	}

	void Gles3Render2DBackend::UploadPendingToGL(GlTexture& entry)
	{
		if (entry.uploaded || !glInitialized) return;
		glActiveTexture(GL_TEXTURE0);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		if (entry.isYCbCr)
		{
			glGenTextures(1, &entry.mainTex);
			glBindTexture(GL_TEXTURE_2D, entry.mainTex);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RG8, entry.pendingYA.width, entry.pendingYA.height, 0, GL_RG, GL_UNSIGNED_BYTE, entry.pendingYA.rg.data());
			glGenTextures(1, &entry.cbCrTex);
			glBindTexture(GL_TEXTURE_2D, entry.cbCrTex);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RG8, entry.pendingCbCr.width, entry.pendingCbCr.height, 0, GL_RG, GL_UNSIGNED_BYTE, entry.pendingCbCr.rg.data());
			entry.pendingYA.rg.clear();
			entry.pendingYA.rg.shrink_to_fit();
			entry.pendingCbCr.rg.clear();
			entry.pendingCbCr.rg.shrink_to_fit();
		}
		else if (entry.isCompressed)
		{
			glGenTextures(1, &entry.mainTex);
			glBindTexture(GL_TEXTURE_2D, entry.mainTex);
			glCompressedTexImage2D(GL_TEXTURE_2D, 0, entry.compressedFormat,
				entry.size.x, entry.size.y, 0,
				static_cast<GLsizei>(entry.pendingCompressed.size()), entry.pendingCompressed.data());
			entry.pendingCompressed.clear();
			entry.pendingCompressed.shrink_to_fit();
		}
		else
		{
			glGenTextures(1, &entry.mainTex);
			glBindTexture(GL_TEXTURE_2D, entry.mainTex);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, entry.pendingRGBA.width, entry.pendingRGBA.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, entry.pendingRGBA.rgba.data());
			entry.pendingRGBA.rgba.clear();
			entry.pendingRGBA.rgba.shrink_to_fit();
		}
		entry.uploaded = true;
	}

	const Gles3Render2DBackend::GlTexture* Gles3Render2DBackend::GetOrUpload(const Graphics::Tex* tex)
	{
		if (!tex) return nullptr;
		auto it = textures.find(tex);
		if (it == textures.end())
		{
			UploadTexture(*tex);
			it = textures.find(tex);
			if (it == textures.end()) return nullptr;
		}
		UploadPendingToGL(it->second);
		return it->second.uploaded ? &it->second : nullptr;
	}

	void Gles3Render2DBackend::BindSamplerParams(GLuint texId, Graphics::TextureAddressMode addrU, Graphics::TextureAddressMode addrV, Graphics::TextureFilter filter)
	{
		glBindTexture(GL_TEXTURE_2D, texId);
		const GLint glFilter = (filter == Graphics::TextureFilter::Point) ? GL_NEAREST : GL_LINEAR;
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, glFilter);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, glFilter);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, addrU == Graphics::TextureAddressMode::WrapRepeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, addrV == Graphics::TextureAddressMode::WrapRepeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
	}

	void Gles3Render2DBackend::SetBlendMode(Graphics::AetBlendMode mode)
	{
		glEnable(GL_BLEND);
		glBlendEquation(GL_FUNC_ADD);
		switch (mode)
		{
		case Graphics::AetBlendMode::Add:
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
			break;
		case Graphics::AetBlendMode::Multiply:
			glBlendFuncSeparate(GL_DST_COLOR, GL_ZERO, GL_ZERO, GL_ONE);
			break;
		case Graphics::AetBlendMode::Screen:
			glBlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ZERO, GL_ONE);
			break;
		case Graphics::AetBlendMode::LinearDodge:
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_COLOR, GL_ZERO, GL_ONE);
			break;
		default:
			glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
			break;
		}
	}

	void Gles3Render2DBackend::BeginFrame(const Render::Camera2D&, const Render::RenderTarget2D::RenderParam& param)
	{
		if (!glInitialized) InitGL();
		glViewport(0, 0, viewportWidth, viewportHeight);
		glDisable(GL_SCISSOR_TEST);
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_CULL_FACE);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		glActiveTexture(GL_TEXTURE0);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		if (param.Clear)
		{
			glClearColor(param.ClearColor.r, param.ClearColor.g, param.ClearColor.b, param.ClearColor.a);
			glClear(GL_COLOR_BUFFER_BIT);
		}
		glUseProgram(program);
		glBindVertexArray(vao);
	}

	void Gles3Render2DBackend::DrawBatches(
		const Render::Camera2D& camera,
		const std::vector<Render::Detail::SpriteDrawCallBatch>& batches,
		const std::vector<Render::Detail::SpriteBatchItem>& items,
		const std::vector<Render::Detail::SpriteQuadVertices>& quadVertices,
		const std::vector<Render::Detail::SpriteVertex>& shapeVertices)
	{
		if (!glInitialized || batches.empty()) return;

		// Single bulk upload for ALL 2D quads + shapes of this DrawBatches call into a triple-buffered persistent VBO!
		const size_t quadBytes = quadVertices.size() * sizeof(Render::Detail::SpriteQuadVertices);
		const size_t shapeBytes = shapeVertices.size() * sizeof(Render::Detail::SpriteVertex);
		const size_t totalBytes = quadBytes + shapeBytes;
		if (totalBytes == 0) return;

		vboRingSlot = (vboRingSlot + 1) % kVboRingSlots;
		const GLuint activeVbo = vboRing[vboRingSlot];
		glBindBuffer(GL_ARRAY_BUFFER, activeVbo);
		if (totalBytes > vboSlotCap[vboRingSlot])
		{
			vboSlotCap[vboRingSlot] = ((totalBytes + 65535u) / 65536u) * 65536u;
			glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vboSlotCap[vboRingSlot]), nullptr, GL_DYNAMIC_DRAW);
		}
		if (quadBytes > 0)
			glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(quadBytes), quadVertices.data());
		if (shapeBytes > 0)
			glBufferSubData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(quadBytes), static_cast<GLsizeiptr>(shapeBytes), shapeVertices.data());

		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
		using V = Render::Detail::SpriteVertex;
		auto bindAttribOffset = [&](size_t byteOffset) {
			glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<const void*>(byteOffset + offsetof(V, Position)));
			glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<const void*>(byteOffset + offsetof(V, TextureCoordinates)));
			glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<const void*>(byteOffset + offsetof(V, TextureMaskCoordinates)));
			glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(V), reinterpret_cast<const void*>(byteOffset + offsetof(V, Color)));
		};

		glUniformMatrix4fv(uViewProj, 1, GL_FALSE, glm::value_ptr(camera.GetViewProjection()));
		glUniform1i(uTex, 0);
		glUniform1i(uCbCrTex, 1);
		glUniform1i(uMaskTex, 2);
		glUniform1i(uMaskCbCrTex, 3);

		bool hasBlend = false;
		Graphics::AetBlendMode lastBlend = Graphics::AetBlendMode::Normal;
		bool shapeOffsetBound = false;

		for (const auto& batch : batches)
		{
			const auto& firstItem = items[batch.ItemIndex];
			if (!hasBlend || lastBlend != firstItem.BlendMode)
			{
				SetBlendMode(firstItem.BlendMode);
				glUniform1i(uMultiplyBlend, firstItem.BlendMode == Graphics::AetBlendMode::Multiply ? 1 : firstItem.BlendMode == Graphics::AetBlendMode::Screen ? 2 : 0);
				lastBlend = firstItem.BlendMode;
				hasBlend = true;
			}
			glUniform1i(uDrawTextBorder, firstItem.DrawTextBorder ? 1 : 0);

			if (firstItem.ShapeVertexCount > 0)
			{
				const auto* glTex = GetOrUpload(firstItem.TexView.Texture);
				if (!glTex) continue;
				glActiveTexture(GL_TEXTURE0);
				BindSamplerParams(glTex->mainTex, firstItem.TexView.AddressU, firstItem.TexView.AddressV, firstItem.TexView.Filter);
				if (glTex->isYCbCr)
				{
					glActiveTexture(GL_TEXTURE1);
					BindSamplerParams(glTex->cbCrTex, firstItem.TexView.AddressU, firstItem.TexView.AddressV, firstItem.TexView.Filter);
				}
				glUniform1i(uIsYCbCr, glTex->isYCbCr ? 1 : 0);
				glUniform1i(uHasMask, 0);
				glUniform1i(uClampBorderU, firstItem.TexView.AddressU == Graphics::TextureAddressMode::ClampBorder ? 1 : 0);
				glUniform1i(uClampBorderV, firstItem.TexView.AddressV == Graphics::TextureAddressMode::ClampBorder ? 1 : 0);
				glUniform2f(uTexSize, static_cast<float>(glTex->size.x), static_cast<float>(glTex->size.y));

				if (!shapeOffsetBound)
				{
					bindAttribOffset(quadBytes);
					shapeOffsetBound = true;
				}
				for (u16 k = 0; k < batch.ItemCount; ++k)
				{
					const auto& item = items[batch.ItemIndex + k];
					const GLenum mode = (item.Primitive == Graphics::PrimitiveType::TriangleStrip) ? GL_TRIANGLE_STRIP : GL_TRIANGLES;
					glDrawArrays(mode, static_cast<GLint>(item.ShapeVertexIndex), item.ShapeVertexCount);
				}
				continue;
			}

			// Draw quads grouped per item texture using the single pre-uploaded static EBO + VBO offset!
			for (u16 k = 0; k < batch.ItemCount; )
			{
				const auto& item = items[batch.ItemIndex + k];
				u16 run = 1;
				if (!item.MaskTexView)
				{
					while (k + run < batch.ItemCount && run < kMaxStaticQuads)
					{
						const auto& next = items[batch.ItemIndex + k + run];
						if (next.MaskTexView || next.TexView != item.TexView) break;
						++run;
					}
				}

				const auto* glTex = GetOrUpload(item.TexView.Texture);
				const auto* maskGl = item.MaskTexView ? GetOrUpload(item.MaskTexView.Texture) : nullptr;
				if (!glTex) { k += run; continue; }

				glActiveTexture(GL_TEXTURE0);
				BindSamplerParams(glTex->mainTex, item.TexView.AddressU, item.TexView.AddressV, item.TexView.Filter);
				if (glTex->isYCbCr)
				{
					glActiveTexture(GL_TEXTURE1);
					BindSamplerParams(glTex->cbCrTex, item.TexView.AddressU, item.TexView.AddressV, item.TexView.Filter);
				}
				glUniform1i(uIsYCbCr, glTex->isYCbCr ? 1 : 0);
				glUniform1i(uClampBorderU, item.TexView.AddressU == Graphics::TextureAddressMode::ClampBorder ? 1 : 0);
				glUniform1i(uClampBorderV, item.TexView.AddressV == Graphics::TextureAddressMode::ClampBorder ? 1 : 0);
				glUniform2f(uTexSize, static_cast<float>(glTex->size.x), static_cast<float>(glTex->size.y));

				if (item.MaskTexView && maskGl)
				{
					glActiveTexture(GL_TEXTURE2);
					BindSamplerParams(maskGl->mainTex, item.MaskTexView.AddressU, item.MaskTexView.AddressV, item.MaskTexView.Filter);
					if (maskGl->isYCbCr)
					{
						glActiveTexture(GL_TEXTURE3);
						BindSamplerParams(maskGl->cbCrTex, item.MaskTexView.AddressU, item.MaskTexView.AddressV, item.MaskTexView.Filter);
					}
					glUniform1i(uHasMask, 1);
					glUniform1i(uMaskIsYCbCr, maskGl->isYCbCr ? 1 : 0);
				}
				else
				{
					glUniform1i(uHasMask, 0);
				}

				const size_t byteOff = static_cast<size_t>(batch.QuadIndex + k) * sizeof(Render::Detail::SpriteQuadVertices);
				bindAttribOffset(byteOff);
				shapeOffsetBound = false;
				glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(run) * 6, GL_UNSIGNED_SHORT, nullptr);
				k += run;
			}
		}
	}

	void Gles3Render2DBackend::EndFrame(const Render::RenderTarget2D::RenderParam&)
	{
		glBindVertexArray(0);
		glUseProgram(0);
	}

	std::unique_ptr<u8[]> Gles3Render2DBackend::TakeScreenshot(ivec2& outResolution)
	{
		outResolution = ivec2(viewportWidth, viewportHeight);
		return nullptr;
	}
}
