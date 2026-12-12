#include "Diva3DRenderer.h"
#include "TextureDecode.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

// OpenGL 3.3 Core constants not in Windows' legacy <GL/gl.h>
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_MIRRORED_REPEAT
#define GL_MIRRORED_REPEAT 0x8370
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_TEXTURE_CUBE_MAP
#define GL_TEXTURE_CUBE_MAP 0x8513
#endif
#ifndef GL_TEXTURE_CUBE_MAP_POSITIVE_X
#define GL_TEXTURE_CUBE_MAP_POSITIVE_X 0x8515
#endif
#ifndef GL_TEXTURE_CUBE_MAP_SEAMLESS
#define GL_TEXTURE_CUBE_MAP_SEAMLESS 0x884F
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
#ifndef GL_RENDERBUFFER
#define GL_RENDERBUFFER 0x8D41
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_DEPTH_STENCIL_ATTACHMENT
#define GL_DEPTH_STENCIL_ATTACHMENT 0x821A
#endif
#ifndef GL_DEPTH24_STENCIL8
#define GL_DEPTH24_STENCIL8 0x88F0
#endif
#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
#ifndef GL_HALF_FLOAT
#define GL_HALF_FLOAT 0x140B
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef GL_COMPRESSED_RGB_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGB_S3TC_DXT1_EXT 0x83F0
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT1_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT1_EXT 0x83F1
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT3_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT3_EXT 0x83F2
#endif
#ifndef GL_COMPRESSED_RGBA_S3TC_DXT5_EXT
#define GL_COMPRESSED_RGBA_S3TC_DXT5_EXT 0x83F3
#endif
#ifndef GL_COMPRESSED_RED_RGTC1
#define GL_COMPRESSED_RED_RGTC1 0x8DBB
#endif
#ifndef GL_COMPRESSED_RG_RGTC2
#define GL_COMPRESSED_RG_RGTC2 0x8DBD
#endif
#ifndef GL_FUNC_ADD
#define GL_FUNC_ADD 0x8006
#endif
#ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif
#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif
#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL 0x813D
#endif
#ifndef GL_NUM_EXTENSIONS
#define GL_NUM_EXTENSIONS 0x821D
#endif
#ifndef GL_PRIMITIVE_RESTART
#define GL_PRIMITIVE_RESTART 0x8F9D
#endif

namespace Comfy::Diva3D
{
	namespace
	{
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
		using PFNGLUSEPROGRAMPROC = void(APIENTRY*)(GLuint);
		using PFNGLDELETEPROGRAMPROC = void(APIENTRY*)(GLuint);
		using PFNGLGETUNIFORMLOCATIONPROC = GLint(APIENTRY*)(GLuint, const char*);
		using PFNGLUNIFORM1IPROC = void(APIENTRY*)(GLint, GLint);
		using PFNGLUNIFORM1FPROC = void(APIENTRY*)(GLint, GLfloat);
		using PFNGLUNIFORM3FVPROC = void(APIENTRY*)(GLint, GLsizei, const GLfloat*);
		using PFNGLUNIFORM4FVPROC = void(APIENTRY*)(GLint, GLsizei, const GLfloat*);
		using PFNGLUNIFORMMATRIX4FVPROC = void(APIENTRY*)(GLint, GLsizei, GLboolean, const GLfloat*);
		using PFNGLGENVERTEXARRAYSPROC = void(APIENTRY*)(GLsizei, GLuint*);
		using PFNGLBINDVERTEXARRAYPROC = void(APIENTRY*)(GLuint);
		using PFNGLDELETEVERTEXARRAYSPROC = void(APIENTRY*)(GLsizei, const GLuint*);
		using PFNGLGENBUFFERSPROC = void(APIENTRY*)(GLsizei, GLuint*);
		using PFNGLBINDBUFFERPROC = void(APIENTRY*)(GLenum, GLuint);
		using PFNGLBUFFERDATAPROC = void(APIENTRY*)(GLenum, GLsizeiptr, const void*, GLenum);
		using PFNGLDELETEBUFFERSPROC = void(APIENTRY*)(GLsizei, const GLuint*);
		using PFNGLENABLEVERTEXATTRIBARRAYPROC = void(APIENTRY*)(GLuint);
		using PFNGLVERTEXATTRIBPOINTERPROC = void(APIENTRY*)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
		using PFNGLACTIVETEXTUREPROC = void(APIENTRY*)(GLenum);
		using PFNGLCOMPRESSEDTEXIMAGE2DPROC = void(APIENTRY*)(GLenum, GLint, GLenum, GLsizei, GLsizei, GLint, GLsizei, const void*);
		using PFNGLGENERATEMIPMAPPROC = void(APIENTRY*)(GLenum);
		using PFNGLGENFRAMEBUFFERSPROC = void(APIENTRY*)(GLsizei, GLuint*);
		using PFNGLBINDFRAMEBUFFERPROC = void(APIENTRY*)(GLenum, GLuint);
		using PFNGLDELETEFRAMEBUFFERSPROC = void(APIENTRY*)(GLsizei, const GLuint*);
		using PFNGLFRAMEBUFFERTEXTURE2DPROC = void(APIENTRY*)(GLenum, GLenum, GLenum, GLuint, GLint);
		using PFNGLGENRENDERBUFFERSPROC = void(APIENTRY*)(GLsizei, GLuint*);
		using PFNGLBINDRENDERBUFFERPROC = void(APIENTRY*)(GLenum, GLuint);
		using PFNGLRENDERBUFFERSTORAGEPROC = void(APIENTRY*)(GLenum, GLenum, GLsizei, GLsizei);
		using PFNGLFRAMEBUFFERRENDERBUFFERPROC = void(APIENTRY*)(GLenum, GLenum, GLenum, GLuint);
		using PFNGLDELETERENDERBUFFERSPROC = void(APIENTRY*)(GLsizei, const GLuint*);
		using PFNGLCHECKFRAMEBUFFERSTATUSPROC = GLenum(APIENTRY*)(GLenum);
		using PFNGLGETSTRINGIPROC = const GLubyte*(APIENTRY*)(GLenum, GLuint);
		using PFNGLPRIMITIVERESTARTINDEXPROC = void(APIENTRY*)(GLuint);

		struct GlApi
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
			PFNGLUSEPROGRAMPROC UseProgram = nullptr;
			PFNGLDELETEPROGRAMPROC DeleteProgram = nullptr;
			PFNGLGETUNIFORMLOCATIONPROC GetUniformLocation = nullptr;
			PFNGLUNIFORM1IPROC Uniform1i = nullptr;
			PFNGLUNIFORM1FPROC Uniform1f = nullptr;
			PFNGLUNIFORM3FVPROC Uniform3fv = nullptr;
			PFNGLUNIFORM4FVPROC Uniform4fv = nullptr;
			PFNGLUNIFORMMATRIX4FVPROC UniformMatrix4fv = nullptr;
			PFNGLGENVERTEXARRAYSPROC GenVertexArrays = nullptr;
			PFNGLBINDVERTEXARRAYPROC BindVertexArray = nullptr;
			PFNGLDELETEVERTEXARRAYSPROC DeleteVertexArrays = nullptr;
			PFNGLGENBUFFERSPROC GenBuffers = nullptr;
			PFNGLBINDBUFFERPROC BindBuffer = nullptr;
			PFNGLBUFFERDATAPROC BufferData = nullptr;
			PFNGLDELETEBUFFERSPROC DeleteBuffers = nullptr;
			PFNGLENABLEVERTEXATTRIBARRAYPROC EnableVertexAttribArray = nullptr;
			PFNGLVERTEXATTRIBPOINTERPROC VertexAttribPointer = nullptr;
			PFNGLACTIVETEXTUREPROC ActiveTexture = nullptr;
			PFNGLCOMPRESSEDTEXIMAGE2DPROC CompressedTexImage2D = nullptr;
			PFNGLGENERATEMIPMAPPROC GenerateMipmap = nullptr;
			PFNGLGENFRAMEBUFFERSPROC GenFramebuffers = nullptr;
			PFNGLBINDFRAMEBUFFERPROC BindFramebuffer = nullptr;
			PFNGLDELETEFRAMEBUFFERSPROC DeleteFramebuffers = nullptr;
			PFNGLFRAMEBUFFERTEXTURE2DPROC FramebufferTexture2D = nullptr;
			PFNGLGENRENDERBUFFERSPROC GenRenderbuffers = nullptr;
			PFNGLBINDRENDERBUFFERPROC BindRenderbuffer = nullptr;
			PFNGLRENDERBUFFERSTORAGEPROC RenderbufferStorage = nullptr;
			PFNGLFRAMEBUFFERRENDERBUFFERPROC FramebufferRenderbuffer = nullptr;
			PFNGLDELETERENDERBUFFERSPROC DeleteRenderbuffers = nullptr;
			PFNGLCHECKFRAMEBUFFERSTATUSPROC CheckFramebufferStatus = nullptr;
			PFNGLGETSTRINGIPROC GetStringi = nullptr;
			PFNGLPRIMITIVERESTARTINDEXPROC PrimitiveRestartIndex = nullptr;

			template<typename T>
			static bool Load(T& fn, const char* name)
			{
				fn = reinterpret_cast<T>(wglGetProcAddress(name));
				return fn != nullptr;
			}

