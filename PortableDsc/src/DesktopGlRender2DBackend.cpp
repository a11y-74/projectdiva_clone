#include "DesktopGlRender2DBackend.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#endif

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cstdlib>

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_BGRA
#define GL_BGRA 0x80E1
#endif
#ifndef GL_R8
#define GL_R8 0x8229
#endif
#ifndef GL_RED
#define GL_RED 0x1903
#endif
#ifndef GL_RG8
#define GL_RG8 0x822B
#endif
#ifndef GL_RG
#define GL_RG 0x8227
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_TEXTURE1
#define GL_TEXTURE1 0x84C1
#endif
#ifndef GL_TEXTURE2
#define GL_TEXTURE2 0x84C2
#endif
#ifndef GL_TEXTURE3
#define GL_TEXTURE3 0x84C3
#endif
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_ELEMENT_ARRAY_BUFFER
#define GL_ELEMENT_ARRAY_BUFFER 0x8893
#endif
#ifndef GL_STATIC_DRAW
#define GL_STATIC_DRAW 0x88E4
#endif
#ifndef GL_DYNAMIC_DRAW
#define GL_DYNAMIC_DRAW 0x88E8
#endif
#ifndef GL_STREAM_DRAW
#define GL_STREAM_DRAW 0x88E0
#endif
#ifndef GL_FUNC_ADD
#define GL_FUNC_ADD 0x8006
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_TEXTURE_BASE_LEVEL
#define GL_TEXTURE_BASE_LEVEL 0x813C
#endif
#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL 0x813D
#endif

namespace Comfy::PortableDsc
{
	namespace
	{
		using GLintptr = ptrdiff_t;
		using GLsizeiptr = ptrdiff_t;
		using PFNGLCREATESHADERPROC = GLuint(APIENTRY*)(GLenum);
		using PFNGLSHADERSOURCEPROC = void(APIENTRY*)(GLuint, GLsizei, const char* const*, const GLint*);
		using PFNGLCOMPILESHADERPROC = void(APIENTRY*)(GLuint);
		using PFNGLGETSHADERIVPROC = void(APIENTRY*)(GLuint, GLenum, GLint*);
		using PFNGLGETSHADERINFOLOGPROC = void(APIENTRY*)(GLuint, GLsizei, GLsizei*, char*);
		using PFNGLDELETESHADERPROC = void(APIENTRY*)(GLuint);
		using PFNGLCREATEPROGRAMPROC = GLuint(APIENTRY*)(void);
		using PFNGLATTACHSHADERPROC = void(APIENTRY*)(GLuint, GLuint);
		using PFNGLLINKPROGRAMPROC = void(APIENTRY*)(GLuint);
		using PFNGLGETPROGRAMIVPROC = void(APIENTRY*)(GLuint, GLenum, GLint*);
		using PFNGLGETPROGRAMINFOLOGPROC = void(APIENTRY*)(GLuint, GLsizei, GLsizei*, char*);
		using PFNGLDELETEPROGRAMPROC = void(APIENTRY*)(GLuint);
		using PFNGLUSEPROGRAMPROC = void(APIENTRY*)(GLuint);
		using PFNGLGETUNIFORMLOCATIONPROC = GLint(APIENTRY*)(GLuint, const char*);
		using PFNGLUNIFORM1IPROC = void(APIENTRY*)(GLint, GLint);
		using PFNGLUNIFORM2FPROC = void(APIENTRY*)(GLint, GLfloat, GLfloat);
		using PFNGLUNIFORMMATRIX4FVPROC = void(APIENTRY*)(GLint, GLsizei, GLboolean, const GLfloat*);
		using PFNGLGENVERTEXARRAYSPROC = void(APIENTRY*)(GLsizei, GLuint*);
		using PFNGLDELETEVERTEXARRAYSPROC = void(APIENTRY*)(GLsizei, const GLuint*);
		using PFNGLBINDVERTEXARRAYPROC = void(APIENTRY*)(GLuint);
		using PFNGLGENBUFFERSPROC = void(APIENTRY*)(GLsizei, GLuint*);
		using PFNGLDELETEBUFFERSPROC = void(APIENTRY*)(GLsizei, const GLuint*);
		using PFNGLBINDBUFFERPROC = void(APIENTRY*)(GLenum, GLuint);
		using PFNGLBUFFERDATAPROC = void(APIENTRY*)(GLenum, GLsizeiptr, const void*, GLenum);
		using PFNGLBUFFERSUBDATAPROC = void(APIENTRY*)(GLenum, GLintptr, GLsizeiptr, const void*);
		using PFNGLENABLEVERTEXATTRIBARRAYPROC = void(APIENTRY*)(GLuint);
		using PFNGLVERTEXATTRIBPOINTERPROC = void(APIENTRY*)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
		using PFNGLACTIVETEXTUREPROC = void(APIENTRY*)(GLenum);
		using PFNGLBLENDEQUATIONPROC = void(APIENTRY*)(GLenum);
		using PFNGLBLENDFUNCSEPARATEPROC = void(APIENTRY*)(GLenum, GLenum, GLenum, GLenum);
		using PFNGLBINDFRAMEBUFFERPROC = void(APIENTRY*)(GLenum, GLuint);
		using PFNGLBINDSAMPLERPROC = void(APIENTRY*)(GLuint, GLuint);

