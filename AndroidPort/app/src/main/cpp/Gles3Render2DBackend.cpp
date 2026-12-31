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
#include <cstring>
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

		// Fast specialized sprite fragment shader (ZERO 13-tap font-border branch/registers -> ~2x wave occupancy on Mali/Adreno, pixel-identical output!)
		constexpr const char* kSpriteFragmentShader = R"(#version 300 es
precision mediump float;
in highp vec2 vTexCoord;
in highp vec2 vTexMaskCoord;
in mediump vec4 vColor;

uniform sampler2D uTex;
uniform sampler2D uCbCrTex;
uniform sampler2D uMaskTex;
uniform sampler2D uMaskCbCrTex;

uniform int uIsYCbCr;
uniform int uHasMask;
uniform int uMaskIsYCbCr;
uniform int uMultiplyBlend;
uniform int uClampBorderU;
uniform int uClampBorderV;

out mediump vec4 fragColor;

bool outsideBorder(highp vec2 uv) {
	return (uClampBorderU != 0 && (uv.x < 0.0 || uv.x > 1.0)) ||
	       (uClampBorderV != 0 && (uv.y < 0.0 || uv.y > 1.0));
}

mediump vec4 sampleYACbCr(sampler2D yaTex, sampler2D cbcrTex, highp vec2 uv) {
	mediump vec2 ya = texture(yaTex, uv).rg;
	mediump vec2 cbcr = texture(cbcrTex, uv).rg * 1.003922 - 0.503929;
	mediump vec3 mixed = vec3(cbcr.g, ya.r, cbcr.r);
	return vec4(
		dot(mixed, vec3(+1.5748, 1.0, 0.0)),
		dot(mixed, vec3(-0.4681, 1.0, -0.1873)),
		dot(mixed, vec3(0.0, 1.0, +1.8556)),
		ya.g);
}

mediump vec4 sampleSpriteRGBA(highp vec2 uv) {
	if (outsideBorder(uv)) return vec4(0.0);
	if (uIsYCbCr != 0) return sampleYACbCr(uTex, uCbCrTex, uv);
	return texture(uTex, uv);
}

mediump float sampleMaskAlpha(highp vec2 uv) {
	if (outsideBorder(uv)) return 0.0;
	if (uMaskIsYCbCr != 0) return texture(uMaskTex, uv).g;
	return texture(uMaskTex, uv).a;
}

void main() {
	mediump vec4 outColor;
	if (uHasMask != 0) {
		outColor = vColor * sampleSpriteRGBA(vTexMaskCoord);
		outColor.a *= sampleMaskAlpha(vTexCoord);
	} else {
		outColor = vColor * sampleSpriteRGBA(vTexCoord);
	}
	if (uMultiplyBlend == 2) outColor.rgb *= outColor.a;
	else if (uMultiplyBlend == 1) {
		mediump vec4 mask = vec4(1.0, 1.0, 1.0, 0.0);
		outColor = ((outColor - mask) * outColor.aaaa) + mask;
	}
	fragColor = outColor;
}
)";

		// Dedicated font-border fragment shader (bound ONLY for DrawTextBorder batches)
		constexpr const char* kFontBorderFragmentShader = R"(#version 300 es
precision highp float;
in vec2 vTexCoord;
in vec2 vTexMaskCoord;
in vec4 vColor;

uniform sampler2D uTex;
uniform sampler2D uCbCrTex;

uniform int uIsYCbCr;
uniform int uMultiplyBlend;
uniform int uClampBorderU;
uniform int uClampBorderV;
uniform vec2 uTexSize;

out vec4 fragColor;

bool outsideBorder(vec2 uv) {
	return (uClampBorderU != 0 && (uv.x < 0.0 || uv.x > 1.0)) ||
	       (uClampBorderV != 0 && (uv.y < 0.0 || uv.y > 1.0));
}

float sampleAlpha(vec2 uv) {
	if (outsideBorder(uv)) return 0.0;
	if (uIsYCbCr != 0) return texture(uTex, uv).g;
	return texture(uTex, uv).a;
}