			bool Init()
			{
				bool ok = true;
				ok &= Load(CreateShader, "glCreateShader");
				ok &= Load(ShaderSource, "glShaderSource");
				ok &= Load(CompileShader, "glCompileShader");
				ok &= Load(GetShaderiv, "glGetShaderiv");
				ok &= Load(GetShaderInfoLog, "glGetShaderInfoLog");
				ok &= Load(DeleteShader, "glDeleteShader");
				ok &= Load(CreateProgram, "glCreateProgram");
				ok &= Load(AttachShader, "glAttachShader");
				ok &= Load(LinkProgram, "glLinkProgram");
				ok &= Load(GetProgramiv, "glGetProgramiv");
				ok &= Load(GetProgramInfoLog, "glGetProgramInfoLog");
				ok &= Load(UseProgram, "glUseProgram");
				ok &= Load(DeleteProgram, "glDeleteProgram");
				ok &= Load(GetUniformLocation, "glGetUniformLocation");
				ok &= Load(Uniform1i, "glUniform1i");
				ok &= Load(Uniform1f, "glUniform1f");
				ok &= Load(Uniform3fv, "glUniform3fv");
				ok &= Load(Uniform4fv, "glUniform4fv");
				ok &= Load(UniformMatrix4fv, "glUniformMatrix4fv");
				ok &= Load(GenVertexArrays, "glGenVertexArrays");
				ok &= Load(BindVertexArray, "glBindVertexArray");
				ok &= Load(DeleteVertexArrays, "glDeleteVertexArrays");
				ok &= Load(GenBuffers, "glGenBuffers");
				ok &= Load(BindBuffer, "glBindBuffer");
				ok &= Load(BufferData, "glBufferData");
				ok &= Load(DeleteBuffers, "glDeleteBuffers");
				ok &= Load(EnableVertexAttribArray, "glEnableVertexAttribArray");
				ok &= Load(VertexAttribPointer, "glVertexAttribPointer");
				ok &= Load(ActiveTexture, "glActiveTexture");
				Load(CompressedTexImage2D, "glCompressedTexImage2D");
				Load(GenerateMipmap, "glGenerateMipmap");
				ok &= Load(GenFramebuffers, "glGenFramebuffers");
				ok &= Load(BindFramebuffer, "glBindFramebuffer");
				ok &= Load(DeleteFramebuffers, "glDeleteFramebuffers");
				ok &= Load(FramebufferTexture2D, "glFramebufferTexture2D");
				ok &= Load(GenRenderbuffers, "glGenRenderbuffers");
				ok &= Load(BindRenderbuffer, "glBindRenderbuffer");
				ok &= Load(RenderbufferStorage, "glRenderbufferStorage");
				ok &= Load(FramebufferRenderbuffer, "glFramebufferRenderbuffer");
				ok &= Load(DeleteRenderbuffers, "glDeleteRenderbuffers");
				ok &= Load(CheckFramebufferStatus, "glCheckFramebufferStatus");
				Load(GetStringi, "glGetStringi");
				Load(PrimitiveRestartIndex, "glPrimitiveRestartIndex");
				return ok;
			}
		};

		GlApi gl;

		struct DivaVertex
		{
			vec3 pos;
			vec3 normal;
			vec4 tangent;
			vec2 uv0;
			vec2 uv1;
			vec4 color;
			vec4 boneWeights;
			vec4 boneIndices;
		};

		// Future Tone / DivaGL-inspired unified PBR/Blinn/Skin/Hair/Cloth/Sky OpenGL 3.3 Core shaders
		constexpr const char* kMainVS = R"GLSL(
#version 330 core
layout(location = 0) in vec3 a_Pos;
layout(location = 1) in vec3 a_Normal;
layout(location = 2) in vec4 a_Tangent;
layout(location = 3) in vec2 a_UV0;
layout(location = 4) in vec2 a_UV1;
layout(location = 5) in vec4 a_Color;
layout(location = 6) in vec4 a_BoneWeights;
layout(location = 7) in vec4 a_BoneIndices;

uniform mat4 u_World;
uniform mat4 u_ViewProj;
uniform mat4 u_UVMat0;
uniform mat4 u_UVMat1;
uniform int u_UseSkinning;
uniform mat4 u_Joints[96];

out vec3 v_WorldPos;
out vec3 v_Normal;
out vec3 v_Tangent;
out vec3 v_Bitangent;
out vec2 v_UV0;
out vec2 v_UV1;
out vec4 v_Color;

void main() {
    vec4 pos = vec4(a_Pos, 1.0);
    vec3 nrm = a_Normal;
    vec3 tan = a_Tangent.xyz;

    if (u_UseSkinning != 0) {
        ivec4 idx = clamp(ivec4(a_BoneIndices + 0.5), ivec4(0), ivec4(95));
        vec4 w = a_BoneWeights;
        float wSum = w.x + w.y + w.z + w.w;
        if (wSum > 0.0001) {
            w /= wSum;
            mat4 skinM = u_Joints[idx.x] * w.x
                       + u_Joints[idx.y] * w.y
                       + u_Joints[idx.z] * w.z
                       + u_Joints[idx.w] * w.w;
            pos = skinM * pos;
            mat3 skinR = mat3(skinM);
            nrm = skinR * nrm;
            tan = skinR * tan;
        }
    }

    vec4 worldPos = u_World * pos;
    v_WorldPos = worldPos.xyz;
    gl_Position = u_ViewProj * worldPos;

    mat3 normMat = mat3(u_World);
    vec3 N = normalize(normMat * nrm);
    vec3 T = (length(tan) > 0.001) ? normalize(normMat * tan) : normalize(cross(abs(N.y) < 0.99 ? vec3(0,1,0) : vec3(1,0,0), N));
    T = normalize(T - dot(T, N) * N);
    float handed = (abs(a_Tangent.w) > 0.1) ? sign(a_Tangent.w) : 1.0;
    vec3 B = cross(N, T) * handed;

    v_Normal = N;
    v_Tangent = T;
    v_Bitangent = B;
    v_UV0 = (u_UVMat0 * vec4(a_UV0, 0.0, 1.0)).xy;
    v_UV1 = (u_UVMat1 * vec4(a_UV1, 0.0, 1.0)).xy;
    v_Color = a_Color;
}
)GLSL";

		constexpr const char* kMainFS = R"GLSL(
#version 330 core
in vec3 v_WorldPos;
in vec3 v_Normal;
in vec3 v_Tangent;
in vec3 v_Bitangent;
in vec2 v_UV0;
in vec2 v_UV1;
in vec4 v_Color;

uniform sampler2D u_DiffuseTex;
uniform sampler2D u_MaskTex;
uniform sampler2D u_NormalTex;
uniform sampler2D u_SpecularTex;
uniform sampler2D u_TransTex;

uniform int u_HasDiffuse;
uniform int u_HasMask;
uniform int u_HasNormal;
uniform int u_NormalIsBC5;
uniform int u_HasSpecular;
uniform int u_HasTrans;
uniform int u_ShaderMode; // 0=Stage/Blinn, 1=Skin, 2=Hair, 3=Cloth, 4=Sky, 5=Eye, 6=Water
uniform int u_PunchThrough;
uniform int u_UseVertexColor;
uniform int u_NoFog;
uniform int u_MaskBlendMode;
uniform int u_MaskUvIndex;

uniform vec4 u_DiffuseColor;
uniform vec4 u_AmbientColor;
uniform vec4 u_SpecularColor;
uniform vec4 u_EmissionColor;
uniform float u_Shininess;
uniform float u_Reflectivity;
uniform float u_BumpDepth;

uniform vec3 u_CameraPos;
uniform vec3 u_LightDir;
uniform vec3 u_LightDiffuse;
uniform vec3 u_LightAmbient;
uniform vec3 u_LightSpecular;
uniform vec3 u_SkyZenith;
uniform vec3 u_SkyHorizon;
uniform vec3 u_GroundBounce;
uniform float u_FogDensity;
uniform float u_FogStart;
uniform float u_FogEnd;
uniform vec3 u_FogColor;

out vec4 o_Color;