		struct GlProcs
		{
			PFNGLCREATESHADERPROC CreateShader = nullptr;
			PFNGLSHADERSOURCEPROC ShaderSource = nullptr;
			PFNGLCOMPILESHADERPROC CompileShader = nullptr;
			PFNGLGETSHADERIVPROC GetShaderiv = nullptr;
			PFNGLGETSHADERINFOLOGPROC GetShaderInfoLog = nullptr;
			PFNGLDELETESHADERPROC DeleteShader = nullptr;
			PFNGLCREATEPROGRAMPROC CreateProgram = nullptr;
			PFNGLATTACHSHADERPROC AttachShader = nullptr;
			PFNGLLINKPROGRAMPROC LinkProgram = nullptr;
			PFNGLGETPROGRAMIVPROC GetProgramiv = nullptr;
			PFNGLGETPROGRAMINFOLOGPROC GetProgramInfoLog = nullptr;
			PFNGLDELETEPROGRAMPROC DeleteProgram = nullptr;
			PFNGLUSEPROGRAMPROC UseProgram = nullptr;
			PFNGLGETUNIFORMLOCATIONPROC GetUniformLocation = nullptr;
			PFNGLUNIFORM1IPROC Uniform1i = nullptr;
			PFNGLUNIFORM2FPROC Uniform2f = nullptr;
			PFNGLUNIFORMMATRIX4FVPROC UniformMatrix4fv = nullptr;
			PFNGLGENVERTEXARRAYSPROC GenVertexArrays = nullptr;
			PFNGLDELETEVERTEXARRAYSPROC DeleteVertexArrays = nullptr;
			PFNGLBINDVERTEXARRAYPROC BindVertexArray = nullptr;
			PFNGLGENBUFFERSPROC GenBuffers = nullptr;
			PFNGLDELETEBUFFERSPROC DeleteBuffers = nullptr;
			PFNGLBINDBUFFERPROC BindBuffer = nullptr;
			PFNGLBUFFERDATAPROC BufferData = nullptr;
			PFNGLBUFFERSUBDATAPROC BufferSubData = nullptr;
			PFNGLENABLEVERTEXATTRIBARRAYPROC EnableVertexAttribArray = nullptr;
			PFNGLVERTEXATTRIBPOINTERPROC VertexAttribPointer = nullptr;
			PFNGLACTIVETEXTUREPROC ActiveTexture = nullptr;
			PFNGLBLENDEQUATIONPROC BlendEquation = nullptr;
			PFNGLBLENDFUNCSEPARATEPROC BlendFuncSeparate = nullptr;
			PFNGLBINDFRAMEBUFFERPROC BindFramebuffer = nullptr;
			PFNGLBINDSAMPLERPROC BindSampler = nullptr;
		} g_gl;

		template <typename T>
		bool LoadGlProc(HMODULE oglMod, T& fn, const char* name)
		{
			void* p = reinterpret_cast<void*>(wglGetProcAddress(name));
			if (!p || p == reinterpret_cast<void*>(1) || p == reinterpret_cast<void*>(2) ||
			    p == reinterpret_cast<void*>(3) || p == reinterpret_cast<void*>(-1))
			{
				p = reinterpret_cast<void*>(GetProcAddress(oglMod, name));
			}
			fn = reinterpret_cast<T>(p);
			return fn != nullptr;
		}

		bool EnsureGlProcsLoaded()
		{
			if (g_gl.CreateShader && g_gl.BlendFuncSeparate && g_gl.GenVertexArrays)
				return true;
			HMODULE ogl = GetModuleHandleA("opengl32.dll");
			if (!ogl) ogl = LoadLibraryA("opengl32.dll");
			bool ok = true;
			ok &= LoadGlProc(ogl, g_gl.CreateShader, "glCreateShader");
			ok &= LoadGlProc(ogl, g_gl.ShaderSource, "glShaderSource");
			ok &= LoadGlProc(ogl, g_gl.CompileShader, "glCompileShader");
			ok &= LoadGlProc(ogl, g_gl.GetShaderiv, "glGetShaderiv");
			ok &= LoadGlProc(ogl, g_gl.GetShaderInfoLog, "glGetShaderInfoLog");
			ok &= LoadGlProc(ogl, g_gl.DeleteShader, "glDeleteShader");
			ok &= LoadGlProc(ogl, g_gl.CreateProgram, "glCreateProgram");
			ok &= LoadGlProc(ogl, g_gl.AttachShader, "glAttachShader");
			ok &= LoadGlProc(ogl, g_gl.LinkProgram, "glLinkProgram");
			ok &= LoadGlProc(ogl, g_gl.GetProgramiv, "glGetProgramiv");
			ok &= LoadGlProc(ogl, g_gl.GetProgramInfoLog, "glGetProgramInfoLog");
			ok &= LoadGlProc(ogl, g_gl.DeleteProgram, "glDeleteProgram");
			ok &= LoadGlProc(ogl, g_gl.UseProgram, "glUseProgram");
			ok &= LoadGlProc(ogl, g_gl.GetUniformLocation, "glGetUniformLocation");
			ok &= LoadGlProc(ogl, g_gl.Uniform1i, "glUniform1i");
			ok &= LoadGlProc(ogl, g_gl.Uniform2f, "glUniform2f");
			ok &= LoadGlProc(ogl, g_gl.UniformMatrix4fv, "glUniformMatrix4fv");
			ok &= LoadGlProc(ogl, g_gl.GenVertexArrays, "glGenVertexArrays");
			ok &= LoadGlProc(ogl, g_gl.DeleteVertexArrays, "glDeleteVertexArrays");
			ok &= LoadGlProc(ogl, g_gl.BindVertexArray, "glBindVertexArray");
			ok &= LoadGlProc(ogl, g_gl.GenBuffers, "glGenBuffers");
			ok &= LoadGlProc(ogl, g_gl.DeleteBuffers, "glDeleteBuffers");
			ok &= LoadGlProc(ogl, g_gl.BindBuffer, "glBindBuffer");
			ok &= LoadGlProc(ogl, g_gl.BufferData, "glBufferData");
			ok &= LoadGlProc(ogl, g_gl.BufferSubData, "glBufferSubData");
			ok &= LoadGlProc(ogl, g_gl.EnableVertexAttribArray, "glEnableVertexAttribArray");
			ok &= LoadGlProc(ogl, g_gl.VertexAttribPointer, "glVertexAttribPointer");
			ok &= LoadGlProc(ogl, g_gl.ActiveTexture, "glActiveTexture");
			ok &= LoadGlProc(ogl, g_gl.BlendEquation, "glBlendEquation");
			ok &= LoadGlProc(ogl, g_gl.BlendFuncSeparate, "glBlendFuncSeparate");
			LoadGlProc(ogl, g_gl.BindFramebuffer, "glBindFramebuffer");
			LoadGlProc(ogl, g_gl.BindSampler, "glBindSampler");
			return ok;
		}