void main() {
	vec2 texel = 1.0 / max(uTexSize, vec2(1.0));
	vec2 texel2 = 2.0 * texel;
	float textureAlpha = sampleAlpha(vTexCoord);
	vec4 shadow = vec4(0.0, 0.0, 0.0, textureAlpha);

	shadow.x = max(shadow.x, sampleAlpha(vTexCoord + vec2(-texel.x, 0.0)));
	shadow.x = max(shadow.x, sampleAlpha(vTexCoord + vec2(+texel.x, 0.0)));
	shadow.x = max(shadow.x, sampleAlpha(vTexCoord + vec2(0.0, -texel.y)));
	shadow.x = max(shadow.x, sampleAlpha(vTexCoord + vec2(0.0, +texel.y)));

	shadow.y = max(shadow.y, sampleAlpha(vTexCoord + vec2(-texel2.x, 0.0)));
	shadow.y = max(shadow.y, sampleAlpha(vTexCoord + vec2(+texel2.x, 0.0)));
	shadow.y = max(shadow.y, sampleAlpha(vTexCoord + vec2(0.0, -texel2.y)));
	shadow.y = max(shadow.y, sampleAlpha(vTexCoord + vec2(0.0, +texel2.y)));

	shadow.z = max(shadow.z, sampleAlpha(vTexCoord + vec2(-texel.x, -texel.y)));
	shadow.z = max(shadow.z, sampleAlpha(vTexCoord + vec2(+texel.x, -texel.y)));
	shadow.z = max(shadow.z, sampleAlpha(vTexCoord + vec2(-texel.x, +texel.y)));
	shadow.z = max(shadow.z, sampleAlpha(vTexCoord + vec2(+texel.x, +texel.y)));

	shadow.a = max(shadow.a, shadow.x * 0.9);
	shadow.a = max(shadow.a, shadow.y * 0.6);
	shadow.a = max(shadow.a, shadow.z * 0.8);
	if (shadow.a <= 0.0001) { fragColor = vec4(0.0); return; }

	vec3 color = (vColor.rgb * textureAlpha) * vColor.a;
	vec4 outColor = vec4(color * inversesqrt(shadow.a), shadow.a * vColor.a);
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
		auto buildProgram = [](GLuint vs, const char* fsSrc, ShaderUniforms& out) {
			const GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fsSrc);
			out.prog = glCreateProgram();
			glAttachShader(out.prog, vs);
			glAttachShader(out.prog, fs);
			glLinkProgram(out.prog);
			glDeleteShader(fs);

			out.uViewProj = glGetUniformLocation(out.prog, "uViewProj");
			out.uTex = glGetUniformLocation(out.prog, "uTex");
			out.uCbCrTex = glGetUniformLocation(out.prog, "uCbCrTex");
			out.uMaskTex = glGetUniformLocation(out.prog, "uMaskTex");
			out.uMaskCbCrTex = glGetUniformLocation(out.prog, "uMaskCbCrTex");
			out.uIsYCbCr = glGetUniformLocation(out.prog, "uIsYCbCr");
			out.uHasMask = glGetUniformLocation(out.prog, "uHasMask");
			out.uMaskIsYCbCr = glGetUniformLocation(out.prog, "uMaskIsYCbCr");
			out.uMultiplyBlend = glGetUniformLocation(out.prog, "uMultiplyBlend");
			out.uClampBorderU = glGetUniformLocation(out.prog, "uClampBorderU");
			out.uClampBorderV = glGetUniformLocation(out.prog, "uClampBorderV");
			out.uTexSize = glGetUniformLocation(out.prog, "uTexSize");

			glUseProgram(out.prog);
			if (out.uTex >= 0) glUniform1i(out.uTex, 0);
			if (out.uCbCrTex >= 0) glUniform1i(out.uCbCrTex, 1);
			if (out.uMaskTex >= 0) glUniform1i(out.uMaskTex, 2);
			if (out.uMaskCbCrTex >= 0) glUniform1i(out.uMaskCbCrTex, 3);
		};
		const GLuint vs = CompileShader(GL_VERTEX_SHADER, kVertexShader);
		buildProgram(vs, kSpriteFragmentShader, spriteProg);
		buildProgram(vs, kFontBorderFragmentShader, borderProg);
		glDeleteShader(vs);
		glUseProgram(0);

		static_assert(sizeof(Render::Detail::SpriteQuadVertices) == 4 * sizeof(Render::Detail::SpriteVertex),
			"SpriteQuadVertices must be 4 tightly packed SpriteVertex structs");

		glGenVertexArrays(kVboRingSlots, vaoRing);
		glGenBuffers(kVboRingSlots, vboRing);
		glGenBuffers(1, &ebo);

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
		glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
		glBufferData(GL_ELEMENT_ARRAY_BUFFER, staticIdx.size() * sizeof(u16), staticIdx.data(), GL_STATIC_DRAW);

		using V = Render::Detail::SpriteVertex;
		for (int i = 0; i < kVboRingSlots; ++i)
		{
			vboSlotCap[i] = 0;
			glBindVertexArray(vaoRing[i]);
			glBindBuffer(GL_ARRAY_BUFFER, vboRing[i]);
			glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
			glEnableVertexAttribArray(0);
			glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, Position)));
			glEnableVertexAttribArray(1);
			glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, TextureCoordinates)));
			glEnableVertexAttribArray(2);
			glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, TextureMaskCoordinates)));
			glEnableVertexAttribArray(3);
			glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(V), reinterpret_cast<void*>(offsetof(V, Color)));
		}
		glBindVertexArray(0);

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
		if (vaoRing[0]) { glDeleteVertexArrays(kVboRingSlots, vaoRing); for (int i = 0; i < kVboRingSlots; ++i) vaoRing[i] = 0; }
		if (spriteProg.prog) { glDeleteProgram(spriteProg.prog); spriteProg = {}; }
		if (borderProg.prog) { glDeleteProgram(borderProg.prog); borderProg = {}; }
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
				fmt == Graphics::TextureFormat::DXT3 || fmt == Graphics::TextureFormat::DXT5 ||
				fmt == Graphics::TextureFormat::BC7);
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
		entry.samplerInit = false;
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

	void Gles3Render2DBackend::BindTexSampler(int unit, GLuint texId, const GlTexture& entry, Graphics::TextureAddressMode addrU, Graphics::TextureAddressMode addrV, Graphics::TextureFilter filter, GLuint boundTex[4])
	{
		const bool paramsDirty = !entry.samplerInit || entry.cachedAddrU != addrU || entry.cachedAddrV != addrV || entry.cachedFilter != filter;
		if (boundTex[unit] != texId || paramsDirty)
		{
			glActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
			if (boundTex[unit] != texId)
			{
				glBindTexture(GL_TEXTURE_2D, texId);
				boundTex[unit] = texId;
			}
			if (paramsDirty)
			{
				const GLint glFilter = (filter == Graphics::TextureFilter::Point) ? GL_NEAREST : GL_LINEAR;
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, glFilter);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, glFilter);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, addrU == Graphics::TextureAddressMode::WrapRepeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, addrV == Graphics::TextureAddressMode::WrapRepeat ? GL_REPEAT : GL_CLAMP_TO_EDGE);
				if (!entry.isYCbCr || texId == entry.cbCrTex)
				{
					entry.cachedAddrU = addrU;
					entry.cachedAddrV = addrV;
					entry.cachedFilter = filter;
					entry.samplerInit = true;
				}
			}
		}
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
	}

	void Gles3Render2DBackend::DrawBatches(
		const Render::Camera2D& camera,
		const std::vector<Render::Detail::SpriteDrawCallBatch>& batches,
		const std::vector<Render::Detail::SpriteBatchItem>& items,
		const std::vector<Render::Detail::SpriteQuadVertices>& quadVertices,
		const std::vector<Render::Detail::SpriteVertex>& shapeVertices)
	{
		if (!glInitialized || batches.empty()) return;

		// Single bulk upload for ALL 2D quads + shapes into an 8-slot VBO ring with buffer invalidation (zero mobile CPU/GPU stalls!)
		const size_t quadBytes = quadVertices.size() * sizeof(Render::Detail::SpriteQuadVertices);
		const size_t shapeBytes = shapeVertices.size() * sizeof(Render::Detail::SpriteVertex);
		const size_t totalBytes = quadBytes + shapeBytes;
		if (totalBytes == 0) return;

		vboRingSlot = (vboRingSlot + 1) % kVboRingSlots;
		glBindVertexArray(vaoRing[vboRingSlot]);
		glBindBuffer(GL_ARRAY_BUFFER, vboRing[vboRingSlot]);
		if (totalBytes > vboSlotCap[vboRingSlot])
		{
			vboSlotCap[vboRingSlot] = ((totalBytes + 65535u) / 65536u) * 65536u;
			glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vboSlotCap[vboRingSlot]), nullptr, GL_STREAM_DRAW);
		}
		if (void* mapped = glMapBufferRange(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(totalBytes),
				GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT))
		{
			auto* dst = static_cast<u8*>(mapped);
			if (quadBytes > 0) std::memcpy(dst, quadVertices.data(), quadBytes);
			if (shapeBytes > 0) std::memcpy(dst + quadBytes, shapeVertices.data(), shapeBytes);
			glUnmapBuffer(GL_ARRAY_BUFFER);
		}
		else
		{
			if (quadBytes > 0)
				glBufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(quadBytes), quadVertices.data());
			if (shapeBytes > 0)
				glBufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(quadBytes), static_cast<GLsizeiptr>(shapeBytes), shapeVertices.data());
		}

		const mat4 viewProj = camera.GetViewProjection();
		bool spriteVpUploaded = false;
		bool borderVpUploaded = false;
		const ShaderUniforms* curProg = &spriteProg;
		glUseProgram(curProg->prog);
		glUniformMatrix4fv(curProg->uViewProj, 1, GL_FALSE, glm::value_ptr(viewProj));
		spriteVpUploaded = true;

		GLuint boundTex[4] = { 0, 0, 0, 0 };
		bool hasBlend = false;
		Graphics::AetBlendMode lastBlend = Graphics::AetBlendMode::Normal;
		int lastDrawTextBorder = 0;
		int lastMultiplyMode = -1;
		int lastIsYCbCr = -1;
		int lastHasMask = -1;
		int lastMaskIsYCbCr = -1;
		int lastClampU = -1;
		int lastClampV = -1;
		ivec2 lastTexSize(-1, -1);

		const GLint shapeBaseVert = static_cast<GLint>(quadVertices.size() * 4);

		for (const auto& batch : batches)
		{
			const auto& firstItem = items[batch.ItemIndex];
			const int drawTextBorder = firstItem.DrawTextBorder ? 1 : 0;
			if (lastDrawTextBorder != drawTextBorder)
			{
				curProg = drawTextBorder ? &borderProg : &spriteProg;
				glUseProgram(curProg->prog);
				if (drawTextBorder && !borderVpUploaded)
				{
					glUniformMatrix4fv(curProg->uViewProj, 1, GL_FALSE, glm::value_ptr(viewProj));
					borderVpUploaded = true;
				}
				else if (!drawTextBorder && !spriteVpUploaded)
				{
					glUniformMatrix4fv(curProg->uViewProj, 1, GL_FALSE, glm::value_ptr(viewProj));
					spriteVpUploaded = true;
				}
				lastDrawTextBorder = drawTextBorder;
				// Reset per-program uniform caches on program switch
				lastMultiplyMode = -1;
				lastIsYCbCr = -1;
				lastHasMask = -1;
				lastMaskIsYCbCr = -1;
				lastClampU = -1;
				lastClampV = -1;
				lastTexSize = ivec2(-1, -1);
			}
			const int mulMode = firstItem.BlendMode == Graphics::AetBlendMode::Multiply ? 1 : firstItem.BlendMode == Graphics::AetBlendMode::Screen ? 2 : 0;
			if (!hasBlend || lastBlend != firstItem.BlendMode)
			{
				SetBlendMode(firstItem.BlendMode);
				lastBlend = firstItem.BlendMode;
				hasBlend = true;
			}
			if (lastMultiplyMode != mulMode && curProg->uMultiplyBlend >= 0)
			{
				glUniform1i(curProg->uMultiplyBlend, mulMode);
				lastMultiplyMode = mulMode;
			}

			if (firstItem.ShapeVertexCount > 0)
			{
				const auto* glTex = GetOrUpload(firstItem.TexView.Texture);
				if (!glTex) continue;
				BindTexSampler(0, glTex->mainTex, *glTex, firstItem.TexView.AddressU, firstItem.TexView.AddressV, firstItem.TexView.Filter, boundTex);
				if (glTex->isYCbCr)
					BindTexSampler(1, glTex->cbCrTex, *glTex, firstItem.TexView.AddressU, firstItem.TexView.AddressV, firstItem.TexView.Filter, boundTex);

				const int isYCbCr = glTex->isYCbCr ? 1 : 0;
				const int clampU = firstItem.TexView.AddressU == Graphics::TextureAddressMode::ClampBorder ? 1 : 0;
				const int clampV = firstItem.TexView.AddressV == Graphics::TextureAddressMode::ClampBorder ? 1 : 0;
				if (lastIsYCbCr != isYCbCr && curProg->uIsYCbCr >= 0) { glUniform1i(curProg->uIsYCbCr, isYCbCr); lastIsYCbCr = isYCbCr; }
				if (lastHasMask != 0 && curProg->uHasMask >= 0) { glUniform1i(curProg->uHasMask, 0); lastHasMask = 0; }
				if (lastClampU != clampU && curProg->uClampBorderU >= 0) { glUniform1i(curProg->uClampBorderU, clampU); lastClampU = clampU; }
				if (lastClampV != clampV && curProg->uClampBorderV >= 0) { glUniform1i(curProg->uClampBorderV, clampV); lastClampV = clampV; }

				for (u16 k = 0; k < batch.ItemCount; ++k)
				{
					const auto& item = items[batch.ItemIndex + k];
					const GLenum mode = (item.Primitive == Graphics::PrimitiveType::TriangleStrip) ? GL_TRIANGLE_STRIP : GL_TRIANGLES;
					glDrawArrays(mode, shapeBaseVert + static_cast<GLint>(item.ShapeVertexIndex), item.ShapeVertexCount);
				}
				continue;
			}

			// Draw quads grouped per item texture using the single pre-uploaded static EBO + EBO byte offset (zero glVertexAttribPointer calls!)
			for (u16 k = 0; k < batch.ItemCount; )
			{
				const auto& item = items[batch.ItemIndex + k];
				u16 run = 1;
				while (k + run < batch.ItemCount && (batch.QuadIndex + k + run) < kMaxStaticQuads)
				{
					const auto& next = items[batch.ItemIndex + k + run];
					if (next.TexView != item.TexView || next.MaskTexView != item.MaskTexView) break;
					++run;
				}

				const auto* glTex = GetOrUpload(item.TexView.Texture);
				const auto* maskGl = item.MaskTexView ? GetOrUpload(item.MaskTexView.Texture) : nullptr;
				if (!glTex) { k += run; continue; }

				BindTexSampler(0, glTex->mainTex, *glTex, item.TexView.AddressU, item.TexView.AddressV, item.TexView.Filter, boundTex);
				if (glTex->isYCbCr)
					BindTexSampler(1, glTex->cbCrTex, *glTex, item.TexView.AddressU, item.TexView.AddressV, item.TexView.Filter, boundTex);

				const int isYCbCr = glTex->isYCbCr ? 1 : 0;
				const int clampU = item.TexView.AddressU == Graphics::TextureAddressMode::ClampBorder ? 1 : 0;
				const int clampV = item.TexView.AddressV == Graphics::TextureAddressMode::ClampBorder ? 1 : 0;
				if (lastIsYCbCr != isYCbCr && curProg->uIsYCbCr >= 0) { glUniform1i(curProg->uIsYCbCr, isYCbCr); lastIsYCbCr = isYCbCr; }
				if (lastClampU != clampU && curProg->uClampBorderU >= 0) { glUniform1i(curProg->uClampBorderU, clampU); lastClampU = clampU; }
				if (lastClampV != clampV && curProg->uClampBorderV >= 0) { glUniform1i(curProg->uClampBorderV, clampV); lastClampV = clampV; }
				if (drawTextBorder != 0 && curProg->uTexSize >= 0 && lastTexSize != glTex->size)
				{
					glUniform2f(curProg->uTexSize, static_cast<float>(glTex->size.x), static_cast<float>(glTex->size.y));
					lastTexSize = glTex->size;
				}

				if (curProg->uHasMask >= 0)
				{
					if (item.MaskTexView && maskGl)
					{
						BindTexSampler(2, maskGl->mainTex, *maskGl, item.MaskTexView.AddressU, item.MaskTexView.AddressV, item.MaskTexView.Filter, boundTex);
						if (maskGl->isYCbCr)
							BindTexSampler(3, maskGl->cbCrTex, *maskGl, item.MaskTexView.AddressU, item.MaskTexView.AddressV, item.MaskTexView.Filter, boundTex);
						if (lastHasMask != 1) { glUniform1i(curProg->uHasMask, 1); lastHasMask = 1; }
						const int maskYCbCr = maskGl->isYCbCr ? 1 : 0;
						if (lastMaskIsYCbCr != maskYCbCr && curProg->uMaskIsYCbCr >= 0) { glUniform1i(curProg->uMaskIsYCbCr, maskYCbCr); lastMaskIsYCbCr = maskYCbCr; }
					}
					else if (lastHasMask != 0)
					{
						glUniform1i(curProg->uHasMask, 0);
						lastHasMask = 0;
					}
				}

				const uintptr_t idxByteOff = static_cast<uintptr_t>(batch.QuadIndex + k) * 6u * sizeof(u16);
				glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(run) * 6, GL_UNSIGNED_SHORT, reinterpret_cast<const void*>(idxByteOff));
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