vec3 sampleHemisphereIBL(vec3 dir) {
    float h = clamp(dir.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 sky = mix(u_SkyHorizon, u_SkyZenith, pow(clamp(dir.y, 0.0, 1.0), 0.65));
    return mix(u_GroundBounce, sky, smoothstep(0.15, 0.85, h));
}

void main() {
    vec4 texCol = (u_HasDiffuse != 0) ? texture(u_DiffuseTex, v_UV0) : vec4(1.0);
    if (u_HasMask != 0) {
        vec2 muv = (u_MaskUvIndex == 0) ? v_UV0 : v_UV1;
        vec4 mCol = texture(u_MaskTex, muv);
        if (u_MaskBlendMode == 2) {
            texCol.rgb += mCol.rgb;
        } else if (u_MaskBlendMode == 1) {
            texCol.rgb = mix(texCol.rgb, mCol.rgb, mCol.a);
        } else {
            texCol.rgb *= mCol.rgb;
            texCol.a *= mCol.a;
        }
    }
    if (u_HasTrans != 0) {
        texCol.a *= texture(u_TransTex, v_UV0).r;
    }

    vec4 baseColor = texCol * u_DiffuseColor;
    if (u_UseVertexColor != 0) {
        baseColor *= v_Color;
    } else {
        baseColor.rgb *= mix(vec3(1.0), v_Color.rgb, 0.35);
    }

    if (u_PunchThrough != 0 && baseColor.a < 0.45) {
        discard;
    }
    if (baseColor.a < 0.005) {
        discard;
    }

    // Sky / pure emissive stage backdrop
    if (u_ShaderMode == 4) {
        vec3 skyOut = baseColor.rgb + u_EmissionColor.rgb * 0.6;
        o_Color = vec4(skyOut, baseColor.a);
        return;
    }

    // Reconstruct normal (handles BC5 RG, DXT5-NM WY, and standard RGB normal maps)
    vec3 N = normalize(v_Normal);
    if (!gl_FrontFacing) N = -N;
    if (u_HasNormal != 0) {
        vec4 ns = texture(u_NormalTex, v_UV0);
        vec2 nxy;
        if (u_NormalIsBC5 != 0) {
            nxy = ns.rg * 2.0 - 1.0;
        } else {
            // DIVA DXT5 normal maps store X in alpha(w) and Y in green(y), or RGB tangent normals
            bool isDxt5Nm = (abs(ns.r - ns.g) < 0.02 && ns.b < 0.08 && ns.a < 0.99);
            nxy = isDxt5Nm ? (ns.wy * 2.0 - 1.0) : (ns.rg * 2.0 - 1.0);
        }
        nxy *= clamp(u_BumpDepth, 0.25, 2.0);
        float nz = sqrt(max(0.04, 1.0 - dot(nxy, nxy)));
        vec3 T = normalize(v_Tangent);
        vec3 B = normalize(v_Bitangent);
        N = normalize(T * nxy.x + B * nxy.y + N * nz);
    }

    vec3 V = normalize(u_CameraPos - v_WorldPos);
    vec3 L = normalize(u_LightDir);
    vec3 H = normalize(L + V);

    float NdotL = dot(N, L);
    float NdotV = max(dot(N, V), 0.0);
    float NdotH = max(dot(N, H), 0.0);
    float fresnel = pow(1.0 - NdotV, 3.2);

    vec3 specMap = (u_HasSpecular != 0) ? texture(u_SpecularTex, v_UV0).rgb : vec3(1.0);
    float shin = clamp(u_Shininess, 4.0, 128.0);
    vec3 iblDiff = sampleHemisphereIBL(N);
    vec3 iblSpec = sampleHemisphereIBL(reflect(-V, N));

    vec3 lit = vec3(0.0);
    if (u_ShaderMode == 1) {
        // SKIN: Future Tone soft wrap-diffuse + warm subsurface scattering + gentle rim
        float wrap = clamp((NdotL + 0.42) / 1.42, 0.0, 1.0);
        float sssBand = pow(clamp(1.0 - abs(NdotL), 0.0, 1.0), 2.5) * 0.22;
        vec3 sssTint = vec3(1.0, 0.42, 0.34) * sssBand;
        vec3 diffTerm = u_LightDiffuse * (wrap * 0.85 + 0.15) + sssTint + (u_LightAmbient * 0.55 + iblDiff * 0.45);
        float specPow = pow(NdotH, 18.0) * 0.14;
        vec3 rim = u_SkyHorizon * fresnel * 0.18;
        lit = baseColor.rgb * diffTerm + u_LightSpecular * specPow * specMap + rim;
    } else if (u_ShaderMode == 2) {
        // HAIR: Future Tone dual-lobe anisotropic silk highlight + bright rim
        float wrap = clamp((NdotL + 0.30) / 1.30, 0.0, 1.0);
        vec3 diffTerm = u_LightDiffuse * wrap + (u_LightAmbient * 0.50 + iblDiff * 0.50);
        vec3 T = normalize(v_Tangent);
        float TdotH = dot(T, H);
        float sinTH = sqrt(max(0.0, 1.0 - TdotH * TdotH));
        float aniso1 = pow(sinTH, 36.0) * 0.45;
        float aniso2 = pow(sinTH, 10.0) * 0.18;
        vec3 hairSpec = u_LightSpecular * u_SpecularColor.rgb * specMap * (aniso1 + aniso2) * clamp(NdotL + 0.5, 0.0, 1.0);
        vec3 rim = mix(baseColor.rgb, vec3(1.0), 0.5) * fresnel * 0.35;
        lit = baseColor.rgb * diffTerm + hairSpec + rim;
    } else if (u_ShaderMode == 3) {
        // CLOTH: Crisp diffuse + fabric sheen + Fresnel rim + subtle specular
        float diff = clamp((NdotL + 0.22) / 1.22, 0.0, 1.0);
        vec3 diffTerm = u_LightDiffuse * diff + (u_LightAmbient * 0.55 + iblDiff * 0.45);
        float spec = pow(NdotH, max(12.0, shin * 0.6)) * 0.32;
        vec3 rim = u_SkyHorizon * fresnel * 0.26;
        lit = baseColor.rgb * diffTerm + u_LightSpecular * u_SpecularColor.rgb * specMap * spec + rim;
    } else if (u_ShaderMode == 5) {
        // EYEBALL / EYELENS: Bright anime eye catchlight + clean diffuse
        float diff = clamp((NdotL + 0.55) / 1.55, 0.0, 1.0);
        vec3 diffTerm = u_LightDiffuse * diff + u_LightAmbient * 0.75 + iblDiff * 0.35;
        float spec = pow(NdotH, 96.0) * 0.95;
        lit = baseColor.rgb * diffTerm + vec3(1.0) * spec;
    } else {
        // STAGE / BLINN / ITEM / WATER (Future Tone balanced diffuse + emission without whiteout)
        float diff = max(NdotL, 0.0);
        vec3 diffTerm = u_LightDiffuse * (diff * 0.62 + 0.14) + (u_LightAmbient * 0.35 + iblDiff * 0.22);
        // Material emission lifts shadowed areas up to fullbright pastel without blowing out lit surfaces to >2.5x white
        vec3 effLight = max(diffTerm, u_EmissionColor.rgb * 0.92);
        float spec = pow(NdotH, shin) * 0.30;
        vec3 envRefl = iblSpec * specMap * clamp(u_Reflectivity * 0.45 + fresnel * 0.15, 0.0, 0.6);
        lit = baseColor.rgb * effLight + u_LightSpecular * u_SpecularColor.rgb * specMap * spec + envRefl * 0.25;
    }

    // Add material emission gently for non-stage shaders (character glowing LEDs/accessories)
    if (u_ShaderMode != 0) {
        lit += u_EmissionColor.rgb * texCol.rgb * 0.35;
    }

    // Distance fog
    if (u_NoFog == 0 && u_FogDensity > 0.0001) {
        float dist = length(u_CameraPos - v_WorldPos);
        float f = clamp((dist - u_FogStart) / max(1.0, u_FogEnd - u_FogStart), 0.0, 1.0) * u_FogDensity;
        lit = mix(lit, u_FogColor, clamp(f, 0.0, 0.85));
    }

    o_Color = vec4(lit, baseColor.a);
}
)GLSL";

		constexpr const char* kFullscreenVS = R"GLSL(
#version 330 core
out vec2 v_UV;
void main() {
    vec2 pos = vec2((gl_VertexID == 1) ? 3.0 : -1.0, (gl_VertexID == 2) ? 3.0 : -1.0);
    v_UV = pos * 0.5 + 0.5;
    gl_Position = vec4(pos, 0.0, 1.0);
}
)GLSL";

		constexpr const char* kSkyBgFS = R"GLSL(
#version 330 core
in vec2 v_UV;
uniform vec3 u_SkyZenith;
uniform vec3 u_SkyHorizon;
uniform vec3 u_GroundBounce;
out vec4 o_Color;
void main() {
    vec3 col = mix(u_GroundBounce, u_SkyHorizon, smoothstep(0.0, 0.42, v_UV.y));
    col = mix(col, u_SkyZenith, smoothstep(0.38, 1.0, v_UV.y));
    o_Color = vec4(col, 1.0);
}
)GLSL";

		constexpr const char* kBloomBrightFS = R"GLSL(
#version 330 core
in vec2 v_UV;
uniform sampler2D u_SceneTex;
out vec4 o_Color;
void main() {
    vec3 c = texture(u_SceneTex, v_UV).rgb;
    float lum = dot(c, vec3(0.2126, 0.7152, 0.0722));
    float knee = smoothstep(0.88, 1.65, lum);
    o_Color = vec4(c * knee, 1.0);
}
)GLSL";

		constexpr const char* kBloomBlurFS = R"GLSL(
#version 330 core
in vec2 v_UV;
uniform sampler2D u_SrcTex;
uniform vec3 u_Direction; // xy = texel step
out vec4 o_Color;
void main() {
    const float w[5] = float[](0.227027, 0.1945946, 0.1216216, 0.054054, 0.016216);
    vec3 acc = texture(u_SrcTex, v_UV).rgb * w[0];
    for (int i = 1; i < 5; ++i) {
        vec2 off = u_Direction.xy * float(i);
        acc += texture(u_SrcTex, v_UV + off).rgb * w[i];
        acc += texture(u_SrcTex, v_UV - off).rgb * w[i];
    }
    o_Color = vec4(acc, 1.0);
}
)GLSL";

		constexpr const char* kTonemapFS = R"GLSL(