		constexpr const char* kVertexShader = R"(#version 330 core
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

		constexpr const char* kFragmentShader = R"(#version 330 core
in vec2 vTexCoord;
in vec2 vTexMaskCoord;
in vec4 vColor;

uniform sampler2D uTex;
uniform sampler2D uCbCrTex;
uniform sampler2D uMaskTex;
uniform sampler2D uMaskCbCrTex;

uniform int uIsYCbCr;
uniform int uVideoBt709;
uniform int uVideoFullRange;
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

vec4 sampleNv12(sampler2D yTex, sampler2D cbcrTex, vec2 uv) {
	float yRaw = texture(yTex, uv).r;
	float y = (uVideoFullRange != 0) ? yRaw : max(0.0, yRaw - 16.0 / 255.0) * (255.0 / 219.0);
	vec2 cbcr = texture(cbcrTex, uv).rg - vec2(128.0 / 255.0);
	if (uVideoFullRange == 0) cbcr *= (255.0 / 224.0);
	vec3 rgb;
	if (uVideoBt709 != 0) {
		rgb = vec3(
			y + 1.5748 * cbcr.g,
			y - 0.1873 * cbcr.r - 0.4681 * cbcr.g,
			y + 1.8556 * cbcr.r);
	} else {
		rgb = vec3(
			y + 1.4020 * cbcr.g,
			y - 0.344136 * cbcr.r - 0.714136 * cbcr.g,
			y + 1.7720 * cbcr.r);
	}
	return vec4(clamp(rgb, 0.0, 1.0), 1.0);
}

vec4 sampleSpriteRGBA(vec2 uv) {
	if (outsideBorder(uv)) return vec4(0.0);
	if (uIsYCbCr == 2) return sampleNv12(uTex, uCbCrTex, uv);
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
			GLuint s = g_gl.CreateShader(type);
			g_gl.ShaderSource(s, 1, &src, nullptr);
			g_gl.CompileShader(s);
			GLint ok = 0;
			g_gl.GetShaderiv(s, GL_COMPILE_STATUS, &ok);
			if (!ok)
			{
				char log[1024] = {};
				g_gl.GetShaderInfoLog(s, sizeof(log), nullptr, log);
				std::fprintf(stderr, "DesktopGL shader error: %s\n", log);
				g_gl.DeleteShader(s);
				return 0;
			}
			return s;
		}
	}

	DesktopGlRender2DBackend::~DesktopGlRender2DBackend()
	{
		DestroyGL();
	}

	bool DesktopGlRender2DBackend::InitGL()
	{
		if (glInitialized) return true;
		if (!EnsureGlProcsLoaded())
		{
			std::fprintf(stderr, "DesktopGL: Failed to load OpenGL 3.3 entry points\n");
			return false;
		}
		const GLuint vs = CompileShader(GL_VERTEX_SHADER, kVertexShader);
		const GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kFragmentShader);
		if (!vs || !fs) return false;

		program = g_gl.CreateProgram();
		g_gl.AttachShader(program, vs);
		g_gl.AttachShader(program, fs);
		g_gl.LinkProgram(program);
		g_gl.DeleteShader(vs);
		g_gl.DeleteShader(fs);

		GLint linked = 0;
		g_gl.GetProgramiv(program, GL_LINK_STATUS, &linked);
		if (!linked)
		{
			char log[1024] = {};
			g_gl.GetProgramInfoLog(program, sizeof(log), nullptr, log);
			std::fprintf(stderr, "DesktopGL link error: %s\n", log);
			return false;
		}