#version 330 core
in vec2 v_UV;
uniform sampler2D u_SceneTex;
uniform sampler2D u_BloomTex;
uniform float u_Exposure;
uniform float u_BloomIntensity;
out vec4 o_Color;
vec3 acesFilm(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}
void main() {
    vec3 hdr = texture(u_SceneTex, v_UV).rgb + texture(u_BloomTex, v_UV).rgb * u_BloomIntensity;
    vec3 mapped = acesFilm(hdr * u_Exposure);
    // Slight Future Tone vibrancy & clean gamma curve
    mapped = pow(mapped, vec3(1.0 / 1.12));
    o_Color = vec4(mapped, 1.0);
}
)GLSL";

		u32 CompileShader(GLenum type, const char* src, const char* label)
		{
			const u32 sh = gl.CreateShader(type);
			gl.ShaderSource(sh, 1, &src, nullptr);
			gl.CompileShader(sh);
			GLint ok = 0;
			gl.GetShaderiv(sh, GL_COMPILE_STATUS, &ok);
			if (!ok)
			{
				char log[1024] = {};
				gl.GetShaderInfoLog(sh, sizeof(log), nullptr, log);
				std::fprintf(stderr, "[Diva3D] Shader compile failed (%s): %s\n", label, log);
				gl.DeleteShader(sh);
				return 0;
			}
			return sh;
		}

		u32 LinkProgram(const char* vsSrc, const char* fsSrc, const char* label)
		{
			const u32 vs = CompileShader(GL_VERTEX_SHADER, vsSrc, label);
			const u32 fs = CompileShader(GL_FRAGMENT_SHADER, fsSrc, label);
			if (!vs || !fs)
			{
				if (vs) gl.DeleteShader(vs);
				if (fs) gl.DeleteShader(fs);
				return 0;
			}
			const u32 prog = gl.CreateProgram();
			gl.AttachShader(prog, vs);
			gl.AttachShader(prog, fs);
			gl.LinkProgram(prog);
			gl.DeleteShader(vs);
			gl.DeleteShader(fs);
			GLint ok = 0;
			gl.GetProgramiv(prog, GL_LINK_STATUS, &ok);
			if (!ok)
			{
				char log[1024] = {};
				gl.GetProgramInfoLog(prog, sizeof(log), nullptr, log);
				std::fprintf(stderr, "[Diva3D] Program link failed (%s): %s\n", label, log);
				gl.DeleteProgram(prog);
				return 0;
			}
			return prog;
		}

		GLenum BlendFactorToGL(Comfy::Graphics::BlendFactor f)
		{
			using BF = Comfy::Graphics::BlendFactor;
			switch (f)
			{
			case BF::Zero: return GL_ZERO;
			case BF::One: return GL_ONE;
			case BF::SrcColor: return GL_SRC_COLOR;
			case BF::InverseSrcColor: return GL_ONE_MINUS_SRC_COLOR;
			case BF::SrcAlpha: return GL_SRC_ALPHA;
			case BF::InverseSrcAlpha: return GL_ONE_MINUS_SRC_ALPHA;
			case BF::DstAlpha: return GL_DST_ALPHA;
			case BF::InverseDstAlpha: return GL_ONE_MINUS_DST_ALPHA;
			case BF::DstColor: return GL_DST_COLOR;
			case BF::InverseDstColor: return GL_ONE_MINUS_DST_COLOR;
			default: return GL_ONE;
			}
		}

		i32 ClassifyShaderMode(const std::string& sh, const std::string& matName, bool isCharacter)
		{
			if (sh == "SKIN") return 1;
			if (sh == "HAIR") return 2;
			if (sh == "CLOTH" || sh == "TIGHTS") return 3;
			if (sh == "SKY") return 4;
			if (sh == "EYEBALL" || sh == "EYELENS" || sh == "GLASEYE") return 5;
			if (sh == "WATER01" || sh == "WATER02") return 6;
			if (matName.find("sky") != std::string::npos || matName.find("SKY") != std::string::npos) return 4;
			if (isCharacter && sh == "ITEM") return 3;
			return 0;
		}
	}

	Diva3DRenderer::~Diva3DRenderer()
	{
		DestroyGL();
	}

	bool Diva3DRenderer::InitGL(i32 width, i32 height)
	{
		if (!gl.Init())
		{
			std::fprintf(stderr, "[Diva3D] Failed to load OpenGL 3.3 Core entry points.\n");
			return false;
		}
		fbWidth = std::max(1, width);
		fbHeight = std::max(1, height);

		if (const char* v = reinterpret_cast<const char*>(glGetString(GL_VERSION))) glVersionStr = v;
		if (const char* r = reinterpret_cast<const char*>(glGetString(GL_RENDERER))) glRendererStr = r;

		// Detect GPU texture compression extensions
		if (gl.GetStringi)
		{
			GLint extCount = 0;
			glGetIntegerv(GL_NUM_EXTENSIONS, &extCount);
			for (GLint i = 0; i < extCount; ++i)
			{
				const char* ext = reinterpret_cast<const char*>(gl.GetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
				if (!ext) continue;
				if (std::strstr(ext, "texture_compression_s3tc")) hasS3TC = true;
				if (std::strstr(ext, "texture_compression_rgtc")) hasRGTC = true;
			}
		}

		glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
		gl.GenVertexArrays(1, &quadVao);

		// 1x1 fallback white and flat normal textures
		const u8 whitePx[4] = { 255, 255, 255, 255 };
		glGenTextures(1, &whiteTex);
		glBindTexture(GL_TEXTURE_2D, whiteTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, whitePx);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

		const u8 normalPx[4] = { 128, 128, 255, 128 };
		glGenTextures(1, &flatNormalTex);
		glBindTexture(GL_TEXTURE_2D, flatNormalTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, normalPx);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

		if (!CreateShaders() || !CreateFramebuffers(fbWidth, fbHeight))
			return false;

		initialized = true;
		return true;
	}

	bool Diva3DRenderer::CreateShaders()
	{
		mainProgram = LinkProgram(kMainVS, kMainFS, "DivaMain");
		skyBgProgram = LinkProgram(kFullscreenVS, kSkyBgFS, "DivaSkyBg");
		bloomBrightProgram = LinkProgram(kFullscreenVS, kBloomBrightFS, "DivaBloomBright");
		bloomBlurProgram = LinkProgram(kFullscreenVS, kBloomBlurFS, "DivaBloomBlur");
		tonemapProgram = LinkProgram(kFullscreenVS, kTonemapFS, "DivaTonemap");
		return mainProgram && skyBgProgram && bloomBrightProgram && bloomBlurProgram && tonemapProgram;
	}

	bool Diva3DRenderer::CreateFramebuffers(i32 w, i32 h)
	{
		DestroyFramebuffers();
		fbWidth = std::max(1, w);
		fbHeight = std::max(1, h);

		gl.GenFramebuffers(1, &hdrFbo);
		gl.BindFramebuffer(GL_FRAMEBUFFER, hdrFbo);

		glGenTextures(1, &hdrColorTex);
		glBindTexture(GL_TEXTURE_2D, hdrColorTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, fbWidth, fbHeight, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, hdrColorTex, 0);

		gl.GenRenderbuffers(1, &hdrDepthRbo);
		gl.BindRenderbuffer(GL_RENDERBUFFER, hdrDepthRbo);
		gl.RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, fbWidth, fbHeight);
		gl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, hdrDepthRbo);

		if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
		{
			std::fprintf(stderr, "[Diva3D] HDR FBO incomplete!\n");
			gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
			return false;
		}

		bloomW = std::max(1, fbWidth / 2);
		bloomH = std::max(1, fbHeight / 2);
		gl.GenFramebuffers(2, bloomFbo);
		glGenTextures(2, bloomTex);
		for (int i = 0; i < 2; ++i)
		{
			gl.BindFramebuffer(GL_FRAMEBUFFER, bloomFbo[i]);
			glBindTexture(GL_TEXTURE_2D, bloomTex[i]);
			glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, bloomW, bloomH, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
			gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, bloomTex[i], 0);
		}
		gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
		return true;
	}

	void Diva3DRenderer::DestroyFramebuffers()
	{
		if (hdrFbo) { gl.DeleteFramebuffers(1, &hdrFbo); hdrFbo = 0; }
		if (hdrColorTex) { glDeleteTextures(1, &hdrColorTex); hdrColorTex = 0; }
		if (hdrDepthRbo) { gl.DeleteRenderbuffers(1, &hdrDepthRbo); hdrDepthRbo = 0; }
		if (bloomFbo[0] || bloomFbo[1]) { gl.DeleteFramebuffers(2, bloomFbo); bloomFbo[0] = bloomFbo[1] = 0; }
		if (bloomTex[0] || bloomTex[1]) { glDeleteTextures(2, bloomTex); bloomTex[0] = bloomTex[1] = 0; }
	}

	void Diva3DRenderer::Resize(i32 width, i32 height)
	{
		if (!initialized || width <= 0 || height <= 0) return;
		if (width == fbWidth && height == fbHeight) return;
		CreateFramebuffers(width, height);
	}

	void Diva3DRenderer::DestroyGL()
	{
		if (!initialized) return;
		DestroyFramebuffers();
		if (mainProgram) { gl.DeleteProgram(mainProgram); mainProgram = 0; }
		if (skyBgProgram) { gl.DeleteProgram(skyBgProgram); skyBgProgram = 0; }
		if (bloomBrightProgram) { gl.DeleteProgram(bloomBrightProgram); bloomBrightProgram = 0; }
		if (bloomBlurProgram) { gl.DeleteProgram(bloomBlurProgram); bloomBlurProgram = 0; }
		if (tonemapProgram) { gl.DeleteProgram(tonemapProgram); tonemapProgram = 0; }
		if (quadVao) { gl.DeleteVertexArrays(1, &quadVao); quadVao = 0; }
		if (whiteTex) { glDeleteTextures(1, &whiteTex); whiteTex = 0; }
		if (flatNormalTex) { glDeleteTextures(1, &flatNormalTex); flatNormalTex = 0; }
		globalTexById.clear();
		globalTexIsBC5.clear();
		initialized = false;
	}

	u32 Diva3DRenderer::UploadTexture(const Comfy::Graphics::Tex& tex, bool& outIsBC5)
	{
		outIsBC5 = false;
		if (tex.MipMapsArray.empty() || tex.MipMapsArray.front().empty())
			return 0;

		const bool isCube = (tex.MipMapsArray.size() == 6);
		const GLenum bindTarget = isCube ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D;

		u32 glTex = 0;
		glGenTextures(1, &glTex);
		glBindTexture(bindTarget, glTex);

		using TF = Comfy::Graphics::TextureFormat;
		const auto& baseMip = tex.MipMapsArray.front().front();
		const TF fmt = baseMip.Format;
		outIsBC5 = (fmt == TF::RGTC2);

		GLenum compFmt = 0;
		if (hasS3TC && gl.CompressedTexImage2D)
		{
			if (fmt == TF::DXT1) compFmt = GL_COMPRESSED_RGB_S3TC_DXT1_EXT;
			else if (fmt == TF::DXT1a) compFmt = GL_COMPRESSED_RGBA_S3TC_DXT1_EXT;
			else if (fmt == TF::DXT3) compFmt = GL_COMPRESSED_RGBA_S3TC_DXT3_EXT;
			else if (fmt == TF::DXT5) compFmt = GL_COMPRESSED_RGBA_S3TC_DXT5_EXT;
		}
		if (hasRGTC && gl.CompressedTexImage2D)
		{
			if (fmt == TF::RGTC1) compFmt = GL_COMPRESSED_RED_RGTC1;
			else if (fmt == TF::RGTC2) compFmt = GL_COMPRESSED_RG_RGTC2;
		}

		const size_t faceCount = isCube ? 6 : 1;
		size_t uploadedMips = 0;
		for (size_t face = 0; face < faceCount; ++face)
		{
			const GLenum target = isCube
				? static_cast<GLenum>(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face)
				: GL_TEXTURE_2D;
			const auto& mips = tex.MipMapsArray[face];
			uploadedMips = std::max(uploadedMips, mips.size());
			for (size_t level = 0; level < mips.size(); ++level)
			{
				const auto& mip = mips[level];
				if (!mip.Data || mip.Size.x <= 0 || mip.Size.y <= 0) continue;
				if (compFmt != 0)
				{
					gl.CompressedTexImage2D(target, static_cast<GLint>(level), compFmt,
						mip.Size.x, mip.Size.y, 0, static_cast<GLsizei>(mip.DataSize), mip.Data.get());
				}
				else
				{
					std::vector<u8> rgba;
					if (fmt == TF::RGBA8 && mip.DataSize >= static_cast<u32>(mip.Size.x * mip.Size.y * 4))
					{
						glTexImage2D(target, static_cast<GLint>(level), GL_RGBA8,
							mip.Size.x, mip.Size.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, mip.Data.get());
					}
					else if (fmt == TF::RGB8 && mip.DataSize >= static_cast<u32>(mip.Size.x * mip.Size.y * 3))
					{
						glTexImage2D(target, static_cast<GLint>(level), GL_RGB8,
							mip.Size.x, mip.Size.y, 0, GL_RGB, GL_UNSIGNED_BYTE, mip.Data.get());
					}
					else if (Comfy::PortableDsc::DecodeDXTToRGBA8(fmt, mip.Data.get(), mip.DataSize, mip.Size.x, mip.Size.y, rgba))
					{
						glTexImage2D(target, static_cast<GLint>(level), GL_RGBA8,
							mip.Size.x, mip.Size.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
					}
					else if (fmt == TF::RGTC2)
					{
						std::vector<u8> rg;
						if (Comfy::PortableDsc::DecodeBC5ToRG8(mip.Data.get(), mip.DataSize, mip.Size.x, mip.Size.y, rg))
						{
							rgba.resize(static_cast<size_t>(mip.Size.x) * mip.Size.y * 4);
							for (size_t k = 0; k < static_cast<size_t>(mip.Size.x) * mip.Size.y; ++k)
							{
								rgba[k * 4 + 0] = rg[k * 2 + 0];
								rgba[k * 4 + 1] = rg[k * 2 + 1];
								rgba[k * 4 + 2] = 255;
								rgba[k * 4 + 3] = 255;
							}
							glTexImage2D(target, static_cast<GLint>(level), GL_RGBA8,
								mip.Size.x, mip.Size.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
						}
					}
					else if (fmt == TF::RGTC1)
					{
						std::vector<u8> r;
						if (Comfy::PortableDsc::DecodeBC4ToR8(mip.Data.get(), mip.DataSize, mip.Size.x, mip.Size.y, r))
						{
							rgba.resize(static_cast<size_t>(mip.Size.x) * mip.Size.y * 4);
							for (size_t k = 0; k < static_cast<size_t>(mip.Size.x) * mip.Size.y; ++k)
							{
								rgba[k * 4 + 0] = r[k];
								rgba[k * 4 + 1] = r[k];
								rgba[k * 4 + 2] = r[k];
								rgba[k * 4 + 3] = 255;
							}
							glTexImage2D(target, static_cast<GLint>(level), GL_RGBA8,
								mip.Size.x, mip.Size.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
						}
					}
				}
			}
		}

		if (uploadedMips <= 1 && gl.GenerateMipmap)
			gl.GenerateMipmap(bindTarget);
		else if (uploadedMips > 1)
			glTexParameteri(bindTarget, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(uploadedMips - 1));

		glTexParameteri(bindTarget, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
		glTexParameteri(bindTarget, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(bindTarget, GL_TEXTURE_WRAP_S, isCube ? GL_CLAMP_TO_EDGE : GL_REPEAT);
		glTexParameteri(bindTarget, GL_TEXTURE_WRAP_T, isCube ? GL_CLAMP_TO_EDGE : GL_REPEAT);
		return glTex;
	}

	std::shared_ptr<GpuObjSet> Diva3DRenderer::UploadObjSet(const Comfy::Graphics::ObjSet& objSet, bool isCharacter)
	{
		auto gpu = std::make_shared<GpuObjSet>();
		gpu->name = objSet.Name;

		// 1. Upload all textures in TexSet and map TexID -> GLuint
		std::unordered_map<u32, bool> localIsBC5;
		if (objSet.TexSet)
		{
			const size_t texCount = objSet.TexSet->Textures.size();
			for (size_t i = 0; i < texCount; ++i)
			{
				const auto& tex = objSet.TexSet->Textures[i];
				if (!tex) continue;
				bool isBC5 = false;
				const u32 glTex = UploadTexture(*tex, isBC5);
				if (!glTex) continue;
				gpu->ownedTextures.push_back(glTex);
				if (i < objSet.TextureIDs.size())
				{
					const u32 tid = static_cast<u32>(objSet.TextureIDs[i]);
					gpu->texById[tid] = glTex;
					localIsBC5[tid] = isBC5;
					globalTexById[tid] = glTex;
					globalTexIsBC5[tid] = isBC5;
				}
			}
		}

		auto lookupTex = [&](u32 tid, bool& outBC5) -> u32 {
			if (tid == 0 || tid == 0xFFFFFFFFu) return 0;
			if (auto it = gpu->texById.find(tid); it != gpu->texById.end())
			{
				outBC5 = localIsBC5[tid];
				return it->second;
			}
			if (auto it = globalTexById.find(tid); it != globalTexById.end())
			{
				outBC5 = globalTexIsBC5[tid];
				return it->second;
			}
			return 0;
		};

		// 2. Upload all Objects, Materials, Meshes, and SubMeshes
		gpu->objects.reserve(objSet.Objects.size());
		for (const auto& srcObj : objSet.Objects)
		{
			GpuObj gobj {};
			gobj.name = srcObj.Name;
			gobj.isSkinned = srcObj.Skeleton.has_value() && !srcObj.Skeleton->Bones.empty();

			// Materials
			gobj.materials.reserve(srcObj.Materials.size());
			for (const auto& sm : srcObj.Materials)
			{
				GpuMaterial gm {};
				size_t nameLen = 0;
				while (nameLen < sm.Name.size() && sm.Name[nameLen] != '\0') ++nameLen;
				gm.name.assign(sm.Name.data(), nameLen);
				size_t shLen = 0;
				while (shLen < sm.ShaderType.size() && sm.ShaderType[shLen] != '\0') ++shLen;
				gm.shaderType.assign(sm.ShaderType.data(), shLen);
				gm.shaderMode = ClassifyShaderMode(gm.shaderType, gm.name, isCharacter);

				gm.doubleSided = sm.BlendFlags.DoubleSided != 0;
				gm.punchThrough = sm.BlendFlags.PunchThrough != 0;
				gm.noFog = sm.BlendFlags.NoFog != 0;
				gm.useVertexColor = (sm.ShaderFlags.ColorSourceType == Comfy::Graphics::ColorSourceType::VertexColor);

				gm.diffuseColor = vec4(sm.Color.Diffuse, sm.Color.Transparency);
				if (glm::length(sm.Color.Diffuse) < 0.001f && sm.Color.Transparency <= 0.001f)
					gm.diffuseColor = vec4(1.0f);
				if (gm.diffuseColor.a <= 0.001f) gm.diffuseColor.a = 1.0f;
				gm.ambientColor = sm.Color.Ambient;
				gm.specularColor = vec4(sm.Color.Specular, 1.0f);
				gm.emissionColor = sm.Color.Emission;
				gm.shininess = (sm.Color.Shininess > 1.0f) ? sm.Color.Shininess : 24.0f;
				gm.reflectivity = sm.Color.Reflectivity;
				gm.bumpDepth = (sm.BumpDepth > 0.01f) ? sm.BumpDepth : 1.0f;

				gm.transparent = !sm.BlendFlags.ForceOpaque && !gm.punchThrough && (gm.shaderMode != 1) &&
					((sm.BlendFlags.AlphaTexture != 0) || (sm.BlendFlags.AlphaMaterial != 0) || (gm.diffuseColor.a < 0.99f));
				gm.additive = (sm.BlendFlags.DstBlendFactor == Comfy::Graphics::BlendFactor::One);

				for (const auto& td : sm.Textures)
				{
					const u32 tid = static_cast<u32>(td.TextureID.ID);
					if (tid == 0 || tid == 0xFFFFFFFFu) continue;
					bool isBC5 = false;
					const u32 glTex = lookupTex(tid, isBC5);
					if (!glTex) continue;

					using MTT = Comfy::Graphics::MaterialTextureType;
					if (td.TextureFlags.Type == MTT::ColorMap)
					{
						if (gm.diffuseTex == 0)
						{
							gm.diffuseTex = glTex;
							gm.uvMat0 = glm::transpose(td.TextureCoordinateMatrix);
						}
						else if (gm.maskTex == 0)
						{
							gm.maskTex = glTex;
							gm.maskUvIndex = (td.TextureFlags.UVIndex == Comfy::Graphics::MaterialTextureUVIndex::Index_0) ? 0 : 1;
							gm.maskBlendMode = td.SamplerFlags.Blend;
							gm.uvMat1 = glm::transpose(td.TextureCoordinateMatrix);
						}
					}
					else if (td.TextureFlags.Type == MTT::NormalMap && gm.normalTex == 0)
					{
						gm.normalTex = glTex;
						gm.normalIsBC5 = isBC5;
					}
					else if (td.TextureFlags.Type == MTT::SpecularMap && gm.specularTex == 0)
					{
						gm.specularTex = glTex;
					}
					else if (td.TextureFlags.Type == MTT::TransparencyMap && gm.transparencyTex == 0)
					{
						gm.transparencyTex = glTex;
						gm.transparent = true;
					}
					else if (td.TextureFlags.Type == MTT::EnvironmentMapCube && gm.envCubeTex == 0)
					{
						gm.envCubeTex = glTex;
					}
				}
				gobj.materials.push_back(std::move(gm));
			}

			// Meshes
			gobj.meshes.reserve(srcObj.Meshes.size());
			for (const auto& sm : srcObj.Meshes)
			{
				const size_t vCount = sm.VertexData.Positions.size();
				if (vCount == 0) continue;

				GpuMesh gm {};
				size_t mLen = 0;
				while (mLen < sm.Name.size() && sm.Name[mLen] != '\0') ++mLen;
				gm.name.assign(sm.Name.data(), mLen);

				const bool hasWeights = sm.VertexData.BoneWeights.size() == vCount &&
					sm.VertexData.BoneIndices.size() == vCount;
				gm.hasSkinning = gobj.isSkinned && hasWeights;

				// Detect whether VertexData.BoneIndices are stored as multiples of 3 (classic FT 3x4 row indices!)
				bool allMultOf3 = gm.hasSkinning;
				f32 maxRawIdx = 0.0f;
				if (gm.hasSkinning)
				{
					for (size_t v = 0; v < vCount; ++v)
					{
						const vec4 bi = sm.VertexData.BoneIndices[v];
						for (int c = 0; c < 4; ++c)
						{
							if (bi[c] < 0.0f) continue;
							maxRawIdx = std::max(maxRawIdx, bi[c]);
							const int iv = static_cast<int>(std::round(bi[c]));
							if (iv % 3 != 0) allMultOf3 = false;
						}
					}
				}
				size_t maxSubBones = 0;
				for (const auto& sub : sm.SubMeshes) maxSubBones = std::max(maxSubBones, sub.BoneIndices.size());
				gm.boneIndicesDiv3 = gm.hasSkinning && allMultOf3 && (maxRawIdx >= static_cast<f32>(std::max<size_t>(1, maxSubBones)) || maxRawIdx >= 3.0f);

				std::vector<DivaVertex> verts(vCount);
				for (size_t v = 0; v < vCount; ++v)
				{
					auto& dv = verts[v];
					dv.pos = sm.VertexData.Positions[v];
					dv.normal = (v < sm.VertexData.Normals.size()) ? sm.VertexData.Normals[v] : vec3(0.0f, 1.0f, 0.0f);
					dv.tangent = (v < sm.VertexData.Tangents.size()) ? sm.VertexData.Tangents[v] : vec4(1.0f, 0.0f, 0.0f, 1.0f);
					dv.uv0 = (v < sm.VertexData.TextureCoordinates[0].size()) ? sm.VertexData.TextureCoordinates[0][v] : vec2(0.0f);
					dv.uv1 = (v < sm.VertexData.TextureCoordinates[1].size()) ? sm.VertexData.TextureCoordinates[1][v] : dv.uv0;
					dv.color = (v < sm.VertexData.Colors[0].size()) ? sm.VertexData.Colors[0][v] : vec4(1.0f);
					if (gm.hasSkinning)
					{
						vec4 bw = sm.VertexData.BoneWeights[v];
						vec4 bi = sm.VertexData.BoneIndices[v];
						for (int c = 0; c < 4; ++c)
						{
							if (bi[c] < 0.0f || bw[c] <= 0.0f) { bi[c] = 0.0f; bw[c] = 0.0f; }
							else if (gm.boneIndicesDiv3) bi[c] = std::floor(bi[c] / 3.0f + 0.1f);
						}
						dv.boneWeights = bw;
						dv.boneIndices = bi;
					}
					else
					{
						dv.boneWeights = vec4(1.0f, 0.0f, 0.0f, 0.0f);
						dv.boneIndices = vec4(0.0f);
					}
				}

				gl.GenVertexArrays(1, &gm.vao);
				gl.BindVertexArray(gm.vao);
				gl.GenBuffers(1, &gm.vbo);
				gl.BindBuffer(GL_ARRAY_BUFFER, gm.vbo);
				gl.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(DivaVertex)), verts.data(), GL_STATIC_DRAW);

				const GLsizei stride = sizeof(DivaVertex);
				gl.EnableVertexAttribArray(0);
				gl.VertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(DivaVertex, pos)));
				gl.EnableVertexAttribArray(1);
				gl.VertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(DivaVertex, normal)));
				gl.EnableVertexAttribArray(2);
				gl.VertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(DivaVertex, tangent)));
				gl.EnableVertexAttribArray(3);
				gl.VertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(DivaVertex, uv0)));
				gl.EnableVertexAttribArray(4);
				gl.VertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(DivaVertex, uv1)));
				gl.EnableVertexAttribArray(5);
				gl.VertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(DivaVertex, color)));
				gl.EnableVertexAttribArray(6);
				gl.VertexAttribPointer(6, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(DivaVertex, boneWeights)));
				gl.EnableVertexAttribArray(7);
				gl.VertexAttribPointer(7, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(DivaVertex, boneIndices)));
				gl.BindVertexArray(0);

				// SubMeshes
				gm.subMeshes.reserve(sm.SubMeshes.size());
				for (const auto& ssub : sm.SubMeshes)
				{
					const size_t ic = ssub.GetIndexCount();
					if (ic == 0) continue;
					GpuSubMesh gsub {};
					gsub.materialIndex = ssub.MaterialIndex;
					gsub.indexCount = static_cast<u32>(ic);
					gsub.boneIndices = ssub.BoneIndices;
					gsub.hasSkinning = gm.hasSkinning;
					gsub.center = ssub.BoundingSphere.Center;
					gsub.transparent = ssub.Flags.Transparent != 0;
					if (ssub.MaterialIndex < gobj.materials.size())
					{
						if (gobj.materials[ssub.MaterialIndex].shaderMode == 1)
							gsub.transparent = false;
						else if (gobj.materials[ssub.MaterialIndex].transparent)
							gsub.transparent = true;
					}

					using PT = Comfy::Graphics::PrimitiveType;
					gsub.glPrimitive = (ssub.Primitive == PT::TriangleStrip) ? GL_TRIANGLE_STRIP
						: (ssub.Primitive == PT::TriangleFan) ? GL_TRIANGLE_FAN : GL_TRIANGLES;

					using IF = Comfy::Graphics::IndexFormat;
					const auto ifmt = ssub.GetIndexFormat();
					gsub.glIndexType = (ifmt == IF::U8) ? GL_UNSIGNED_BYTE
						: (ifmt == IF::U32) ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT;

					gl.GenBuffers(1, &gsub.ebo);
					gl.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, gsub.ebo);
					gl.BufferData(GL_ELEMENT_ARRAY_BUFFER, static_cast<GLsizeiptr>(ssub.GetRawIndicesByteSize()),
						ssub.GetRawIndices(), GL_STATIC_DRAW);
					gl.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);

					gm.subMeshes.push_back(std::move(gsub));
				}
				gobj.meshes.push_back(std::move(gm));
			}
			gpu->objects.push_back(std::move(gobj));
		}

		return gpu;
	}

	void Diva3DRenderer::FreeObjSet(GpuObjSet& gpuSet)
	{
		for (auto& obj : gpuSet.objects)
		{
			for (auto& m : obj.meshes)
			{
				for (auto& s : m.subMeshes)
					if (s.ebo) gl.DeleteBuffers(1, &s.ebo);
				if (m.vbo) gl.DeleteBuffers(1, &m.vbo);
				if (m.vao) gl.DeleteVertexArrays(1, &m.vao);
			}
		}
		if (!gpuSet.ownedTextures.empty())
			glDeleteTextures(static_cast<GLsizei>(gpuSet.ownedTextures.size()), gpuSet.ownedTextures.data());
		gpuSet.objects.clear();
		gpuSet.ownedTextures.clear();
		gpuSet.texById.clear();
	}

	void Diva3DRenderer::BeginFrame(const CameraState& camera, const SceneLighting& lighting)
	{
		curCam = camera;
		curLight = lighting;
		const f32 aspect = static_cast<f32>(fbWidth) / static_cast<f32>(std::max(1, fbHeight));
		curView = glm::lookAt(camera.eye, camera.target, camera.up);
		curProj = glm::perspective(camera.verticalFovRad, aspect, camera.nearPlane, camera.farPlane);
		curViewProj = curProj * curView;
		transparentQueue.clear();

		gl.BindFramebuffer(GL_FRAMEBUFFER, hdrFbo);
		glViewport(0, 0, fbWidth, fbHeight);
		glClearColor(lighting.skyHorizon.r, lighting.skyHorizon.g, lighting.skyHorizon.b, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

		// Draw vibrant gradient sky backdrop before 3D geometry
		glDisable(GL_DEPTH_TEST);
		glDepthMask(GL_FALSE);
		glDisable(GL_CULL_FACE);
		glDisable(GL_BLEND);
		gl.UseProgram(skyBgProgram);
		gl.Uniform3fv(gl.GetUniformLocation(skyBgProgram, "u_SkyZenith"), 1, &lighting.skyZenith.x);
		gl.Uniform3fv(gl.GetUniformLocation(skyBgProgram, "u_SkyHorizon"), 1, &lighting.skyHorizon.x);
		gl.Uniform3fv(gl.GetUniformLocation(skyBgProgram, "u_GroundBounce"), 1, &lighting.groundBounce.x);
		gl.BindVertexArray(quadVao);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		gl.BindVertexArray(0);

		glEnable(GL_DEPTH_TEST);
		glDepthFunc(GL_LEQUAL);
		glDepthMask(GL_TRUE);
	}

	void Diva3DRenderer::DrawSubMeshImmediate(
		const GpuMesh& mesh,
		const GpuSubMesh& sub,
		const GpuMaterial& mat,
		const mat4& world,
		bool isCharacter,
		const std::vector<mat4>* skinPalette)
	{
		gl.UseProgram(mainProgram);
		gl.UniformMatrix4fv(gl.GetUniformLocation(mainProgram, "u_World"), 1, GL_FALSE, &world[0][0]);
		gl.UniformMatrix4fv(gl.GetUniformLocation(mainProgram, "u_ViewProj"), 1, GL_FALSE, &curViewProj[0][0]);
		gl.UniformMatrix4fv(gl.GetUniformLocation(mainProgram, "u_UVMat0"), 1, GL_FALSE, &mat.uvMat0[0][0]);
		gl.UniformMatrix4fv(gl.GetUniformLocation(mainProgram, "u_UVMat1"), 1, GL_FALSE, &mat.uvMat1[0][0]);

		// Skinning palette remapped through SubMesh::BoneIndices (or direct skeleton palette if empty!)
		const bool doSkin = sub.hasSkinning && skinPalette != nullptr && !skinPalette->empty();
		gl.Uniform1i(gl.GetUniformLocation(mainProgram, "u_UseSkinning"), doSkin ? 1 : 0);
		if (doSkin)
		{
			mat4 localJoints[96];
			const size_t n = !sub.boneIndices.empty()
				? std::min<size_t>(96, sub.boneIndices.size())
				: std::min<size_t>(96, skinPalette->size());
			for (size_t i = 0; i < n; ++i)
			{
				const u16 skelIdx = !sub.boneIndices.empty() ? sub.boneIndices[i] : static_cast<u16>(i);
				localJoints[i] = (skelIdx < skinPalette->size()) ? (*skinPalette)[skelIdx] : mat4(1.0f);
			}
			gl.UniformMatrix4fv(gl.GetUniformLocation(mainProgram, "u_Joints"), static_cast<GLsizei>(n), GL_FALSE, &localJoints[0][0][0]);
		}

		// Textures
		auto bindTex = [&](int unit, const char* samplerName, const char* flagName, u32 texId, u32 fallback) {
			gl.ActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
			glBindTexture(GL_TEXTURE_2D, texId ? texId : fallback);
			gl.Uniform1i(gl.GetUniformLocation(mainProgram, samplerName), unit);
			if (flagName) gl.Uniform1i(gl.GetUniformLocation(mainProgram, flagName), texId ? 1 : 0);
		};
		bindTex(0, "u_DiffuseTex", "u_HasDiffuse", mat.diffuseTex, whiteTex);
		bindTex(1, "u_MaskTex", "u_HasMask", mat.maskTex, whiteTex);
		bindTex(2, "u_NormalTex", "u_HasNormal", mat.normalTex, flatNormalTex);
		bindTex(3, "u_SpecularTex", "u_HasSpecular", mat.specularTex, whiteTex);
		bindTex(4, "u_TransTex", "u_HasTrans", mat.transparencyTex, whiteTex);

		gl.Uniform1i(gl.GetUniformLocation(mainProgram, "u_NormalIsBC5"), mat.normalIsBC5 ? 1 : 0);
		gl.Uniform1i(gl.GetUniformLocation(mainProgram, "u_ShaderMode"), mat.shaderMode);
		gl.Uniform1i(gl.GetUniformLocation(mainProgram, "u_PunchThrough"), mat.punchThrough ? 1 : 0);
		gl.Uniform1i(gl.GetUniformLocation(mainProgram, "u_UseVertexColor"), mat.useVertexColor ? 1 : 0);
		gl.Uniform1i(gl.GetUniformLocation(mainProgram, "u_NoFog"), (mat.noFog || isCharacter) ? 1 : 0);
		gl.Uniform1i(gl.GetUniformLocation(mainProgram, "u_MaskBlendMode"), static_cast<GLint>(mat.maskBlendMode));
		gl.Uniform1i(gl.GetUniformLocation(mainProgram, "u_MaskUvIndex"), static_cast<GLint>(mat.maskUvIndex));

		gl.Uniform4fv(gl.GetUniformLocation(mainProgram, "u_DiffuseColor"), 1, &mat.diffuseColor.x);
		gl.Uniform4fv(gl.GetUniformLocation(mainProgram, "u_AmbientColor"), 1, &mat.ambientColor.x);
		gl.Uniform4fv(gl.GetUniformLocation(mainProgram, "u_SpecularColor"), 1, &mat.specularColor.x);
		gl.Uniform4fv(gl.GetUniformLocation(mainProgram, "u_EmissionColor"), 1, &mat.emissionColor.x);
		gl.Uniform1f(gl.GetUniformLocation(mainProgram, "u_Shininess"), mat.shininess);
		gl.Uniform1f(gl.GetUniformLocation(mainProgram, "u_Reflectivity"), mat.reflectivity);
		gl.Uniform1f(gl.GetUniformLocation(mainProgram, "u_BumpDepth"), mat.bumpDepth);

		const vec3 lDir = isCharacter ? curLight.charaLightDir : curLight.stageLightDir;
		const vec3 lDiff = isCharacter ? curLight.charaDiffuse : curLight.stageDiffuse;
		const vec3 lAmb = isCharacter ? curLight.charaAmbient : curLight.stageAmbient;
		const vec3 lSpec = isCharacter ? curLight.charaSpecular : curLight.stageSpecular;

		gl.Uniform3fv(gl.GetUniformLocation(mainProgram, "u_CameraPos"), 1, &curCam.eye.x);
		gl.Uniform3fv(gl.GetUniformLocation(mainProgram, "u_LightDir"), 1, &lDir.x);
		gl.Uniform3fv(gl.GetUniformLocation(mainProgram, "u_LightDiffuse"), 1, &lDiff.x);
		gl.Uniform3fv(gl.GetUniformLocation(mainProgram, "u_LightAmbient"), 1, &lAmb.x);
		gl.Uniform3fv(gl.GetUniformLocation(mainProgram, "u_LightSpecular"), 1, &lSpec.x);
		gl.Uniform3fv(gl.GetUniformLocation(mainProgram, "u_SkyZenith"), 1, &curLight.skyZenith.x);
		gl.Uniform3fv(gl.GetUniformLocation(mainProgram, "u_SkyHorizon"), 1, &curLight.skyHorizon.x);
		gl.Uniform3fv(gl.GetUniformLocation(mainProgram, "u_GroundBounce"), 1, &curLight.groundBounce.x);
		gl.Uniform1f(gl.GetUniformLocation(mainProgram, "u_FogDensity"), curLight.fogDensity);
		gl.Uniform1f(gl.GetUniformLocation(mainProgram, "u_FogStart"), curLight.fogStart);
		gl.Uniform1f(gl.GetUniformLocation(mainProgram, "u_FogEnd"), curLight.fogEnd);
		gl.Uniform3fv(gl.GetUniformLocation(mainProgram, "u_FogColor"), 1, &curLight.fogColor.x);

		if (mat.doubleSided || mat.shaderMode == 4 || mat.shaderMode == 2)
			glDisable(GL_CULL_FACE);
		else
		{
			glEnable(GL_CULL_FACE);
			glCullFace(GL_BACK);
		}

		gl.BindVertexArray(mesh.vao);
		gl.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, sub.ebo);
		if (sub.glPrimitive == GL_TRIANGLE_STRIP && gl.PrimitiveRestartIndex)
		{
			glEnable(GL_PRIMITIVE_RESTART);
			const GLuint restartIdx = (sub.glIndexType == GL_UNSIGNED_INT) ? 0xFFFFFFFFu
				: (sub.glIndexType == GL_UNSIGNED_BYTE) ? 0xFFu : 0xFFFFu;
			gl.PrimitiveRestartIndex(restartIdx);
		}
		else
		{
			glDisable(GL_PRIMITIVE_RESTART);
		}
		glDrawElements(sub.glPrimitive, static_cast<GLsizei>(sub.indexCount), sub.glIndexType, nullptr);
		glDisable(GL_PRIMITIVE_RESTART);
		gl.BindVertexArray(0);
	}

	void Diva3DRenderer::DrawSingleObj(
		const GpuObj& obj,
		const mat4& worldMatrix,
		bool isCharacter,
		const std::vector<mat4>* skinPalette)
	{
		static const GpuMaterial kDefaultMat {};
		for (const auto& mesh : obj.meshes)
		{
			for (const auto& sub : mesh.subMeshes)
			{
				const GpuMaterial& mat = (sub.materialIndex < obj.materials.size())
					? obj.materials[sub.materialIndex] : kDefaultMat;
				if (sub.transparent)
				{
					const vec3 wp = vec3(worldMatrix * vec4(sub.center, 1.0f));
					const vec3 d = wp - curCam.eye;
					TransparentDraw td {};
					td.obj = &obj;
					td.mesh = &mesh;
					td.sub = &sub;
					td.mat = &mat;
					td.world = worldMatrix;
					td.isCharacter = isCharacter;
					if (skinPalette) td.skinPalette = *skinPalette;
					td.distSq = glm::dot(d, d);
					transparentQueue.push_back(std::move(td));
				}
				else
				{
					glDisable(GL_BLEND);
					glDepthMask(GL_TRUE);
					DrawSubMeshImmediate(mesh, sub, mat, worldMatrix, isCharacter, skinPalette);
				}
			}
		}
	}

	void Diva3DRenderer::DrawObjSet(
		const GpuObjSet& gpuSet,
		const mat4& worldMatrix,
		bool isCharacter,
		const std::unordered_map<std::string, mat4>* perObjTransforms,
		const std::unordered_map<std::string, bool>* perObjVisibility,
		const std::vector<std::vector<mat4>>* perObjSkinPalettes)
	{
		static const GpuMaterial kDefaultMat {};
		for (size_t oi = 0; oi < gpuSet.objects.size(); ++oi)
		{
			const auto& obj = gpuSet.objects[oi];
			std::string lowerName = obj.name;
			for (char& c : lowerName) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

			const bool isEffectObj = !isCharacter && (lowerName.find("_eff_") != std::string::npos);
			if (perObjVisibility)
			{
				auto it = perObjVisibility->find(lowerName);
				if (it == perObjVisibility->end()) it = perObjVisibility->find(obj.name);
				if (it != perObjVisibility->end())
				{
					if (!it->second) continue;
				}
				else if (isEffectObj)
				{
					continue;
				}
			}
			else if (isEffectObj)
			{
				continue;
			}
			mat4 objWorld = worldMatrix;
			if (perObjTransforms)
			{
				auto it = perObjTransforms->find(lowerName);
				if (it == perObjTransforms->end()) it = perObjTransforms->find(obj.name);
				if (it != perObjTransforms->end()) objWorld = worldMatrix * it->second;
			}
			const std::vector<mat4>* skinPal = (perObjSkinPalettes && oi < perObjSkinPalettes->size())
				? &(*perObjSkinPalettes)[oi] : nullptr;

			for (const auto& mesh : obj.meshes)
			{
				for (const auto& sub : mesh.subMeshes)
				{
					const GpuMaterial& mat = (sub.materialIndex < obj.materials.size())
						? obj.materials[sub.materialIndex] : kDefaultMat;
					if (sub.transparent)
					{
						const vec3 wp = vec3(objWorld * vec4(sub.center, 1.0f));
						const vec3 d = wp - curCam.eye;
						TransparentDraw td {};
						td.obj = &obj;
						td.mesh = &mesh;
						td.sub = &sub;
						td.mat = &mat;
						td.world = objWorld;
						td.isCharacter = isCharacter;
						if (skinPal) td.skinPalette = *skinPal;
						td.distSq = glm::dot(d, d);
						transparentQueue.push_back(std::move(td));
					}
					else
					{
						glDisable(GL_BLEND);
						glDepthMask(GL_TRUE);
						DrawSubMeshImmediate(mesh, sub, mat, objWorld, isCharacter, skinPal);
					}
				}
			}
		}
	}

	void Diva3DRenderer::EndFrame()
	{
		// Draw transparent submeshes back-to-front
		std::stable_sort(transparentQueue.begin(), transparentQueue.end(),
			[](const TransparentDraw& a, const TransparentDraw& b) { return a.distSq > b.distSq; });

		glEnable(GL_BLEND);
		glDepthMask(GL_FALSE);
		for (const auto& item : transparentQueue)
		{
			if (item.mat->additive)
				glBlendFunc(GL_SRC_ALPHA, GL_ONE);
			else
				glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			DrawSubMeshImmediate(*item.mesh, *item.sub, *item.mat, item.world, item.isCharacter,
				item.skinPalette.empty() ? nullptr : &item.skinPalette);
		}
		glDepthMask(GL_TRUE);
		glDisable(GL_BLEND);
		glDisable(GL_CULL_FACE);
		glDisable(GL_DEPTH_TEST);

		// Post-process Pass 1: Bloom bright-pass extract
		gl.BindFramebuffer(GL_FRAMEBUFFER, bloomFbo[0]);
		glViewport(0, 0, bloomW, bloomH);
		gl.UseProgram(bloomBrightProgram);
		gl.ActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, hdrColorTex);
		gl.Uniform1i(gl.GetUniformLocation(bloomBrightProgram, "u_SceneTex"), 0);
		gl.BindVertexArray(quadVao);
		glDrawArrays(GL_TRIANGLES, 0, 3);

		// Post-process Pass 2: Separable Gaussian bloom blur (2 iterations)
		gl.UseProgram(bloomBlurProgram);
		gl.Uniform1i(gl.GetUniformLocation(bloomBlurProgram, "u_SrcTex"), 0);
		const GLint dirLoc = gl.GetUniformLocation(bloomBlurProgram, "u_Direction");
		for (int iter = 0; iter < 2; ++iter)
		{
			const vec3 hDir(1.6f / static_cast<f32>(bloomW), 0.0f, 0.0f);
			gl.BindFramebuffer(GL_FRAMEBUFFER, bloomFbo[1]);
			glBindTexture(GL_TEXTURE_2D, bloomTex[0]);
			gl.Uniform3fv(dirLoc, 1, &hDir.x);
			glDrawArrays(GL_TRIANGLES, 0, 3);

			const vec3 vDir(0.0f, 1.6f / static_cast<f32>(bloomH), 0.0f);
			gl.BindFramebuffer(GL_FRAMEBUFFER, bloomFbo[0]);
			glBindTexture(GL_TEXTURE_2D, bloomTex[1]);
			gl.Uniform3fv(dirLoc, 1, &vDir.x);
			glDrawArrays(GL_TRIANGLES, 0, 3);
		}

		// Post-process Pass 3: ACES Filmic Tone-Map + Bloom Composite -> Default Backbuffer
		gl.BindFramebuffer(GL_FRAMEBUFFER, 0);
		glViewport(0, 0, fbWidth, fbHeight);
		gl.UseProgram(tonemapProgram);
		gl.ActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, hdrColorTex);
		gl.Uniform1i(gl.GetUniformLocation(tonemapProgram, "u_SceneTex"), 0);
		gl.ActiveTexture(GL_TEXTURE0 + 1);
		glBindTexture(GL_TEXTURE_2D, bloomTex[0]);
		gl.Uniform1i(gl.GetUniformLocation(tonemapProgram, "u_BloomTex"), 1);
		gl.Uniform1f(gl.GetUniformLocation(tonemapProgram, "u_Exposure"), curLight.exposure);
		gl.Uniform1f(gl.GetUniformLocation(tonemapProgram, "u_BloomIntensity"), curLight.bloomIntensity);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		gl.BindVertexArray(0);
	}

	bool Diva3DRenderer::CaptureRGBA(std::vector<u8>& outRgba, i32& outW, i32& outH) const
	{
		if (fbWidth <= 0 || fbHeight <= 0) return false;
		outW = fbWidth;
		outH = fbHeight;
		outRgba.resize(static_cast<size_t>(fbWidth) * fbHeight * 4);
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		glReadPixels(0, 0, fbWidth, fbHeight, GL_RGBA, GL_UNSIGNED_BYTE, outRgba.data());
		// Flip vertically (OpenGL bottom-left -> PNG top-left)
		const size_t rowBytes = static_cast<size_t>(fbWidth) * 4;
		std::vector<u8> tmp(rowBytes);
		for (i32 y = 0; y < fbHeight / 2; ++y)
		{
			u8* r0 = outRgba.data() + static_cast<size_t>(y) * rowBytes;
			u8* r1 = outRgba.data() + static_cast<size_t>(fbHeight - 1 - y) * rowBytes;
			std::memcpy(tmp.data(), r0, rowBytes);
			std::memcpy(r0, r1, rowBytes);
			std::memcpy(r1, tmp.data(), rowBytes);
		}
		return true;
	}
}