		uViewProj = g_gl.GetUniformLocation(program, "uViewProj");
		uTex = g_gl.GetUniformLocation(program, "uTex");
		uCbCrTex = g_gl.GetUniformLocation(program, "uCbCrTex");
		uMaskTex = g_gl.GetUniformLocation(program, "uMaskTex");
		uMaskCbCrTex = g_gl.GetUniformLocation(program, "uMaskCbCrTex");
		uIsYCbCr = g_gl.GetUniformLocation(program, "uIsYCbCr");
		uVideoBt709 = g_gl.GetUniformLocation(program, "uVideoBt709");
		uVideoFullRange = g_gl.GetUniformLocation(program, "uVideoFullRange");
		uHasMask = g_gl.GetUniformLocation(program, "uHasMask");
		uMaskIsYCbCr = g_gl.GetUniformLocation(program, "uMaskIsYCbCr");
		uDrawTextBorder = g_gl.GetUniformLocation(program, "uDrawTextBorder");
		uMultiplyBlend = g_gl.GetUniformLocation(program, "uMultiplyBlend");
		uClampBorderU = g_gl.GetUniformLocation(program, "uClampBorderU");
		uClampBorderV = g_gl.GetUniformLocation(program, "uClampBorderV");
		uTexSize = g_gl.GetUniformLocation(program, "uTexSize");

		g_gl.UseProgram(program);
		g_gl.Uniform1i(uTex, 0);
		g_gl.Uniform1i(uCbCrTex, 1);
		g_gl.Uniform1i(uMaskTex, 2);
		g_gl.Uniform1i(uMaskCbCrTex, 3);
		g_gl.UseProgram(0);

		static_assert(sizeof(Render::Detail::SpriteQuadVertices) == 4 * sizeof(Render::Detail::SpriteVertex),
			"SpriteQuadVertices must be 4 tightly packed SpriteVertex structs");

		g_gl.GenVertexArrays(kVboRingSlots, vaoRing);
		g_gl.GenBuffers(kVboRingSlots, vboRing);
		g_gl.GenBuffers(1, &ebo);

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
		using V = Render::Detail::SpriteVertex;
		for (int i = 0; i < kVboRingSlots; ++i)
		{
			vboSlotCap[i] = 0;
			g_gl.BindVertexArray(vaoRing[i]);
			g_gl.BindBuffer(GL_ARRAY_BUFFER, vboRing[i]);
			g_gl.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, ebo);
			if (i == 0)
			{
				// Upload EBO while a valid VAO is bound (required by strict OpenGL 3.3+/4.3 Core Profile).
				g_gl.BufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(staticIdx.size() * sizeof(u16)), staticIdx.data(), GL_STATIC_DRAW);
			}
			g_gl.EnableVertexAttribArray(0);
			g_gl.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, Position)));
			g_gl.EnableVertexAttribArray(1);
			g_gl.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, TextureCoordinates)));
			g_gl.EnableVertexAttribArray(2);
			g_gl.VertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, sizeof(V), reinterpret_cast<void*>(offsetof(V, TextureMaskCoordinates)));
			g_gl.EnableVertexAttribArray(3);
			g_gl.VertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(V), reinterpret_cast<void*>(offsetof(V, Color)));
		}
		g_gl.BindVertexArray(0);
		vboRingSlot = 0;

		glInitialized = true;
		return true;
	}

	void DesktopGlRender2DBackend::DestroyGL()
	{
		for (auto& [_, tex] : textures)
		{
			if (tex.mainTex) { GLuint id = tex.mainTex; glDeleteTextures(1, &id); }
			if (tex.cbCrTex) { GLuint id = tex.cbCrTex; glDeleteTextures(1, &id); }
		}
		textures.clear();
		if (videoTex) { GLuint id = videoTex; glDeleteTextures(1, &id); videoTex = 0; videoTexW = videoTexH = 0; }
		if (videoCbCrTex) { GLuint id = videoCbCrTex; glDeleteTextures(1, &id); videoCbCrTex = 0; }
		videoTexIsNv12 = false;
		if (ebo && g_gl.DeleteBuffers) { GLuint id = ebo; g_gl.DeleteBuffers(1, &id); ebo = 0; }
		if (vboRing[0] && g_gl.DeleteBuffers)
		{
			g_gl.DeleteBuffers(kVboRingSlots, vboRing);
			for (int i = 0; i < kVboRingSlots; ++i) { vboRing[i] = 0; vboSlotCap[i] = 0; }
		}
		if (vaoRing[0] && g_gl.DeleteVertexArrays)
		{
			g_gl.DeleteVertexArrays(kVboRingSlots, vaoRing);
			for (int i = 0; i < kVboRingSlots; ++i) vaoRing[i] = 0;
		}
		if (program && g_gl.DeleteProgram) { g_gl.DeleteProgram(program); program = 0; }
		glInitialized = false;
	}

	void DesktopGlRender2DBackend::SetViewport(i32 width, i32 height)
	{
		viewportWidth = std::max(1, width);
		viewportHeight = std::max(1, height);
	}

	static void DrawVideoFullscreenQuad(
		u32 program, u32 vao, u32 vbo, size_t& vboCap,
		i32 uViewProj, i32 uTex, i32 uCbCrTex, i32 uIsYCbCr, i32 uVideoBt709, i32 uVideoFullRange,
		i32 uHasMask, i32 uMaskIsYCbCr, i32 uDrawTextBorder, i32 uMultiplyBlend, i32 uClampBorderU, i32 uClampBorderV,
		const Render::Camera2D& camera, i32 width, i32 height, bool flipY,
		i32 yCbCrMode, bool bt709, bool fullRange, int scaling)
	{
		const float aspect = static_cast<float>(width) / static_cast<float>(height);
		float qw = 1920.0f, qh = 1080.0f;
		if (aspect > (1920.0f / 1080.0f))
			qh = 1920.0f / aspect;
		else
			qw = 1080.0f * aspect;
		const float fittedScale = std::max(1e-6f, std::min(camera.ProjectionSize.x / 1920.0f, camera.ProjectionSize.y / 1080.0f));
		if (scaling == 1) {
			const float coverScale = std::max(camera.ProjectionSize.x / qw, camera.ProjectionSize.y / qh) / fittedScale;
			qw *= coverScale;
			qh *= coverScale;
		} else if (scaling == 2) {
			qw = camera.ProjectionSize.x / fittedScale;
			qh = camera.ProjectionSize.y / fittedScale;
		}
		const float x0 = (1920.0f - qw) * 0.5f;
		const float y0 = (1080.0f - qh) * 0.5f;
		const float x1 = x0 + qw;
		const float y1 = y0 + qh;

		const float vTop = flipY ? 1.0f : 0.0f;
		const float vBot = flipY ? 0.0f : 1.0f;
		Render::Detail::SpriteQuadVertices quad {};
		quad.TopLeft.Position = vec2(x0, y0);
		quad.TopLeft.TextureCoordinates = vec2(0.0f, vTop);
		quad.TopLeft.Color = 0xFFFFFFFF;
		quad.TopRight.Position = vec2(x1, y0);
		quad.TopRight.TextureCoordinates = vec2(1.0f, vTop);
		quad.TopRight.Color = 0xFFFFFFFF;
		quad.BottomLeft.Position = vec2(x0, y1);
		quad.BottomLeft.TextureCoordinates = vec2(0.0f, vBot);
		quad.BottomLeft.Color = 0xFFFFFFFF;
		quad.BottomRight.Position = vec2(x1, y1);
		quad.BottomRight.TextureCoordinates = vec2(1.0f, vBot);
		quad.BottomRight.Color = 0xFFFFFFFF;

		glDisable(GL_BLEND);
		g_gl.UseProgram(program);
		g_gl.BindVertexArray(vao);
		g_gl.UniformMatrix4fv(uViewProj, 1, GL_FALSE, glm::value_ptr(camera.GetViewProjection()));
		g_gl.Uniform1i(uTex, 0);
		g_gl.Uniform1i(uCbCrTex, 1);
		g_gl.Uniform1i(uIsYCbCr, yCbCrMode);
		g_gl.Uniform1i(uVideoBt709, bt709 ? 1 : 0);
		g_gl.Uniform1i(uVideoFullRange, fullRange ? 1 : 0);
		g_gl.Uniform1i(uHasMask, 0);
		g_gl.Uniform1i(uMaskIsYCbCr, 0);
		g_gl.Uniform1i(uDrawTextBorder, 0);
		g_gl.Uniform1i(uMultiplyBlend, 0);
		g_gl.Uniform1i(uClampBorderU, 0);
		g_gl.Uniform1i(uClampBorderV, 0);

		g_gl.BindBuffer(GL_ARRAY_BUFFER, vbo);
		if (sizeof(quad) > vboCap)
		{
			vboCap = 65536u;
			g_gl.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vboCap), nullptr, GL_DYNAMIC_DRAW);
		}
		g_gl.BufferSubData(GL_ARRAY_BUFFER, 0, sizeof(quad), &quad);
		glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, nullptr);
		g_gl.BindVertexArray(0);
		g_gl.UseProgram(0);
	}

	void DesktopGlRender2DBackend::DrawVideoBackground(
		const Render::Camera2D& camera,
		const u8* bgraPixels,
		i32 width,
		i32 height,
		bool flipY,
		bool fresh, int scaling)
	{
		if (!glInitialized && !InitGL()) return;
		if (!bgraPixels || width <= 0 || height <= 0) return;

		if (g_gl.BindFramebuffer) g_gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
		if (g_gl.BindSampler) g_gl.BindSampler(0, 0);
		glViewport(0, 0, viewportWidth, viewportHeight);
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_CULL_FACE);
		glDisable(GL_SCISSOR_TEST);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);

		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
		glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
		glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
		g_gl.ActiveTexture(GL_TEXTURE0);
		if (!videoTex)
		{
			GLuint id = 0;
			glGenTextures(1, &id);
			videoTex = id;
			glBindTexture(GL_TEXTURE_2D, videoTex);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		}
		else
		{
			glBindTexture(GL_TEXTURE_2D, videoTex);
		}
		if (videoTexIsNv12 || videoTexW != width || videoTexH != height)
		{
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_BGRA, GL_UNSIGNED_BYTE, bgraPixels);
			videoTexW = width;
			videoTexH = height;
			videoTexIsNv12 = false;
		}
		else if (fresh)
		{
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_BGRA, GL_UNSIGNED_BYTE, bgraPixels);
		}

		vboRingSlot = (vboRingSlot + 1) % kVboRingSlots;
		DrawVideoFullscreenQuad(
			program, vaoRing[vboRingSlot], vboRing[vboRingSlot], vboSlotCap[vboRingSlot],
			uViewProj, uTex, uCbCrTex, uIsYCbCr, uVideoBt709, uVideoFullRange,
			uHasMask, uMaskIsYCbCr, uDrawTextBorder, uMultiplyBlend, uClampBorderU, uClampBorderV,
			camera, width, height, flipY, 0, true, false, scaling);
		g_gl.ActiveTexture(GL_TEXTURE0);
	}

	void DesktopGlRender2DBackend::DrawVideoBackgroundNv12(
		const Render::Camera2D& camera,
		const u8* nv12Bytes,
		i32 width,
		i32 height,
		bool bt709,
		bool fullRange,
		bool flipY,
		bool fresh, int scaling)
	{
		if (!glInitialized && !InitGL()) return;
		if (!nv12Bytes || width <= 0 || height <= 0) return;

		if (g_gl.BindFramebuffer) g_gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
		if (g_gl.BindSampler)
		{
			g_gl.BindSampler(0, 0);
			g_gl.BindSampler(1, 0);
		}
		glViewport(0, 0, viewportWidth, viewportHeight);
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_CULL_FACE);
		glDisable(GL_SCISSOR_TEST);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT);

		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
		glPixelStorei(GL_UNPACK_SKIP_PIXELS, 0);
		glPixelStorei(GL_UNPACK_SKIP_ROWS, 0);
		const i32 uvW = (width + 1) / 2;
		const i32 uvH = (height + 1) / 2;
		const u8* yPlane = nv12Bytes;
		const u8* uvPlane = nv12Bytes + static_cast<std::size_t>(width) * height;
		const bool reallocTex = (!videoTexIsNv12 || videoTexW != width || videoTexH != height);

		g_gl.ActiveTexture(GL_TEXTURE0);
		if (!videoTex)
		{
			GLuint id = 0; glGenTextures(1, &id); videoTex = id;
			glBindTexture(GL_TEXTURE_2D, videoTex);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		}
		else
		{
			glBindTexture(GL_TEXTURE_2D, videoTex);
		}
		if (reallocTex)
			glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, width, height, 0, GL_RED, GL_UNSIGNED_BYTE, yPlane);
		else if (fresh)
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RED, GL_UNSIGNED_BYTE, yPlane);

		g_gl.ActiveTexture(GL_TEXTURE1);
		if (!videoCbCrTex)
		{
			GLuint id = 0; glGenTextures(1, &id); videoCbCrTex = id;
			glBindTexture(GL_TEXTURE_2D, videoCbCrTex);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		}
		else
		{
			glBindTexture(GL_TEXTURE_2D, videoCbCrTex);
		}
		if (reallocTex)
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RG8, uvW, uvH, 0, GL_RG, GL_UNSIGNED_BYTE, uvPlane);
		else if (fresh)
			glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, uvW, uvH, GL_RG, GL_UNSIGNED_BYTE, uvPlane);

		videoTexW = width;
		videoTexH = height;
		videoTexIsNv12 = true;

		vboRingSlot = (vboRingSlot + 1) % kVboRingSlots;
		DrawVideoFullscreenQuad(
			program, vaoRing[vboRingSlot], vboRing[vboRingSlot], vboSlotCap[vboRingSlot],
			uViewProj, uTex, uCbCrTex, uIsYCbCr, uVideoBt709, uVideoFullRange,
			uHasMask, uMaskIsYCbCr, uDrawTextBorder, uMultiplyBlend, uClampBorderU, uClampBorderV,
			camera, width, height, flipY, 2, bt709, fullRange, scaling);
		g_gl.ActiveTexture(GL_TEXTURE0);
	}

	void DesktopGlRender2DBackend::UploadTexture(const Graphics::Tex& tex)
	{
		if (textures.find(&tex) != textures.end()) return;
		GlTexture entry;
		entry.size = tex.GetSize();
		if (tex.GetFormat() == Graphics::TextureFormat::RGTC2)
		{
			// RGTC2 is overloaded in the DIVA archives: a two-plane (Y + CbCr) pair for movie
			// surfaces, or a plain single-plane BC5 texture used as artwork/mask. Only the pair
			// may take the YCbCr sampler path - treating a lone BC5 plane as chroma either drops
			// the sprite completely or paints it with garbage rainbow chroma.
			if (DecodeRGTC2Planes(tex, entry.pendingYA, entry.pendingCbCr))
			{
				entry.isYCbCr = true;
				textures.emplace(&tex, std::move(entry));
				return;
			}
			if (DecodeBC5ToRGBA8(tex, entry.pendingRGBA))
			{
				entry.isYCbCr = false;
				textures.emplace(&tex, std::move(entry));
				return;
			}
			if (std::getenv("PV_TRACE_TEXTURES"))
				std::fprintf(stderr, "[2DTEX] RGTC2 decode failed (%dx%d)\n", entry.size.x, entry.size.y);
		}
		else if (DecodeTexToRGBA8(tex, entry.pendingRGBA))
		{
			entry.isYCbCr = false;
			textures.emplace(&tex, std::move(entry));
		}
		else if (std::getenv("PV_TRACE_TEXTURES"))
		{
			std::fprintf(stderr, "[2DTEX] unsupported format %d (%dx%d)\n",
				static_cast<int>(tex.GetFormat()), entry.size.x, entry.size.y);
		}
	}

	void DesktopGlRender2DBackend::FreeTexture(const Graphics::Tex* tex)
	{
		if (auto it = textures.find(tex); it != textures.end())
		{
			if (it->second.mainTex) { GLuint id = it->second.mainTex; glDeleteTextures(1, &id); }
			if (it->second.cbCrTex) { GLuint id = it->second.cbCrTex; glDeleteTextures(1, &id); }
			textures.erase(it);
		}
	}

	void DesktopGlRender2DBackend::UploadPendingToGL(GlTexture& entry)
	{
		if (entry.uploaded || !glInitialized) return;
		g_gl.ActiveTexture(GL_TEXTURE0);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		if (entry.isYCbCr)
		{
			GLuint ids[2] = {};
			glGenTextures(2, ids);
			entry.mainTex = ids[0];
			entry.cbCrTex = ids[1];
			glBindTexture(GL_TEXTURE_2D, entry.mainTex);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RG8, entry.pendingYA.width, entry.pendingYA.height, 0, GL_RG, GL_UNSIGNED_BYTE, entry.pendingYA.rg.data());
			glBindTexture(GL_TEXTURE_2D, entry.cbCrTex);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RG8, entry.pendingCbCr.width, entry.pendingCbCr.height, 0, GL_RG, GL_UNSIGNED_BYTE, entry.pendingCbCr.rg.data());
			std::vector<u8>().swap(entry.pendingYA.rg);
			std::vector<u8>().swap(entry.pendingCbCr.rg);
		}
		else
		{
			GLuint id = 0;
			glGenTextures(1, &id);
			entry.mainTex = id;
			glBindTexture(GL_TEXTURE_2D, entry.mainTex);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, entry.pendingRGBA.width, entry.pendingRGBA.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, entry.pendingRGBA.rgba.data());
			std::vector<u8>().swap(entry.pendingRGBA.rgba);
		}
		entry.samplerInit = false;
		entry.uploaded = true;
	}

	const DesktopGlRender2DBackend::GlTexture* DesktopGlRender2DBackend::GetOrUpload(const Graphics::Tex* tex)
	{
		if (!tex) return nullptr;
		auto it = textures.find(tex);
		if (it == textures.end())
		{
			UploadTexture(*tex);
			it = textures.find(tex);
			if (it == textures.end()) return nullptr;
		}
		if (!it->second.uploaded)
			UploadPendingToGL(it->second);
		return it->second.uploaded ? &it->second : nullptr;
	}

	void DesktopGlRender2DBackend::BindTexSampler(int unit, u32 texId, const GlTexture& entry, Graphics::TextureAddressMode addrU, Graphics::TextureAddressMode addrV, Graphics::TextureFilter filter, u32 boundTex[4])
	{
		const bool paramsDirty = !entry.samplerInit || entry.cachedAddrU != addrU || entry.cachedAddrV != addrV || entry.cachedFilter != filter;
		if (boundTex[unit] != texId || paramsDirty)
		{
			g_gl.ActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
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

	void DesktopGlRender2DBackend::SetBlendMode(Graphics::AetBlendMode mode)
	{
		glEnable(GL_BLEND);
		g_gl.BlendEquation(GL_FUNC_ADD);
		switch (mode)
		{
		case Graphics::AetBlendMode::Add:
			g_gl.BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
			break;
		case Graphics::AetBlendMode::Multiply:
			g_gl.BlendFuncSeparate(GL_DST_COLOR, GL_ZERO, GL_ZERO, GL_ONE);
			break;
		case Graphics::AetBlendMode::Screen:
			g_gl.BlendFuncSeparate(GL_ONE, GL_ONE_MINUS_SRC_COLOR, GL_ZERO, GL_ONE);
			break;
		case Graphics::AetBlendMode::LinearDodge:
			g_gl.BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE, GL_ZERO, GL_ONE);
			break;
		default:
			g_gl.BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
			break;
		}
	}

	void DesktopGlRender2DBackend::BeginFrame(const Render::Camera2D&, const Render::RenderTarget2D::RenderParam& param)
	{
		if (!glInitialized && !InitGL()) return;
		if (g_gl.BindFramebuffer) g_gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
		glViewport(0, 0, viewportWidth, viewportHeight);
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_CULL_FACE);
		glDisable(GL_SCISSOR_TEST);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		if (param.Clear)
		{
			glClearColor(param.ClearColor.r, param.ClearColor.g, param.ClearColor.b, param.ClearColor.a);
			glClear(GL_COLOR_BUFFER_BIT);
		}
		g_gl.UseProgram(program);
	}

	void DesktopGlRender2DBackend::DrawBatches(
		const Render::Camera2D& camera,
		const std::vector<Render::Detail::SpriteDrawCallBatch>& batches,
		const std::vector<Render::Detail::SpriteBatchItem>& items,
		const std::vector<Render::Detail::SpriteQuadVertices>& quadVertices,
		const std::vector<Render::Detail::SpriteVertex>& shapeVertices)
	{
		if (!glInitialized || batches.empty()) return;

		const size_t quadBytes = quadVertices.size() * sizeof(Render::Detail::SpriteQuadVertices);
		const size_t shapeBytes = shapeVertices.size() * sizeof(Render::Detail::SpriteVertex);
		const size_t totalBytes = quadBytes + shapeBytes;
		if (totalBytes == 0) return;

		vboRingSlot = (vboRingSlot + 1) % kVboRingSlots;
		g_gl.BindVertexArray(vaoRing[vboRingSlot]);
		g_gl.BindBuffer(GL_ARRAY_BUFFER, vboRing[vboRingSlot]);
		if (totalBytes > vboSlotCap[vboRingSlot])
		{
			vboSlotCap[vboRingSlot] = ((totalBytes + 65535u) / 65536u) * 65536u;
			g_gl.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vboSlotCap[vboRingSlot]), nullptr, GL_DYNAMIC_DRAW);
		}
		if (quadBytes > 0)
			g_gl.BufferSubData(GL_ARRAY_BUFFER, 0, static_cast<GLsizeiptr>(quadBytes), quadVertices.data());
		if (shapeBytes > 0)
			g_gl.BufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(quadBytes), static_cast<GLsizeiptr>(shapeBytes), shapeVertices.data());

		g_gl.UniformMatrix4fv(uViewProj, 1, GL_FALSE, glm::value_ptr(camera.GetViewProjection()));

		u32 boundTex[4] = { 0, 0, 0, 0 };
		bool hasBlend = false;
		Graphics::AetBlendMode lastBlend = Graphics::AetBlendMode::Normal;
		int lastDrawTextBorder = -1;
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
			if (!hasBlend || lastBlend != firstItem.BlendMode)
			{
				SetBlendMode(firstItem.BlendMode);
				g_gl.Uniform1i(uMultiplyBlend, firstItem.BlendMode == Graphics::AetBlendMode::Multiply ? 1 : firstItem.BlendMode == Graphics::AetBlendMode::Screen ? 2 : 0);
				lastBlend = firstItem.BlendMode;
				hasBlend = true;
			}
			const int drawTextBorder = firstItem.DrawTextBorder ? 1 : 0;
			if (lastDrawTextBorder != drawTextBorder)
			{
				g_gl.Uniform1i(uDrawTextBorder, drawTextBorder);
				lastDrawTextBorder = drawTextBorder;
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
				if (lastIsYCbCr != isYCbCr) { g_gl.Uniform1i(uIsYCbCr, isYCbCr); lastIsYCbCr = isYCbCr; }
				if (lastHasMask != 0) { g_gl.Uniform1i(uHasMask, 0); lastHasMask = 0; }
				if (lastClampU != clampU) { g_gl.Uniform1i(uClampBorderU, clampU); lastClampU = clampU; }
				if (lastClampV != clampV) { g_gl.Uniform1i(uClampBorderV, clampV); lastClampV = clampV; }

				for (u16 k = 0; k < batch.ItemCount; ++k)
				{
					const auto& item = items[batch.ItemIndex + k];
					const GLenum mode = (item.Primitive == Graphics::PrimitiveType::TriangleStrip) ? GL_TRIANGLE_STRIP : GL_TRIANGLES;
					glDrawArrays(mode, shapeBaseVert + static_cast<GLint>(item.ShapeVertexIndex), item.ShapeVertexCount);
				}
				continue;
			}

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
				if (lastIsYCbCr != isYCbCr) { g_gl.Uniform1i(uIsYCbCr, isYCbCr); lastIsYCbCr = isYCbCr; }
				if (lastClampU != clampU) { g_gl.Uniform1i(uClampBorderU, clampU); lastClampU = clampU; }
				if (lastClampV != clampV) { g_gl.Uniform1i(uClampBorderV, clampV); lastClampV = clampV; }
				if (drawTextBorder != 0 && lastTexSize != glTex->size)
				{
					g_gl.Uniform2f(uTexSize, static_cast<float>(glTex->size.x), static_cast<float>(glTex->size.y));
					lastTexSize = glTex->size;
				}

				if (item.MaskTexView && maskGl)
				{
					BindTexSampler(2, maskGl->mainTex, *maskGl, item.MaskTexView.AddressU, item.MaskTexView.AddressV, item.MaskTexView.Filter, boundTex);
					if (maskGl->isYCbCr)
						BindTexSampler(3, maskGl->cbCrTex, *maskGl, item.MaskTexView.AddressU, item.MaskTexView.AddressV, item.MaskTexView.Filter, boundTex);
					if (lastHasMask != 1) { g_gl.Uniform1i(uHasMask, 1); lastHasMask = 1; }
					const int maskYCbCr = maskGl->isYCbCr ? 1 : 0;
					if (lastMaskIsYCbCr != maskYCbCr) { g_gl.Uniform1i(uMaskIsYCbCr, maskYCbCr); lastMaskIsYCbCr = maskYCbCr; }
				}
				else if (lastHasMask != 0)
				{
					g_gl.Uniform1i(uHasMask, 0);
					lastHasMask = 0;
				}

				const uintptr_t idxByteOff = static_cast<uintptr_t>(batch.QuadIndex + k) * 6u * sizeof(u16);
				glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(run) * 6, GL_UNSIGNED_SHORT, reinterpret_cast<const void*>(idxByteOff));
				k += run;
			}
		}
	}

	void DesktopGlRender2DBackend::EndFrame(const Render::RenderTarget2D::RenderParam&)
	{
		g_gl.BindVertexArray(0);
		g_gl.UseProgram(0);
		g_gl.ActiveTexture(GL_TEXTURE0);
	}

	std::unique_ptr<u8[]> DesktopGlRender2DBackend::TakeScreenshot(ivec2& outResolution)
	{
		outResolution = ivec2(viewportWidth, viewportHeight);
		if (!glInitialized || viewportWidth <= 0 || viewportHeight <= 0)
			return nullptr;
		const std::size_t rowBytes = static_cast<std::size_t>(viewportWidth) * 4;
		auto flipped = std::make_unique<u8[]>(rowBytes * static_cast<std::size_t>(viewportHeight));
		std::vector<u8> raw(rowBytes * static_cast<std::size_t>(viewportHeight));
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		glReadPixels(0, 0, viewportWidth, viewportHeight, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
		for (i32 y = 0; y < viewportHeight; ++y)
			std::memcpy(flipped.get() + static_cast<std::size_t>(y) * rowBytes, &raw[static_cast<std::size_t>(viewportHeight - 1 - y) * rowBytes], rowBytes);
		return flipped;
	}
}
