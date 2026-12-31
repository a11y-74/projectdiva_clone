#include "Diva3DRenderer.h"
#include "DivaA3DC.h"
#include "TextureDecode.h"
#include "MobileTextureCache.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#elif defined(__APPLE__)
#include <OpenGLES/ES3/gl.h>
#include <dlfcn.h>
#include <mach/mach.h>
#define APIENTRY
#else
#include <GLES3/gl3.h>
#include <EGL/egl.h>
#include <dlfcn.h>
#define APIENTRY
#endif

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <regex>
#include <map>
#include <filesystem>
#include <fstream>
#include <chrono>
#ifdef __ANDROID__
#include "AndroidGl.h"
#endif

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
#ifndef GL_UNIFORM_BUFFER
#define GL_UNIFORM_BUFFER 0x8A11
#endif
#ifndef GL_STREAM_DRAW
#define GL_STREAM_DRAW 0x88E0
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
#ifndef GL_FRAMEBUFFER_BINDING
#define GL_FRAMEBUFFER_BINDING 0x8CA6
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
#ifndef GL_COMPRESSED_RGBA_BPTC_UNORM
#define GL_COMPRESSED_RGBA_BPTC_UNORM 0x8E8C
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
#ifndef GL_R8
#define GL_R8 0x8229
#endif
#ifndef GL_RG8
#define GL_RG8 0x822B
#endif
#ifndef GL_RG
#define GL_RG 0x8227
#endif
#ifndef GL_R16F
#define GL_R16F 0x822D
#endif
#ifndef GL_R32F
#define GL_R32F 0x822E
#endif
#ifndef GL_NUM_PROGRAM_BINARY_FORMATS
#define GL_NUM_PROGRAM_BINARY_FORMATS 0x87FE
#endif

namespace Comfy::Diva3D
{
	void SceneLighting::ApplyLightControls(const A3DCFile& anim, f32 frame)
	{
		const float value = anim.exposure.Sample(frame);
		if (value > 0 && std::isfinite(value)) exposure = nprExposure = value;
		if (anim.saturation.HasData()) saturation = std::max(0.f, anim.saturation.Sample(frame));
		if (anim.gamma.HasData()) toneGamma = std::max(0.05f, anim.gamma.Sample(frame));
		if (anim.autoExposure.HasData()) autoExposure = anim.autoExposure.Sample(frame) >= 0.5f;

		// The FT fragment programs interpolate between two colors by luminance.
		for (const auto& light : anim.lights)
		{
			if (!light.charColorWeight.HasData()) continue;
			// This component is the blend weight in apply_chara_color.
			charaColor1.w = glm::clamp(light.charColorWeight.Sample(frame), 0.f, 1.f);
			for (int i = 0; i < 3; ++i)
			{
				charaColor0[i] = light.diffuse[i].Sample(frame);
				charaColor1[i] = light.specular[i].Sample(frame, 1);
			}
		}
	}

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
			void (APIENTRY *DrawArraysInstanced)(GLenum, GLint, GLsizei, GLsizei) = nullptr;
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
			void (APIENTRY* BindBufferBase)(GLenum, GLuint, GLuint) = nullptr;
			void (APIENTRY* BindBufferRange)(GLenum, GLuint, GLuint, GLsizeiptr, GLsizeiptr) = nullptr;
			GLuint (APIENTRY* GetUniformBlockIndex)(GLuint, const char*) = nullptr;
			void (APIENTRY* UniformBlockBinding)(GLuint, GLuint, GLuint) = nullptr;
			PFNGLGENBUFFERSPROC GenBuffers = nullptr;
			PFNGLBINDBUFFERPROC BindBuffer = nullptr;
			void (APIENTRY* BufferSubData)(GLenum, GLsizeiptr, GLsizeiptr, const void*) = nullptr;
			PFNGLBUFFERDATAPROC BufferData = nullptr;
			PFNGLDELETEBUFFERSPROC DeleteBuffers = nullptr;
			PFNGLENABLEVERTEXATTRIBARRAYPROC EnableVertexAttribArray = nullptr;
			void (APIENTRY* DisableVertexAttribArray)(GLuint) = nullptr;
			void (APIENTRY* VertexAttrib4f)(GLuint, GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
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
			void (APIENTRY* BlendEquation)(GLenum) = nullptr;
			void (APIENTRY* ProgramParameteri)(GLuint, GLenum, GLint) = nullptr;
			void (APIENTRY* GetProgramBinary)(GLuint, GLsizei, GLsizei*, GLenum*, void*) = nullptr;
			void (APIENTRY* ProgramBinary)(GLuint, GLenum, const void*, GLsizei) = nullptr;
			void (APIENTRY* InvalidateFramebuffer)(GLenum, GLsizei, const GLenum*) = nullptr;
			void* (APIENTRY* MapBufferRange)(GLenum, GLsizeiptr, GLsizeiptr, GLbitfield) = nullptr;
			GLboolean (APIENTRY* UnmapBuffer)(GLenum) = nullptr;

			template<typename T>
			static bool Load(T& fn, const char* name)
			{
				#ifdef _WIN32
                fn = reinterpret_cast<T>(wglGetProcAddress(name));
#elif defined(__APPLE__)
                fn = reinterpret_cast<T>(dlsym(RTLD_DEFAULT, name));
#else
#ifdef __ANDROID__
                if (Comfy::Android::bundledAngle) {
                    fn = reinterpret_cast<T>(Comfy::Android::AngleProc(name));
                    return fn != nullptr;
                }
#endif
                fn = reinterpret_cast<T>(dlsym(RTLD_DEFAULT, name));
                if (!fn) fn = reinterpret_cast<T>(eglGetProcAddress(name));
#endif
				return fn != nullptr;
			}

			bool Init()
			{
				bool ok = true;
				ok &= Load(DrawArraysInstanced, "glDrawArraysInstanced");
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
				ok &= Load(BindBufferBase, "glBindBufferBase");
				Load(BindBufferRange, "glBindBufferRange");
				ok &= Load(GetUniformBlockIndex, "glGetUniformBlockIndex");
				ok &= Load(UniformBlockBinding, "glUniformBlockBinding");
				ok &= Load(GenBuffers, "glGenBuffers");
				ok &= Load(BindBuffer, "glBindBuffer");
				ok &= Load(BufferData, "glBufferData");
				ok &= Load(BufferSubData, "glBufferSubData");
				ok &= Load(DeleteBuffers, "glDeleteBuffers");
				ok &= Load(EnableVertexAttribArray, "glEnableVertexAttribArray");
				Load(DisableVertexAttribArray, "glDisableVertexAttribArray");
				Load(VertexAttrib4f, "glVertexAttrib4f");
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
				Load(BlendEquation, "glBlendEquation");
				Load(ProgramParameteri, "glProgramParameteri");
				Load(GetProgramBinary, "glGetProgramBinary");
				Load(ProgramBinary, "glProgramBinary");
				Load(InvalidateFramebuffer, "glInvalidateFramebuffer");
				Load(MapBufferRange, "glMapBufferRange");
				Load(UnmapBuffer, "glUnmapBuffer");
				return ok;
			}
		};

#ifdef __ANDROID__
		thread_local GlApi gl;
#else
		GlApi gl;
#endif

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
		// Generate camera-facing particles directly from the vertex ID and song clock.
		constexpr const char* kWeatherVS=R"GLSL(
#version 330 core
uniform mat4 view,proj;
uniform vec4 volume,base,velocity,variation,params;
uniform int mode;
out vec2 uv;
out float opacity;
float random1(uint x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return float(x)*(1.0/4294967296.0);
}
void main() {
    // Keep the original diagonal and winding with four vertices per particle.
    const vec2 corners[4]=vec2[4](vec2(1,-1),vec2(1,1),vec2(-1,-1),vec2(-1,1));
    vec2 q=corners[gl_VertexID];
    uv=q*.5+.5;
    uint id=uint(gl_InstanceID)*8u+uint(mode)*1234567u;
    vec3 seed=vec3(random1(id),random1(id+1u),random1(id+2u));
    vec3 v=velocity.xyz+variation.xyz*(vec3(random1(id+3u),random1(id+4u),random1(id+5u))*2.-1.);
    float t=volume.w;
    float scale=.6+.8*random1(id+6u);
    opacity=1.;
    if (mode==0) {
        vec2 p=fract(seed.xz+v.xz*t/volume.x)-.5;
        vec2 world=p*volume.x+q*scale*params.x*volume.x/512.;
        gl_Position=vec4(world*vec2(.125,-.125),0,1);
        opacity=params.z;
    } else {
        vec3 span=max(volume.xyz,vec3(.001));
        vec3 p=fract(seed+v*t/span);
        opacity=smoothstep(0.,.08,min(p.y,1.-p.y));
        vec3 world=base.xyz+(p-vec3(.5,0,.5))*span;
        vec4 eye=view*vec4(world,1.);
        opacity*=smoothstep(.2,1.3,-eye.z);
        if (mode==1) {
            vec3 dir=mat3(view)*v;
            eye.xyz+=dir*q.y*params.y*.025;
            eye.xy+=normalize(vec2(-dir.y,dir.x)+vec2(.0001))*q.x*params.x*.5;
            opacity*=.4;
        } else {
            eye.xy+=q*params.xy*scale*.5;
        }
        gl_Position=proj*eye;
    }
}
)GLSL";
		constexpr const char* kWeatherFS=R"GLSL(
#version 330 core
in vec2 uv;
in float opacity;
uniform sampler2D sprite;
uniform int textured,mode;
uniform vec4 color;
out vec4 frag;
void main(){
    vec2 q=uv*2.-1.;
    float w=max(0.,1.-dot(q,q));
    if(textured!=0){
        vec4 sampleColor=texture(sprite,uv);
        w=sampleColor.a*sampleColor.r;
    } else w*=w;
    frag=mode==0 ? vec4(w*opacity*color.r) : vec4(color.rgb,w*opacity*color.a);
}
)GLSL";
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
layout(std140) uniform SkinPalette { mat3x4 joints[256]; };
uniform int u_JointCount;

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
        ivec4 idx = ivec4(a_BoneIndices + 0.5);
        vec4 w = mix(vec4(0.0), a_BoneWeights, lessThan(idx, ivec4(u_JointCount)));
        idx = clamp(idx, ivec4(0), ivec4(255));
        float wSum = dot(w, vec4(1.0));
        if (wSum > 0.0001) {
            w /= wSum;
            mat3x4 skin = joints[idx.x] * w.x + joints[idx.y] * w.y
                        + joints[idx.z] * w.z + joints[idx.w] * w.w;
            pos.xyz = pos * skin;
            nrm = vec4(nrm, 0) * skin;
            tan = vec4(tan, 0) * skin;
        }
    }

    vec4 worldPos = u_World * pos;
    v_WorldPos = worldPos.xyz;
    gl_Position = u_ViewProj * worldPos;

    mat3 world = mat3(u_World);
    float det = determinant(world);
    vec3 normal = abs(det) > 1e-10 ? transpose(inverse(world)) * nrm : nrm;
    vec3 N = dot(normal, normal) > 1e-12 ? normalize(normal) : vec3(0,1,0);
    vec3 T = world * tan;
    T -= dot(T, N) * N;
    if (dot(T, T) < 1e-10) T = cross(abs(N.y) < 0.99 ? vec3(0,1,0) : vec3(1,0,0), N);
    T = normalize(T);
    float handed = (abs(a_Tangent.w) > 0.1) ? sign(a_Tangent.w) : 1.0;
    vec3 B = cross(N, T) * handed * (det < 0.0 ? -1.0 : 1.0);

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
uniform int u_ShaderMode; // 0=Fallback, 1=Skin, 2=Hair, 3=Cloth, 4=Sky, 5=Eye, 6=Water
uniform int u_PunchThrough;
uniform int u_UseVertexColor;
uniform int u_NoFog;
uniform int u_MaskBlendMode;
uniform int u_MaskUvIndex;

uniform vec4 u_DiffuseColor;
uniform int u_AnisoDirection;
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
uniform vec4 u_HeightFog;
uniform vec3 u_HeightColor;
uniform sampler2D u_FogMap;
uniform int u_NprType;
uniform int u_Character;

out vec4 o_Color;

uniform samplerCube u_Irradiance, u_Gloss, u_Rough, u_ShadowGloss, u_ShadowRough, u_Environment;
uniform int u_HasIbl, u_HasEnvironment;
uniform sampler2D u_ShadowDepth;
uniform mat4 u_ContourView;
uniform int u_ShadowPass, u_HasShadow;
uniform mat4 u_ShadowVP;

float characterVisibility(float nl) {
    if (u_HasShadow == 0) return 1.0;
    vec3 uvz = (u_ShadowVP * vec4(v_WorldPos,1)).xyz * 0.5 + 0.5;
    if (any(lessThan(uvz,vec3(0))) || any(greaterThan(uvz,vec3(1)))) return 1.0;
    vec2 px = 1.0 / vec2(textureSize(u_ShadowDepth,0));
    float bias = px.x * (0.45 + 1.2 * (1.0-abs(nl)));
    float vis = 0.0;
    for (int y=-1;y<=1;++y) for (int x=-1;x<=1;++x) {
        float z = texture(u_ShadowDepth,uvz.xy+vec2(x,y)*px).r;
        vis += exp2(min(0.0,(z-uvz.z+bias)*720.0));
    }
    return vis / 9.0;
}

// PDAFT fragment programs use Cr,Y,Cb register order.
vec3 to601(vec3 c) {
    return vec3(dot(c,vec3(0.5,-0.4183426,-0.0816574)),dot(c,vec3(0.2989,0.5866,0.1145)),
                dot(c,vec3(-0.1687747,-0.3312253,0.5)));
}
vec3 from601(vec3 c) {
    return clamp(vec3(c.y+1.4022*c.x,c.y-0.714486*c.x-0.345686*c.z,c.y+1.771*c.z),0.0,1.0);
}
vec3 hairStrand(vec3 N) {
    vec3 t = u_AnisoDirection == 2 ? v_Bitangent : v_Tangent;
    if (u_AnisoDirection == 3) {
        vec2 flow = v_UV0 * 2.0 - 1.0;
        t = v_Tangent * flow.x + v_Bitangent * flow.y + N * 0.01;
    }
    t -= N * dot(t,N);
    return dot(t,t)>1e-8 ? normalize(t) : v_Tangent;
}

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
            texCol.a *= mCol.a;
        } else if (u_MaskBlendMode == 1) {
            texCol *= mCol;
        } else if (u_MaskBlendMode == 3) {
            texCol.rgb *= mCol.rgb / (0.004 + mCol.a);
        } else {
            texCol.rgb = mix(texCol.rgb, mCol.rgb, mCol.a);
        }
    }
    if (u_HasTrans != 0) {
        texCol.a *= texture(u_TransTex, v_UV1).a;
    }

    vec4 baseColor = texCol * u_DiffuseColor;
    if (u_UseVertexColor != 0) {
        baseColor *= v_Color;
    }

    if (u_PunchThrough != 0 && baseColor.a < 0.5) {
        discard;
    }
    if (baseColor.a < 0.005) {
        discard;
    }

    if (u_ShadowPass == 2) {
        vec3 n=normalize(mat3(u_ContourView)*v_Normal);
        o_Color=vec4(0.0,2.0+n.xy,u_ShaderMode == 1 ? 1.0 : 0.01);
        return;
    }
    if (u_ShadowPass != 0) {
        if (u_ShaderMode == 2 && baseColor.a < 0.5) discard;
        return;
    }
    if (u_ShaderMode == 14) {
        if (texCol.a < 0.01) discard;
        o_Color = vec4(texCol.a * (texCol.a<0.5 ? vec3(2) : u_EmissionColor.rgb),1.0);
        return;
    }
    if (u_ShaderMode == 15) {
        o_Color = u_UseVertexColor!=0 ? v_Color*texCol.a : texCol;
        return;
    }
    // Sky / pure emissive stage backdrop and unlit modes (before normal/shadow/IBL math)
    if (u_ShaderMode == 4) {
        vec3 skyOut = baseColor.rgb * max(vec3(1.0), u_EmissionColor.rgb);
        o_Color = vec4(skyOut, baseColor.a);
        return;
    }
    if (u_ShaderMode == 8 || u_ShaderMode == 17) {
        o_Color = baseColor;
        return;
    }
    if (u_ShaderMode == 10) {
        o_Color = vec4(0.0, 0.0, 0.0, baseColor.a);
        return;
    }
    if (u_ShaderMode == 12) {
        o_Color = vec4(baseColor.rgb + u_EmissionColor.rgb, baseColor.a);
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
    float visibility = characterVisibility(NdotL);
    float lc = min(visibility,pow(clamp(1.0+NdotL,0.0,1.0),4.0));
    float NdotV = max(dot(N, V), 0.0);
    float NdotH = max(dot(N, H), 0.0);
    float fresnel = pow(1.0 - NdotV, 3.2);

    vec3 specMap = (u_HasSpecular != 0) ? texture(u_SpecularTex, v_UV0).rgb : vec3(1.0);
    float shin = clamp(u_Shininess, 4.0, 128.0);
    vec3 reflected = reflect(-V, N);
    vec3 iblDiff;
    vec3 iblSpec;
    if (u_HasIbl != 0) {
        iblDiff = textureLod(u_Irradiance, N, 1.0 - lc).rgb;
        float gloss = clamp(shin / 128.0, 0.0, 1.0);
        vec3 direct = mix(textureLod(u_Rough, reflected, 0.0).rgb, textureLod(u_Gloss, reflected, 0.0).rgb, gloss);
        vec3 shade = mix(textureLod(u_ShadowRough, reflected, 0.0).rgb, textureLod(u_ShadowGloss, reflected, 0.0).rgb, gloss);
        iblSpec = mix(shade, direct, lc);
    } else {
        iblDiff = sampleHemisphereIBL(N);
        iblSpec = sampleHemisphereIBL(reflected);
    }
    if (u_HasEnvironment != 0) iblSpec = texture(u_Environment, reflected).rgb;

    vec3 lit = vec3(0.0);
    if ((u_ShaderMode == 18 || u_ShaderMode == 19) && u_Character == 0 &&
        all(greaterThanEqual(u_EmissionColor.rgb,vec3(0.999)))) {
        // Fully emissive scenery includes flat illustrated cards. Avoid lighting them twice.
        lit = baseColor.rgb * u_EmissionColor.rgb;
    } else if (u_ShaderMode == 18) {
        // stage_blinn: emission is modulated by the diffuse texture, not the vertex light.
        vec3 albedo = texCol.rgb * u_DiffuseColor.rgb;
        vec3 irradiance = u_HasIbl != 0 ? iblDiff : u_LightAmbient;
        vec3 diffuse = (irradiance + vec3(max(NdotL,0.0))) * u_LightDiffuse;
        float highlight = pow(NdotH,shin) * max(NdotL,0.0);
        lit = 0.96 * (baseColor.rgb * diffuse + albedo * u_EmissionColor.rgb)
            + u_LightSpecular * u_SpecularColor.rgb * specMap * highlight;
    } else if (u_ShaderMode == 19) {
        // blinn_per_frag combines cube lighting with a half-intensity vertex term.
        vec3 vertex = u_UseVertexColor != 0 ? v_Color.rgb : vec3(1.0);
        lit = texCol.rgb * (iblDiff * u_LightDiffuse + 0.5 * vertex)
            + iblSpec * u_LightSpecular * u_SpecularColor.rgb * specMap;
    } else if (u_ShaderMode == 13) {
        vec2 perturb = u_HasNormal!=0 ? texture(u_NormalTex,v_UV0).ag*2.0-1.0 : vec2(0);
        vec4 cube = u_HasEnvironment!=0 ? texture(u_Environment,vec3(perturb,0.8)) : vec4(iblSpec,1.0/25.5);
        lit = baseColor.rgb + specMap*cube.rgb*(25.5*cube.a*max(0.0,u_Reflectivity));
    } else if (u_ShaderMode == 6) {
        float reflectance = mix(clamp(u_Reflectivity,0.0,1.0),1.0,pow(1.0-min(NdotV,1.0),5.0));
        lit = baseColor.rgb + iblSpec*u_SpecularColor.rgb*reflectance;
    } else if (u_ShaderMode == 16) {
        float strength = u_HasSpecular!=0 ? texture(u_SpecularTex,v_UV0).a : 1.0;
        vec3 shine = pow(NdotH,shin)*u_LightSpecular*u_SpecularColor.rgb*specMap;
        lit = baseColor.rgb*(u_LightAmbient+u_LightDiffuse*max(0.0,NdotL)) +
              strength*(shine+iblSpec*clamp(u_Reflectivity,0.0,1.0));
    } else if (u_ShaderMode == 17) {
        lit = baseColor.rgb;
    } else if (u_ShaderMode == 8) {
        lit = baseColor.rgb;
    } else if (u_ShaderMode == 9) {
        lit = baseColor.rgb*(u_LightAmbient + u_LightDiffuse*max(0.0,NdotL)*visibility + u_EmissionColor.rgb);
    } else if (u_ShaderMode == 10) {
        lit = vec3(0);
    } else if (u_ShaderMode == 12) {
        lit = baseColor.rgb + u_EmissionColor.rgb;
    } else if (u_ShaderMode == 7) {
        // item_blinn: diffuse environment, material emission and glossy reflection.
        vec3 irradiance = iblDiff*u_LightDiffuse + u_LightAmbient + u_EmissionColor.rgb;
        lit = 0.96*baseColor.rgb*irradiance;
        lit += iblSpec*u_LightSpecular*specMap*u_SpecularColor.rgb*(0.04+0.96*fresnel)*lc;
    } else if (u_ShaderMode == 11) {
        float edge = pow(max(0.0,1.0-NdotV*NdotV),8.0);
        lit = 0.96*baseColor.rgb*(iblDiff*u_LightDiffuse+u_LightAmbient);
        lit += iblSpec*specMap*u_LightSpecular*u_SpecularColor.rgb*(0.1+0.9*fresnel)*lc;
        lit += 0.5*edge*u_SkyHorizon*lc;
    } else if (u_Character == 0 && min(min(u_EmissionColor.r,u_EmissionColor.g),u_EmissionColor.b) >= 0.999) {
        // Self-lit scenery carries its artwork in the diffuse map.
        lit = baseColor.rgb * u_EmissionColor.rgb * (u_NprType == 1 ? 0.84 : 1.0);
    } else if (u_NprType == 1 && u_Character != 0) {
        float facing = smoothstep(-0.15,0.12,NdotL);
        vec3 shade = mix(vec3(0.52,0.50,0.62),vec3(1),facing);
        lit = baseColor.rgb * shade * u_LightDiffuse + u_LightAmbient;
        if (u_ShaderMode == 2) {
            // hair_npr1.10000101100000.fp
            vec3 hairSample = textureLod(u_DiffuseTex,v_UV0,3.0).rgb;
            vec3 c = to601(pow(hairSample,vec3(2.2)));
            float edge = clamp(c.x*25.0-0.5,0.0,1.0)*clamp(1.5-c.z*25.0,0.0,1.0);
            vec3 tint = edge*mix(vec3(0.10,0.05,0.05),vec3(0.15,0,0.08),clamp(c.z*10.0+1.5,0.0,1.0));
            float key = pow(max(dot(N,normalize(vec3(0.6,1.0,0.3))),0.0),0.3)*lc;
            vec3 hair = mix(from601(c*vec3(0.8,0.4,0.8)),from601(c*vec3(1.3,1,1.3)),key)+tint;
            lit = hair*u_LightDiffuse+u_LightAmbient;
            if (u_AnisoDirection != 0) {
                float band = pow(clamp(1.05-abs(dot(hairStrand(N),H)),0.0,1.0),12.0);
                lit = mix(lit,vec3(1),0.7*band*(0.75*lc+0.25));
            }
        } else if (u_ShaderMode == 3) {
            // cloth_npr1.100000000000000.fp with optional specular map
            vec3 c = to601(texCol.rgb);
            vec3 dark = c;
            dark.z += 0.5*max(0.0,0.12-sqrt(dot(c.xz,c.xz)+1e-6));
            dark = dark*vec3(1.2,0.8,1.2)+vec3(0,-0.15,0.01);
            dark.y = max(dark.y,0.1);
            dark.z = max(dark.z,0.4*dark.z+0.04);
            vec3 bright;
            bright.xz = 0.5*sign(c.xz)*pow(abs(c.xz*2.0),vec2(0.85));
            bright.y = 1.0-0.97*pow(max(0.0,1.0-c.y),1.5);
            lit = mix(from601(dark),from601(bright),pow(max(NdotL,0.0),0.3)*lc)*u_LightDiffuse+u_LightAmbient;
            if (u_HasSpecular != 0) {
                vec3 h = normalize(normalize(vec3(-1,1,-0.5))+V);
                float shine = pow(min(1.0,0.05+abs(dot(h,N))),1000.0);
                lit = mix(lit,u_LightSpecular,shine*max(0.05,lc*1.2-0.5));
            }
        } else if (u_ShaderMode == 1) {
            shade = mix(vec3(0.78,0.57,0.60),vec3(1.0,0.95,0.91),smoothstep(-0.15,0.68,NdotL)*visibility);
            lit = baseColor.rgb * shade * u_LightDiffuse + u_LightAmbient;
        } else if (u_ShaderMode == 5) {
            lit = texCol.rgb * (0.55+0.15*visibility)*u_LightDiffuse + u_LightAmbient;
        }
    } else if (u_ShaderMode == 1) {
        // SKIN: Future Tone soft wrap-diffuse + warm subsurface scattering + gentle rim
        float wrap = clamp((NdotL + 0.44) / 1.44, 0.0, 1.0);
        float sssBand = pow(clamp(1.0 - abs(NdotL), 0.0, 1.0), 2.5) * 0.24;
        vec3 sssTint = vec3(1.0, 0.44, 0.36) * sssBand;
        vec3 diffTerm = u_LightDiffuse * (wrap * 0.84 + 0.16) + sssTint + (u_LightAmbient * 0.55 + iblDiff * 0.45);
        float specPow = pow(NdotH, 20.0) * 0.12;
        vec3 rim = u_SkyHorizon * fresnel * 0.18;
        lit = baseColor.rgb * diffTerm + u_LightSpecular * specPow * specMap + rim;
    } else if (u_ShaderMode == 2) {
        // hair_aniso: tangent-projected front and back lobes.
        vec3 T = hairStrand(N);
        float tl = dot(T,L), tv = dot(T,V);
        float sinL2 = max(0.0,1.01-tl*tl);
        float product = sqrt(sinL2*max(0.0,1.01-tv*tv));
        vec2 lobes = pow(clamp(product+vec2(-1,1)*tl*tv,0.0,1.0),vec2(shin));
        lobes *= clamp(vec2(0.3)+vec2(0.7,-0.7)*NdotL,0.0,1.0)*vec2(0.18,0.05);
        float rim = pow(max(0.0,1.0-NdotV*NdotV),8.0);
        vec3 diff = u_LightDiffuse * clamp((NdotL+0.32)/1.32,0.0,1.0)+u_LightAmbient*0.52+iblDiff*0.48;
        lit = baseColor.rgb * diff * (0.75+0.25*sinL2) + 0.5*rim*u_SkyHorizon;
        lit += (lobes.x*u_LightSpecular+lobes.y*u_GroundBounce)*u_SpecularColor.rgb*specMap;
    } else if (u_ShaderMode == 3) {
        // cloth_default and cloth_aniso share the environment lighting pass.
        float grazing = pow(max(1.0-NdotV*NdotV,0.0),8.0);
        vec3 reflection = iblSpec;
        if (u_AnisoDirection != 0) {
            vec3 t = hairStrand(N);
            vec3 bent = normalize(N + t*dot(t,V)*0.45);
            if (u_HasIbl != 0) reflection = textureLod(u_Rough,reflect(-V,bent),1.0).rgb;
        }
        vec3 ratio = u_SpecularColor.rgb*specMap*mix(clamp(u_Reflectivity,0.0,1.0),1.0,fresnel);
        lit = 0.96*baseColor.rgb*(iblDiff*u_LightDiffuse+u_LightAmbient);
        lit += u_LightSpecular*reflection*ratio*lc + 0.5*grazing*lc*u_SkyHorizon;
    } else if (u_ShaderMode == 5) {
        // EYEBALL / EYELENS: Bright anime eye catchlight + clean diffuse
        float diff = clamp((NdotL + 0.58) / 1.58, 0.0, 1.0);
        vec3 diffTerm = u_LightDiffuse * diff + u_LightAmbient * 0.78 + iblDiff * 0.35;
        float spec = pow(NdotH, 96.0) * 0.95;
        lit = baseColor.rgb * diffTerm + vec3(1.0) * spec;
    } else {
        // Fallback for unclassified materials
        float diff = max(NdotL, 0.0);
        if (u_NprType == 1) diff = mix(diff, smoothstep(0.10, 0.45, diff) * 0.55 + 0.45, 0.55);
        vec3 diffTerm = u_LightDiffuse * (diff * 0.62 + 0.16) + (u_LightAmbient * 0.36 + iblDiff * 0.24);
        // Material emission lifts shadowed areas up to fullbright pastel without blowing out lit surfaces to >2.5x white
        vec3 effLight = max(diffTerm, u_EmissionColor.rgb * 0.94);
        float spec = pow(NdotH, shin) * 0.28;
        vec3 envRefl = iblSpec * specMap * clamp(u_Reflectivity * 0.45 + fresnel * 0.15, 0.0, 0.6);
        lit = baseColor.rgb * effLight + u_LightSpecular * u_SpecularColor.rgb * specMap * spec + envRefl * 0.25;
    }

    if (u_Character != 0 && u_NprType != 1) lit *= mix(0.65,1.0,visibility);
    if (u_ShaderMode == 5) {
        // glass_eye uses a second UV set for the authored highlight.
        float highlight = u_HasSpecular != 0 ? 0.9*texture(u_SpecularTex,v_UV1).a : 0.0;
        lit += u_LightSpecular * (highlight + pow(NdotH,160.0)*visibility);
        if (u_HasIbl != 0) lit += iblSpec * (0.03+0.12*fresnel) * visibility;
    }
    // Add material emission gently for non-stage shaders (character glowing LEDs/accessories)
    if (u_ShaderMode > 0 && u_ShaderMode < 7 && u_Character != 0) {
        lit += u_EmissionColor.rgb * texCol.rgb * 0.35;
    }

    if (u_NoFog == 0) {
        float depth = 1.0 / max(gl_FragCoord.w, 0.00001);
        float f = clamp((depth-u_FogStart)/max(0.0001,u_FogEnd-u_FogStart),0.0,1.0)*u_FogDensity;
        if (u_HeightFog.x>0.0) {
            float h = clamp((-v_WorldPos.y-u_HeightFog.y)/max(0.0001,u_HeightFog.z-u_HeightFog.y),0.0,1.0);
            if (u_HeightFog.w>0.0) {
                float e=texture(u_FogMap,v_WorldPos.xz*vec2(.0625,-.0625)+.5).r;
                h=1.0-pow(1.0-h,1.0+3.0*max(e,0.0));
            }
            lit=mix(lit,u_HeightColor,clamp(max(f,h*u_HeightFog.x),0.0,1.0));
        } else lit=mix(lit,u_FogColor,clamp(f,0.0,1.0));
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

		constexpr const char* kFocusFS = R"GLSL(
#version 330 core
in vec2 v_UV;
uniform sampler2D sceneTex, depthTex;
uniform vec4 focus, camera, grade;
out vec4 color;
float depthAt(vec2 uv) {
    float z=texture(depthTex,uv).r;
    return camera.x*camera.y / max(camera.y-z*(camera.y-camera.x),1e-6);
}
float defocus(float z) {
    return clamp((abs(z-focus.x)-focus.y)/max(focus.z,0.001),0.0,1.0)*focus.w;
}
void main() {
    float z=depthAt(v_UV), amount=defocus(z);
    vec4 center=texture(sceneTex,v_UV);
    vec3 rgb=center.rgb;
    if (amount>0.015) {
        float total=1.0;
        for (int i=0;i<24;++i) {
            float angle=float(i)*2.39996323;
            vec2 uv=v_UV+vec2(cos(angle),sin(angle))*sqrt((float(i)+0.5)/24.0)*amount*camera.zw;
            float sampleZ=depthAt(uv);
            float weight=sampleZ<z ? smoothstep(0.0,amount,defocus(sampleZ)) : 1.0;
            rgb+=texture(sceneTex,uv).rgb*weight;
            total+=weight;
        }
        rgb/=total;
    }
    rgb=pow(max(rgb,vec3(0)),max(grade.rgb*0.5,vec3(0.01)));
    color=vec4(max(vec3(0),(rgb-0.18)*(1.0+grade.a)+0.18),center.a);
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
vec3 safeHdr(vec3 c) {
    return vec3(
        (isnan(c.x) || isinf(c.x) || c.x < 0.0) ? 0.0 : min(c.x, 16.0),
        (isnan(c.y) || isinf(c.y) || c.y < 0.0) ? 0.0 : min(c.y, 16.0),
        (isnan(c.z) || isinf(c.z) || c.z < 0.0) ? 0.0 : min(c.z, 16.0)
    );
}
void main() {
    vec2 h = 0.5/vec2(textureSize(u_SceneTex,0));
    vec3 a = safeHdr(texture(u_SceneTex,v_UV-h).rgb);
    vec3 b = safeHdr(texture(u_SceneTex,v_UV+h).rgb);
    vec3 d = safeHdr(texture(u_SceneTex,v_UV+vec2(h.x,-h.y)).rgb);
    vec3 e = safeHdr(texture(u_SceneTex,v_UV+vec2(-h.x,h.y)).rgb);
    vec3 peak = max(max(a,b),max(d,e));
    o_Color = vec4(max(peak-vec3(1.0),vec3(0)),dot((a+b+d+e)*0.25,vec3(0.35,0.45,0.20)));
}
)GLSL";

		constexpr const char* kBgVideoFS = R"GLSL(
#version 330 core
in vec2 v_UV;
uniform sampler2D u_Tex;
uniform int u_FlipY;
uniform int u_ForceOpaque;
uniform int u_Fxaa;
vec3 filterEdges(vec2 uv, vec3 center) {
    vec2 px=1.0/vec2(textureSize(u_Tex,0));
    const vec3 weights=vec3(.299,.587,.114);
    float nw=dot(texture(u_Tex,uv-px).rgb,weights);
    float se=dot(texture(u_Tex,uv+px).rgb,weights);
    float ne=dot(texture(u_Tex,uv+vec2(px.x,-px.y)).rgb,weights);
    float sw=dot(texture(u_Tex,uv+vec2(-px.x,px.y)).rgb,weights);
    float m=dot(center,weights);
    float lo=min(m,min(min(nw,ne),min(sw,se)));
    float hi=max(m,max(max(nw,ne),max(sw,se)));
    if(hi-lo<max(.03125,hi*.125)) return center;
    vec2 dir=vec2(sw+se-nw-ne,nw+sw-ne-se);
    float bias=max((nw+ne+sw+se)/32.0,1.0/128.0);
    dir=clamp(dir/(min(abs(dir.x),abs(dir.y))+bias),-8.0,8.0)*px;
    vec3 inner=.5*(texture(u_Tex,uv-dir/6.0).rgb+texture(u_Tex,uv+dir/6.0).rgb);
    vec3 wide=.5*inner+.25*(texture(u_Tex,uv-.5*dir).rgb+texture(u_Tex,uv+.5*dir).rgb);
    float luma=dot(wide,weights);
    return luma<lo || luma>hi ? inner : wide;
}
uniform vec4 u_UvRect; // xy = scale, zw = offset (centered 16:9 cover-fill crop!)
out vec4 o_Color;
void main() {
    vec2 uv = v_UV * u_UvRect.xy + u_UvRect.zw;
    if (u_FlipY != 0) uv.y = 1.0 - uv.y;
    vec4 c = texture(u_Tex, uv);
    if(u_Fxaa!=0) c.rgb=filterEdges(uv,c.rgb);
    o_Color = vec4(c.rgb, u_ForceOpaque != 0 ? 1.0 : c.a);
}
)GLSL";

		constexpr const char* kBloomBlurFS = R"GLSL(
#version 330 core
in vec2 v_UV;
uniform sampler2D u_SrcTex;
uniform vec3 u_Direction; // xy = texel step
uniform vec3 u_Gaussian[7];
out vec4 o_Color;
void main() {
    vec3 acc = texture(u_SrcTex, v_UV).rgb * u_Gaussian[0];
    for (int i = 1; i < 7; ++i) {
        vec2 off = u_Direction.xy * float(i);
        acc += (texture(u_SrcTex,v_UV+off).rgb + texture(u_SrcTex,v_UV-off).rgb)*u_Gaussian[i];
    }
    o_Color = vec4(acc, 1.0);
}
)GLSL";

		// R keeps 16 scene samples, G at texel zero is their filtered average.
		constexpr const char* kExposureFS = R"GLSL(
#version 330 core
uniform sampler2D u_Luma, u_Previous;
uniform int u_Advance;
uniform vec3 u_Spot[2];
out vec4 o_Color;
float measure() {
    float sum = 0.0, weight = 0.0;
    for (int y=0;y<4;y++) for (int x=0;x<4;x++) {
        float w = 0.8 + (x==1||x==2 ? 0.2 : 0.0) + (y==1||y==2 ? 0.2 : 0.0);
        float cell = 0.0;
        for (int k=0;k<8;k++) {
            vec2 uv = (vec2(x,y)+(vec2(k%4,k/4)+0.5)/vec2(4,2))*0.25;
            cell += textureLod(u_Luma,uv,0.0).a;
        }
        sum += w*cell*0.125;
        weight += w;
    }
    sum /= weight;
    weight = 1.0;
    for (int i=0;i<2;++i) if (u_Spot[i].z>0.0) {
        float spot = 0.0;
        for (int k=0;k<8;k++) {
            vec2 offset = (vec2(k%4,k/4)-vec2(1.5,0.5))*vec2(0.012,0.04);
            spot += textureLod(u_Luma,u_Spot[i].xy+offset,0.0).a;
        }
        sum += u_Spot[i].z * spot/(8.0*1.1);
        weight += u_Spot[i].z;
    }
    return sum/weight;
}
void main() {
    int index = int(gl_FragCoord.x);
    float value = index<u_Advance ? measure() : texelFetch(u_Previous,ivec2(index-u_Advance,0),0).g;
    float total = 0.0;
    if (index==0) {
        total = value*float(u_Advance);
        for (int i=0;i<16-u_Advance;i++) total+=texelFetch(u_Previous,ivec2(i,0),0).g;
    }
    o_Color = vec4(index==0 ? total/16.0 : value, value, 0, 1);
}
)GLSL";

		constexpr const char* kTonemapFS = R"GLSL(
#version 330 core
in vec2 v_UV;
uniform sampler2D u_SceneTex;
uniform sampler2D u_BloomTex;
uniform float u_Exposure;
uniform int u_AutoExposure;
uniform sampler2D u_ExposureHistory;
uniform int u_ToneMethod, u_SaturationPower;
uniform float u_ToneGamma, u_Saturation;
uniform vec3 u_ToneMin, u_ToneMax;
uniform vec4 u_Fade;
uniform int u_FadeMode;

// Analytic equivalent of the method 0 luminance/saturation LUT.
vec3 toneMapYbr(vec3 hdr) {
    float exposure = u_Exposure;
    if (u_AutoExposure!=0) {
        float measured = texelFetch(u_ExposureHistory,ivec2(0),0).r;
        exposure *= 0.5*(2.9*exp2(-1.8*measured)+0.4);
    }
    vec3 rgb = max(hdr,vec3(0.0)) * exposure;
    float y = dot(rgb,vec3(0.30,0.59,0.11));
    float luma = pow(1.0-exp(-min(16.0,y)),1.5*u_ToneGamma);
    float s = 2.0*luma-1.0;
    for (int i=0;i<u_SaturationPower;++i) {
        s *= s; s *= s; s *= s; s *= s;
    }
    vec3 color = luma + (rgb-y)*(luma*u_Saturation*(1.0-s)/max(y,1e-6));
    return clamp((color-u_ToneMin)/max(u_ToneMax-u_ToneMin,vec3(1e-5)),0.0,1.0);
}
uniform float u_BloomIntensity;
uniform vec3 u_BloomGain;
uniform int u_TransparentBg;
uniform int u_NprType;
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
    vec4 sceneSample = texture(u_SceneTex, v_UV);
    vec3 hdr = sceneSample.rgb + texture(u_BloomTex, v_UV).rgb * u_BloomIntensity * u_BloomGain;
    vec3 mapped;
    if (u_NprType == 1) mapped = clamp(hdr * (0.48 * u_Exposure), 0.0, 0.96);
    else if (u_ToneMethod == 0) mapped = toneMapYbr(hdr);
    else mapped = pow(acesFilm(hdr * u_Exposure),vec3(1.0/1.12));
    float outA = (u_TransparentBg != 0) ? clamp(sceneSample.a, 0.0, 1.0) : 1.0;
    if (u_Fade.a>0.) {
        if (u_FadeMode==0) mapped=mix(mapped,u_Fade.rgb,u_Fade.a);
        else if (u_FadeMode==2) mapped+=u_Fade.rgb*u_Fade.a;
        else mapped*=u_Fade.rgb*u_Fade.a;
    }
    o_Color = vec4(mapped, outA);
}
)GLSL";


        std::string lastShaderError;

#ifndef _WIN32
        std::string MobileShaderSource(const char* original, GLenum type, const char* label)
        {
            std::string source(original);
            // Strip any leading whitespace/newlines (raw string literals R"GLSL(\n#version...) start with '\n')
            const size_t firstNonWs = source.find_first_not_of(" \t\r\n");
            if (firstNonWs != std::string::npos && firstNonWs > 0)
                source.erase(0, firstNonWs);
            // Keep ALL Future Tone shaders in full highp FP32 (FP16/mediump overflows pow/normalize/IBL
            // and causes flickering white firefly spots through bloom!). Also sanitize HDR fragment outputs
            // against NaN/Inf/fireflies so malformed tangents/normals can never blow up into white blobs.
            auto sanitizeHdrFragment = [&](std::string& s) {
                if (type != GL_FRAGMENT_SHADER || !label) return;
                if (std::strstr(label, "esm") || std::strstr(label, "contour") ||
                    std::strstr(label, "exposure") || std::strstr(label, "Focus") ||
                    std::strstr(label, "sss_filter") || std::strstr(label, "sss_skin") || std::strstr(label, "tone_map") ||
                    std::strstr(label, "mlaa") || std::strstr(label, "Main"))
                    return;
                if (s.find("layout(location = 0) out vec4 result;") == std::string::npos)
                    return;
                const size_t mpos = s.find("void main()");
                if (mpos == std::string::npos) return;
                s.replace(mpos, 11, "void _ft_main()");
                s += "\nvoid main() {\n"
                     "    _ft_main();\n"
                     "    result.rgb = vec3(\n"
                     "        (isnan(result.x) || isinf(result.x) || result.x < 0.0) ? 0.0 : min(result.x, 16.0),\n"
                     "        (isnan(result.y) || isinf(result.y) || result.y < 0.0) ? 0.0 : min(result.y, 16.0),\n"
                     "        (isnan(result.z) || isinf(result.z) || result.z < 0.0) ? 0.0 : min(result.z, 16.0)\n"
                     "    );\n"
                     "}\n";
            };
            if (source.rfind("#version 300 es", 0) == 0)
            {
                sanitizeHdrFragment(source);
                return source;
            }
            const size_t vpos = source.find("#version");
            if (vpos != std::string::npos)
            {
                const size_t vend = source.find('\n', vpos);
                const size_t replaceLen = (vend == std::string::npos) ? source.size() : vend;
                source.replace(0, replaceLen, "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\nprecision highp samplerCube;");
            }
            else
            {
                source.insert(0, "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\nprecision highp samplerCube;\n");
            }
            static const std::regex reSkin(R"(layout\(std430,\s*binding\s*=\s*0\)\s*readonly buffer Skinning)");
            static const std::regex reUbo(R"(layout\(std140,\s*binding\s*=\s*\d+\))");
            static const std::regex reBind(R"(layout\(binding\s*=\s*\d+\)\s*)");
            static const std::regex reOut(R"(layout\(location\s*=\s*\d+\)\s*out)");
            static const std::regex reIn(R"(layout\(location\s*=\s*\d+\)\s*in)");
            static const std::regex reLod(R"(textureQueryLod\(\s*\w+\s*,[^;]+?\)\.x)");
            source = std::regex_replace(source, reSkin, "layout(std140) uniform Skinning");
            source = std::regex_replace(source, reUbo, "layout(std140)");
            source = std::regex_replace(source, reBind, "");
            if (type == GL_VERTEX_SHADER)
                source = std::regex_replace(source, reOut, "out");
            else
                source = std::regex_replace(source, reIn, "in");
            // GLSL ES 3.0 exposes explicit LOD sampling but no implicit LOD query.
            source = std::regex_replace(source, reLod, "0.0");
            sanitizeHdrFragment(source);
            return source;
        }

        void BindMobileShaderResources(u32 program, const char* source)
        {
            const std::string code(source);
            static const std::regex blocks(R"(layout\(std140,\s*binding\s*=\s*(\d+)\)\s*uniform\s+(\w+))");
            for (auto it=std::sregex_iterator(code.begin(),code.end(),blocks); it!=std::sregex_iterator(); ++it) {
                const GLuint block=gl.GetUniformBlockIndex(program,(*it)[2].str().c_str());
                if (block!=GL_INVALID_INDEX) gl.UniformBlockBinding(program,block,std::stoi((*it)[1]));
            }
            const GLuint skin=gl.GetUniformBlockIndex(program,"Skinning");
            if (skin!=GL_INVALID_INDEX) gl.UniformBlockBinding(program,skin,5);
            static const std::regex samplers(R"(layout\(binding\s*=\s*(\d+)\)\s*uniform\s+\w+\s+(\w+))");
            gl.UseProgram(program);
            for (auto it=std::sregex_iterator(code.begin(),code.end(),samplers); it!=std::sregex_iterator(); ++it)
                gl.Uniform1i(gl.GetUniformLocation(program,(*it)[2].str().c_str()),std::stoi((*it)[1]));
        }
#endif

		u32 CompileShader(GLenum type, const char* src, const char* label)
		{
			#ifndef _WIN32
            const auto mobileSource = MobileShaderSource(src, type, label);
            src = mobileSource.c_str();
#endif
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
				if (lastShaderError.empty())
				{
					lastShaderError = std::string("Shader ") + (label ? label : "?") + ": " + log;
					if (lastShaderError.size() > 96) lastShaderError.resize(96);
				}
				gl.DeleteShader(sh);
				return 0;
			}
			return sh;
		}


        std::filesystem::path shaderCacheRoot;
        std::filesystem::path textureCacheRoot;
        bool driverSupportsProgramBinary = false;

        std::filesystem::path ShaderCachePath(const char* vertex,const char* fragment)
        {
            if (shaderCacheRoot.empty()) return {};
            uint64_t hash=14695981039346656037ull;
            auto append=[&](const char* text) {
                for (const unsigned char* p=reinterpret_cast<const unsigned char*>(text); p && *p; ++p)
                    hash=(hash^*p)*1099511628211ull;
                hash=(hash^0xff)*1099511628211ull;
            };
#ifdef _WIN32
            append("desktop-glsl430-v2");
#else
            append("mobile-glsl300-v4-npr-mask");
#endif
            append(vertex); append(fragment);
            for (auto name:{GL_VENDOR,GL_RENDERER,GL_VERSION,0x8B8C /* GL_SHADING_LANGUAGE_VERSION */})
                append(reinterpret_cast<const char*>(glGetString(name)));
            std::ostringstream name; name << std::hex << hash << ".bin";
            return shaderCacheRoot/name.str();
        }

        u32 LinkProgram(const char* vsSrc, const char* fsSrc, const char* label)
		{
            const bool canBinaryCache = driverSupportsProgramBinary &&
                (gl.ProgramParameteri != nullptr && gl.GetProgramBinary != nullptr && gl.ProgramBinary != nullptr);
            const auto cachePath = canBinaryCache ? ShaderCachePath(vsSrc, fsSrc) : std::filesystem::path{};
            if (canBinaryCache && !cachePath.empty()) {
                std::ifstream file(cachePath,std::ios::binary);
                uint32_t header[3]={};
                if (file.read(reinterpret_cast<char*>(header),sizeof(header)) && header[0]==0x44565331 &&
                    header[2]>0 && header[2]<=64*1024*1024) {
                    std::vector<unsigned char> bytes(header[2]);
                    if (file.read(reinterpret_cast<char*>(bytes.data()),bytes.size())) {
                        const u32 program=gl.CreateProgram();
                        gl.ProgramBinary(program,header[1],bytes.data(),GLsizei(bytes.size()));
                        GLint valid=0;gl.GetProgramiv(program,GL_LINK_STATUS,&valid);
                        if (valid) {
#ifndef _WIN32
                            BindMobileShaderResources(program,vsSrc);
                            BindMobileShaderResources(program,fsSrc);
#endif
                            return program;
                        }
                        gl.DeleteProgram(program);
                    }
                }
            }
			const u32 vs = CompileShader(GL_VERTEX_SHADER, vsSrc, label);
			const u32 fs = CompileShader(GL_FRAGMENT_SHADER, fsSrc, label);
			if (!vs || !fs)
			{
				if (vs) gl.DeleteShader(vs);
				if (fs) gl.DeleteShader(fs);
				return 0;
			}
			const u32 prog = gl.CreateProgram();
            if (canBinaryCache && !cachePath.empty())
                gl.ProgramParameteri(prog, 0x8257 /* GL_PROGRAM_BINARY_RETRIEVABLE_HINT */, GL_TRUE);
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
				if (lastShaderError.empty())
				{
					lastShaderError = std::string("Link ") + (label ? label : "?") + ": " + log;
					if (lastShaderError.size() > 96) lastShaderError.resize(96);
				}
				gl.DeleteProgram(prog);
				return 0;
			}
#ifndef _WIN32
            BindMobileShaderResources(prog,vsSrc);
            BindMobileShaderResources(prog,fsSrc);
#endif
            if (canBinaryCache && !cachePath.empty()) {
                GLint length=0; gl.GetProgramiv(prog, 0x8741 /* GL_PROGRAM_BINARY_LENGTH */, &length);
                if (length>0 && length<=64*1024*1024) {
                    std::vector<unsigned char> bytes(length);
                    GLenum format=0;GLsizei written=0;
                    gl.GetProgramBinary(prog,length,&written,&format,bytes.data());
                    std::error_code ec;
                    std::filesystem::create_directories(cachePath.parent_path(),ec);
                    const auto temporary=cachePath.string()+".tmp";
                    std::ofstream output(temporary,std::ios::binary|std::ios::trunc);
                    const uint32_t header[]={0x44565331,format,uint32_t(written)};
                    if (written>0 && output.write(reinterpret_cast<const char*>(header),sizeof(header)) &&
                        output.write(reinterpret_cast<const char*>(bytes.data()),written)) {
                        output.close();
                        std::filesystem::rename(temporary,cachePath,ec);
                    }
                }
            }
			return prog;
		}

		#ifdef _WIN32
#include "DivaFT.inc"
#else
#include "DivaFTMobile.inc"
#endif

        u32 LinkFt(const char* vertex, const char* fragment, const std::string& flags = {})
        {
            auto specialize = [&](std::string code) {
                std::string defs;
                for (int i=0;i<16;++i)
                    defs += "#define _"+std::to_string(i)+" "+(i<int(flags.size()) ? flags[i] : '0')+"\n";
                code.insert(code.find('\n')+1,defs);
                return code;
            };
            for (const auto& pair : ftPairs)
                if (std::string(pair.vert)==vertex && std::string(pair.frag)==fragment)
                    return LinkProgram(specialize(pair.vs).c_str(),specialize(pair.fs).c_str(),fragment);
            return 0;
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

		// Glass eyes take part in scattering but do not generate normal edges.
		bool ScattersLight(const GpuMaterial& mat, bool toon)
		{
			return mat.shaderMode == 1 || mat.shaderMode == 5 ||
				(!toon && (mat.shaderMode == 11 ||
					(mat.shaderMode == 3 && mat.ambientColor.w < 1.f && !mat.anisoDirection)));
		}

		i32 ClassifyShaderMode(const std::string& sh, const std::string& matName, bool isCharacter)
		{
			if (sh == "STAGE") return 18;
			if (sh == "BLINN") return 19;
			if (sh == "SKIN") return 1;
			if (sh == "HAIR") return 2;
			if (sh == "CLOTH") return 3;
			if (sh == "SKY") return 4;
			if (sh == "EYEBALL" || sh == "EYELENS" || sh == "GLASEYE") return 5;
			if (sh == "WATER01") return 6;
			if (sh == "WATER02") return 13;
			if (sh == "SUN") return 14;
			if (sh == "STAR") return 15;
			if (sh == "FLOOR") return 16;
			if (sh == "FENCE" || sh == "FENCE_AL") return 17;

			if (sh == "ITEM") return 7;
			if (sh == "CONSTANT") return 8;
			if (sh == "LAMBERT") return 9;
			if (sh == "SILHOUET" || sh == "SILHOUETTE") return 10;
			if (sh == "TIGHTS") return 11;
			if (sh == "SIMPLE") return 12;
			return 0;
		}
	}

	Diva3DRenderer::~Diva3DRenderer()
	{
		DestroyGL();
	}

	i32 Diva3DRenderer::GetProcessMemoryMB()
	{
#if defined(__APPLE__)
		task_vm_info_data_t vmInfo {};
		mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
		if (task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&vmInfo), &count) == KERN_SUCCESS)
			return static_cast<i32>(vmInfo.phys_footprint / (1024ull * 1024ull));
#endif
		return 0;
	}

    void Diva3DRenderer::SetShaderCacheDirectory(const std::string& directory)
    {
        shaderCacheRoot = std::filesystem::u8path(directory);
        if (textureCacheRoot.empty() && !shaderCacheRoot.empty())
            textureCacheRoot = shaderCacheRoot.parent_path() / ".tex_cache";
    }

    void Diva3DRenderer::SetTextureCacheDirectory(const std::string& directory)
    {
        textureCacheRoot = std::filesystem::u8path(directory);
    }

    void Diva3DRenderer::SetAntiAliasing(i32 mode)
    {
        mode=std::clamp(mode,0,3);
        if(antiAliasing==mode) return;
        if((mode==3 || antiAliasing==3) && initialized) framebuffersDirty=true;
        antiAliasing=mode;
        bgCacheValid=false;
    }

    void Diva3DRenderer::SetQuality(i32 quality, i32 renderHeight)
    {
        const i32 clamped = std::clamp(quality, 0, 2);
        if (clamped == qualityLevel && requestedHeight == renderHeight) return;
        requestedHeight = renderHeight;
        qualityLevel = clamped;
        // Defer FBO recreation to BeginFrame() so UI/touch callbacks never issue GL calls
        // outside an active framebuffer/EAGLContext!
        if (initialized)
            framebuffersDirty = true;
    }

    void Diva3DRenderer::SetTextureQuality(i32 texQuality)
    {
        textureQualityLevel = std::clamp(texQuality, 0, 3);
    }

	bool Diva3DRenderer::InitGL(i32 width, i32 height)
	{
		lastError.clear();
		lastShaderError.clear();
		glGetIntegerv(GL_FRAMEBUFFER_BINDING,&outputFramebuffer);
        if (!gl.Init())
		{
			lastError = "GL symbols unavailable";
			std::fprintf(stderr, "[Diva3D] Failed to load OpenGL 3.3 Core entry points.\n");
			return false;
		}
		if (const char* envQ = std::getenv("PV_QUALITY"))
			qualityLevel = std::clamp(std::atoi(envQ), 0, 2);
		GLint alignVal = 256;
		glGetIntegerv(0x8A34 /* GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT */, &alignVal);
		uboAlign = static_cast<u32>(std::max<GLint>(16, alignVal));
		ssboAlign = uboAlign;
#ifdef _WIN32
		GLint ssboVal = 256;
		glGetIntegerv(0x90DF /* GL_SHADER_STORAGE_BUFFER_OFFSET_ALIGNMENT */, &ssboVal);
		if (ssboVal > 0) ssboAlign = static_cast<u32>(std::max<GLint>(16, ssboVal));
#endif
		auto alignUp = [](size_t sz, size_t a) { return ((sz + a - 1) / a) * a; };
		ftQuadStride = alignUp(sizeof(vec4) * 4, uboAlign);
		ftBatchStride = alignUp(sizeof(FtBatch), uboAlign);
		jointStride = alignUp(256 * 3 * sizeof(vec4), std::max<u32>(uboAlign, ssboAlign));
		ftQuadRingCap = ftQuadStride * 2048;
		ftBatchRingCap = ftBatchStride * 2048;
		jointRingCap = jointStride * 96;
		envTraceScene = (std::getenv("PV_TRACE_SCENE") != nullptr);
		envTraceTextures = (std::getenv("PV_TRACE_TEXTURES") != nullptr);
		envValidateFt = (std::getenv("PV_VALIDATE_FT") != nullptr);
		envRawShadow = (std::getenv("PV_RAW_SHADOW") != nullptr);
		envDisableContour = (std::getenv("PV_DISABLE_CONTOUR") != nullptr);
		envDisableMlaa = (std::getenv("PV_DISABLE_MLAA") != nullptr);
		outputWidth = width; outputHeight = height;
        fbWidth = std::max(1, width);
		fbHeight = std::max(1, height);

		if (const char* v = reinterpret_cast<const char*>(glGetString(GL_VERSION))) glVersionStr = v;
		if (const char* r = reinterpret_cast<const char*>(glGetString(GL_RENDERER))) glRendererStr = r;

		// Detect GPU texture compression, FBO float support, and binary shader formats
		hasS3TC = false;
		hasRGTC = false;
		hasBPTC = false;
		hasColorBufferFloat = false;
		hasColorBufferHalfFloat = false;
		hasFloatLinear = false;
		hasProgramBinary = false;
		maxAnisotropy = 1.0f;
		bool hasAnisoExt = false;
#ifdef _WIN32
		hasColorBufferFloat = true;
		hasColorBufferHalfFloat = true;
		hasFloatLinear = true;
#endif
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
				if (std::strstr(ext, "texture_compression_bptc")) hasBPTC = true;
				if (std::strstr(ext, "EXT_color_buffer_float")) hasColorBufferFloat = true;
				if (std::strstr(ext, "EXT_color_buffer_half_float")) hasColorBufferHalfFloat = true;
				if (std::strstr(ext, "OES_texture_float_linear")) hasFloatLinear = true;
				if (std::strstr(ext, "texture_filter_anisotropic")) hasAnisoExt = true;
			}
		}
		if (hasAnisoExt)
		{
			GLfloat maxA = 1.0f;
			glGetFloatv(0x84FF /* GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT */, &maxA);
			maxAnisotropy = std::clamp(maxA, 1.0f, 8.0f);
		}
		if (hasColorBufferFloat) hasColorBufferHalfFloat = true;
		GLint numBinFmts = 0;
		glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &numBinFmts);
		hasProgramBinary = (numBinFmts > 0);
		driverSupportsProgramBinary = hasProgramBinary;
		hdrInternalFmt = hasColorBufferHalfFloat ? GL_RGBA16F : GL_RGBA8;
		hdrPixelType = hasColorBufferHalfFloat ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE;

		#ifdef _WIN32
        glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS);
#endif
		gl.GenVertexArrays(1, &quadVao);
		gl.GenBuffers(kRingSlots, jointRing);
		gl.GenBuffers(kRingSlots, ftPostRing);
		gl.GenBuffers(kRingSlots, ftSceneRing);
		for (int i = 0; i < kRingSlots; ++i)
		{
			gl.BindBuffer(GL_UNIFORM_BUFFER, ftPostRing[i]);
			gl.BufferData(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(ftPostCap), nullptr, GL_DYNAMIC_DRAW);
			gl.BindBuffer(GL_UNIFORM_BUFFER, ftSceneRing[i]);
			gl.BufferData(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(ftSceneCap), nullptr, GL_DYNAMIC_DRAW);
			jointSlotCap[i] = 0;
			batchSlotCap[i] = 0;
			flagsSlotCap[i] = 0;
		}
		gl.BindBuffer(GL_UNIFORM_BUFFER, 0);
		jointBuffer = jointRing[0];

		// 1x1 fallback white and flat normal textures
		const u8 whitePx[4] = { 255, 255, 255, 255 };
		glGenTextures(1, &whiteTex);
		glBindTexture(GL_TEXTURE_2D, whiteTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, whitePx);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

		// get_shadow_stage takes the max of the color mask and ESM visibility.
		const u8 blackPx[4] = {};
		glGenTextures(1, &blackTex);
		glBindTexture(GL_TEXTURE_2D, blackTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, blackPx);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);

		const u8 normalPx[4] = { 128, 128, 255, 128 };
		glGenTextures(1, &flatNormalTex);
		glBindTexture(GL_TEXTURE_2D, flatNormalTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, normalPx);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

		if (!CreateShaders())
		{
			lastError = lastShaderError.empty() ? "CreateShaders failed" : lastShaderError;
			return false;
		}
		if (!CreateFramebuffers(fbWidth, fbHeight))
		{
			if (lastError.empty()) lastError = "CreateFramebuffers failed";
			return false;
		}

		initialized = true;
		return true;
	}

	bool Diva3DRenderer::CreateShaders()
	{
		mainProgram = LinkProgram(kMainVS, kMainFS, "DivaMain");
		if (mainProgram)
		{
			gl.UniformBlockBinding(mainProgram, gl.GetUniformBlockIndex(mainProgram, "SkinPalette"), 0);
			gl.UseProgram(mainProgram);
			auto ml = [&](const char* n) { return gl.GetUniformLocation(mainProgram, n); };
			mainLocs.u_World = ml("u_World");
			mainLocs.u_ViewProj = ml("u_ViewProj");
			mainLocs.u_UVMat0 = ml("u_UVMat0");
			mainLocs.u_UVMat1 = ml("u_UVMat1");
			mainLocs.u_UseSkinning = ml("u_UseSkinning");
			mainLocs.u_JointCount = ml("u_JointCount");
			mainLocs.u_HasDiffuse = ml("u_HasDiffuse");
			mainLocs.u_HasMask = ml("u_HasMask");
			mainLocs.u_HasNormal = ml("u_HasNormal");
			mainLocs.u_HasSpecular = ml("u_HasSpecular");
			mainLocs.u_HasTrans = ml("u_HasTrans");
			mainLocs.u_HasEnvironment = ml("u_HasEnvironment");
			mainLocs.u_HasShadow = ml("u_HasShadow");
			mainLocs.u_HasIbl = ml("u_HasIbl");
			mainLocs.u_ShadowPass = ml("u_ShadowPass");
			mainLocs.u_ContourView = ml("u_ContourView");
			mainLocs.u_ShadowVP = ml("u_ShadowVP");
			mainLocs.u_NormalIsBC5 = ml("u_NormalIsBC5");
			mainLocs.u_AnisoDirection = ml("u_AnisoDirection");
			mainLocs.u_ShaderMode = ml("u_ShaderMode");
			mainLocs.u_PunchThrough = ml("u_PunchThrough");
			mainLocs.u_UseVertexColor = ml("u_UseVertexColor");
			mainLocs.u_NoFog = ml("u_NoFog");
			mainLocs.u_HeightFog = ml("u_HeightFog");
			mainLocs.u_HeightColor = ml("u_HeightColor");
			mainLocs.u_MaskBlendMode = ml("u_MaskBlendMode");
			mainLocs.u_MaskUvIndex = ml("u_MaskUvIndex");
			mainLocs.u_DiffuseColor = ml("u_DiffuseColor");
			mainLocs.u_AmbientColor = ml("u_AmbientColor");
			mainLocs.u_SpecularColor = ml("u_SpecularColor");
			mainLocs.u_EmissionColor = ml("u_EmissionColor");
			mainLocs.u_Shininess = ml("u_Shininess");
			mainLocs.u_Reflectivity = ml("u_Reflectivity");
			mainLocs.u_BumpDepth = ml("u_BumpDepth");
			mainLocs.u_CameraPos = ml("u_CameraPos");
			mainLocs.u_LightDir = ml("u_LightDir");
			mainLocs.u_LightDiffuse = ml("u_LightDiffuse");
			mainLocs.u_LightAmbient = ml("u_LightAmbient");
			mainLocs.u_LightSpecular = ml("u_LightSpecular");
			mainLocs.u_SkyZenith = ml("u_SkyZenith");
			mainLocs.u_SkyHorizon = ml("u_SkyHorizon");
			mainLocs.u_GroundBounce = ml("u_GroundBounce");
			mainLocs.u_FogDensity = ml("u_FogDensity");
			mainLocs.u_FogStart = ml("u_FogStart");
			mainLocs.u_FogEnd = ml("u_FogEnd");
			mainLocs.u_FogColor = ml("u_FogColor");
			mainLocs.u_NprType = ml("u_NprType");
			mainLocs.u_Character = ml("u_Character");
			// Bind static sampler units once
			gl.Uniform1i(ml("u_DiffuseTex"), 0);
			gl.Uniform1i(ml("u_MaskTex"), 1);
			gl.Uniform1i(ml("u_NormalTex"), 2);
			gl.Uniform1i(ml("u_SpecularTex"), 3);
			gl.Uniform1i(ml("u_TransTex"), 4);
			gl.Uniform1i(ml("u_ShadowDepth"), 5);
			// Keep IBL and fog on the same units as the FT shaders. Both draw
			// paths cache these bindings across mixed material draws.
			gl.Uniform1i(ml("u_Irradiance"), 9);
			gl.Uniform1i(ml("u_Gloss"), 10);
			gl.Uniform1i(ml("u_Rough"), 11);
			gl.Uniform1i(ml("u_ShadowGloss"), 12);
			gl.Uniform1i(ml("u_ShadowRough"), 13);
			gl.Uniform1i(ml("u_Environment"), 6);
			gl.Uniform1i(ml("u_FogMap"), 14);
		}
		weatherProgram=LinkProgram(kWeatherVS,kWeatherFS,"StageWeather");
		if (weatherProgram)
		{
			auto wl = [&](const char* n) { return gl.GetUniformLocation(weatherProgram, n); };
			weatherLocs.view = wl("view");
			weatherLocs.proj = wl("proj");
			weatherLocs.mode = wl("mode");
			weatherLocs.volume = wl("volume");
			weatherLocs.base = wl("base");
			weatherLocs.velocity = wl("velocity");
			weatherLocs.variation = wl("variation");
			weatherLocs.params = wl("params");
			weatherLocs.color = wl("color");
			weatherLocs.sprite = wl("sprite");
			weatherLocs.textured = wl("textured");
			gl.UseProgram(weatherProgram);
			gl.Uniform1i(weatherLocs.sprite, 0);
		}
		focusProgram=LinkProgram(kFullscreenVS,kFocusFS,"DivaFocus");
		if (focusProgram)
		{
			auto fl = [&](const char* n) { return gl.GetUniformLocation(focusProgram, n); };
			focusLocs.sceneTex = fl("sceneTex");
			focusLocs.depthTex = fl("depthTex");
			focusLocs.camera = fl("camera");
			focusLocs.focus = fl("focus");
			focusLocs.grade = fl("grade");
			gl.UseProgram(focusProgram);
			gl.Uniform1i(focusLocs.sceneTex, 0);
			gl.Uniform1i(focusLocs.depthTex, 1);
		}
		skyBgProgram = LinkProgram(kFullscreenVS, kSkyBgFS, "DivaSkyBg");
		if (skyBgProgram)
		{
			skyBgLocs.u_SkyZenith = gl.GetUniformLocation(skyBgProgram, "u_SkyZenith");
			skyBgLocs.u_SkyHorizon = gl.GetUniformLocation(skyBgProgram, "u_SkyHorizon");
			skyBgLocs.u_GroundBounce = gl.GetUniformLocation(skyBgProgram, "u_GroundBounce");
		}
		bgVideoProgram = LinkProgram(kFullscreenVS, kBgVideoFS, "DivaBgVideo");
		if (bgVideoProgram)
		{
			gl.UseProgram(bgVideoProgram);
			gl.Uniform1i(gl.GetUniformLocation(bgVideoProgram, "u_Tex"), 0);
			fxaaLoc=gl.GetUniformLocation(bgVideoProgram,"u_Fxaa");
            bgVideoFlipLoc = gl.GetUniformLocation(bgVideoProgram, "u_FlipY");
			bgVideoOpaqueLoc = gl.GetUniformLocation(bgVideoProgram, "u_ForceOpaque");
			bgVideoUvRectLoc = gl.GetUniformLocation(bgVideoProgram, "u_UvRect");
		}
		bloomBrightProgram = LinkProgram(kFullscreenVS, kBloomBrightFS, "DivaBloomBright");
		if (bloomBrightProgram)
		{
			bloomBrightLocs.u_SceneTex = gl.GetUniformLocation(bloomBrightProgram, "u_SceneTex");
			gl.UseProgram(bloomBrightProgram);
			gl.Uniform1i(bloomBrightLocs.u_SceneTex, 0);
		}
		bloomBlurProgram = LinkProgram(kFullscreenVS, kBloomBlurFS, "DivaBloomBlur");
		if (bloomBlurProgram)
		{
			bloomBlurLocs.u_SrcTex = gl.GetUniformLocation(bloomBlurProgram, "u_SrcTex");
			bloomBlurLocs.u_Direction = gl.GetUniformLocation(bloomBlurProgram, "u_Direction");
			bloomBlurLocs.u_Gaussian = gl.GetUniformLocation(bloomBlurProgram, "u_Gaussian[0]");
			gl.UseProgram(bloomBlurProgram);
			gl.Uniform1i(bloomBlurLocs.u_SrcTex, 0);
		}
		exposureProgram = LinkProgram(kFullscreenVS,kExposureFS,"DivaExposure");
		if (exposureProgram)
		{
			exposureLocs.u_Luma = gl.GetUniformLocation(exposureProgram, "u_Luma");
			exposureLocs.u_Previous = gl.GetUniformLocation(exposureProgram, "u_Previous");
			exposureLocs.u_Advance = gl.GetUniformLocation(exposureProgram, "u_Advance");
			exposureLocs.u_Spot = gl.GetUniformLocation(exposureProgram, "u_Spot[0]");
			gl.UseProgram(exposureProgram);
			gl.Uniform1i(exposureLocs.u_Luma, 0);
			gl.Uniform1i(exposureLocs.u_Previous, 1);
		}
		int major=0,minor=0;
        glGetIntegerv(0x821B /* GL_MAJOR_VERSION */,&major); glGetIntegerv(0x821C /* GL_MINOR_VERSION */,&minor);
        #ifdef _WIN32
        if (major*10+minor>=43)
#else
        if (major>=3)
#endif
        {
            if (envValidateFt)
            {
                int ok = 0, linked = 0, variants = 0;
                for (const auto& pair : ftPairs) {
                    std::istringstream input(pair.variants);
                    std::string flags;
                    bool first=true;
                    while (input>>flags) {
                        ++variants;
                        const u32 program = LinkFt(pair.vert,pair.frag,flags);
                        if (program) { gl.DeleteProgram(program); ++linked; if (first) ++ok; }
                        else std::fprintf(stderr,"[FT] failed %s %s\n",pair.frag,flags.c_str());
                        first=false;
                    }
                }
                std::printf("[FT] linked %d/%d variants\n",linked,variants);
                std::printf("[FT] linked %d/%zu base programs\n",ok,sizeof(ftPairs)/sizeof(ftPairs[0]));
            }
            gl.GenBuffers(1,&ftEye);
            {
                constexpr float scale = 0.02f, n = 1.45f;
                const float f = (1.0f - n) / (1.0f + n);
                const vec3 cornea = scale * vec3(1.0f, 1.2f, 0.45f);
                const vec3 iris = scale * vec3(1.0f, 1.2f, 0.25f);
                const vec3 pupil = scale * vec3(0.5f, 0.6f, 0.4f);
                auto ellipsoid = [](vec3 r) { return vec4(vec3(1.0f) / (r * r), -1.0f); };
                const vec4 optics[13] = {
                    vec4(vec3(ellipsoid(cornea)), cornea.z * cornea.z), vec4(cornea, 1.0f),
                    vec4(5.0f, 5.0f, 0.5f, 0.5f), vec4(0.0f), vec4(1.0f), vec4(2.5f, 2.5f, 0.5f, 0.5f),
                    vec4(1.0f - f * f, f * f, 0.0f, 0.0f), vec4(1.0f / (n * n), 1.0f - 1.0f / (n * n), 1.0f / n, 0.0f),
                    vec4(n * n, 1.0f - n * n, n, 0.0f),
                    ellipsoid(iris), ellipsoid(cornea), ellipsoid(pupil),
                    vec4(1.0f / (5.0f * iris.x), 1.0f / (5.0f * iris.y), 0.85f / scale * 1.442695f, -0.2f * scale)
                };
                gl.BindBuffer(GL_UNIFORM_BUFFER, ftEye);
                gl.BufferData(GL_UNIFORM_BUFFER, sizeof(optics), optics, GL_STATIC_DRAW);
            }
            gl.GenBuffers(kRingSlots, ftBatchRing);
            gl.GenBuffers(kRingSlots, ftQuadRing);
            gl.GenBuffers(1,&ftParams);
            ftBatch = ftBatchRing[0];
            ftQuad = ftQuadRing[0];
            ftContour=LinkFt("contour","contour","0");
            ftContourNpr=LinkFt("contour_npr","contour_npr","0");
            ftEdge=LinkFt("mlaa_edge","mlaa_edge","00");
            ftArea=LinkFt("mlaa_area","mlaa_area","02");
            ftBlend=LinkFt("mlaa_blend","mlaa_blend","00");
            ftEsmGauss=LinkFt("esm_gauss","esm_gauss","0");
            ftEsmMin=LinkFt("esm_filter_min","esm_filter_min");
            ftEsmErode=LinkFt("esm_filter_erosion","esm_filter_erosion");
            ftReduce=LinkFt("reduce_tex_reduce_4","reduce_tex_reduce_4");
            ftMinify=LinkFt("exposure_minify","exposure_minify");
            ftMeasure=LinkFt("exposure_measure","exposure_measure");
            ftAverage=LinkFt("exposure_average","exposure_average");
            ftCone=LinkFt("pp_gauss_cone","pp_gauss_cone");
            ftComposite=LinkFt("reduce_tex_reduce_composite_4","reduce_tex_reduce_composite_4");
            ftExtract = LinkFt("reduce_tex_reduce_4_extract","reduce_tex_reduce_4_extract");
            ftMin = LinkFt("sss_filter_min","sss_filter_min");
            ftMinNpr = LinkFt("sss_filter_min","sss_filter_min_npr");
            ftScatter = LinkFt("sss_filter_gauss_2d","sss_filter_gauss_2d");
            ftGaussian = LinkFt("pp_gauss_usual","pp_gauss_usual");
            ftNpr = LinkFt("tone_map_npr1","tone_map_npr1","00");
            ftYcc = LinkFt("tone_map","tone_map","00");
            ftLinear = LinkFt("tone_map","tone_map","10");
            ftLinear2 = LinkFt("tone_map","tone_map","20");
            glGenTextures(1, &toneMapLutTex);
            glBindTexture(GL_TEXTURE_2D, toneMapLutTex);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glBindTexture(GL_TEXTURE_2D, 0);
        }
        tonemapProgram = LinkProgram(kFullscreenVS, kTonemapFS, "DivaTonemap");
		if (tonemapProgram)
		{
			auto tl = [&](const char* n) { return gl.GetUniformLocation(tonemapProgram, n); };
			tonemapLocs.u_SceneTex = tl("u_SceneTex");
			tonemapLocs.u_BloomTex = tl("u_BloomTex");
			tonemapLocs.u_ExposureHistory = tl("u_ExposureHistory");
			tonemapLocs.u_AutoExposure = tl("u_AutoExposure");
			tonemapLocs.u_NprType = tl("u_NprType");
			tonemapLocs.u_Exposure = tl("u_Exposure");
			tonemapLocs.u_ToneMethod = tl("u_ToneMethod");
			tonemapLocs.u_SaturationPower = tl("u_SaturationPower");
			tonemapLocs.u_ToneGamma = tl("u_ToneGamma");
			tonemapLocs.u_Saturation = tl("u_Saturation");
			tonemapLocs.u_Fade = tl("u_Fade");
			tonemapLocs.u_FadeMode = tl("u_FadeMode");
			tonemapLocs.u_ToneMin = tl("u_ToneMin");
			tonemapLocs.u_ToneMax = tl("u_ToneMax");
			tonemapLocs.u_BloomIntensity = tl("u_BloomIntensity");
			tonemapLocs.u_BloomGain = tl("u_BloomGain");
			tonemapLocs.u_TransparentBg = tl("u_TransparentBg");
			gl.UseProgram(tonemapProgram);
			gl.Uniform1i(tonemapLocs.u_SceneTex, 0);
			gl.Uniform1i(tonemapLocs.u_BloomTex, 1);
			gl.Uniform1i(tonemapLocs.u_ExposureHistory, 2);
		}
		gl.UseProgram(0);
		return mainProgram && exposureProgram && skyBgProgram && bloomBrightProgram && bloomBlurProgram && tonemapProgram;
	}

	void Diva3DRenderer::UpdateToneMapLut()
	{
		if (!toneMapLutTex) return;
		if (std::abs(curLight.toneGamma - lastLutGamma) < 1e-4f &&
			std::abs(curLight.saturation - lastLutSat) < 1e-4f &&
			curLight.saturationPower == lastLutSatPow)
			return;
		lastLutGamma = curLight.toneGamma;
		lastLutSat = curLight.saturation;
		lastLutSatPow = curLight.saturationPower;

		// Authentic SEGA Future Tone YCC Exponent LUT (512x1 RGBA16F):
		// .y (G) = tone-mapped luma, .w (A) = chroma scale / y
		constexpr int N = 512;
		std::vector<f32> lut(N * 4, 0.0f);
		const f32 gammaPow = 1.5f * std::max(0.05f, curLight.toneGamma);
		const int satPow = std::clamp(curLight.saturationPower, 0, 8);
		for (int i = 0; i < N; ++i)
		{
			const f32 y = (static_cast<f32>(i) / static_cast<f32>(N)) * 16.0f;
			const f32 luma = std::pow(std::max(0.0f, 1.0f - std::exp(-y)), gammaPow);
			f32 s = 2.0f * luma - 1.0f;
			for (int p = 0; p < satPow; ++p)
			{
				s *= s; s *= s; s *= s; s *= s;
			}
			const f32 sat = (y > 1e-5f) ? (luma * curLight.saturation * (1.0f - s) / y) : 0.0f;
			lut[i * 4 + 0] = luma;
			lut[i * 4 + 1] = luma;
			lut[i * 4 + 2] = sat;
			lut[i * 4 + 3] = sat;
		}
		gl.ActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, toneMapLutTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, N, 1, 0, GL_RGBA, GL_FLOAT, lut.data());
		glBindTexture(GL_TEXTURE_2D, 0);
	}

	bool Diva3DRenderer::LoadIbl(const std::vector<u8>& bytes)
	{
		if (iblTextures[0] && !iblTexturesOwnedByCache)
		{
			glDeleteTextures(5, iblTextures);
		}
		std::fill_n(iblTextures, 5, 0u);
		iblTexturesOwnedByCache = false;
		hasIblDiffCoef = false;
		iblLitDir[0] = vec3(0.45f, 0.72f, 0.55f);
		iblLitDir[1] = vec3(0.35f, 0.80f, 0.45f);
		iblLitDir[2] = vec3(-0.45f, -0.72f, -0.55f);
		iblLitCol[0] = vec3(0.55f);
		iblLitCol[1] = vec3(0.55f);
		iblLitCol[2] = vec3(0.20f);
		for (int s = 0; s < 2; ++s)
			for (int c = 0; c < 3; ++c)
				iblDiffCoef[s][c] = mat4(0.0f);
		exposureTick = -1;
		auto buildSyntheticStudioIbl = [&]() {
			// Synthesize balanced studio HDR cubemaps so Future Tone PBR shaders (skin/hair/cloth/eye)
			// always remain active even on stages that ship without an .ibl file (e.g. PV 242, PV 249).
			constexpr int kSz = 16;
			gl.ActiveTexture(GL_TEXTURE0);
			glGenTextures(5, iblTextures);
			auto faceDir = [](int face, float u, float v) -> vec3 {
				switch (face)
				{
				case 0: return glm::normalize(vec3( 1.0f, -v, -u));
				case 1: return glm::normalize(vec3(-1.0f, -v,  u));
				case 2: return glm::normalize(vec3( u,  1.0f,  v));
				case 3: return glm::normalize(vec3( u, -1.0f, -v));
				case 4: return glm::normalize(vec3( u, -v,  1.0f));
				default: return glm::normalize(vec3(-u, -v, -1.0f));
				}
			};
			std::vector<f32> pixels(static_cast<size_t>(kSz) * kSz * 4);
			for (int mapIdx = 0; mapIdx < 5; ++mapIdx)
			{
				const float scale = (mapIdx == 0) ? 0.58f : (mapIdx == 1 ? 0.85f : (mapIdx == 2 ? 0.65f : 0.40f));
				glBindTexture(GL_TEXTURE_CUBE_MAP, iblTextures[mapIdx]);
				for (int f = 0; f < 6; ++f)
				{
					for (int y = 0; y < kSz; ++y)
					{
						for (int x = 0; x < kSz; ++x)
						{
							const float u = (static_cast<float>(x) + 0.5f) / kSz * 2.0f - 1.0f;
							const float v = (static_cast<float>(y) + 0.5f) / kSz * 2.0f - 1.0f;
							const vec3 d = faceDir(f, u, v);
							const float up = std::clamp(d.y * 0.5f + 0.5f, 0.0f, 1.0f);
							const vec3 hemi = glm::mix(vec3(0.36f, 0.36f, 0.42f), vec3(0.88f, 0.92f, 1.00f), up);
							const float key = std::pow(std::max(0.0f, glm::dot(d, glm::normalize(vec3(0.45f, 0.72f, 0.55f)))), mapIdx == 1 ? 8.0f : 2.0f);
							const vec3 c = (hemi + vec3(0.45f, 0.44f, 0.42f) * key) * scale;
							const size_t o = (static_cast<size_t>(y) * kSz + x) * 4;
							pixels[o + 0] = c.r;
							pixels[o + 1] = c.g;
							pixels[o + 2] = c.b;
							pixels[o + 3] = 1.0f;
						}
					}
					glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X + f, 0, GL_RGBA16F, kSz, kSz, 0, GL_RGBA, GL_FLOAT, pixels.data());
				}
				glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
				const bool canMipHalfFloat = hasColorBufferHalfFloat && gl.GenerateMipmap != nullptr;
				glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MIN_FILTER, canMipHalfFloat ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
				glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_CUBE_MAP, 0x8072 /* WRAP_R */, GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_CUBE_MAP, GL_TEXTURE_MAX_LEVEL, canMipHalfFloat ? 2 : 0);
				if (canMipHalfFloat) gl.GenerateMipmap(GL_TEXTURE_CUBE_MAP);
			}
			glBindTexture(GL_TEXTURE_CUBE_MAP, 0);
		};
		if (bytes.empty()) { buildSyntheticStudioIbl(); return false; }
		const std::string header(reinterpret_cast<const char*>(bytes.data()), std::min<size_t>(bytes.size(),65536));
		const size_t marker = header.find("\nBINARY\n");
		if (marker == std::string::npos) { buildSyntheticStudioIbl(); return false; }
		size_t cursor = marker+8;
		std::istringstream input(header.substr(0,marker));
		std::string line, format;
		if (!std::getline(input,line)) return false;
		if (!line.empty() && line.back() == '\r') line.pop_back();
		if (line != "VF5_IBL") return false;
		int dims[6] = {};
		bool gotMap[6] = {};
		while (std::getline(input, line))
		{
			if (!line.empty() && line.back() == '\r') line.pop_back();
			if (line == "LIT_DIR")
			{
				int id = -1; vec3 d(0.0f);
				if ((input >> id >> d.x >> d.y >> d.z) && id >= 0 && id < 4)
					iblLitDir[id] = (glm::length(d) > 1e-5f) ? glm::normalize(d) : vec3(0, 1, 0);
			}
			else if (line == "LIT_COL")
			{
				int id = -1; vec3 col(0.0f);
				if ((input >> id >> col.x >> col.y >> col.z) && id >= 0 && id < 4)
					iblLitCol[id] = col;
			}
			else if (line == "DIFF_COEF")
			{
				int id = -1;
				if ((input >> id) && id >= 0 && id < 2)
				{
					bool ok = true;
					for (int c = 0; c < 3 && ok; ++c)
					{
						mat4 m(0.0f);
						for (int r = 0; r < 4 && ok; ++r)
							for (int k = 0; k < 4 && ok; ++k)
								if (!(input >> m[k][r])) ok = false;
						iblDiffCoef[id][c] = m;
					}
					if (ok && id == 1) hasIblDiffCoef = true;
				}
			}
			else if (line == "LIGHT_MAP")
			{
				int id = -1, w = 0, h = 0;
				if ((input >> id >> format >> w >> h) && id >= 0 && id < 6 &&
					format == "RGBA16F_CUBE" && w >= 1 && w <= 2048 && w == h)
				{
					dims[id] = w;
					gotMap[id] = true;
				}
			}
		}
		size_t total = 0;
		for (int i = 0; i < 6; ++i)
		{
			if (!gotMap[i] || (i == 1 && dims[1] != dims[0] / 2)) return false;
			total += size_t(dims[i]) * dims[i] * 6 * 8;
		}
		if (total > bytes.size()-cursor) return false;
		gl.ActiveTexture(GL_TEXTURE0);
		glGenTextures(5,iblTextures);
		for (int i=0;i<6;++i)
		{
			const int w=dims[i], level=i==1 ? 1 : 0;
			const size_t stride=size_t(w)*w*8;
			glBindTexture(GL_TEXTURE_CUBE_MAP,iblTextures[i<2 ? 0 : i-1]);
			for (int f=0;f<6;f++,cursor+=stride)
				glTexImage2D(GL_TEXTURE_CUBE_MAP_POSITIVE_X+f,level,GL_RGBA16F,w,w,0,
					GL_RGBA,GL_HALF_FLOAT,bytes.data()+cursor);
			glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
			const bool canMipHalfFloat = hasColorBufferHalfFloat && gl.GenerateMipmap != nullptr;
			const bool hasMips = (i < 2) || canMipHalfFloat;
			glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MIN_FILTER,hasMips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
			glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_CUBE_MAP,0x8072 /* WRAP_R */,GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MAX_LEVEL,i<2 ? 1 : (canMipHalfFloat ? 2 : 0));
			if (i>=2 && canMipHalfFloat) gl.GenerateMipmap(GL_TEXTURE_CUBE_MAP);
		}
		glBindTexture(GL_TEXTURE_CUBE_MAP,0);
		return true;
	}

	bool Diva3DRenderer::PreloadIbl(const std::string& key, const std::vector<u8>& bytes)
	{
		if (key.empty()) return false;
		if (cachedIblSets.count(key) != 0) return true;
		// Preserve currently bound IBL state while uploading the cached cubemap set
		u32 prevTex[5]; std::copy_n(iblTextures, 5, prevTex);
		vec3 prevDir[4]; std::copy_n(iblLitDir, 4, prevDir);
		vec3 prevCol[4]; std::copy_n(iblLitCol, 4, prevCol);
		mat4 prevCoef[2][3]; std::memcpy(prevCoef, iblDiffCoef, sizeof(prevCoef));
		const bool prevHasCoef = hasIblDiffCoef;
		const bool prevOwnedByCache = iblTexturesOwnedByCache;
		const i32 prevExpTick = exposureTick;
		// Temporarily detach active handles so LoadIbl does not delete them
		std::fill_n(iblTextures, 5, 0u);
		iblTexturesOwnedByCache = false;
		LoadIbl(bytes);
		CachedIblSet entry {};
		std::copy_n(iblTextures, 5, entry.textures);
		std::copy_n(iblLitDir, 4, entry.litDir);
		std::copy_n(iblLitCol, 4, entry.litCol);
		std::memcpy(entry.diffCoef, iblDiffCoef, sizeof(entry.diffCoef));
		entry.hasDiffCoef = hasIblDiffCoef;
		cachedIblSets[key] = entry;
		// Restore previous active IBL
		std::copy_n(prevTex, 5, iblTextures);
		std::copy_n(prevDir, 4, iblLitDir);
		std::copy_n(prevCol, 4, iblLitCol);
		std::memcpy(iblDiffCoef, prevCoef, sizeof(prevCoef));
		hasIblDiffCoef = prevHasCoef;
		iblTexturesOwnedByCache = prevOwnedByCache;
		exposureTick = prevExpTick;
		return true;
	}

	bool Diva3DRenderer::BindCachedIbl(const std::string& key)
	{
		auto it = cachedIblSets.find(key);
		if (it == cachedIblSets.end()) return false;
		if (iblTextures[0] && !iblTexturesOwnedByCache)
			glDeleteTextures(5, iblTextures);
		const auto& e = it->second;
		std::copy_n(e.textures, 5, iblTextures);
		std::copy_n(e.litDir, 4, iblLitDir);
		std::copy_n(e.litCol, 4, iblLitCol);
		std::memcpy(iblDiffCoef, e.diffCoef, sizeof(iblDiffCoef));
		hasIblDiffCoef = e.hasDiffCoef;
		iblTexturesOwnedByCache = true;
		exposureTick = -1;
		return true;
	}

	void Diva3DRenderer::SetToonProbe(const std::string& key)
    {
        const auto it = cachedIblSets.find(key);
        toonProbe = it != cachedIblSets.end() && it->second.hasDiffCoef ? &it->second : nullptr;
    }

    void Diva3DRenderer::ClearIblCache()
    {
        toonProbe = nullptr;
		for (auto& [_, e] : cachedIblSets)
			if (e.textures[0]) glDeleteTextures(5, e.textures);
		cachedIblSets.clear();
		if (iblTexturesOwnedByCache)
		{
			std::fill_n(iblTextures, 5, 0u);
			iblTexturesOwnedByCache = false;
		}
	}

	// Four glow levels, scene luminance, history input and averaged exposure.
	static constexpr int meterW[]={256,128,64,32,8,32,1};
	static constexpr int meterH[]={144,72,36,18,8,1,1};

	void Diva3DRenderer::ComputeOutputViewport(i32& vx, i32& vy, i32& vw, i32& vh) const
	{
		// Center the authentic 16:9 3D render and scale it proportionally until all black bars are gone!
		constexpr double kAspect16x9 = 16.0 / 9.0;
		const i32 outW = std::max(1, outputWidth);
		const i32 outH = std::max(1, outputHeight);
		const double outAspect = static_cast<double>(outW) / static_cast<double>(outH);
		if (outAspect < kAspect16x9)
		{
			vh = outH;
			vw = std::max(outW, static_cast<i32>(std::lround(static_cast<double>(outH) * kAspect16x9)));
		}
		else
		{
			vw = outW;
			vh = std::max(outH, static_cast<i32>(std::lround(static_cast<double>(outW) / kAspect16x9)));
		}
		vx = (outW - vw) / 2;
		vy = (outH - vh) / 2;
	}

	bool Diva3DRenderer::NeedsCoverCrop() const
	{
		constexpr double kAspect16x9 = 16.0 / 9.0;
		const double outAspect = static_cast<double>(std::max(1, outputWidth)) / static_cast<double>(std::max(1, outputHeight));
		return std::abs(outAspect - kAspect16x9) > 0.005;
	}

	vec4 Diva3DRenderer::ComputeCoverUvRect() const
	{
		// Exact proportional 16:9 centered cover-fill via UV crop (ZERO negative glViewport,
		// so Apple Metal / GLES3 / Adreno / Mali never clamp or leave bottom/side black bars!).
		constexpr double kAspect16x9 = 16.0 / 9.0;
		const double outAspect = static_cast<double>(std::max(1, outputWidth)) / static_cast<double>(std::max(1, outputHeight));
		f32 sx = 1.0f, sy = 1.0f;
		if (outAspect < kAspect16x9)
			sx = static_cast<f32>(outAspect / kAspect16x9);
		else if (outAspect > kAspect16x9)
			sy = static_cast<f32>(kAspect16x9 / outAspect);
		return vec4(sx, sy, (1.0f - sx) * 0.5f, (1.0f - sy) * 0.5f);
	}

	bool Diva3DRenderer::EnsureBgCacheFbo()
	{
		if (!bgVideoProgram) return false;
		if (bgCacheFbo && bgCacheTex) return true;
		gl.GenFramebuffers(1, &bgCacheFbo);
		glGenTextures(1, &bgCacheTex);
		glBindTexture(GL_TEXTURE_2D, bgCacheTex);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, fbWidth, fbHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		gl.BindFramebuffer(GL_FRAMEBUFFER, bgCacheFbo);
		gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, bgCacheTex, 0);
		if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
		{
			gl.DeleteFramebuffers(1, &bgCacheFbo); bgCacheFbo = 0;
			glDeleteTextures(1, &bgCacheTex); bgCacheTex = 0;
			return false;
		}
		return true;
	}

	bool Diva3DRenderer::CreateFramebuffers(i32 w, i32 h)
	{
		GLint curFb = 0;
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &curFb);
		if (curFb != static_cast<GLint>(hdrFbo) && curFb != static_cast<GLint>(hdrColorOnlyFbo))
			outputFramebuffer = curFb;
		DestroyFramebuffers();
        outputWidth=w; outputHeight=h;
        i32 targetH = h;
        if (qualityLevel == 0)
        {
#ifdef _WIN32
            targetH = std::min(h, 720);
#else
            targetH = std::min(h, 720);
#endif
            activeShadowSize = 512;
        }
        else if (qualityLevel == 1)
        {
#ifdef _WIN32
            targetH = std::min(h, 900);
#else
            targetH = std::min(h, 900);
#endif
            activeShadowSize = 768;
        }
        else
        {
#ifndef _WIN32
            targetH = std::min(h, 1080);
#else
            targetH = h;
#endif
            activeShadowSize = 1536;
        }
        if (requestedHeight >= 0)
        {
#ifdef _WIN32
            targetH = (requestedHeight == 0) ? h : requestedHeight;
#else
            // Allow crisp Native Retina up to 1440p height on mobile/iPad
            targetH = (requestedHeight == 0) ? std::min(h, 1440) : std::min(requestedHeight, 1440);
#endif
        }
        if (const char* envScale = std::getenv("PV_RENDER_SCALE"))
        {
            const float parsed = std::strtof(envScale, nullptr);
            if (parsed >= 0.35f && parsed <= 1.0f)
                targetH = std::max(1, static_cast<i32>(std::round(h * parsed)));
        }
        // Render natively in exact 16:9 so cameras, stage cards, and AET overlays match arcade framing 1:1;
        // ComputeOutputViewport() then centers and scales proportionally to fill any 4:3 iPad or ultrawide screen!
        fbHeight = std::max(1, targetH);
        fbWidth = std::max(1, static_cast<i32>(std::lround(static_cast<double>(fbHeight) * (16.0 / 9.0))));
        GLint limit = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &limit);
        if (limit > 0 && (fbWidth > limit || fbHeight > limit))
        {
            const double clampS = static_cast<double>(limit) / static_cast<double>(std::max(fbWidth, fbHeight));
            fbWidth = std::max(1, static_cast<i32>(std::floor(fbWidth * clampS)));
            fbHeight = std::max(1, static_cast<i32>(std::floor(fbHeight * clampS)));
        }
        if (envTraceScene)
            std::printf("[PV3D] render=%dx%d window=%dx%d quality=%d\n", fbWidth,fbHeight,outputWidth,outputHeight,qualityLevel);

		gl.GenFramebuffers(1, &hdrFbo);
		gl.BindFramebuffer(GL_FRAMEBUFFER, hdrFbo);

		glGenTextures(1, &hdrColorTex);
		glBindTexture(GL_TEXTURE_2D, hdrColorTex);
		glTexImage2D(GL_TEXTURE_2D, 0, hdrInternalFmt, fbWidth, fbHeight, 0, GL_RGBA, hdrPixelType, nullptr);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, hdrColorTex, 0);

		// Color-only FBO sharing hdrColorTex so NPR contour composite can sample hdrDepthTex without mutating hdrFbo!
		gl.GenFramebuffers(1, &hdrColorOnlyFbo);
		gl.BindFramebuffer(GL_FRAMEBUFFER, hdrColorOnlyFbo);
		gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, hdrColorTex, 0);

		gl.GenFramebuffers(1, &shadowFbo);
		gl.BindFramebuffer(GL_FRAMEBUFFER, shadowFbo);
		glGenTextures(1, &shadowDepth);
		glBindTexture(GL_TEXTURE_2D, shadowDepth);
		glTexImage2D(GL_TEXTURE_2D, 0, 0x81A6 /* DEPTH_COMPONENT24 */, activeShadowSize, activeShadowSize,
			0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, nullptr);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		gl.FramebufferTexture2D(GL_FRAMEBUFFER, 0x8D00 /* DEPTH_ATTACHMENT */, GL_TEXTURE_2D, shadowDepth, 0);
		#ifdef _WIN32
                glDrawBuffer(GL_NONE);
#else
                const GLenum shadowOutputs[] = {GL_NONE};
                glDrawBuffers(1, shadowOutputs);
#endif
		glReadBuffer(GL_NONE);
		if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
		{
			gl.DeleteFramebuffers(1, &shadowFbo);
			shadowFbo = 0;
		}
		gl.BindFramebuffer(GL_FRAMEBUFFER, hdrFbo);
		glGenTextures(1,&hdrDepthTex);
		glBindTexture(GL_TEXTURE_2D,hdrDepthTex);
		glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH24_STENCIL8,fbWidth,fbHeight,0,0x84F9,0x84FA,nullptr);
		glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
		glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
		gl.FramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_TEXTURE_2D,hdrDepthTex,0);

		if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
		{
			// Fallback to RGBA8 if mobile driver rejected RGBA16F attachment
			if (hdrInternalFmt != GL_RGBA8)
			{
				hdrInternalFmt = GL_RGBA8;
				hdrPixelType = GL_UNSIGNED_BYTE;
				glBindTexture(GL_TEXTURE_2D, hdrColorTex);
				glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, fbWidth, fbHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
				gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, hdrColorTex, 0);
			}
			if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
			{
				const GLenum st = gl.CheckFramebufferStatus(GL_FRAMEBUFFER);
				char buf[64];
				std::snprintf(buf, sizeof(buf), "HDR FBO incomplete (0x%X)", static_cast<unsigned>(st));
				lastError = buf;
				std::fprintf(stderr, "[Diva3D] %s\n", buf);
				gl.BindFramebuffer(GL_FRAMEBUFFER, outputFramebuffer);
				return false;
			}
		}

		bloomW = std::max(1, fbWidth / 2);
		bloomH = std::max(1, fbHeight / 2);
#ifndef _WIN32
		// On mobile, cap bloom composite target to 480x270 (or 256x144 on Fast):
		// FtPostProcess pyramid tops out at 256x144, so larger bloom FBOs only waste VRAM & fillrate!
		if (qualityLevel == 0)
		{
			bloomW = std::min(bloomW, 256);
			bloomH = std::min(bloomH, 144);
		}
		else
		{
			bloomW = std::min(bloomW, 480);
			bloomH = std::min(bloomH, 270);
		}
#endif
		// Keep the skin filter independent of the mobile bloom resolution.
		if (ftScatter && ftMin && ftMinNpr) {

            gl.GenFramebuffers(1, &skinHalfFbo);
            gl.BindFramebuffer(GL_FRAMEBUFFER, skinHalfFbo);
            glGenTextures(1, &skinHalfTex);
            glBindTexture(GL_TEXTURE_2D, skinHalfTex);
            glTexImage2D(GL_TEXTURE_2D, 0, hdrInternalFmt, 640, 360, 0, GL_RGBA, hdrPixelType, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, skinHalfTex, 0);
            glGenTextures(1, &skinHalfDepth);
            glBindTexture(GL_TEXTURE_2D, skinHalfDepth);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, 640, 360, 0, 0x84F9, 0x84FA, nullptr);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, skinHalfDepth, 0);
            if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
                gl.DeleteFramebuffers(1, &skinHalfFbo); skinHalfFbo = 0;
                glDeleteTextures(1, &skinHalfTex); skinHalfTex = 0;
                glDeleteTextures(1, &skinHalfDepth); skinHalfDepth = 0;
            }

        }
        if ((qualityLevel >= 1 || toonTargets || antiAliasing==3) && ftScatter && ftMin && ftMinNpr) {
            // Full-res skinFbo: on Balanced (qualityLevel==1) with skinHalfFbo available, skinFbo is only used
            // for fullscreen focus/grade pass (no depth needed!), saving TWO full-res D24S8 textures (16-24 MB VRAM)!
            const bool needFullSkinDepth = toonTargets || (qualityLevel >= 2) || (skinHalfFbo == 0);
            gl.GenFramebuffers(1,&skinFbo);
            gl.BindFramebuffer(GL_FRAMEBUFFER,skinFbo);
            glGenTextures(1,&skinTex);
            glBindTexture(GL_TEXTURE_2D,skinTex);
            glTexImage2D(GL_TEXTURE_2D,0,hdrInternalFmt,fbWidth,fbHeight,0,GL_RGBA,hdrPixelType,nullptr);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            gl.FramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,skinTex,0);
            if (needFullSkinDepth) {
                glGenTextures(1,&skinDepth);
                glBindTexture(GL_TEXTURE_2D,skinDepth);
                glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH24_STENCIL8,fbWidth,fbHeight,0,0x84F9,0x84FA,nullptr);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
                gl.FramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_TEXTURE_2D,skinDepth,0);
            }
            if (qualityLevel >= 2 || toonTargets || antiAliasing==3) {
                glGenTextures(1,&contourDepth);
                glBindTexture(GL_TEXTURE_2D,contourDepth);
                glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH24_STENCIL8,fbWidth,fbHeight,0,0x84F9,0x84FA,nullptr);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
            }
            if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
                gl.DeleteFramebuffers(1,&skinFbo); skinFbo=0;
                glDeleteTextures(1,&skinTex); skinTex=0;
                if (skinDepth) { glDeleteTextures(1,&skinDepth); skinDepth=0; }
                if (contourDepth) { glDeleteTextures(1,&contourDepth); contourDepth=0; }
            }
        }
        if ((((qualityLevel >= 2 || antiAliasing==3) && ftEdge && ftArea && ftBlend) || toonTargets) && skinFbo && contourDepth) {
			// Each MLAA crossing type occupies a 7x7 grid of left/right edge distances.
			vec2 area[35*35]={};
			auto coverage=[](int x,int width) {
				const float slope=.5f/(width-.5f);
				return x>=width-1 ? (.5f-x*slope)*.25f : .5f-(x+.5f)*slope;
			};
			for (int a:{0,1,3,4}) for (int b:{0,1,3,4}) {
				if ((a==0 || a==4) && (b==0 || b==4)) continue;
				for (int l=0;l<=6;l++) for (int r=0;r<=6;r++) {
					vec2& w=area[(7*b+r)*35+7*a+l];
					int span=l+r+1;
					if (!a || !b) {
						w[(a+b)==1]=coverage(a?l:r,std::min(span,7));
						continue;
					}
					const int left=a==4 ? b==3 : a==1;
					const int right=b==4 ? a==3 : b==1;
					int d=std::min(l,r);
					float part=span%2 ? coverage(d,span/2+1) : .5f-(d+.5f)/span;
					if (l<=r) w[left]+=part;
					if (r<=l) w[right]+=part;
				}
			}
			glGenTextures(1,&aaTable);
			glGenTextures(1,&aaTex);
			for (auto tex:{aaTable,aaTex}) {
				glBindTexture(GL_TEXTURE_2D,tex);
				if (tex==aaTable) glTexImage2D(GL_TEXTURE_2D,0,0x822F /* RG16F */,35,35,0,0x8227 /* RG */,GL_FLOAT,area);
				else glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,fbWidth,fbHeight,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
				glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
				glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
				glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
			}
			gl.GenFramebuffers(1,&aaFbo);
			gl.BindFramebuffer(GL_FRAMEBUFFER,aaFbo);
			gl.FramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,aaTex,0);
			gl.FramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_TEXTURE_2D,contourDepth,0);
			if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
				gl.DeleteFramebuffers(1,&aaFbo); aaFbo=0;
				glDeleteTextures(1,&aaTable); aaTable=0;
				glDeleteTextures(1,&aaTex); aaTex=0;
			}
		}
		if (qualityLevel >= 1 && shadowFbo && ftEsmGauss && ftEsmMin && ftEsmErode &&
		    ((hasColorBufferFloat && hasFloatLinear) || hasColorBufferHalfFloat)) {
			const GLenum esmFmt = (hasColorBufferFloat && hasFloatLinear) ? GL_R32F : GL_R16F;
			const GLenum esmType = (esmFmt == GL_R32F) ? GL_FLOAT : GL_HALF_FLOAT;
			gl.GenFramebuffers(4,esmFbo);
			glGenTextures(4,esmTex);
			bool esmOk = true;
			for (int i=0;i<4;i++) {
				const int dim=activeShadowSize/(i<2?2:4);
				glBindTexture(GL_TEXTURE_2D,esmTex[i]);
				glTexImage2D(GL_TEXTURE_2D,0,esmFmt,dim,dim,0,GL_RED,esmType,nullptr);
				glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
				glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
				glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
				gl.BindFramebuffer(GL_FRAMEBUFFER,esmFbo[i]);
				gl.FramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,esmTex[i],0);
				if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) { esmOk = false; break; }
			}
			if (!esmOk) {
				gl.DeleteFramebuffers(4,esmFbo); std::fill_n(esmFbo,4,0u);
				glDeleteTextures(4,esmTex); std::fill_n(esmTex,4,0u);
			}
		}
		gl.GenFramebuffers(7,meterFbo);
		glGenTextures(7,meterTex);
		gl.GenFramebuffers(1,&historyFbo);
		glGenTextures(1,&historyTex);
		bool meterOk = true;
		for (int i=0;i<8;i++) {
			glBindTexture(GL_TEXTURE_2D,i<7?meterTex[i]:historyTex);
			glTexImage2D(GL_TEXTURE_2D,0,hdrInternalFmt,i<7?meterW[i]:32,i<7?meterH[i]:1,0,GL_RGBA,hdrPixelType,nullptr);
			// meterTex[6] is a 1x1 exposure value sampled in tone_map.vert; GL_NEAREST guarantees vertex-shader
			// compatibility on all GLES3/Metal/ANGLE drivers. historyTex keeps GL_LINEAR for 16-tap averaging.
			const GLenum filter = (i == 6) ? GL_NEAREST : GL_LINEAR;
			glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,filter);
			glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,filter);
			glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
			glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
			gl.BindFramebuffer(GL_FRAMEBUFFER,i<7?meterFbo[i]:historyFbo);
			gl.FramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,i<7?meterTex[i]:historyTex,0);
			if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) { meterOk = false; break; }
			if (i == 6 || i == 7) {
				glClearColor(0.5f, 0.5f, 0.5f, 1.0f);
				glClear(GL_COLOR_BUFFER_BIT);
			}
		}
		if (!meterOk) {
			gl.DeleteFramebuffers(7,meterFbo); std::fill_n(meterFbo,7,0u);
			glDeleteTextures(7,meterTex); std::fill_n(meterTex,7,0u);
			gl.DeleteFramebuffers(1,&historyFbo); historyFbo=0;
			glDeleteTextures(1,&historyTex); historyTex=0;
		} else {
			// Dedicated ping-pong scratch targets for FtPostProcess (eliminates 7 glCopyTexSubImage2D stalls/frame!)
			gl.GenFramebuffers(4, meterScratchFbo);
			glGenTextures(4, meterScratchTex);
			bool scratchOk = true;
			for (int i = 0; i < 4; ++i)
			{
				glBindTexture(GL_TEXTURE_2D, meterScratchTex[i]);
				glTexImage2D(GL_TEXTURE_2D, 0, hdrInternalFmt, meterW[i], meterH[i], 0, GL_RGBA, hdrPixelType, nullptr);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
				gl.BindFramebuffer(GL_FRAMEBUFFER, meterScratchFbo[i]);
				gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, meterScratchTex[i], 0);
				if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { scratchOk = false; break; }
			}
			if (!scratchOk) {
				gl.DeleteFramebuffers(4, meterScratchFbo); std::fill_n(meterScratchFbo, 4, 0u);
				glDeleteTextures(4, meterScratchTex); std::fill_n(meterScratchTex, 4, 0u);
			}
		}
		gl.GenFramebuffers(2, exposureFbo);
		glGenTextures(2, exposureTex);
		bool expOk = true;
		for (int i=0;i<2;++i)
		{
			gl.BindFramebuffer(GL_FRAMEBUFFER,exposureFbo[i]);
			glBindTexture(GL_TEXTURE_2D, exposureTex[i]);
			glTexImage2D(GL_TEXTURE_2D,0,hdrInternalFmt,16,1,0,GL_RGBA,hdrPixelType,nullptr);
			glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);
			glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);
			gl.FramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,exposureTex[i],0);
			if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) { expOk = false; break; }
		}
		if (!expOk) {
			gl.DeleteFramebuffers(2, exposureFbo); exposureFbo[0]=exposureFbo[1]=0;
			glDeleteTextures(2, exposureTex); exposureTex[0]=exposureTex[1]=0;
		}
		auto allocatePair = [&](u32* targets, u32* textures, int w, int h) {
			gl.GenFramebuffers(2, targets);
			glGenTextures(2, textures);
			for (int i = 0; i < 2; ++i)
			{
				gl.BindFramebuffer(GL_FRAMEBUFFER, targets[i]);
				glBindTexture(GL_TEXTURE_2D, textures[i]);
				glTexImage2D(GL_TEXTURE_2D, 0, hdrInternalFmt, w, h, 0, GL_RGBA, hdrPixelType, nullptr);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
				gl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[i], 0);
				if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) return false;
			}
			return true;
		};
		if (!allocatePair(bloomFbo, bloomTex, bloomW, bloomH)) {
			gl.BindFramebuffer(GL_FRAMEBUFFER, outputFramebuffer);
			lastError = "Incomplete bloom framebuffer";
			return false;
		}
		if (skinHalfFbo && !allocatePair(scatterFbo, scatterTex, 320, 180)) {
			gl.DeleteFramebuffers(2, scatterFbo);
			glDeleteTextures(2, scatterTex);
			std::fill_n(scatterFbo, 2, 0u);
			std::fill_n(scatterTex, 2, 0u);
		}
		gl.BindFramebuffer(GL_FRAMEBUFFER, outputFramebuffer);
		return true;
	}

	void Diva3DRenderer::DestroyFramebuffers()
	{
		if (hdrFbo) { gl.DeleteFramebuffers(1, &hdrFbo); hdrFbo = 0; }
		if (hdrColorOnlyFbo) { gl.DeleteFramebuffers(1, &hdrColorOnlyFbo); hdrColorOnlyFbo = 0; }
		if (hdrColorTex) { glDeleteTextures(1, &hdrColorTex); hdrColorTex = 0; }
		if (shadowDepth) { glDeleteTextures(1, &shadowDepth); shadowDepth = 0; }
		if (shadowFbo) { gl.DeleteFramebuffers(1, &shadowFbo); shadowFbo = 0; }
		if (skinFbo) { gl.DeleteFramebuffers(1,&skinFbo); skinFbo=0; }
        if (skinDepth) { glDeleteTextures(1,&skinDepth); skinDepth=0; }
        if (contourDepth) { glDeleteTextures(1,&contourDepth); contourDepth=0; }
        if (skinTex) { glDeleteTextures(1,&skinTex); skinTex=0; }
        if (skinHalfFbo) { gl.DeleteFramebuffers(1, &skinHalfFbo); skinHalfFbo = 0; }
        if (skinHalfDepth) { glDeleteTextures(1, &skinHalfDepth); skinHalfDepth = 0; }
        if (skinHalfTex) { glDeleteTextures(1, &skinHalfTex); skinHalfTex = 0; }
        if (hdrDepthTex) { glDeleteTextures(1,&hdrDepthTex); hdrDepthTex=0; }
		exposureTick = -1;
		esmReady=false;
		if (aaFbo) { gl.DeleteFramebuffers(1,&aaFbo); aaFbo=0; }
		if (aaTable) { glDeleteTextures(1,&aaTable); aaTable=0; }
		if (aaTex) { glDeleteTextures(1,&aaTex); aaTex=0; }
		if (esmFbo[0]) { gl.DeleteFramebuffers(4,esmFbo); std::fill_n(esmFbo,4,0u); }
		if (esmTex[0]) { glDeleteTextures(4,esmTex); std::fill_n(esmTex,4,0u); }
		if (meterFbo[0]) { gl.DeleteFramebuffers(7,meterFbo); std::fill_n(meterFbo,7,0u); }
		if (meterTex[0]) { glDeleteTextures(7,meterTex); std::fill_n(meterTex,7,0u); }
		if (meterScratchFbo[0]) { gl.DeleteFramebuffers(4, meterScratchFbo); std::fill_n(meterScratchFbo, 4, 0u); }
		if (meterScratchTex[0]) { glDeleteTextures(4, meterScratchTex); std::fill_n(meterScratchTex, 4, 0u); }
		if (historyFbo) { gl.DeleteFramebuffers(1,&historyFbo); historyFbo=0; }
		if (historyTex) { glDeleteTextures(1,&historyTex); historyTex=0; }
		if (exposureFbo[0]) { gl.DeleteFramebuffers(2,exposureFbo); exposureFbo[0]=exposureFbo[1]=0; }
		if (exposureTex[0]) { glDeleteTextures(2,exposureTex); exposureTex[0]=exposureTex[1]=0; }
		if (scatterFbo[0]) { gl.DeleteFramebuffers(2, scatterFbo); std::fill_n(scatterFbo, 2, 0u); }
		if (scatterTex[0]) { glDeleteTextures(2, scatterTex); std::fill_n(scatterTex, 2, 0u); }
		if (bloomFbo[0] || bloomFbo[1]) { gl.DeleteFramebuffers(2, bloomFbo); bloomFbo[0] = bloomFbo[1] = 0; }
		if (bloomTex[0] || bloomTex[1]) { glDeleteTextures(2, bloomTex); bloomTex[0] = bloomTex[1] = 0; }
		if (bgCacheFbo) { gl.DeleteFramebuffers(1, &bgCacheFbo); bgCacheFbo = 0; }
		if (bgCacheTex) { glDeleteTextures(1, &bgCacheTex); bgCacheTex = 0; }
		bgCacheValid = false;
		frameTexValid = false;
		activeFrameTex = 0;
	}

	void Diva3DRenderer::Resize(i32 width, i32 height)
	{
		if (!initialized || width <= 0 || height <= 0) return;
		if (width == outputWidth && height == outputHeight) return;
		outputWidth = width;
		outputHeight = height;
		framebuffersDirty = true;
	}

	void Diva3DRenderer::DestroyGL()
	{
		if (!initialized) return;
		DestroyFramebuffers();
		for (auto p : {&ftMin,&ftMinNpr,&ftScatter,&ftNpr,&ftYcc,&ftLinear,&ftLinear2,&ftGaussian,&ftExtract,&ftReduce,&ftMinify,&ftMeasure,&ftAverage,&ftCone,&ftComposite,&ftEsmGauss,&ftEsmMin,&ftEsmErode,&ftContour,&ftContourNpr,&ftEdge,&ftArea,&ftBlend})
            if (*p) { gl.DeleteProgram(*p); *p = 0; }
        if (toneMapLutTex) { glDeleteTextures(1, &toneMapLutTex); toneMapLutTex = 0; }
        for (auto& pair : ftMaterials) if (pair.second) gl.DeleteProgram(pair.second);
        ftMaterials.clear();
        ftMaterialCache.clear();
        for (auto p : {&ftParams,&ftEye})
            if (*p) { gl.DeleteBuffers(1,p); *p = 0; }
        if (ftQuadRing[0]) { gl.DeleteBuffers(kRingSlots, ftQuadRing); std::fill_n(ftQuadRing, kRingSlots, 0u); ftQuad = 0; }
        if (ftBatchRing[0]) { gl.DeleteBuffers(kRingSlots, ftBatchRing); std::fill_n(ftBatchRing, kRingSlots, 0u); ftBatch = 0; }
        if (ftPostRing[0]) { gl.DeleteBuffers(kRingSlots, ftPostRing); std::fill_n(ftPostRing, kRingSlots, 0u); }
        if (ftSceneRing[0]) { gl.DeleteBuffers(kRingSlots, ftSceneRing); std::fill_n(ftSceneRing, kRingSlots, 0u); }
        if (jointRing[0]) { gl.DeleteBuffers(kRingSlots, jointRing); std::fill_n(jointRing, kRingSlots, 0u); jointBuffer = 0; }
		if (mainProgram) { gl.DeleteProgram(mainProgram); mainProgram = 0; }
		if (fogMapFbo) { gl.DeleteFramebuffers(1,&fogMapFbo); fogMapFbo=0; }
		if (fogMapTex) { glDeleteTextures(1,&fogMapTex); fogMapTex=0; }
		if (weatherProgram) { gl.DeleteProgram(weatherProgram); weatherProgram=0; }
		if (focusProgram) { gl.DeleteProgram(focusProgram); focusProgram=0; }
		if (skyBgProgram) { gl.DeleteProgram(skyBgProgram); skyBgProgram = 0; }
		if (bgVideoProgram) { gl.DeleteProgram(bgVideoProgram); bgVideoProgram = 0; bgVideoFlipLoc = -1; bgVideoOpaqueLoc = -1; bgVideoUvRectLoc = -1; }
		if (bloomBrightProgram) { gl.DeleteProgram(bloomBrightProgram); bloomBrightProgram = 0; }
		if (bloomBlurProgram) { gl.DeleteProgram(bloomBlurProgram); bloomBlurProgram = 0; }
		if (exposureProgram) { gl.DeleteProgram(exposureProgram); exposureProgram = 0; }
		if (tonemapProgram) { gl.DeleteProgram(tonemapProgram); tonemapProgram = 0; }
		if (quadVao) { gl.DeleteVertexArrays(1, &quadVao); quadVao = 0; }
		if (blackTex) { glDeleteTextures(1, &blackTex); blackTex = 0; }
		if (whiteTex) { glDeleteTextures(1, &whiteTex); whiteTex = 0; }
		ClearIblCache();
		if (iblTextures[0]) { glDeleteTextures(5, iblTextures); std::fill_n(iblTextures, 5, 0u); }
		iblTexturesOwnedByCache = false;
		if (flatNormalTex) { glDeleteTextures(1, &flatNormalTex); flatNormalTex = 0; }
		globalTexById.clear();
		globalTexIsBC5.clear();
		skyPlaneTypes.clear();
		skippedMips.clear();
		globalTexArea.clear();
		globalTexByName.clear();
		texNameById.clear();
		initialized = false;
	}

	void Diva3DRenderer::RegisterTexDb(const u8* data, size_t size)
	{
		if (!data || size < 16) return;
		auto rdU32 = [&](size_t off) -> u32 {
			return u32(data[off]) | (u32(data[off + 1]) << 8) | (u32(data[off + 2]) << 16) | (u32(data[off + 3]) << 24);
		};
		const u32 count = rdU32(0);
		const u32 arrOff = rdU32(4);
		if (count == 0 || count > 200000 || arrOff + static_cast<size_t>(count) * 8 > size) return;
		for (u32 i = 0; i < count; ++i)
		{
			const u32 id = rdU32(arrOff + i * 8);
			const u32 no = rdU32(arrOff + i * 8 + 4);
			if (no == 0 || no >= size) continue;
			const char* s = reinterpret_cast<const char*>(data + no);
			size_t len = 0;
			const size_t maxLen = size - no;
			while (len < maxLen && s[len] != '\0') ++len;
			std::string lower(s, len);
			for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			texNameById[id] = lower;
			if (auto itGl = globalTexById.find(id); itGl != globalTexById.end())
				globalTexByName[lower] = itGl->second;
		}
		std::printf("[Diva3D] Registered tex_db: %u texture names\n", count);
	}

	u32 Diva3DRenderer::FindGlTexByName(const std::string& lowerName) const
	{
		auto it = globalTexByName.find(lowerName);
		return (it != globalTexByName.end()) ? it->second : 0;
	}

	static void ApplyModuleTone(std::vector<u8>& rgba, const ModuleTone& tone)
	{
		// Adjust RGB only. Preserve the original strand coverage at every mip level.
		const float angle = glm::radians(-tone.hue);
		const float c = std::cos(angle)*tone.saturation, sn = std::sin(angle)*tone.saturation;
		for (size_t i=0; i+3<rgba.size(); i+=4)
		{
			vec3 rgb = vec3(rgba[i],rgba[i+1],rgba[i+2])/255.f;
			if (tone.inverse) rgb = 1.f-rgb;
			rgb = rgb*tone.blend + tone.offset;
			const float y = glm::dot(rgb,vec3(.299f,.587f,.114f));
			const float u = (rgb.b-y)*.564f, v = (rgb.r-y)*.713f;
			const float l = (y+tone.value-.5f)*tone.contrast + .5f;
			const float b = (u*c-v*sn)/.564f, r = (v*c+u*sn)/.713f;
			rgb = glm::clamp(vec3(r,-(.299f*r+.114f*b)/.587f,b)+l,0.f,1.f);
			for (int j=0;j<3;++j) rgba[i+j]=u8(rgb[j]*255.f+.5f);
		}
	}

	u32 Diva3DRenderer::UploadTexture(const Comfy::Graphics::Tex& tex, bool& outIsBC5, bool isCharacter, const ModuleTone* tone)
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
        // DivaGL samples WY for tangent normals. Preserve RG for BC5 and mirror R in A.
        if (outIsBC5) glTexParameteri(bindTarget,0x8E45,GL_RED); // GL_TEXTURE_SWIZZLE_A
        // Single-channel BC4 (RGTC1) is used for alpha/transparency/mask maps: swizzle (R,R,R,R) so .a and .rgb both work!
        if (fmt == TF::RGTC1)
        {
            const GLint swiz[4] = { GL_RED, GL_RED, GL_RED, GL_RED };
            #ifdef _WIN32
            glTexParameteriv(bindTarget, 0x8E46 /* GL_TEXTURE_SWIZZLE_RGBA */, swiz);
#else
            for (int channel=0; channel<4; ++channel)
                glTexParameteri(bindTarget,GL_TEXTURE_SWIZZLE_R+channel,swiz[channel]);
#endif
        }
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);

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
		if (hasBPTC && gl.CompressedTexImage2D)
		{
			if (fmt == TF::BC7) compFmt = GL_COMPRESSED_RGBA_BPTC_UNORM;
		}

		if (tone) compFmt=0;
		const bool useMobileEtc2 =
#ifndef _WIN32
			(!tone && compFmt == 0 && gl.CompressedTexImage2D != nullptr &&
			 (fmt == TF::DXT1 || fmt == TF::DXT1a || fmt == TF::DXT3 || fmt == TF::DXT5 || fmt == TF::BC7) &&
			 baseMip.Size.x >= 4 && baseMip.Size.y >= 4);
#else
			false;
#endif
		const bool isCompressedUpload = (compFmt != 0) || useMobileEtc2;

		const size_t faceCount = isCube ? 6 : 1;
		size_t uploadedMips = 0;
		for (size_t face = 0; face < faceCount; ++face)
		{
			const GLenum target = isCube
				? static_cast<GLenum>(GL_TEXTURE_CUBE_MAP_POSITIVE_X + face)
				: GL_TEXTURE_2D;
			const auto& mips = tex.MipMapsArray[face];

			size_t firstMip=0;
#ifndef _WIN32
            // User-configurable texture quality (0=512, 1=1024, 2=2048, 3=4096) + proactive iOS Jetsam guard
            const bool isSkyYuv = (!isCube && ((fmt == TF::RGTC2 && mips.size() == 2) || (fmt == TF::RGTC1 && mips.size() == 3)));
            const bool isUncompressedNormalOrMask = (fmt == TF::RGTC1 || fmt == TF::RGTC2);
            static constexpr i32 kTexCaps[4] = { 512, 1024, 2048, 4096 };
            i32 mobileMaxDim = kTexCaps[std::clamp(textureQualityLevel, 0, 3)];
            if (isUncompressedNormalOrMask && textureQualityLevel < 3)
                mobileMaxDim = std::min(mobileMaxDim, textureQualityLevel >= 2 ? 1024 : 512);
            const i32 memMB = GetProcessMemoryMB();
            if (memMB >= 1050)
                mobileMaxDim = std::min(mobileMaxDim, 512);
            else if (memMB >= 850 && !isCharacter)
                mobileMaxDim = std::min(mobileMaxDim, 1024);
            if (!isCube && !isSkyYuv) while (firstMip+1<mips.size() &&
                std::max(mips[firstMip].Size.x,mips[firstMip].Size.y)>mobileMaxDim) ++firstMip;
#endif
            if (firstMip && isCharacter) skippedMips[glTex] = u32(firstMip);
            uploadedMips = std::max(uploadedMips,mips.size()-firstMip);
            for (size_t level = firstMip; level < mips.size(); ++level)
			{
				const auto& mip = mips[level];
				if (!mip.Data || mip.Size.x <= 0 || mip.Size.y <= 0) continue;
				if (tone)
				{
					std::vector<u8> pixels;
					const size_t size=size_t(mip.Size.x)*mip.Size.y*4;
					if (fmt==TF::RGBA8 && mip.DataSize>=size)
						pixels.assign(mip.Data.get(),mip.Data.get()+size);
					else if (fmt==TF::BC7)
					{
						if (!PortableDsc::DecodeBC7ToRGBA8(mip.Data.get(),mip.DataSize,mip.Size.x,mip.Size.y,pixels))
						{
							glDeleteTextures(1,&glTex);
							skippedMips.erase(glTex);
							return UploadTexture(tex,outIsBC5,isCharacter);
						}
					}
					else if (!PortableDsc::DecodeDXTToRGBA8(fmt,mip.Data.get(),mip.DataSize,mip.Size.x,mip.Size.y,pixels))
					{
						glDeleteTextures(1,&glTex);
						skippedMips.erase(glTex);
						return UploadTexture(tex,outIsBC5,isCharacter);
					}
					ApplyModuleTone(pixels,*tone);
					glTexImage2D(target,GLint(level-firstMip),GL_RGBA8,mip.Size.x,mip.Size.y,0,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
				}
				else if (compFmt != 0)
				{
					gl.CompressedTexImage2D(target, static_cast<GLint>(level-firstMip), compFmt,
						mip.Size.x, mip.Size.y, 0, static_cast<GLsizei>(mip.DataSize), mip.Data.get());
				}
				else
				{
					std::vector<u8> rgba;
					if (fmt == TF::RGBA8 && mip.DataSize >= static_cast<u32>(mip.Size.x * mip.Size.y * 4))
					{
						glTexImage2D(target, static_cast<GLint>(level-firstMip), GL_RGBA8,
							mip.Size.x, mip.Size.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, mip.Data.get());
					}
					else if (fmt == TF::RGB8 && mip.DataSize >= static_cast<u32>(mip.Size.x * mip.Size.y * 3))
					{
						glTexImage2D(target, static_cast<GLint>(level-firstMip), GL_RGB8,
							mip.Size.x, mip.Size.y, 0, GL_RGB, GL_UNSIGNED_BYTE, mip.Data.get());
					}
					else if ((fmt == TF::BC7 && Comfy::PortableDsc::DecodeBC7ToRGBA8(mip.Data.get(), mip.DataSize, mip.Size.x, mip.Size.y, rgba)) ||
						Comfy::PortableDsc::DecodeDXTToRGBA8(fmt, mip.Data.get(), mip.DataSize, mip.Size.x, mip.Size.y, rgba))
					{
#ifndef _WIN32
						// On mobile GLES 3.0 / ANGLE without S3TC: transcode EVERY mip of DXT1/3/5 -> native ETC2/EAC
						// consistently so all mip levels share the exact same internal format (required by ES 3.0!).
						if (useMobileEtc2)
						{
							const bool withAlpha = (fmt != TF::DXT1);
							const u32 etcFmt = withAlpha ? kGlCompressedRgba8Etc2Eac : kGlCompressedRgb8Etc2;
							const bool useDiskCache = (mip.Size.x * mip.Size.y >= 4096);
							std::vector<u8> etcBytes;
							if (useDiskCache)
							{
								const uint64_t hash = HashTextureMipBytes(etcFmt, mip.Size.x, mip.Size.y, mip.Data.get(), mip.DataSize);
								if (!LoadCachedEtc2Mip(textureCacheRoot, hash, etcFmt, mip.Size.x, mip.Size.y, etcBytes))
								{
									EncodeRGBA8ToETC2(rgba.data(), mip.Size.x, mip.Size.y, withAlpha, etcBytes);
									SaveCachedEtc2Mip(textureCacheRoot, hash, etcFmt, mip.Size.x, mip.Size.y, etcBytes);
								}
							}
							else
							{
								EncodeRGBA8ToETC2(rgba.data(), mip.Size.x, mip.Size.y, withAlpha, etcBytes);
							}
							gl.CompressedTexImage2D(target, static_cast<GLint>(level - firstMip), etcFmt,
								mip.Size.x, mip.Size.y, 0, static_cast<GLsizei>(etcBytes.size()), etcBytes.data());
						}
						else
#endif
						{
							glTexImage2D(target, static_cast<GLint>(level-firstMip), GL_RGBA8,
								mip.Size.x, mip.Size.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
						}
					}
					else if (fmt == TF::RGTC2)
					{
						std::vector<u8> rg;
						if (Comfy::PortableDsc::DecodeBC5ToRG8(mip.Data.get(), mip.DataSize, mip.Size.x, mip.Size.y, rg))
						{
#ifndef _WIN32
							// Native 2-channel GL_RG8 cuts normal map VRAM in half on mobile (swizzle A=R already set).
							glTexImage2D(target, static_cast<GLint>(level-firstMip), GL_RG8,
								mip.Size.x, mip.Size.y, 0, GL_RG, GL_UNSIGNED_BYTE, rg.data());
#else
							rgba.resize(static_cast<size_t>(mip.Size.x) * mip.Size.y * 4);
							for (size_t k = 0; k < static_cast<size_t>(mip.Size.x) * mip.Size.y; ++k)
							{
								rgba[k * 4 + 0] = rg[k * 2 + 0];
								rgba[k * 4 + 1] = rg[k * 2 + 1];
								rgba[k * 4 + 2] = 255;
								rgba[k * 4 + 3] = 255;
							}
							glTexImage2D(target, static_cast<GLint>(level-firstMip), GL_RGBA8,
								mip.Size.x, mip.Size.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
#endif
						}
					}
					else if (fmt == TF::RGTC1)
					{
						std::vector<u8> r;
						if (Comfy::PortableDsc::DecodeBC4ToR8(mip.Data.get(), mip.DataSize, mip.Size.x, mip.Size.y, r))
						{
#ifndef _WIN32
							// Native 1-channel GL_R8 cuts BC4 mask VRAM by 4x on mobile (swizzle RGBA=RRRR already set).
							glTexImage2D(target, static_cast<GLint>(level-firstMip), GL_R8,
								mip.Size.x, mip.Size.y, 0, GL_RED, GL_UNSIGNED_BYTE, r.data());
#else
							rgba.resize(static_cast<size_t>(mip.Size.x) * mip.Size.y * 4);
							for (size_t k = 0; k < static_cast<size_t>(mip.Size.x) * mip.Size.y; ++k)
							{
								rgba[k * 4 + 0] = r[k];
								rgba[k * 4 + 1] = r[k];
								rgba[k * 4 + 2] = r[k];
								rgba[k * 4 + 3] = r[k];
							}
							glTexImage2D(target, static_cast<GLint>(level-firstMip), GL_RGBA8,
								mip.Size.x, mip.Size.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
#endif
						}
					}
					else if (fmt == TF::A8 && mip.DataSize >= static_cast<u32>(mip.Size.x * mip.Size.y))
					{
						const size_t px = static_cast<size_t>(mip.Size.x) * mip.Size.y;
						rgba.resize(px * 4);
						for (size_t k = 0; k < px; ++k)
						{
							const u8 a = mip.Data[k];
							rgba[k * 4 + 0] = 255; rgba[k * 4 + 1] = 255; rgba[k * 4 + 2] = 255; rgba[k * 4 + 3] = a;
						}
						glTexImage2D(target, static_cast<GLint>(level-firstMip), GL_RGBA8,
							mip.Size.x, mip.Size.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
					}
					else if (fmt == TF::L8 && mip.DataSize >= static_cast<u32>(mip.Size.x * mip.Size.y))
					{
						const size_t px = static_cast<size_t>(mip.Size.x) * mip.Size.y;
						rgba.resize(px * 4);
						for (size_t k = 0; k < px; ++k)
						{
							const u8 l = mip.Data[k];
							rgba[k * 4 + 0] = l; rgba[k * 4 + 1] = l; rgba[k * 4 + 2] = l; rgba[k * 4 + 3] = l;
						}
						glTexImage2D(target, static_cast<GLint>(level-firstMip), GL_RGBA8,
							mip.Size.x, mip.Size.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
					}
					else if (fmt == TF::L8A8 && mip.DataSize >= static_cast<u32>(mip.Size.x * mip.Size.y * 2))
					{
						const size_t px = static_cast<size_t>(mip.Size.x) * mip.Size.y;
						rgba.resize(px * 4);
						for (size_t k = 0; k < px; ++k)
						{
							const u8 l = mip.Data[k * 2 + 0];
							const u8 a = mip.Data[k * 2 + 1];
							rgba[k * 4 + 0] = l; rgba[k * 4 + 1] = l; rgba[k * 4 + 2] = l; rgba[k * 4 + 3] = a;
						}
						glTexImage2D(target, static_cast<GLint>(level-firstMip), GL_RGBA8,
							mip.Size.x, mip.Size.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
					}
					else if ((fmt == TF::RGB5 || fmt == TF::RGB5_A1 || fmt == TF::RGBA4) &&
						mip.DataSize >= static_cast<u32>(mip.Size.x * mip.Size.y * 2))
					{
						const size_t px = static_cast<size_t>(mip.Size.x) * mip.Size.y;
						rgba.resize(px * 4);
						for (size_t k = 0; k < px; ++k)
						{
							const u16 v = static_cast<u16>(mip.Data[k * 2 + 0]) | (static_cast<u16>(mip.Data[k * 2 + 1]) << 8);
							if (fmt == TF::RGBA4)
							{
								rgba[k * 4 + 0] = static_cast<u8>(((v >> 12) & 0xF) * 17);
								rgba[k * 4 + 1] = static_cast<u8>(((v >> 8) & 0xF) * 17);
								rgba[k * 4 + 2] = static_cast<u8>(((v >> 4) & 0xF) * 17);
								rgba[k * 4 + 3] = static_cast<u8>((v & 0xF) * 17);
							}
							else if (fmt == TF::RGB5_A1)
							{
								rgba[k * 4 + 0] = static_cast<u8>(((v >> 11) & 0x1F) * 255 / 31);
								rgba[k * 4 + 1] = static_cast<u8>(((v >> 6) & 0x1F) * 255 / 31);
								rgba[k * 4 + 2] = static_cast<u8>(((v >> 1) & 0x1F) * 255 / 31);
								rgba[k * 4 + 3] = (v & 1) ? 255 : 0;
							}
							else
							{
								rgba[k * 4 + 0] = static_cast<u8>(((v >> 11) & 0x1F) * 255 / 31);
								rgba[k * 4 + 1] = static_cast<u8>(((v >> 5) & 0x3F) * 255 / 63);
								rgba[k * 4 + 2] = static_cast<u8>((v & 0x1F) * 255 / 31);
								rgba[k * 4 + 3] = 255;
							}
						}
						glTexImage2D(target, static_cast<GLint>(level-firstMip), GL_RGBA8,
							mip.Size.x, mip.Size.y, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
					}
				}
			}
		}

		bool hasMipChain = (uploadedMips > 1);
		if (uploadedMips <= 1)
		{
			if (!isCompressedUpload && gl.GenerateMipmap)
			{
				gl.GenerateMipmap(bindTarget);
				hasMipChain = true;
			}
			else
			{
				glTexParameteri(bindTarget, GL_TEXTURE_MAX_LEVEL, 0);
			}
		}
		else
		{
			glTexParameteri(bindTarget, GL_TEXTURE_MAX_LEVEL, static_cast<GLint>(uploadedMips - 1));
		}

		// SKY encodes BT.709 planes in independent mip levels.
		if (!isCube && fmt==TF::RGTC2 && uploadedMips==2) skyPlaneTypes[glTex]=2;
		if (!isCube && fmt==TF::RGTC1 && uploadedMips==3) skyPlaneTypes[glTex]=3;
		glTexParameteri(bindTarget, GL_TEXTURE_MIN_FILTER, hasMipChain ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
		glTexParameteri(bindTarget, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		if (!isCube && hasMipChain && maxAnisotropy > 1.0f)
			glTexParameterf(GL_TEXTURE_2D, 0x84FE /* GL_TEXTURE_MAX_ANISOTROPY_EXT */, maxAnisotropy);
		glTexParameteri(bindTarget, GL_TEXTURE_WRAP_S, isCube ? GL_CLAMP_TO_EDGE : GL_REPEAT);
		glTexParameteri(bindTarget, GL_TEXTURE_WRAP_T, isCube ? GL_CLAMP_TO_EDGE : GL_REPEAT);
		return glTex;
	}

	std::shared_ptr<GpuObjSet> Diva3DRenderer::UploadObjSet(const Comfy::Graphics::ObjSet& objSet, bool isCharacter, const ModuleTones* tones)
	{
		auto gpu = std::make_shared<GpuObjSet>();
		gpu->name = objSet.Name;

		// 1. Upload all textures in TexSet and map TexID -> GLuint
		// NOTE: SEGA sub-stage objsets (e.g. stgpv629s01) embed 8x8 solid-white dummy placeholders for TexIDs
		// whose real high-res textures live in the shared base objset (e.g. stgpv629). Never overwrite a
		// higher-resolution global texture with a smaller placeholder!
		std::unordered_map<u32, bool> localIsBC5;
		std::unordered_map<u32, u32> localArea;
		std::unordered_map<u32, std::string> localTexNameById;
		if (objSet.TexSet)
		{
			const size_t texCount = objSet.TexSet->Textures.size();
			for (size_t i = 0; i < texCount; ++i)
			{
				const auto& tex = objSet.TexSet->Textures[i];
				if (!tex || tex->MipMapsArray.empty() || tex->MipMapsArray.front().empty()) continue;
				const auto& bm0 = tex->MipMapsArray.front().front();
				const u32 area = static_cast<u32>(std::max(1, bm0.Size.x)) * static_cast<u32>(std::max(1, bm0.Size.y));
				const u32 tid = (i < objSet.TextureIDs.size()) ? static_cast<u32>(objSet.TextureIDs[i]) : 0u;
				if (tid != 0 && tex->Name.has_value() && !tex->Name->empty())
				{
					std::string ln = *tex->Name;
					for (char& c : ln) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
					localTexNameById[tid] = ln;
					if (!texNameById.count(tid))
						texNameById[tid] = ln;
				}

				// Shared flat colors can themselves be 8x8, the same size as a stage placeholder.
				if (std::getenv("PV_TRACE_TEXTURES") && texNameById.count(tid))
					std::printf("[TEX] %s %s %dx%d\n",objSet.Name.c_str(),texNameById.at(tid).c_str(),bm0.Size.x,bm0.Size.y);
				const ModuleTone* tone=nullptr;
				if (tones && texNameById.count(tid))
				{
					auto t=tones->find(texNameById.at(tid));
					if (t!=tones->end() && t->second.enabled) tone=&t->second;
				}
				if (!tone && tid != 0 && globalTexById.count(tid) && (globalTexArea[tid] > area ||
					(!isCharacter && area<=64 && globalTexArea[tid]==area)))
					continue;

				bool isBC5 = (bm0.Format == Comfy::Graphics::TextureFormat::RGTC2);
				u32 glTex = 0;
				uint64_t contentHash = 0;
				if (!tone && bm0.Data && bm0.DataSize > 0)
				{
					const u32 tag = (static_cast<u32>(bm0.Format) << 8) | (tex->MipMapsArray.size() == 6 ? 1u : 0u) | (isCharacter ? 2u : 0u);
					contentHash = HashTextureMipBytes(tag, bm0.Size.x, bm0.Size.y, bm0.Data.get(), bm0.DataSize);
					if (auto itH = globalTexByHash.find(contentHash); itH != globalTexByHash.end())
					{
						glTex = itH->second;
						texRefCount[glTex]++;
					}
				}
				if (!glTex)
				{
					glTex = UploadTexture(*tex, isBC5, isCharacter, tone);
					if (!glTex) continue;
					texRefCount[glTex] = 1;
					if (contentHash != 0)
					{
						globalTexByHash[contentHash] = glTex;
						texHashByGl[glTex] = contentHash;
					}
				}
				gpu->ownedTextures.push_back(glTex);
				if (tid != 0)
				{
					gpu->texById[tid] = glTex;
					localIsBC5[tid] = isBC5;
					localArea[tid] = tone ? ~0u : area;
					if (tone) continue; // Per-performer variant must never replace a shared texture.
					if (!globalTexById.count(tid) || area >= globalTexArea[tid])
					{
						globalTexById[tid] = glTex;
						globalTexIsBC5[tid] = isBC5;
						globalTexArea[tid] = area;
						if (auto itN = texNameById.find(tid); itN != texNameById.end())
							globalTexByName[itN->second] = glTex;
					}
				}
			}
		}

		auto lookupTex = [&](u32 tid, bool& outBC5) -> u32 {
			if (tid == 0 || tid == 0xFFFFFFFFu) return 0;
			auto itG = globalTexById.find(tid);
			auto itL = gpu->texById.find(tid);
			if (itG != globalTexById.end() && (itL == gpu->texById.end() || globalTexArea[tid] > localArea[tid]))
			{
				outBC5 = globalTexIsBC5[tid];
				return itG->second;
			}
			if (itL != gpu->texById.end())
			{
				outBC5 = localIsBC5[tid];
				return itL->second;
			}
			return 0;
		};

		// 2. Upload all Objects, Materials, Meshes, and SubMeshes
		gpu->objects.reserve(objSet.Objects.size());
		for (const auto& srcObj : objSet.Objects)
		{
			GpuObj gobj {};
			gobj.name = srcObj.Name;
			gobj.lowerName = srcObj.Name;
			for (char& c : gobj.lowerName) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			gobj.isSkinned = srcObj.Skeleton.has_value() && !srcObj.Skeleton->Bones.empty();
			gobj.isEffectObj = !isCharacter && (gobj.lowerName.find("_eff_") != std::string::npos);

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
				gm.anisoDirection = static_cast<i32>(sm.ShaderFlags.AnisoDirection);
				gm.shaderMode = ClassifyShaderMode(gm.shaderType, gm.name, isCharacter);

				gm.doubleSided = sm.BlendFlags.DoubleSided != 0;
				gm.punchThrough = sm.BlendFlags.PunchThrough != 0;
				gm.forceOpaque = sm.BlendFlags.ForceOpaque != 0;
				gm.noFog = sm.BlendFlags.NoFog != 0;
				gm.constantLighting=!sm.ShaderFlags.LambertShading && !sm.ShaderFlags.PhongShading;
				// Packed material bits 27 and 29 in the FT layout.
				gm.heightFog = (sm.BlendFlags.Unknown0 & 64u)!=0;
				gm.mappedFog = (sm.BlendFlags.Reserved & 1u)!=0;
				gm.useVertexColor = (sm.ShaderFlags.ColorSourceType == Comfy::Graphics::ColorSourceType::VertexColor);

				gm.diffuseColor = vec4(sm.Color.Diffuse, sm.Color.Transparency);
				if (glm::length(sm.Color.Diffuse) < 0.001f && sm.Color.Transparency <= 0.001f)
					gm.diffuseColor = vec4(1.0f);
				if (gm.diffuseColor.a <= 0.001f) gm.diffuseColor.a = 1.0f;
				gm.ambientColor = sm.Color.Ambient;
				if (std::getenv("PV_TRACE_TEXTURES") && !isCharacter)
					std::printf("[SURFACE] %s amb=%.3f %.3f %.3f alpha=%.2f src=%d constant=%d\n",gm.name.c_str(),gm.ambientColor.x,gm.ambientColor.y,gm.ambientColor.z,gm.diffuseColor.w,int(sm.ShaderFlags.ColorSourceType),int(gm.constantLighting));
				gm.specularColor = vec4(sm.Color.Specular, 1.0f);
				gm.emissionColor = sm.Color.Emission;
				gm.shininess = isCharacter && sm.Color.Shininess<=1.f ? 24.f : std::max(1.f,sm.Color.Shininess);
				if (sm.ShaderFlags.Fresnel) gm.fresnel=std::min(9.f,float(sm.ShaderFlags.Fresnel));
				gm.lineLight=sm.ShaderFlags.LineLight/9.f;
				if (std::getenv("PV_TRACE_TEXTURES") && !isCharacter)
					std::printf("[SPEC] %s spec=%.2f %.2f %.2f gloss=%.1f fresnel=%.1f\n",gm.name.c_str(),gm.specularColor.x,gm.specularColor.y,gm.specularColor.z,gm.shininess,gm.fresnel);
				gm.reflectivity = sm.Color.Reflectivity;
				gm.bumpDepth = (sm.BumpDepth > 0.01f) ? sm.BumpDepth : 1.0f;

				gm.transparent = !sm.BlendFlags.ForceOpaque && !gm.punchThrough && (gm.shaderMode != 1) &&
					((sm.BlendFlags.AlphaTexture != 0) || (sm.BlendFlags.AlphaMaterial != 0) || (gm.diffuseColor.a < 0.99f) ||
					 (sm.BlendFlags.DstBlendFactor == Comfy::Graphics::BlendFactor::One));
				gm.blendSrc = BlendFactorToGL(sm.BlendFlags.SrcBlendFactor);
				gm.blendDst = BlendFactorToGL(sm.BlendFlags.DstBlendFactor);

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
							gm.diffuseTexId = tid;
							if (auto itN = texNameById.find(tid); itN != texNameById.end())
								gm.diffuseTexName = itN->second;
							else if (auto itLN = localTexNameById.find(tid); itLN != localTexNameById.end())
								gm.diffuseTexName = itLN->second;
							if (!isCharacter)
							{
								const bool hasTvSuffix = gm.diffuseTexName.size() >= 3 &&
									gm.diffuseTexName.compare(gm.diffuseTexName.size() - 3, 3, "_tv") == 0;
								const bool hasRenderSuffix = gm.diffuseTexName.size() >= 7 &&
									gm.diffuseTexName.compare(gm.diffuseTexName.size() - 7, 7, "_render") == 0;
								const bool hasFb05Suffix = gm.diffuseTexName.size() >= 5 &&
									gm.diffuseTexName.compare(gm.diffuseTexName.size() - 5, 5, "_fb05") == 0;
								if (hasTvSuffix || hasRenderSuffix || hasFb05Suffix || (tid != 0 && liveStageTexIds.count(tid) != 0))
									gm.isLiveStageTv = true;
							}
							gm.uvMat0 = glm::transpose(td.TextureCoordinateMatrix);
						}
						else if (gm.maskTex == 0)
						{
							gm.maskTex = glTex;
							if (auto itN = texNameById.find(tid); itN != texNameById.end())
								gm.maskTexName = itN->second;
							else if (auto itLN = localTexNameById.find(tid); itLN != localTexNameById.end())
								gm.maskTexName = itLN->second;
							gm.maskUvIndex = (td.TextureFlags.UVIndex == Comfy::Graphics::MaterialTextureUVIndex::Index_0) ? 0 : 1;
							// OBJ sampler operations and shader flags use different enums.
							switch (td.SamplerFlags.Blend) {
								case 6: gm.maskBlendMode=1; break; // multiply lightmap
								case 4: gm.maskBlendMode=2; break; // add
								case 16: gm.maskBlendMode=3; break; // divide by alpha
								default: gm.maskBlendMode=0; break; // interpolate
							}
							if (std::getenv("PV_TRACE_TEXTURES") && !isCharacter)
								std::printf("[MASK_UV] %s %s uv=%d blend=%d\n",gm.name.c_str(),gm.maskTexName.c_str(),int(td.TextureFlags.UVIndex),int(gm.maskBlendMode));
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
					else if (td.TextureFlags.Type == MTT::TranslucencyMap && gm.shaderMode==2)
					{
						gm.translucencyTex=glTex;
						gm.translucencyUvIndex=td.TextureFlags.UVIndex==Comfy::Graphics::MaterialTextureUVIndex::Index_0 ? 0 : 1;
						gm.translucencyMatrix=glm::transpose(td.TextureCoordinateMatrix);
						if (std::getenv("PV_TRACE_TEXTURES")) std::printf("[LUCENCY] %s uv=%u tex=%u\n",gm.name.c_str(),gm.translucencyUvIndex,glTex);
					}
					else if (td.TextureFlags.Type == MTT::TransparencyMap && gm.transparencyTex == 0)
					{
						gm.transparencyTex = glTex;
						gm.transparencyUvIndex = (td.TextureFlags.UVIndex == Comfy::Graphics::MaterialTextureUVIndex::Index_0) ? 0 : 1;
						if (!sm.BlendFlags.ForceOpaque && !gm.punchThrough && gm.shaderMode != 1) gm.transparent = true;
					}
					else if (td.TextureFlags.Type == MTT::EnvironmentMapCube && gm.envCubeTex == 0)
					{
						gm.envCubeTex = glTex;
					}
				}
				// Some exported hair materials reuse the diffuse map in the opacity slot.
				// Its alpha is already sampled by the base pass.
				if (gm.shaderMode == 2 && gm.transparencyTex && gm.transparencyTex == gm.diffuseTex)
					gm.transparencyTex = 0;
				if (std::getenv("PV_TRACE"))
					std::printf("[FLAGS] %s noFog=%d aniso=%d normal=%u spec=%u\n",
						gm.name.c_str(), gm.noFog, gm.anisoDirection, gm.normalTex, gm.specularTex);
				if (std::getenv("PV_TRACE"))
					std::printf("[MAT] %s %s %s tex=%s color=%.2f %.2f %.2f %.2f emit=%.2f %.2f %.2f mask=%u blend=%d/%d vc=%d\n",
						gobj.name.c_str(), gm.name.c_str(), gm.shaderType.c_str(), gm.diffuseTexName.c_str(),
						gm.diffuseColor.r, gm.diffuseColor.g, gm.diffuseColor.b, gm.diffuseColor.a,
						gm.emissionColor.r, gm.emissionColor.g, gm.emissionColor.b, gm.maskTex,
						static_cast<int>(sm.BlendFlags.SrcBlendFactor), static_cast<int>(sm.BlendFlags.DstBlendFactor), gm.useVertexColor);
				gm.noRendering = (gm.name.find("NoRendering") != std::string::npos || gm.name.find("norendering") != std::string::npos);
				gm.isStageCard = !isCharacter && (gm.shaderMode==19 || gm.shaderMode==18 || gm.shaderMode==0) && !gm.normalTex &&
					((gm.constantLighting && glm::length(vec3(gm.emissionColor))>0.f) ||
					 std::min({gm.emissionColor.x,gm.emissionColor.y,gm.emissionColor.z})>=0.999f ||
					 (gm.blendDst==GL_ONE && glm::length(vec3(gm.emissionColor))>0.01f));
				gobj.materials.push_back(std::move(gm));
			}

			// Meshes
			gobj.meshes.reserve(srcObj.Meshes.size());
			for (const auto& sm : srcObj.Meshes)
			{
				const size_t vCount = sm.VertexData.Positions.size();
				if (vCount == 0) continue;

				GpuMesh gm {};
				gm.vertexCount=vCount;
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
							if (bi[c] < 0.0f || sm.VertexData.BoneWeights[v][c] <= 0.0f) continue;
							maxRawIdx = std::max(maxRawIdx, bi[c]);
							const int iv = static_cast<int>(std::round(bi[c]));
							if (iv % 3 != 0) allMultOf3 = false;
						}
					}
				}
				size_t maxSubBones = 0;
				for (const auto& sub : sm.SubMeshes) maxSubBones = std::max(maxSubBones, sub.BoneIndices.size());
				gm.boneIndicesDiv3 = gm.hasSkinning && allMultOf3 && (maxRawIdx >= static_cast<f32>(std::max<size_t>(1, maxSubBones)) || maxRawIdx >= 3.0f);

				const bool hasColor0Stream = (sm.VertexData.Colors[0].size() == vCount);
				std::vector<DivaVertex> verts(vCount);
				for (size_t v = 0; v < vCount; ++v)
				{
					auto& dv = verts[v];
					dv.pos = sm.VertexData.Positions[v];
					dv.normal = (v < sm.VertexData.Normals.size()) ? sm.VertexData.Normals[v] : vec3(0.0f, 1.0f, 0.0f);
					dv.tangent = (v < sm.VertexData.Tangents.size()) ? sm.VertexData.Tangents[v] : vec4(1.0f, 0.0f, 0.0f, 1.0f);
					dv.uv0 = (v < sm.VertexData.TextureCoordinates[0].size()) ? sm.VertexData.TextureCoordinates[0][v] : vec2(0.0f);
					dv.uv1 = (v < sm.VertexData.TextureCoordinates[1].size()) ? sm.VertexData.TextureCoordinates[1][v] : dv.uv0;
					dv.color = hasColor0Stream ? sm.VertexData.Colors[0][v] : vec4(1.0f);
					if (hasColor0Stream)
					{
						if (std::abs(dv.color.r - 1.0f) > 0.005f || std::abs(dv.color.g - 1.0f) > 0.005f ||
							std::abs(dv.color.b - 1.0f) > 0.005f || std::abs(dv.color.a - 1.0f) > 0.005f)
							gm.hasVertexColor = true;
						if (dv.color.r > 1.5f || dv.color.g > 1.5f || dv.color.b > 1.5f)
							gm.hasHdrVertexColor = true;
						if (dv.color.a < 0.99f)
							gm.hasVertexAlpha = true;
					}
					if (gm.hasSkinning)
					{
						vec4 bw = sm.VertexData.BoneWeights[v];
						vec4 bi = sm.VertexData.BoneIndices[v];
						// FT common_skinning.glsl reconstructs the last influence before masking unused joints.
						bw.w = std::max(0.0f, 1.0f - (bw.x + bw.y + bw.z));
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

				gm.hasSeparateUv1 = !sm.VertexData.TextureCoordinates[1].empty();
				auto setupVao = [&](u32& outVao, size_t uv1Offset) {
					gl.GenVertexArrays(1, &outVao);
					gl.BindVertexArray(outVao);
					gl.BindBuffer(GL_ARRAY_BUFFER, gm.vbo);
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
					gl.VertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(uv1Offset));
					gl.EnableVertexAttribArray(5);
					gl.VertexAttribPointer(5, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(DivaVertex, color)));
					gl.EnableVertexAttribArray(6);
					gl.VertexAttribPointer(6, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(DivaVertex, boneWeights)));
					gl.EnableVertexAttribArray(7);
					gl.VertexAttribPointer(7, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<const void*>(offsetof(DivaVertex, boneIndices)));
					gl.BindVertexArray(0);
				};
				gl.GenBuffers(1, &gm.vbo);
				gl.BindBuffer(GL_ARRAY_BUFFER, gm.vbo);
				gl.BufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(verts.size() * sizeof(DivaVertex)), verts.data(), GL_STATIC_DRAW);
				setupVao(gm.vao, offsetof(DivaVertex, uv1));
				if (gm.hasSeparateUv1)
					setupVao(gm.vaoPrimaryUv, offsetof(DivaVertex, uv0));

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
					// Unweighted cloth already has (1,0,0,0) at joint zero. Bind that joint to the waist.
					if (isCharacter && gobj.isSkinned && !hasWeights && gsub.boneIndices.empty()
						&& ssub.MaterialIndex < gobj.materials.size()
						&& (gm.name.find("skirt")!=std::string::npos ||
							gobj.materials[ssub.MaterialIndex].diffuseTexName.find("skirt")!=std::string::npos)) {
						gsub.hasSkinning=true;
						gsub.boneIndices.push_back(static_cast<u16>(srcObj.Skeleton->Bones.size()));
						if (std::getenv("PV_TRACE_SCENE")) std::printf("[CLOTH_BIND] %s %s waist\n",gobj.name.c_str(),gm.name.c_str());
					}
					gsub.center = ssub.BoundingSphere.Center;
					gsub.radius = ssub.BoundingSphere.Radius;
					gsub.transparent = ssub.Flags.Transparent != 0;
					if (ssub.MaterialIndex < gobj.materials.size())
					{
						const auto& subMat = gobj.materials[ssub.MaterialIndex];
						if (subMat.shaderMode == 1 || subMat.punchThrough)
							gsub.transparent = false;
						else if (subMat.transparent || (!isCharacter && gm.hasVertexAlpha && !subMat.forceOpaque))
							gsub.transparent = true;
					}

					if (std::getenv("PV_TRACE") && ssub.MaterialIndex < gobj.materials.size())
					{
						const auto& m = gobj.materials[ssub.MaterialIndex];
						std::printf("[SUB] %s mat=%s count=%zu transp=%d punch=%d two=%d transTex=%u skinned=%d rows=%d joints=%zu\n",
							gobj.name.c_str(), m.name.c_str(), ic, gsub.transparent, m.punchThrough, m.doubleSided,
							m.transparencyTex, gm.hasSkinning, gm.boneIndicesDiv3, gsub.boneIndices.size());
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

		// Precompile all FT material shaders needed by this stage/character while still on the Loading screen!
		PrecompileObjSetMaterials(*gpu, isCharacter);
		return gpu;
	}

	u32 Diva3DRenderer::ResolveFtMaterialProgram(u32 modeId, bool doSkin, bool punchThrough, bool morphing)
	{
		if (!ftBatch || modeId == 0) return 0;
		const u32 cacheKey = (modeId << 4) | (doSkin ? 1u : 0u) | (punchThrough ? 2u : 0u) | (morphing ? 4u : 0u);
		auto itCache = ftMaterialCache.find(cacheKey);
		if (itCache != ftMaterialCache.end())
			return itCache->second;

		const char *vert = nullptr, *frag = nullptr;
		std::string variant;
		const char* s1 = doSkin ? "1" : "0";
		const char* a1 = punchThrough ? "1" : "0";
		switch (modeId)
		{
		case 1:  vert = frag = "sss_skin";       variant = std::string(s1) + a1; break;
		case 2:  vert = frag = "skin_default";   variant = std::string(s1) + a1; break;
		case 3:  vert = "hair_default"; frag = "hair_npr1";    variant = std::string(s1) + a1; break;
		case 4:  vert = frag = "hair_default";   variant = std::string(s1) + a1; break;
		case 5:  vert = "cloth_default"; frag = "cloth_npr1";  variant = std::string(s1) + a1; break;
		case 6:  vert = "cloth_default"; frag = "cloth_aniso"; variant = std::string(s1) + a1; break;
		case 7:  vert = frag = "cloth_default";  variant = std::string(s1) + a1; break;
		case 8:  vert = frag = "sky_default";    variant = "0"; break;
		case 9:  vert = frag = "glass_eye";      variant = s1; break;
		case 10: vert = frag = "water01";        variant = "0"; break;
		case 11: vert = frag = "item_blinn";     variant = std::string(s1) + "0" + a1; break;
		case 12: vert = frag = "constant";       variant = std::string(s1) + "0" + a1; break;
		case 13: vert = frag = "lambert";        variant = std::string(s1) + "0" + a1; break;
		case 14: vert = frag = "silhouette";     variant = std::string(s1) + "0" + a1 + "0"; break;
		case 15: vert = frag = "tights";         variant = std::string(s1) + a1; break;
		case 16: vert = frag = "simple";         variant = std::string(s1) + a1; break;
		case 17: vert = frag = "floor";          variant = std::string(morphing ? "1" : "0") + a1; break;
		case 18: vert = frag = "blinn_per_vert"; variant = std::string(s1) + "0" + a1; break;
		case 19: vert = frag = "stage_blinn";    variant = std::string(s1) + "0" + a1; break;
		case 20: vert = frag = "blinn_per_frag"; variant = std::string(s1) + "0" + a1; break;
		}
		if (!vert || !frag) return 0;
		if (morphing && variant.size() == 3) variant[1] = '1';
		auto entry = ftMaterials.emplace(std::string(frag) + variant, 0);
		if (entry.second)
		{
			entry.first->second = LinkFt(vert, frag, variant);
			std::printf("[FT] material %s %s\n", entry.first->first.c_str(), entry.first->second ? "active" : "fallback");
		}
		const u32 prog = entry.first->second;
		ftMaterialCache.emplace(cacheKey, prog);
		return prog;
	}

	int Diva3DRenderer::PrecompileCoreShaders(const std::function<void(int done, int total)>& progress)
	{
		if (!initialized || !ftBatch) return 0;
		struct CoreSpec { u32 modeId; bool skin; bool punch; bool morph; };
		static constexpr CoreSpec kCore[] = {
			// Character PBR shaders (skinned)
			{ 2, true, false, false }, { 1, true, false, false },
			{ 4, true, false, false }, { 4, true, true, false },
			{ 7, true, false, false }, { 7, true, true, false },
			{ 6, true, false, false }, { 9, true, false, false },
			{ 11, true, false, false }, { 11, true, true, false },
			{ 15, true, false, false }, { 12, true, false, false },
			{ 13, true, false, false }, { 16, true, false, false },
			// Stage shaders (static + punch-through)
			{ 18, false, false, false }, { 18, false, true, false },
			{ 19, false, false, false }, { 19, false, true, false },
			{ 20, false, false, false }, { 20, false, true, false },
			{ 8, false, false, false },  { 10, false, false, false },
			{ 12, false, false, false }, { 12, false, true, false },
			{ 13, false, false, false }, { 17, false, false, false },
			{ 16, false, false, false }, { 11, false, false, false },
		};
		const int total = static_cast<int>(sizeof(kCore) / sizeof(kCore[0]));
		int compiled = 0;
		for (int i = 0; i < total; ++i)
		{
			if (ResolveFtMaterialProgram(kCore[i].modeId, kCore[i].skin, kCore[i].punch, kCore[i].morph))
				++compiled;
			if (progress) progress(i + 1, total);
		}
		return compiled;
	}

	void Diva3DRenderer::PrecompileObjSetMaterials(const GpuObjSet& gpuSet, bool isCharacter)
	{
		if (!initialized || !ftBatch) return;
		for (const auto& obj : gpuSet.objects)
		{
			for (const auto& mesh : obj.meshes)
			{
				for (const auto& sub : mesh.subMeshes)
				{
					if (sub.materialIndex >= obj.materials.size()) continue;
					const auto& mat = obj.materials[sub.materialIndex];
					if (mat.noRendering) continue;
					const bool stageCard = !isCharacter && mat.isStageCard;
					const bool doSkin = sub.hasSkinning;
					u32 modeId = 0;
					switch (mat.shaderMode)
					{
					case 1: modeId = 2u; break;
					case 2: modeId = 4u; break;
					case 3: modeId = mat.anisoDirection ? 6u : 7u; break;
					case 4: modeId = 8u; break;
					case 5: if (mat.specularTex) modeId = 9u; break;
					case 6: modeId = 10u; break;
					case 7: modeId = 11u; break;
					case 8: modeId = 12u; break;
					case 9: modeId = 13u; break;
					case 10: modeId = 14u; break;
					case 11: modeId = 15u; break;
					case 12: modeId = 16u; break;
					case 16: modeId = 17u; break;
					case 18: modeId = stageCard ? 18u : 19u; break;
					case 19:
					case 0:
						if (stageCard && mat.constantLighting) modeId = 12u;
						else if (stageCard || !mat.normalTex) modeId = 18u;
						else modeId = 20u;
						break;
					}
					if (modeId != 0)
					{
						ResolveFtMaterialProgram(modeId, doSkin, mat.punchThrough, false);
						if (mat.shaderMode == 1)
							ResolveFtMaterialProgram(1u, doSkin, mat.punchThrough, false);
						else if (mat.shaderMode == 2)
							ResolveFtMaterialProgram(3u, doSkin, mat.punchThrough, false);
						else if (mat.shaderMode == 3)
							ResolveFtMaterialProgram(5u, doSkin, mat.punchThrough, false);
						// Precompile morphing shader variants for character faces/eyes/skin during Loading
						// so facial expressions mid-song NEVER stall on runtime GLSL compilation!
						if (isCharacter && (mat.shaderMode == 1 || mat.shaderMode == 2 || mat.shaderMode == 4 || mat.shaderMode == 5))
						{
							ResolveFtMaterialProgram(modeId, doSkin, mat.punchThrough, true);
							if (mat.shaderMode == 1)
								ResolveFtMaterialProgram(1u, doSkin, mat.punchThrough, true);
							else if (mat.shaderMode == 2)
								ResolveFtMaterialProgram(3u, doSkin, mat.punchThrough, true);
						}
						else if (!isCharacter && mat.shaderMode == 16)
						{
							ResolveFtMaterialProgram(modeId, doSkin, mat.punchThrough, true);
						}
					}
				}
			}
		}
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
				if (m.vaoPrimaryUv) gl.DeleteVertexArrays(1, &m.vaoPrimaryUv);
			}
		}
		for (auto glTex : gpuSet.ownedTextures)
		{
			auto itRef = texRefCount.find(glTex);
			if (itRef != texRefCount.end() && itRef->second > 1)
			{
				--(itRef->second);
				continue;
			}
			if (itRef != texRefCount.end()) texRefCount.erase(itRef);
			if (auto itH = texHashByGl.find(glTex); itH != texHashByGl.end())
			{
				auto itG = globalTexByHash.find(itH->second);
				if (itG != globalTexByHash.end() && itG->second == glTex)
					globalTexByHash.erase(itG);
				texHashByGl.erase(itH);
			}
			skyPlaneTypes.erase(glTex);
			skippedMips.erase(glTex);
			glDeleteTextures(1, &glTex);
		}
		for (const auto& [tid, glTex] : gpuSet.texById)
		{
			if (texRefCount.count(glTex)) continue; // Still referenced by another ObjSet!
			auto itG = globalTexById.find(tid);
			if (itG != globalTexById.end() && itG->second == glTex)
			{
				if (auto name = texNameById.find(tid); name != texNameById.end())
				{
					auto entry = globalTexByName.find(name->second);
					if (entry != globalTexByName.end() && entry->second == glTex)
						globalTexByName.erase(entry);
				}
				globalTexById.erase(itG);
				globalTexIsBC5.erase(tid);
				globalTexArea.erase(tid);
			}
		}
		gpuSet.objects.clear();
		gpuSet.ownedTextures.clear();
		gpuSet.texById.clear();
	}

	void Diva3DRenderer::DrawWeather(const StageParticles& fx,int mode)
	{
		const bool farLayer=mode==3;
		const int count=farLayer ? fx.farCount : fx.count;
		if (!count || !weatherProgram) return;
		const auto& extent=farLayer ? fx.farExtent : fx.extent;
		if (mode && (extent.x<=0 || extent.y<=0 || extent.z<=0)) return;
		gl.UseProgram(weatherProgram);
		boundProgram = weatherProgram;
		gl.BindVertexArray(quadVao);
		boundVao = quadVao;
		gl.UniformMatrix4fv(weatherLocs.view,1,GL_FALSE,&curView[0][0]);
		gl.UniformMatrix4fv(weatherLocs.proj,1,GL_FALSE,&curProj[0][0]);
		gl.Uniform1i(weatherLocs.mode,mode);
		const vec4 vVol(mode ? extent : vec3(std::max(.01f,fx.ring)),curLight.frameTick/60.f);
		const vec4 vBase(farLayer ? fx.farOffset : fx.offset,0);
		const vec4 vVel(fx.velocity,0);
		const vec4 vVar(fx.variation,0);
		const vec4 vPar(fx.size,fx.density,0);
		gl.Uniform4fv(weatherLocs.volume,1,&vVol.x);
		gl.Uniform4fv(weatherLocs.base,1,&vBase.x);
		gl.Uniform4fv(weatherLocs.velocity,1,&vVel.x);
		gl.Uniform4fv(weatherLocs.variation,1,&vVar.x);
		gl.Uniform4fv(weatherLocs.params,1,&vPar.x);
		gl.Uniform4fv(weatherLocs.color,1,&fx.color.x);
		auto tex=globalTexByName.find(fx.texture);
		bool found=tex!=globalTexByName.end() && tex->second;
		gl.ActiveTexture(GL_TEXTURE0);
		const u32 spriteTex = found ? tex->second : whiteTex;
		glBindTexture(GL_TEXTURE_2D,spriteTex);
		lastBoundTex2D[0] = spriteTex;
		gl.Uniform1i(weatherLocs.textured,found ? 1 : 0);
		glDisable(GL_CULL_FACE);
		cullState = 0;
		glEnable(GL_BLEND);
		if (!mode) glBlendFunc(GL_ONE,GL_ONE);
		else glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
		gl.DrawArraysInstanced(GL_TRIANGLE_STRIP,0,4,count);
		gl.BindVertexArray(0);
		boundVao = 0;
	}

	void Diva3DRenderer::PrepareFogMap()
	{
		fogMapReady=false;
		const auto& ring=curLight.fogRing;
		if (!weatherProgram || !ring.count || curLight.fogHeightDensity<=0) return;
		gl.ActiveTexture(GL_TEXTURE0);
		if (!fogMapTex) {
			glGenTextures(1,&fogMapTex);
			glBindTexture(GL_TEXTURE_2D,fogMapTex);
			glTexImage2D(GL_TEXTURE_2D,0,hdrInternalFmt,256,256,0,GL_RGBA,hdrPixelType,nullptr);
			glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
			glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
			gl.GenFramebuffers(1,&fogMapFbo);
			gl.BindFramebuffer(GL_FRAMEBUFFER,fogMapFbo);
			gl.FramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,fogMapTex,0);
			if (gl.CheckFramebufferStatus(GL_FRAMEBUFFER)!=GL_FRAMEBUFFER_COMPLETE) {
				gl.DeleteFramebuffers(1,&fogMapFbo);
				fogMapFbo=0;
			}
		}
		if (!fogMapFbo) return;
		gl.BindFramebuffer(GL_FRAMEBUFFER,fogMapFbo);
		glViewport(0,0,256,256);
		glDisable(GL_DEPTH_TEST);
		glClearColor(ring.bias,0,0,0);
		glClear(GL_COLOR_BUFFER_BIT);
		DrawWeather(ring,0);
		glDisable(GL_BLEND);
		gl.UseProgram(mainProgram);
		fogMapReady=true;
	}

	i32 Diva3DRenderer::PushFrameTransform(const mat4& world)
	{
		if (world == mat4(1.0f))
		{
			if (identityXfIdx >= 0) return identityXfIdx;
			if (frameTransformCount >= frameTransforms.size())
				frameTransforms.emplace_back();
			auto& xf = frameTransforms[frameTransformCount];
			xf.world = mat4(1.0f);
			xf.worldInv = mat4(1.0f);
			xf.worldView = curView;
			xf.worldViewInv = curViewInv;
			xf.negDet = false;
			identityXfIdx = static_cast<i32>(frameTransformCount++);
			return identityXfIdx;
		}
		if (frameTransformCount >= frameTransforms.size())
			frameTransforms.emplace_back();
		auto& xf = frameTransforms[frameTransformCount];
		xf.world = world;
		xf.worldInv = glm::inverse(world);
		xf.worldView = curView * world;
		// Avoid a second 4x4 matrix inversion: (V * W)^-1 = W^-1 * V^-1
		xf.worldViewInv = xf.worldInv * curViewInv;
		xf.negDet = (glm::determinant(mat3(world)) < 0.0f);
		return static_cast<i32>(frameTransformCount++);
	}

	i32 Diva3DRenderer::PushFrameSkinPalette(const std::vector<mat4>& palette)
	{
		if (frameSkinPaletteCount >= frameSkinPalettes.size())
		{
			frameSkinPalettes.emplace_back();
			frameSkinRows.emplace_back();
		}
		auto& dst = frameSkinPalettes[frameSkinPaletteCount];
		auto& rows = frameSkinRows[frameSkinPaletteCount];
		dst = palette;
		const size_t n = palette.size();
		rows.resize(n * 3);
		for (size_t i = 0; i < n; ++i)
		{
			const mat4& m = palette[i];
			rows[i * 3 + 0] = vec4(m[0][0], m[1][0], m[2][0], m[3][0]);
			rows[i * 3 + 1] = vec4(m[0][1], m[1][1], m[2][1], m[3][1]);
			rows[i * 3 + 2] = vec4(m[0][2], m[1][2], m[2][2], m[3][2]);
		}
		return static_cast<i32>(frameSkinPaletteCount++);
	}

	i32 Diva3DRenderer::PushFrameMatOverride(const ObjMaterialOverride& ov)
	{
		if (frameMatOverrideCount >= frameMatOverrides.size())
			frameMatOverrides.emplace_back();
		frameMatOverrides[frameMatOverrideCount] = ov;
		return static_cast<i32>(frameMatOverrideCount++);
	}

	void Diva3DRenderer::ResetFrameStateCache()
	{
		boundProgram = 0;
		boundVao = 0;
		boundEbo = 0;
		primRestartState = -1;
		cullState = -1;
		lastFtSceneKey = -1;
		lastFtSceneEmiss = vec3(-1.0f);
		lastUploadedSkinPaletteIdx = -1;
		lastUploadedSkinSub = nullptr;
		ftPassTexturesBound = false;
		mainProgramPerFrameReady = false;
		boundJointOffset = SIZE_MAX;
		lastPrimRestartIdx = 0;
		eyeOpticsBound = false;
		mainPassHeaderUploaded = false;
		mainLastHasDiffuse = -1;
		mainLastHasMask = -1;
		mainLastHasTrans = -1;
		std::fill_n(lastBoundTex2D, 21, 0xFFFFFFFFu);
		std::fill_n(lastBoundTexCube, 14, 0xFFFFFFFFu);
	}

	void Diva3DRenderer::BindFtPassTextures(const u32* cubes)
    {
        // Stage and character draws can alternate in the transparent pass.
        if (ftPassTexturesBound && lastBoundTexCube[9] == cubes[0]) return;
        for (int i = 0; i < 5; ++i)
        {
            gl.ActiveTexture(GL_TEXTURE0 + 9 + i);
            glBindTexture(GL_TEXTURE_CUBE_MAP, cubes[i]);
            lastBoundTexCube[9 + i] = cubes[i];
        }
		gl.ActiveTexture(GL_TEXTURE0 + 14);
		const u32 fogT = fogMapReady ? fogMapTex : 0;
		glBindTexture(GL_TEXTURE_2D, fogT);
		lastBoundTex2D[14] = fogT;
		gl.ActiveTexture(GL_TEXTURE0 + 15);
		glBindTexture(GL_TEXTURE_2D, blackTex);
		lastBoundTex2D[15] = blackTex;
		gl.ActiveTexture(GL_TEXTURE0 + 16);
		const u32 skinT = skinReady ? scatterTex[1] : whiteTex;
		glBindTexture(GL_TEXTURE_2D, skinT);
		lastBoundTex2D[16] = skinT;
		gl.ActiveTexture(GL_TEXTURE0);
		ftPassTexturesBound = true;
	}

	void Diva3DRenderer::UploadRingUbo(u32 buf, size_t& cursor, size_t cap, int slot, const void* data, size_t bytes)
	{
		if (!buf || bytes == 0) return;
		const size_t aligned = ((bytes + uboAlign - 1) / uboAlign) * uboAlign;
		gl.BindBuffer(GL_UNIFORM_BUFFER, buf);
		if (gl.BindBufferRange && gl.MapBufferRange && gl.UnmapBuffer && aligned <= cap)
		{
			if (cursor + aligned > cap)
			{
				gl.BufferData(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(cap), nullptr, GL_STREAM_DRAW);
				cursor = 0;
			}
			// UNSYNCHRONIZED tells Apple EAGL->Metal not to ghost-copy or stall the buffer on non-overlapping offsets!
			if (void* ptr = gl.MapBufferRange(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(cursor), static_cast<GLsizeiptr>(bytes),
					0x0002u /* GL_MAP_WRITE_BIT */ | 0x0020u /* GL_MAP_UNSYNCHRONIZED_BIT */))
			{
				std::memcpy(ptr, data, bytes);
				if (gl.UnmapBuffer(GL_UNIFORM_BUFFER))
				{
					gl.BindBufferRange(GL_UNIFORM_BUFFER, slot, buf, static_cast<GLsizeiptr>(cursor), static_cast<GLsizeiptr>(bytes));
					cursor += aligned;
					return;
				}
			}
		}
		// Preserve other ranges bound from this ring if the driver refuses a mapping.
		if (gl.BindBufferRange && aligned <= cap)
		{
			if (cursor + aligned > cap) cursor = 0;
			gl.BufferSubData(GL_UNIFORM_BUFFER, cursor, bytes, data);
			gl.BindBufferRange(GL_UNIFORM_BUFFER, slot, buf, cursor, bytes);
			cursor += aligned;
			return;
		}
		gl.BufferData(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(std::max(cap,bytes)), nullptr, GL_STREAM_DRAW);
		gl.BufferSubData(GL_UNIFORM_BUFFER, 0, bytes, data);
		gl.BindBufferBase(GL_UNIFORM_BUFFER, slot, buf);
		cursor = cap;
	}

	void Diva3DRenderer::FtBlock(int slot, const vec4* values, size_t count)
	{
		UploadRingUbo(ftPostRing[ringSlot], ftPostCursor, ftPostCap, slot, values, count * sizeof(vec4));
	}

	void Diva3DRenderer::InvalidateColor0() const
	{
		if (!gl.InvalidateFramebuffer) return;
		const GLenum att = GL_COLOR_ATTACHMENT0;
		gl.InvalidateFramebuffer(GL_FRAMEBUFFER, 1, &att);
	}

	void Diva3DRenderer::InvalidateDepthStencil() const
	{
		if (!gl.InvalidateFramebuffer) return;
		const GLenum att = GL_DEPTH_STENCIL_ATTACHMENT;
		gl.InvalidateFramebuffer(GL_FRAMEBUFFER, 1, &att);
	}

	bool Diva3DRenderer::IsSphereInFrustum(const vec3& worldCenter, f32 worldRadius) const
	{
		for (int i = 0; i < 6; ++i)
		{
			const vec4& p = frustumPlanes[i];
			if (p.x * worldCenter.x + p.y * worldCenter.y + p.z * worldCenter.z + p.w < -worldRadius)
				return false;
		}
		return true;
	}

	void Diva3DRenderer::DrawBackgroundTexture(u32 glTex, bool flipY)
	{
		if (!initialized || !bgVideoProgram || !glTex) return;
#ifdef __ANDROID__
		outputFramebuffer = 0;
#else
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &outputFramebuffer);
#endif
		glDisable(GL_SCISSOR_TEST);
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_CULL_FACE);
		glDisable(GL_BLEND);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		glViewport(0, 0, outputWidth, outputHeight);
		const vec4 uvRect = ComputeCoverUvRect();
		gl.UseProgram(bgVideoProgram);
		gl.Uniform1i(fxaaLoc,0);
        gl.Uniform1i(bgVideoFlipLoc, flipY ? 1 : 0);
		gl.Uniform1i(bgVideoOpaqueLoc, 1);
		gl.Uniform4fv(bgVideoUvRectLoc, 1, &uvRect.x);
		gl.ActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, glTex);
		gl.BindVertexArray(quadVao);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		gl.BindVertexArray(0);
		gl.UseProgram(0);
	}

	void Diva3DRenderer::PresentCachedOutput(bool alphaBlend)
	{
		if (!initialized || !bgVideoProgram || !bgCacheTex || !bgCacheValid) return;
#ifdef __ANDROID__
		outputFramebuffer = 0;
#else
		glGetIntegerv(GL_FRAMEBUFFER_BINDING, &outputFramebuffer);
#endif
		glDisable(GL_SCISSOR_TEST);
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_CULL_FACE);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		if (alphaBlend)
		{
			glEnable(GL_BLEND);
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		}
		else
		{
			glDisable(GL_BLEND);
		}
		glViewport(0, 0, outputWidth, outputHeight);
		const vec4 uvRect = ComputeCoverUvRect();
		gl.UseProgram(bgVideoProgram);
		gl.Uniform1i(fxaaLoc,antiAliasing==2);
        gl.Uniform1i(bgVideoFlipLoc, 0);
		gl.Uniform1i(bgVideoOpaqueLoc, alphaBlend ? 0 : 1);
		gl.Uniform4fv(bgVideoUvRectLoc, 1, &uvRect.x);
		gl.ActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, bgCacheTex);
		gl.BindVertexArray(quadVao);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		gl.BindVertexArray(0);
		gl.UseProgram(0);
		if (alphaBlend) glDisable(GL_BLEND);
	}

	void Diva3DRenderer::BeginFrame(const CameraState& camera, const SceneLighting& lighting, bool transparentBg)
	{
#ifdef __ANDROID__
        outputFramebuffer = 0;
#else
        glGetIntegerv(GL_FRAMEBUFFER_BINDING,&outputFramebuffer);
#endif
        // The toon outline needs two depth textures even when MLAA is disabled.
        // Keep the allocation across cuts instead of rebuilding it at every cue.
        if (lighting.nprType == 1 && qualityLevel < 2 && !toonTargets) {
            toonTargets = true;
            framebuffersDirty = true;
        }
        if (framebuffersDirty || hdrFbo == 0)
        {
            framebuffersDirty = false;
            CreateFramebuffers(std::max(1, outputWidth), std::max(1, outputHeight));
        }

		// Isolate 3D pass from any GL state left by the 2D UI renderer
		glDisable(GL_SCISSOR_TEST);
		glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
		if (gl.BlendEquation) gl.BlendEquation(GL_FUNC_ADD);
		needsConstantColor = true;
		ringSlot = (ringSlot + 1) % kRingSlots;
		jointBuffer = jointRing[ringSlot];
		if (ftBatchRing[0]) ftBatch = ftBatchRing[ringSlot];
		if (ftQuadRing[0]) ftQuad = ftQuadRing[ringSlot];
		ftPostCursor = 0;
		ftSceneCursor = 0;
		lastFrameDrawCount = 0;
		curCam = camera;
		curCamFwd = glm::normalize(camera.target - camera.eye);
		curLight = lighting;
        if (curLight.useToonProbe && toonProbe && hasIblDiffCoef) {
            // NPR materials use a unit diffuse term. Match the original
            // character probe's intensity before applying scene exposure.
            auto meanLight = [](const mat4* rgb) {
                vec3 mean;
                for (int c = 0; c < 3; ++c) {
                    const auto& m = rgb[c];
                    // Spherical average of the quadratic irradiance form.
                    mean[c] = m[3][3] + (m[0][0] + m[1][1] + m[2][2]) / 3.f;
                }
                return glm::dot(mean, vec3(.2126f, .7152f, .0722f));
            };
            const float reference = meanLight(toonProbe->diffCoef[0]);
            const float source = meanLight(iblDiffCoef[0]);
            if (reference > .001f && source > reference) {
                const float gain = std::min(source / reference, 6.f);
                curLight.charaDiffuse *= gain;
                curLight.charaSpecular *= std::sqrt(gain);
            }
        }
		performerColorEnabled = true;
		curTransparentBg = transparentBg;
		glDepthMask(GL_TRUE);
		const f32 aspect = static_cast<f32>(fbWidth) / static_cast<f32>(std::max(1, fbHeight));
		curView = glm::lookAt(camera.eye, camera.target, camera.up);
		{
			// Rigid inverse for orthonormal view matrix: R^T and -R^T * t
			const mat3 rt = glm::transpose(mat3(curView));
			curViewInv = mat4(rt);
			curViewInv[3] = vec4(-(rt * vec3(curView[3])), 1.0f);
		}
		curProj = glm::perspective(camera.verticalFovRad, aspect, camera.nearPlane, camera.farPlane);
		curViewProj = curProj * curView;
		// Extract 6 normalized Gribb-Hartmann view-frustum planes for off-screen stage culling
		{
			const mat4 m = glm::transpose(curViewProj);
			const vec4 raw[6] = {
				m[3] + m[0], m[3] - m[0],
				m[3] + m[1], m[3] - m[1],
				m[3] + m[2], m[3] - m[2]
			};
			for (int i = 0; i < 6; ++i)
			{
				const f32 len = glm::length(vec3(raw[i]));
				frustumPlanes[i] = (len > 1e-6f) ? (raw[i] / len) : vec4(0, 0, 0, 1e6f);
			}
		}
		PrepareFogMap();
		if (envTraceScene)
			std::printf("[FOG] tick=%d depth=%.4f height=%.4f map=%d rain=%d snow=%d\n",
				curLight.frameTick,curLight.fogDensity,curLight.fogHeightDensity,int(fogMapReady),
				curLight.rain.count,curLight.snow.count+curLight.snow.farCount);
		transparentQueue.clear();
		stageOpaque.clear();
		characterOpaque.clear();
		shadowCenters.clear();
		exposureHeads.clear();
		frameTransformCount = 0;
		identityXfIdx = -1;
		frameSkinPaletteCount = 0;
		frameMatOverrideCount = 0;
		frameUsedLiveTex = false;
		shadowsReady = false;
		ResetFrameStateCache();
		ftQuadRingCursor = 0;
		ftBatchRingCursor = 0;
		jointRingCursor = 0;
		lastJointRingOffset = 0;
		lastJointRingValid = false;

		gl.BindFramebuffer(GL_FRAMEBUFFER, hdrFbo);
		glViewport(0, 0, fbWidth, fbHeight);
		if (transparentBg)
			glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
		else if (!lighting.drawFallbackSky)
			glClearColor(0,0,0,1);
		else
			glClearColor(lighting.skyHorizon.r, lighting.skyHorizon.g, lighting.skyHorizon.b, 1.0f);
		glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

		if (!transparentBg && lighting.drawFallbackSky)
		{
			// Draw vibrant gradient sky backdrop before 3D geometry
			glDisable(GL_DEPTH_TEST);
			glDepthMask(GL_FALSE);
			glDisable(GL_CULL_FACE);
			cullState = 0;
			glDisable(GL_BLEND);
			gl.UseProgram(skyBgProgram);
			boundProgram = skyBgProgram;
			gl.Uniform3fv(skyBgLocs.u_SkyZenith, 1, &lighting.skyZenith.x);
			gl.Uniform3fv(skyBgLocs.u_SkyHorizon, 1, &lighting.skyHorizon.x);
			gl.Uniform3fv(skyBgLocs.u_GroundBounce, 1, &lighting.groundBounce.x);
			gl.BindVertexArray(quadVao);
			boundVao = quadVao;
			glDrawArrays(GL_TRIANGLES, 0, 3);
			gl.BindVertexArray(0);
			boundVao = 0;
		}

		glEnable(GL_DEPTH_TEST);
		glDepthFunc(GL_LEQUAL);
		glDepthMask(GL_TRUE);
	}

	void Diva3DRenderer::PrepareFrameUbos(bool willHaveShadows, bool willHaveSss)
	{
		// 1. Sort stageOpaque and characterOpaque: solid opaque BEFORE punchThrough (Early-Z / Apple HSR!),
		//    then by shader, VAO, and texture to minimize state switches.
		std::sort(stageOpaque.begin(), stageOpaque.end(), [](const TransparentDraw& a, const TransparentDraw& b) {
			if (a.mat->punchThrough != b.mat->punchThrough) return a.mat->punchThrough < b.mat->punchThrough;
			if (a.mat->isStageCard != b.mat->isStageCard) return a.mat->isStageCard < b.mat->isStageCard;
			if (a.mat->shaderMode != b.mat->shaderMode) return a.mat->shaderMode < b.mat->shaderMode;
			if (a.mat->useVertexColor != b.mat->useVertexColor) return a.mat->useVertexColor < b.mat->useVertexColor;
			if (a.mat->diffuseTex != b.mat->diffuseTex) return a.mat->diffuseTex < b.mat->diffuseTex;
			return a.mesh->vao < b.mesh->vao;
		});
		std::sort(characterOpaque.begin(), characterOpaque.end(), [](const TransparentDraw& a, const TransparentDraw& b) {
			if (a.mat->punchThrough != b.mat->punchThrough) return a.mat->punchThrough < b.mat->punchThrough;
			if (a.mat->shaderMode != b.mat->shaderMode) return a.mat->shaderMode < b.mat->shaderMode;
			if (a.mat->useVertexColor != b.mat->useVertexColor) return a.mat->useVertexColor < b.mat->useVertexColor;
			if (a.mat->diffuseTex != b.mat->diffuseTex) return a.mat->diffuseTex < b.mat->diffuseTex;
			if (a.mesh->vao != b.mesh->vao) return a.mesh->vao < b.mesh->vao;
			return a.skinPaletteIdx < b.skinPaletteIdx;
		});
		std::stable_sort(transparentQueue.begin(), transparentQueue.end(),
			[](const TransparentDraw& a, const TransparentDraw& b) { return a.distSq > b.distSq; });

		const size_t jAlign = std::max<size_t>(uboAlign, ssboAlign);
		auto alignUp = [](size_t sz, size_t a) { return ((sz + a - 1) / a) * a; };

		// 2. Pack ALL unique skinning palettes ONCE for the entire frame (reused across Shadow, SSS, Stage, Character, Contour, Transparent!)
		cpuJointStaging.clear();
		auto& packedSkins = scratchPackedSkins;
		packedSkins.clear();
		auto packSkin = [&](TransparentDraw& td) {
			if (!td.sub->hasSkinning || td.skinPaletteIdx < 0 ||
				static_cast<size_t>(td.skinPaletteIdx) >= frameSkinPalettes.size())
				return;
			const auto& pal = frameSkinPalettes[static_cast<size_t>(td.skinPaletteIdx)];
			if (pal.empty()) return;
			const bool hasSubBones = !td.sub->boneIndices.empty();
			const uint64_t key = (static_cast<uint64_t>(td.skinPaletteIdx + 1) << 48) ^
				(hasSubBones ? reinterpret_cast<uintptr_t>(td.sub) : 0ull);
			auto it = packedSkins.find(key);
			if (it != packedSkins.end())
			{
				td.jointOffset = it->second.offset;
				td.jointCount = it->second.count;
				return;
			}
			const size_t count = hasSubBones
				? std::min<size_t>(256, td.sub->boneIndices.size())
				: std::min<size_t>(256, pal.size());
			const size_t rawBytes = count * 3 * sizeof(vec4);
			// Keep each unique skin palette isolated at jointStride (12 KB) so out-of-range mod bone indices never bleed into the next submesh!
			const size_t alignedBytes = jointStride;
			const u32 offset = static_cast<u32>(cpuJointStaging.size());
			cpuJointStaging.resize(offset + alignedBytes, 0);
			const auto& srcRows = frameSkinRows[static_cast<size_t>(td.skinPaletteIdx)];
			vec4* dst = reinterpret_cast<vec4*>(cpuJointStaging.data() + offset);
			if (!hasSubBones)
			{
				std::memcpy(dst, srcRows.data(), rawBytes);
			}
			else
			{
				const size_t palSize = pal.size();
				static const vec4 kIdentRow0(1, 0, 0, 0), kIdentRow1(0, 1, 0, 0), kIdentRow2(0, 0, 1, 0);
				for (size_t i = 0; i < count; ++i)
				{
					const u16 skelIdx = td.sub->boneIndices[i];
					if (skelIdx < palSize)
					{
						dst[i * 3 + 0] = srcRows[skelIdx * 3 + 0];
						dst[i * 3 + 1] = srcRows[skelIdx * 3 + 1];
						dst[i * 3 + 2] = srcRows[skelIdx * 3 + 2];
					}
					else
					{
						dst[i * 3 + 0] = kIdentRow0;
						dst[i * 3 + 1] = kIdentRow1;
						dst[i * 3 + 2] = kIdentRow2;
					}
				}
			}
			packedSkins.emplace(key, PackedSkinEntry{ offset, static_cast<u32>(count) });
			td.jointOffset = offset;
			td.jointCount = static_cast<u32>(count);
		};
		for (auto& td : stageOpaque) packSkin(td);
		for (auto& td : characterOpaque) packSkin(td);
		for (auto& td : transparentQueue) packSkin(td);
		auto uploadPersistentUbo = [&](u32 buf, size_t& slotCap, const std::vector<u8>& staging) {
			if (staging.empty() || !buf) return;
			gl.BindBuffer(GL_UNIFORM_BUFFER, buf);
			if (staging.size() > slotCap)
			{
				slotCap = ((staging.size() + 65535u) / 65536u) * 65536u;
				gl.BufferData(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(slotCap), nullptr, GL_DYNAMIC_DRAW);
			}
			gl.BufferSubData(GL_UNIFORM_BUFFER, 0, static_cast<GLsizeiptr>(staging.size()), staging.data());
		};
		if (!cpuJointStaging.empty())
		{
			// Pad tail by jointStride so glBindBufferRange(..., offset, jointStride) is always strictly in-bounds on Metal/GLES3!
			cpuJointStaging.resize(cpuJointStaging.size() + jointStride, 0);
			uploadPersistentUbo(jointBuffer, jointSlotCap[ringSlot], cpuJointStaging);
		}

		// 3. Bulk-pack ALL FtBatch & Shader flags UBOs ONCE for ALL draws (eliminates 100% of mid-pass glBufferSubData stalls!)
		cpuBatchStaging.clear();
		cpuFlagsStaging.clear();
		if (!ftBatch || !gl.BindBufferRange) return;

		const size_t totalEst = stageOpaque.size() + characterOpaque.size() * (willHaveSss ? 2 : 1) + transparentQueue.size();
		cpuBatchStaging.reserve(totalEst * ftBatchStride);
		cpuFlagsStaging.reserve(totalEst * ftQuadStride);

		const auto rows3 = [](const mat4& m) { return glm::mat3x4(glm::transpose(m)); };
		auto skyType = [&](u32 tex) -> u32 {
			if (skyPlaneTypes.empty() || !tex) return 0u;
			auto i = skyPlaneTypes.find(tex);
			return i == skyPlaneTypes.end() ? 0u : i->second;
		};
		const bool npr = (curLight.nprType == 1);

		auto packFtDraw = [&](TransparentDraw& td, bool isChar, bool forSkinPass, bool sssActive) {
			const GpuMaterial& mat = *td.mat;
			const GpuSubMesh& sub = *td.sub;
			const FrameTransform& xf = frameTransforms[static_cast<size_t>(td.transformIdx)];
			const ObjMaterialOverride* matOverride = td.matOverrideIdx >= 0
				? &frameMatOverrides[static_cast<size_t>(td.matOverrideIdx)] : nullptr;
			const bool doSkin = (td.jointOffset != 0xFFFFFFFFu);
			const bool stageCard = !isChar && mat.isStageCard;
			const bool morphing = td.morphVbo != 0 && !isChar &&
				(mat.shaderMode == 0 || mat.shaderMode == 16 || mat.shaderMode == 18 || mat.shaderMode == 19);

			u32 modeId = 0;
			switch (mat.shaderMode)
			{
			case 1: modeId = 2u; break;
			case 2: modeId = npr ? 3u : 4u; break;
			case 3: modeId = npr ? 5u : (mat.anisoDirection ? 6u : 7u); break;
			case 4: modeId = 8u; break;
			case 5: if (mat.specularTex) modeId = 9u; break;
			case 6: modeId = 10u; break;
			case 7: modeId = 11u; break;
			case 8: modeId = 12u; break;
			case 9: modeId = 13u; break;
			case 10: modeId = 14u; break;
			case 11: modeId = 15u; break;
			case 12: modeId = 16u; break;
			case 16: modeId = 17u; break;
			case 18: modeId = stageCard ? 18u : 19u; break;
			case 19:
			case 0:
				if (stageCard && mat.constantLighting) modeId = 12u;
				else if (stageCard || !mat.normalTex) modeId = 18u;
				else modeId = 20u;
				break;
			}
			if (forSkinPass) modeId = 1u;
			const bool needIbl = (mat.shaderMode == 1 || mat.shaderMode == 5 || mat.shaderMode == 7 || mat.shaderMode == 11 ||
				(!npr && (mat.shaderMode == 2 || mat.shaderMode == 3)) || (mat.shaderMode == 19 && !stageCard && mat.normalTex != 0));
			u32 prog = 0;
			if (modeId != 0 && (!needIbl || iblTextures[0]))
				prog = ResolveFtMaterialProgram(modeId, doSkin, mat.punchThrough, morphing);
			if (!prog) return;

			mat4 effUv0 = mat.uvMat0;
			u32 effDiffTex = mat.diffuseTex;
			const bool lucency = mat.translucencyTex && !npr;
			mat4 effUv1 = lucency ? mat.translucencyMatrix : mat.uvMat1;
			u32 effMaskTex = mat.maskTex;
			if (matOverride && !matOverride->Empty())
			{
				if (!mat.maskTexName.empty())
				{
					if (auto uv = matOverride->uvByTexName.find(mat.maskTexName); uv != matOverride->uvByTexName.end())
						effUv1 = uv->second * effUv1;
					if (auto tex = matOverride->texSwapByName.find(mat.maskTexName); tex != matOverride->texSwapByName.end() && tex->second)
						effMaskTex = tex->second;
				}
				if (!mat.diffuseTexName.empty())
				{
					if (auto itUv = matOverride->uvByTexName.find(mat.diffuseTexName); itUv != matOverride->uvByTexName.end())
						effUv0 = itUv->second * effUv0;
					if (auto itTex = matOverride->texSwapByName.find(mat.diffuseTexName); itTex != matOverride->texSwapByName.end() && itTex->second != 0)
						effDiffTex = itTex->second;
				}
			}
			const bool isLiveTv = mat.isLiveStageTv || (!td.isCharacter && mat.diffuseTexId != 0 && liveStageTexIds.count(mat.diffuseTexId) != 0);
			if (!frameTextureNames.empty() || isLiveTv)
			{
				static const mat4 kFlipV = glm::translate(mat4(1.0f), vec3(0.0f, 1.0f, 0.0f)) * glm::scale(mat4(1.0f), vec3(1.0f, -1.0f, 1.0f));
				const bool isNamedFrameDiff = !mat.diffuseTexName.empty() && frameTextureNames.count(mat.diffuseTexName) != 0;
				if (isLiveTv || isNamedFrameDiff)
				{
					frameUsedLiveTex = true;
					effDiffTex = (frameTexValid && activeFrameTex) ? activeFrameTex : blackTex;
					if (isNamedFrameDiff)
						effUv0 = kFlipV * effUv0;
				}
				if (!mat.maskTexName.empty() && frameTextureNames.count(mat.maskTexName))
				{
					frameUsedLiveTex = true;
					effMaskTex = (frameTexValid && activeFrameTex) ? activeFrameTex : blackTex;
					effUv1 = kFlipV * effUv1;
				}
			}

			FtBatch batch {};
			batch.g_transforms = glm::transpose(curViewProj * xf.world);
			if (morphing && matOverride) batch.g_morph_weight = vec4(matOverride->morphWeight, 1.f - matOverride->morphWeight, 0, 0);
			batch.g_worlds = rows3(xf.world);
			if (mat.shaderMode == 5)
			{
				size_t bone = sub.boneIndices.empty() ? 0 : sub.boneIndices.front();
				mat4 joint = xf.world;
				if (doSkin && bone < frameSkinPalettes[static_cast<size_t>(td.skinPaletteIdx)].size())
					joint *= frameSkinPalettes[static_cast<size_t>(td.skinPaletteIdx)][bone];
				batch.g_joint = rows3(joint);
				batch.g_joint_inverse = rows3(glm::inverse(joint));
			}
			batch.g_worlds_invtrans = glm::mat3x4(xf.worldInv);
			batch.g_worldview = rows3(xf.worldView);
			batch.g_worldview_inverse = rows3(xf.worldViewInv);
			batch.g_texcoord_transforms[0] = glm::mat2x4(glm::transpose(effUv0));
			batch.g_texcoord_transforms[1] = glm::mat2x4(glm::transpose(effUv1));
			batch.g_blend_color = (mat.shaderMode == 16 || mat.shaderMode == 8) ? vec4(1)
				: (effDiffTex && !(stageCard && mat.constantLighting && mat.shaderMode != 18) ? mat.diffuseColor : vec4(1));
			batch.g_sss_param = vec4(sssActive ? skinStrength : 0.0f, 0, 0, mat.punchThrough ? .5f : 0.f);
			batch.g_material_state_diffuse = mat.diffuseColor;
			batch.g_material_state_ambient = mat.ambientColor;
			vec3 effEmiss = vec3(mat.emissionColor);
			if (mat.shaderMode == 4 && glm::length(effEmiss) < 0.001f) effEmiss = vec3(1.0f);
			// In RGBA16F HDR, GL_SRC_COLOR + GL_ONE squares values > 1.0 (e.g. 8.0 -> 64.0 blue bloom fog in STGNS013).
			// Taking sqrt(c) for c > 1 preserves quadratic falloff for c <= 1 while keeping peak radiance linear (c).
			if (mat.blendSrc == GL_SRC_COLOR && mat.blendDst == GL_ONE)
			{
				for (int c = 0; c < 3; ++c)
					if (effEmiss[c] > 1.0f) effEmiss[c] = std::sqrt(effEmiss[c]);
			}
			// For stageCard using stage_blinn (not constant), g_irradiance already carries mat.emissionColor;
			// zero g_material_state_emission so stage_blinn doesn't double-emit or bypass vertex-color fades!
			const bool stageCardUsesConstant = stageCard && mat.constantLighting && mat.shaderMode != 18;
			batch.g_material_state_emission = vec4((stageCard && !stageCardUsesConstant) ? vec3(0.0f) : effEmiss, isChar ? mat.emissionColor.w : 1.f);
			batch.g_material_state_specular = vec4(vec3(mat.specularColor), std::max(0.0f, mat.reflectivity));
			batch.g_material_state_shininess = vec4(std::clamp(mat.shininess / 128.0f, 0.02f, 1.0f));
			batch.g_shininess = vec4(mat.shininess, 0, 0, 0);
			batch.g_fresnel_coefficients = vec4(0.2f, 0.02f, 1, 0);
			if (!isChar)
			{
				batch.g_material_state_shininess = vec4(std::max(0.f, (mat.shininess - 16.f) / 112.f), 0, 0, 1);
				batch.g_fresnel_coefficients = vec4((mat.fresnel - 1.f) * .12f * .82f, .18f, mat.lineLight, 0);
			}
			batch.g_texture_color_coefficients = vec4(1, 1, 1, 0);
			// Explicit toon texture LODs refer to the original ROM mip chain.
			if (curLight.nprType == 1 && mat.shaderMode == 2)
				batch.g_texture_color_offset.w = OriginalLodBias(effDiffTex);
			batch.g_texture_specular_coefficients = vec4(1);
			batch.g_max_alpha = vec4(0, 0, mat.punchThrough ? 0.5f : 0.0f, 0);
			batch.g_bump_depth = vec4(mat.bumpDepth, 0.02f, 0.0f, 0.0f);
			batch.g_intensity = vec4(1.0f);
			batch.g_reflect_uv_scale = vec4(0.02f, 0.02f, 0.0f, 0.0f);

			const bool receiveShadow = willHaveShadows && isChar;
			const bool stageShadow = willHaveShadows && !isChar && !stageCard && !sub.transparent &&
				(mat.shaderMode == 0 || mat.shaderMode == 18 || mat.shaderMode == 19 || mat.shaderMode == 9);
			const bool useHeightFog = curLight.fogHeightDensity > 0.0001f && (mat.heightFog || curLight.fogDensity <= 0.0001f);
			const u32 fogMode = (!mat.noFog && (curLight.fogDensity > 0.0001f || curLight.fogHeightDensity > 0.0001f))
				? (useHeightFog ? (mat.mappedFog && fogMapReady ? 3u : 2u) : 1u) : 0u;
			const u32 flags[4] = {
				(isChar && td.performerColor && curLight.charaColor1.w > 0 ? 1u << 10 : 0u) |
				(mat.punchThrough ? 2u : 0u) | ((u32(mat.anisoDirection) & 3u) << 2) | ((mat.maskBlendMode & 7u) << 5) | (mat.doubleSided ? (1u << 15) : 0u),
				((forSkinPass && npr && mat.shaderMode != 5) ? 1u << 31 : 0u) | (morphing ? ((matOverride && matOverride->texSwapByName.count(mat.diffuseTexName) ? 2u : 3u) << 24) : 0u) | fogMode | ((fogMode ? (fogMapReady ? 2u : 1u) : 0u) << 2) | (curLight.toneCurveEnabled ? (1u << 12) : 0u),
				(skyType(effDiffTex) << 25) | (skyType(effMaskTex) << 27) | (npr ? 1u : 0u) | (receiveShadow ? 512u : 0u) | ((mat.specularTex || mat.reflectivity > 0.01f) ? 1u << 22 : 0u),
				(stageShadow ? 8192u : 0u) | (forSkinPass && ScattersLight(mat, npr) ? 1u : 0u) | (effDiffTex ? (mat.maskTex ? 8u : 4u) : 0u) | (mat.envCubeTex ? 16u : 0u) | (lucency ? 128u : 0u) | (mat.normalTex ? 256u : 0u) | (mat.transparencyTex ? 512u : 0u) | (mat.specularTex ? 16384u : 0u) | (mat.transparencyUvIndex ? (1u << 16) : 0u)
			};

			const u32 bOff = static_cast<u32>(cpuBatchStaging.size());
			cpuBatchStaging.resize(bOff + ftBatchStride);
			std::memcpy(cpuBatchStaging.data() + bOff, &batch, sizeof(batch));

			const u32 fOff = static_cast<u32>(cpuFlagsStaging.size());
			cpuFlagsStaging.resize(fOff + ftQuadStride);
			std::memcpy(cpuFlagsStaging.data() + fOff, flags, sizeof(flags));

			if (forSkinPass)
			{
				td.sssBatchOffset = bOff;
				td.sssFlagsOffset = fOff;
				td.sssProg = prog;
			}
			else
			{
				td.batchOffset = bOff;
				td.flagsOffset = fOff;
				td.resolvedProg = prog;
			}
			td.effDiffTex = effDiffTex;
			td.effMaskTex = effMaskTex;
			td.hasPrepackedTex = true;
		};

		for (auto& td : stageOpaque) packFtDraw(td, false, false, false);
		for (auto& td : characterOpaque)
		{
			if (willHaveSss && (npr || ScattersLight(*td.mat, npr)))
				packFtDraw(td, true, true, false);
			packFtDraw(td, true, false, willHaveSss);
		}
		for (auto& td : transparentQueue) packFtDraw(td, td.isCharacter, false, willHaveSss);

		// Re-sort opaque queues by resolved GL program + cull state + VAO + resolved diffuseTex to minimize GL state churn!
		std::sort(stageOpaque.begin(), stageOpaque.end(), [](const TransparentDraw& a, const TransparentDraw& b) {
			if (a.mat->punchThrough != b.mat->punchThrough) return a.mat->punchThrough < b.mat->punchThrough;
			if (a.mat->isStageCard != b.mat->isStageCard) return a.mat->isStageCard < b.mat->isStageCard;
			if (a.resolvedProg != b.resolvedProg) return a.resolvedProg < b.resolvedProg;
			if (a.mat->doubleSided != b.mat->doubleSided) return a.mat->doubleSided < b.mat->doubleSided;
			if (a.mesh->vao != b.mesh->vao) return a.mesh->vao < b.mesh->vao;
			return a.effDiffTex < b.effDiffTex;
		});
		std::sort(characterOpaque.begin(), characterOpaque.end(), [](const TransparentDraw& a, const TransparentDraw& b) {
			if (a.mat->punchThrough != b.mat->punchThrough) return a.mat->punchThrough < b.mat->punchThrough;
			if (a.resolvedProg != b.resolvedProg) return a.resolvedProg < b.resolvedProg;
			if (a.mat->doubleSided != b.mat->doubleSided) return a.mat->doubleSided < b.mat->doubleSided;
			if (a.mesh->vao != b.mesh->vao) return a.mesh->vao < b.mesh->vao;
			if (a.effDiffTex != b.effDiffTex) return a.effDiffTex < b.effDiffTex;
			return a.skinPaletteIdx < b.skinPaletteIdx;
		});

		uploadPersistentUbo(ftBatch, batchSlotCap[ringSlot], cpuBatchStaging);
		uploadPersistentUbo(ftQuad, flagsSlotCap[ringSlot], cpuFlagsStaging);
	}

	void Diva3DRenderer::DrawSubMeshImmediate(
		const GpuMesh& mesh,
		const GpuSubMesh& sub,
		const GpuMaterial& mat,
		const FrameTransform& xf,
		bool isCharacter,
		i32 skinPaletteIdx,
		const ObjMaterialOverride* matOverride,
		u32 morphVbo,
		const TransparentDraw* prepacked)
	{
		// Skip SEGA invisible dummy/collision marker materials (e.g. COZ_NoRendering) BEFORE touching GL!
		if (mat.noRendering)
			return;

		const std::vector<mat4>* skinPalette = (skinPaletteIdx >= 0 && static_cast<size_t>(skinPaletteIdx) < frameSkinPalettes.size())
			? &frameSkinPalettes[static_cast<size_t>(skinPaletteIdx)] : nullptr;
		const bool doSkin = sub.hasSkinning && skinPalette != nullptr && !skinPalette->empty();

		const bool usePrepackedFt = (prepacked != nullptr) && !shadowPass && !contourPass &&
			((skinPass ? prepacked->sssProg : prepacked->resolvedProg) != 0);

		mat4 effUv0 = mat.uvMat0;
		u32 effDiffTex = mat.diffuseTex;
		const bool lucency = mat.translucencyTex && curLight.nprType != 1 && !shadowPass && !contourPass;
		mat4 effUv1 = lucency ? mat.translucencyMatrix : mat.uvMat1;
		u32 effMaskTex = mat.maskTex;
		if (usePrepackedFt && prepacked->hasPrepackedTex)
		{
			effDiffTex = prepacked->effDiffTex;
			effMaskTex = prepacked->effMaskTex;
		}
		else
		{
			if (matOverride && !matOverride->Empty())
			{
				if (!mat.maskTexName.empty())
				{
					if (auto uv = matOverride->uvByTexName.find(mat.maskTexName); uv != matOverride->uvByTexName.end())
						effUv1 = uv->second * effUv1;
					if (auto tex = matOverride->texSwapByName.find(mat.maskTexName); tex != matOverride->texSwapByName.end() && tex->second)
						effMaskTex = tex->second;
				}
				if (!mat.diffuseTexName.empty())
				{
					if (auto itUv = matOverride->uvByTexName.find(mat.diffuseTexName); itUv != matOverride->uvByTexName.end())
						effUv0 = itUv->second * effUv0;
					if (auto itTex = matOverride->texSwapByName.find(mat.diffuseTexName); itTex != matOverride->texSwapByName.end() && itTex->second != 0)
						effDiffTex = itTex->second;
				}
			}
			const bool isLiveTv = mat.isLiveStageTv || (!isCharacter && mat.diffuseTexId != 0 && liveStageTexIds.count(mat.diffuseTexId) != 0);
			if (!frameTextureNames.empty() || isLiveTv)
			{
				static const mat4 kFlipV = glm::translate(mat4(1.0f), vec3(0.0f, 1.0f, 0.0f)) * glm::scale(mat4(1.0f), vec3(1.0f, -1.0f, 1.0f));
				const bool isNamedFrameDiff = !mat.diffuseTexName.empty() && frameTextureNames.count(mat.diffuseTexName) != 0;
				if (isLiveTv || isNamedFrameDiff)
				{
					frameUsedLiveTex = true;
					effDiffTex = (frameTexValid && activeFrameTex) ? activeFrameTex : blackTex;
					if (isNamedFrameDiff)
						effUv0 = kFlipV * effUv0;
				}
				if (!mat.maskTexName.empty() && frameTextureNames.count(mat.maskTexName))
				{
					frameUsedLiveTex = true;
					effMaskTex = (frameTexValid && activeFrameTex) ? activeFrameTex : blackTex;
					effUv1 = kFlipV * effUv1;
				}
			}
		}

		// Resolve FT material program FIRST (zero work when prepacked in PrepareFrameUbos!)
		u32 materialProgram = 0;
		const bool stageCard = !isCharacter && mat.isStageCard;
		const bool morphing = morphVbo != 0 && !isCharacter &&
			(mat.shaderMode == 0 || mat.shaderMode == 16 || mat.shaderMode == 18 || mat.shaderMode == 19);
		const auto* probe = isCharacter && curLight.useToonProbe ? toonProbe : nullptr;
        const auto* cubes = probe ? probe->textures : iblTextures;
        const auto* lightDirs = probe ? probe->litDir : iblLitDir;
        const auto* lightColors = probe ? probe->litCol : iblLitCol;
        const auto* coefficients = probe ? probe->diffCoef : iblDiffCoef;
        const bool haveCoefficients = probe || hasIblDiffCoef;
		if (usePrepackedFt)
		{
			materialProgram = skinPass ? prepacked->sssProg : prepacked->resolvedProg;
		}
		else if (ftBatch && !shadowPass && !contourPass)
		{
			const bool npr = (curLight.nprType == 1);
			u32 modeId = 0;
			switch (mat.shaderMode)
			{
			case 1: modeId = 2u; break;
			case 2: modeId = npr ? 3u : 4u; break;
			case 3: modeId = npr ? 5u : (mat.anisoDirection ? 6u : 7u); break;
			case 4: modeId = 8u; break;
			case 5: if (mat.specularTex) modeId = 9u; break;
			case 6: modeId = 10u; break;
			case 7: modeId = 11u; break;
			case 8: modeId = 12u; break;
			case 9: modeId = 13u; break;
			case 10: modeId = 14u; break;
			case 11: modeId = 15u; break;
			case 12: modeId = 16u; break;
			case 16: modeId = 17u; break;
			case 18: modeId = stageCard ? 18u : 19u; break;
			case 19:
			case 0:
				if (stageCard && mat.constantLighting) modeId = 12u;
				else if (stageCard || !mat.normalTex) modeId = 18u;
				else modeId = 20u;
				break;
			}
			if (skinPass) modeId = 1u;
			const bool needIbl = (mat.shaderMode == 1 || mat.shaderMode == 5 || mat.shaderMode == 7 || mat.shaderMode == 11 ||
				(!npr && (mat.shaderMode == 2 || mat.shaderMode == 3)) || (mat.shaderMode == 19 && !stageCard && mat.normalTex != 0));
			if (modeId != 0 && (!needIbl || cubes[0]))
				materialProgram = ResolveFtMaterialProgram(modeId, doSkin, mat.punchThrough, morphing);
		}

		// Skinning palette offset: use pre-packed frame jointBuffer offset when available (ZERO mid-pass uploads!)
		size_t uploadedJointCount = 0;
		if (doSkin)
		{
			if (prepacked && prepacked->jointOffset != 0xFFFFFFFFu)
			{
				lastJointRingOffset = prepacked->jointOffset;
				uploadedJointCount = prepacked->jointCount;
			}
			else
			{
				const bool hasSubBones = !sub.boneIndices.empty();
				uploadedJointCount = hasSubBones
					? std::min<size_t>(256, sub.boneIndices.size())
					: std::min<size_t>(256, skinPalette->size());
				const bool sameSkin = lastJointRingValid && (skinPaletteIdx == lastUploadedSkinPaletteIdx) &&
					((!hasSubBones && lastUploadedSkinSub == nullptr) || (hasSubBones && lastUploadedSkinSub == &sub));
				if (!sameSkin)
				{
					const auto& srcRows = frameSkinRows[static_cast<size_t>(skinPaletteIdx)];
					const size_t palSize = skinPalette->size();
					const size_t uploadBytes = uploadedJointCount * 3 * sizeof(vec4);
					gl.BindBuffer(GL_UNIFORM_BUFFER, jointBuffer);
					gl.BufferData(GL_UNIFORM_BUFFER, static_cast<GLsizeiptr>(jointStride), nullptr, GL_STREAM_DRAW);
					lastJointRingOffset = 0;
					if (!hasSubBones)
					{
						gl.BufferSubData(GL_UNIFORM_BUFFER, 0, static_cast<GLsizeiptr>(uploadBytes), srcRows.data());
						lastUploadedSkinSub = nullptr;
					}
					else
					{
						vec4 rows[256 * 3];
						static const vec4 kIdentRow0(1, 0, 0, 0), kIdentRow1(0, 1, 0, 0), kIdentRow2(0, 0, 1, 0);
						for (size_t i = 0; i < uploadedJointCount; ++i)
						{
							const u16 skelIdx = sub.boneIndices[i];
							if (skelIdx < palSize)
							{
								rows[i * 3 + 0] = srcRows[skelIdx * 3 + 0];
								rows[i * 3 + 1] = srcRows[skelIdx * 3 + 1];
								rows[i * 3 + 2] = srcRows[skelIdx * 3 + 2];
							}
							else
							{
								rows[i * 3 + 0] = kIdentRow0;
								rows[i * 3 + 1] = kIdentRow1;
								rows[i * 3 + 2] = kIdentRow2;
							}
						}
						gl.BufferSubData(GL_UNIFORM_BUFFER, 0, static_cast<GLsizeiptr>(uploadBytes), rows);
						lastUploadedSkinSub = &sub;
					}
					lastUploadedSkinPaletteIdx = skinPaletteIdx;
					lastJointRingValid = true;
				}
			}
		}

		// Hair meshes can contain coincident front and back faces with opposite normals.
		// Respect the material flag so only the intended side contributes to lighting.
		const i32 wantCull = (mat.doubleSided || mat.shaderMode == 4)
			? 0 : (xf.negDet ? 2 : 1);
		if (cullState != wantCull)
		{
			if (wantCull == 0)
			{
				glDisable(GL_CULL_FACE);
			}
			else
			{
				if (cullState <= 0) glEnable(GL_CULL_FACE);
				glCullFace(wantCull == 2 ? GL_FRONT : GL_BACK);
			}
			cullState = wantCull;
		}

		auto bindTex2D = [&](int unit, u32 texId) {
			if (lastBoundTex2D[unit] != texId)
			{
				gl.ActiveTexture(static_cast<GLenum>(GL_TEXTURE0 + unit));
				glBindTexture(GL_TEXTURE_2D, texId);
				lastBoundTex2D[unit] = texId;
			}
		};

		const bool receiveShadow = shadowsReady && isCharacter && !shadowPass;

		if (materialProgram)
		{
			if (boundProgram != materialProgram)
			{
				gl.UseProgram(materialProgram);
				boundProgram = materialProgram;
			}

			BindFtPassTextures(cubes);

			// Bind per-material textures only (deduplicated)
			bindTex2D(0, effDiffTex ? effDiffTex : whiteTex);
			bindTex2D(1, lucency ? mat.translucencyTex : (effMaskTex ? effMaskTex : whiteTex));
			if (mat.normalTex) bindTex2D(2, mat.normalTex);
			else bindTex2D(2, flatNormalTex);
			bindTex2D(3, mat.specularTex ? mat.specularTex : whiteTex);
			bindTex2D(4, mat.transparencyTex ? mat.transparencyTex : whiteTex);

			const u32 envCube = mat.envCubeTex ? mat.envCubeTex : cubes[1];
			if (lastBoundTexCube[5] != envCube)
			{
				gl.ActiveTexture(GL_TEXTURE0 + 5);
				glBindTexture(GL_TEXTURE_CUBE_MAP, envCube);
				lastBoundTexCube[5] = envCube;
			}

			const bool stageShadow = shadowsReady && !isCharacter && !stageCard && !sub.transparent &&
				(mat.shaderMode == 0 || mat.shaderMode == 18 || mat.shaderMode == 19 || mat.shaderMode == 9);
			bindTex2D(19, receiveShadow ? (esmReady ? esmTex[1] : shadowDepth) : whiteTex);
			if (stageShadow) bindTex2D(6, blackTex);
			bindTex2D(20, stageShadow ? (esmReady ? esmTex[3] : shadowDepth) : whiteTex);

			const auto rows3 = [](const mat4& m) { return glm::mat3x4(glm::transpose(m)); };

			// Only build & upload FtScene (binding 1) when (isCharacter, stageCard, stageCardEmiss) changes!
			const i32 ftSceneKey = (isCharacter ? 1 : 0) | (stageCard ? 2 : 0);
			const bool sceneDirty = (lastFtSceneKey != ftSceneKey) ||
				(stageCard && vec3(mat.emissionColor) != lastFtSceneEmiss);
			if (sceneDirty)
			{
				const vec3 lDir = isCharacter ? curLight.charaLightDir : curLight.stageLightDir;
				const vec3 lDiff = isCharacter ? curLight.charaDiffuse : curLight.stageDiffuse;
				const vec3 lAmb = isCharacter ? curLight.charaAmbient : curLight.stageAmbient;
				const vec3 lSpec = isCharacter ? curLight.charaSpecular : curLight.stageSpecular;

				FtScene scene {};
				const float specGain = haveCoefficients ? 1.f / (1.f - std::cos(glm::radians(18.f))) : 2.f;
				scene.g_view = rows3(curView);
				scene.g_view_inverse = rows3(curViewInv);
				scene.g_projection_view = glm::transpose(curViewProj);
				scene.g_view_position = vec4(curCam.eye, 1);
				scene.g_framebuffer_size = vec4(1.0f / fbWidth, 1.0f / fbHeight, fbWidth, fbHeight);
				scene.g_chara_color0 = curLight.charaColor0;
				scene.g_chara_color1 = curLight.charaColor1;
				scene.g_light_chara_dir = vec4(lDir, 0);
				scene.g_light_stage_dir = vec4(curLight.stageLightDir, 0);

				if (stageCard)
				{
					vec3 cardEmiss = vec3(mat.emissionColor);
					if (mat.blendSrc == GL_SRC_COLOR && mat.blendDst == GL_ONE)
					{
						for (int c = 0; c < 3; ++c)
							if (cardEmiss[c] > 1.0f) cardEmiss[c] = std::sqrt(cardEmiss[c]);
					}
					scene.g_irradiance_r_transforms = mat4(0);
					scene.g_irradiance_g_transforms = mat4(0);
					scene.g_irradiance_b_transforms = mat4(0);
					scene.g_irradiance_r_transforms[3][3] = cardEmiss.r;
					scene.g_irradiance_g_transforms[3][3] = cardEmiss.g;
					scene.g_irradiance_b_transforms[3][3] = cardEmiss.b;
					scene.g_light_env_stage_diffuse = vec4(1);
					scene.g_light_env_stage_specular = vec4(0);
					scene.g_light_stage_diff = vec4(0);
					scene.g_light_stage_spec = vec4(0);
				}
				else
				{
					if (haveCoefficients)
					{
						scene.g_irradiance_r_transforms = glm::transpose(coefficients[isCharacter ? 0 : 1][0]);
						scene.g_irradiance_g_transforms = glm::transpose(coefficients[isCharacter ? 0 : 1][1]);
						scene.g_irradiance_b_transforms = glm::transpose(coefficients[isCharacter ? 0 : 1][2]);
						if (!isCharacter)
						{
							scene.g_irradiance_r_transforms[3][3] += curLight.stageAmbient.r;
							scene.g_irradiance_g_transforms[3][3] += curLight.stageAmbient.g;
							scene.g_irradiance_b_transforms[3][3] += curLight.stageAmbient.b;
						}
					}
					else
					{
						scene.g_irradiance_r_transforms = mat4(0);
						scene.g_irradiance_g_transforms = mat4(0);
						scene.g_irradiance_b_transforms = mat4(0);
						const vec3 ground = vec3(.36f, .36f, .42f) * .58f;
						const vec3 sky = vec3(.88f, .92f, 1.f) * .58f;
						const vec3 mean = (ground + sky) * .5f + curLight.stageAmbient;
						const vec3 slope = (sky - ground) * .5f;
						scene.g_irradiance_r_transforms[3] = vec4(0, slope.r, 0, mean.r);
						scene.g_irradiance_g_transforms[3] = vec4(0, slope.g, 0, mean.g);
						scene.g_irradiance_b_transforms[3] = vec4(0, slope.b, 0, mean.b);
					}
					const vec3 stgIblCol = haveCoefficients ? lightColors[1] : vec3(0.55f);
					scene.g_light_env_stage_diffuse = vec4(curLight.stageDiffuse, 1);
					scene.g_light_env_stage_specular = vec4(curLight.stageSpecular, 1);
					scene.g_light_stage_diff = vec4(curLight.stageDiffuse * stgIblCol, 1);
					scene.g_light_stage_spec = vec4(curLight.stageSpecular * stgIblCol * specGain, 1);
				}
				const vec3 chrIblCol0 = haveCoefficients ? lightColors[0] : vec3(0.55f);
				const vec3 chrIblCol1 = haveCoefficients ? lightColors[2] : vec3(0.20f);
				scene.g_light_env_chara_diffuse = vec4(lDiff, 1);
				scene.g_light_env_chara_specular = vec4(lSpec, 1);
				scene.g_light_env_chara_ambient = vec4(lAmb, 1);
				scene.g_light_chara_spec = vec4(lSpec * chrIblCol0 * specGain, 1);
				scene.g_light_chara_luce = vec4(chrIblCol0 * (haveCoefficients ? 3.414214f : 2.f), 1);
				scene.g_light_chara_back = vec4(lSpec * chrIblCol1 * specGain, 1);

				const f32 faceVal = curLight.faceOffset * curLight.faceScale;
				const f32 faceExp = (1.0f - std::exp(faceVal * -0.45f)) * 2.0f;
				scene.g_light_face_diff = vec4(faceExp * 0.1f, std::max(faceVal, 0.0f) * 0.06f, 1.0f, 1.0f);

				scene.g_chara_f_dir = vec4(curLight.toneCurveDir, 0.0f);
				scene.g_chara_f_ambient = vec4(curLight.toneCurveAmbient, 0.0f);
				scene.g_chara_f_diffuse = vec4(curLight.toneCurveDiffuse, 0.0f);
				scene.g_chara_tc_param = curLight.toneCurveParam;

				scene.g_normal_tangent_transforms = glm::mat3x4(1);
				if (isCharacter && haveCoefficients && glm::length(lDir) > 1e-5f)
				{
					const vec3 dir = glm::normalize(lDir);
					vec3 axis = glm::cross(lightDirs[0], dir);
					float angle = std::acos(glm::clamp(glm::dot(lightDirs[0], dir), -1.f, 1.f));
					if (glm::length(axis) < 1e-5f)
						axis = glm::cross(dir, std::abs(dir.y) < 0.9f ? vec3(0, 1, 0) : vec3(1, 0, 0));
					scene.g_normal_tangent_transforms = rows3(glm::rotate(mat4(1), -angle, glm::normalize(axis)));
				}
				scene.g_npr_cloth_spec_color = vec4(1, 1, 1, 0.65f);
				scene.g_shadow_ambient = vec4(0.55f, 0.55f, 0.62f, 1.0f);
				scene.g_shadow_ambient1 = vec4(0.45f, 0.45f, 0.38f, 0.0f);
				scene.g_fog_bump_params = vec4(curLight.bumpFogDensity, curLight.bumpFogStart, curLight.bumpFogEnd,
					1.f / std::max(.001f, curLight.bumpFogEnd - curLight.bumpFogStart));
				scene.g_fog_depth_color = vec4(curLight.fogColor, 1);
				scene.g_fog_state_params = vec4(curLight.fogDensity, curLight.fogStart, curLight.fogEnd, 1.0f / std::max(0.001f, curLight.fogEnd - curLight.fogStart));
				scene.g_fog_height_color = vec4(curLight.fogHeightColor, 1);
				scene.g_fog_height_params = vec4(curLight.fogHeightDensity, curLight.fogHeightStart, curLight.fogHeightEnd, 1.0f / std::max(0.001f, curLight.fogHeightEnd - curLight.fogHeightStart));
				scene.g_forward_z_projection_row2 = vec4(0, 0, -1, 0);
				// Convert the 1.5 mm receiver bias and exponential falloff to
				// normalized depth, independent of performer separation.
				scene.g_self_shadow_receivers[0] = rows3(glm::translate(mat4(1), vec3(0.5f, 0.5f, 0.5f - .0015f / shadowDepthSpan)) * glm::scale(mat4(1), vec3(0.5f)) * shadowVP);
				scene.g_esm_param = vec4(125.f * shadowDepthSpan, 0, 0, 0);

				UploadRingUbo(ftSceneRing[ringSlot], ftSceneCursor, ftSceneCap, 1, &scene, sizeof(scene));
				lastFtSceneKey = ftSceneKey;
				lastFtSceneEmiss = stageCard ? vec3(mat.emissionColor) : vec3(-1.0f);
			}

			if (mat.shaderMode == 5 && !eyeOpticsBound)
			{
				gl.BindBufferBase(GL_UNIFORM_BUFFER, 3, ftEye);
				eyeOpticsBound = true;
			}

			if (usePrepackedFt)
			{
				const u32 fOff = skinPass ? prepacked->sssFlagsOffset : prepacked->flagsOffset;
				const u32 bOff = skinPass ? prepacked->sssBatchOffset : prepacked->batchOffset;
				gl.BindBufferRange(GL_UNIFORM_BUFFER, 0, ftQuad, static_cast<GLsizeiptr>(fOff), 16);
				gl.BindBufferRange(GL_UNIFORM_BUFFER, 2, ftBatch, static_cast<GLsizeiptr>(bOff), sizeof(FtBatch));
			}
			else
			{
				FtBatch batch {};
				batch.g_transforms = glm::transpose(curViewProj * xf.world);
				if (morphing && matOverride) batch.g_morph_weight = vec4(matOverride->morphWeight, 1.f - matOverride->morphWeight, 0, 0);
				batch.g_worlds = rows3(xf.world);
				if (mat.shaderMode == 5)
				{
					size_t bone = sub.boneIndices.empty() ? 0 : sub.boneIndices.front();
					mat4 joint = xf.world;
					if (doSkin && bone < skinPalette->size()) joint *= (*skinPalette)[bone];
					batch.g_joint = rows3(joint);
					batch.g_joint_inverse = rows3(glm::inverse(joint));
				}
				batch.g_worlds_invtrans = glm::mat3x4(xf.worldInv);
				batch.g_worldview = rows3(xf.worldView);
				batch.g_worldview_inverse = rows3(xf.worldViewInv);
				batch.g_texcoord_transforms[0] = glm::mat2x4(glm::transpose(effUv0));
				batch.g_texcoord_transforms[1] = glm::mat2x4(glm::transpose(effUv1));
				batch.g_blend_color = (mat.shaderMode == 16 || mat.shaderMode == 8) ? vec4(1)
					: (effDiffTex && !(stageCard && mat.constantLighting && mat.shaderMode != 18) ? mat.diffuseColor : vec4(1));
				batch.g_sss_param = vec4(skinReady ? skinStrength : 0.0f, 0, 0, mat.punchThrough ? .5f : 0.f);
				batch.g_material_state_diffuse = mat.diffuseColor;
				batch.g_material_state_ambient = mat.ambientColor;
				vec3 effEmiss = vec3(mat.emissionColor);
				if (mat.shaderMode == 4 && glm::length(effEmiss) < 0.001f) effEmiss = vec3(1.0f);
				if (mat.blendSrc == GL_SRC_COLOR && mat.blendDst == GL_ONE)
				{
					for (int c = 0; c < 3; ++c)
						if (effEmiss[c] > 1.0f) effEmiss[c] = std::sqrt(effEmiss[c]);
				}
				const bool stageCardUsesConstant = stageCard && mat.constantLighting && mat.shaderMode != 18;
				batch.g_material_state_emission = vec4((stageCard && !stageCardUsesConstant) ? vec3(0.0f) : effEmiss, isCharacter ? mat.emissionColor.w : 1.f);
				batch.g_material_state_specular = vec4(vec3(mat.specularColor), std::max(0.0f, mat.reflectivity));
				batch.g_material_state_shininess = vec4(std::clamp(mat.shininess / 128.0f, 0.02f, 1.0f));
				batch.g_shininess = vec4(mat.shininess, 0, 0, 0);
				batch.g_fresnel_coefficients = vec4(0.2f, 0.02f, 1, 0);
				if (!isCharacter)
				{
					batch.g_material_state_shininess = vec4(std::max(0.f, (mat.shininess - 16.f) / 112.f), 0, 0, 1);
					batch.g_fresnel_coefficients = vec4((mat.fresnel - 1.f) * .12f * .82f, .18f, mat.lineLight, 0);
				}
				batch.g_texture_color_coefficients = vec4(1, 1, 1, 0);
				// Explicit toon texture LODs refer to the original ROM mip chain.
				if (curLight.nprType == 1 && mat.shaderMode == 2)
					batch.g_texture_color_offset.w = OriginalLodBias(effDiffTex);
				batch.g_texture_specular_coefficients = vec4(1);
				batch.g_max_alpha = vec4(0, 0, mat.punchThrough ? 0.5f : 0.0f, 0);
				batch.g_bump_depth = vec4(mat.bumpDepth, 0.02f, 0.0f, 0.0f);
				batch.g_intensity = vec4(1.0f);
				batch.g_reflect_uv_scale = vec4(0.02f, 0.02f, 0.0f, 0.0f);

				const bool useHeightFog = curLight.fogHeightDensity > 0.0001f && (mat.heightFog || curLight.fogDensity <= 0.0001f);
				const u32 fogMode = (!mat.noFog && (curLight.fogDensity > 0.0001f || curLight.fogHeightDensity > 0.0001f))
					? (useHeightFog ? (mat.mappedFog && fogMapReady ? 3u : 2u) : 1u) : 0u;
				auto skyType = [&](u32 tex) -> u32 {
					if (skyPlaneTypes.empty() || !tex) return 0u;
					auto i = skyPlaneTypes.find(tex);
					return i == skyPlaneTypes.end() ? 0u : i->second;
				};
				const u32 flags[4] = {
					(isCharacter && (prepacked ? prepacked->performerColor : performerColorEnabled) && curLight.charaColor1.w > 0 ? 1u << 10 : 0u) |
					(mat.punchThrough ? 2u : 0u) | ((u32(mat.anisoDirection) & 3u) << 2) | ((mat.maskBlendMode & 7u) << 5) | (mat.doubleSided ? (1u << 15) : 0u),
					((skinPass && curLight.nprType == 1 && mat.shaderMode != 5) ? 1u << 31 : 0u) | (morphing ? ((matOverride && matOverride->texSwapByName.count(mat.diffuseTexName) ? 2u : 3u) << 24) : 0u) | fogMode | ((fogMode ? (fogMapReady ? 2u : 1u) : 0u) << 2) | (curLight.toneCurveEnabled ? (1u << 12) : 0u),
					(skyType(effDiffTex) << 25) | (skyType(effMaskTex) << 27) | (curLight.nprType == 1 ? 1u : 0u) | (receiveShadow ? 512u : 0u) | ((mat.specularTex || mat.reflectivity > 0.01f) ? 1u << 22 : 0u),
					(stageShadow ? 8192u : 0u) | (skinPass && ScattersLight(mat, curLight.nprType == 1) ? 1u : 0u) | (effDiffTex ? (mat.maskTex ? 8u : 4u) : 0u) | (mat.envCubeTex ? 16u : 0u) | (lucency ? 128u : 0u) | (mat.normalTex ? 256u : 0u) | (mat.transparencyTex ? 512u : 0u) | (mat.specularTex ? 16384u : 0u) | (mat.transparencyUvIndex ? (1u << 16) : 0u)
				};
				UploadRingUbo(ftPostRing[ringSlot], ftPostCursor, ftPostCap, 0, flags, sizeof(flags));
				UploadRingUbo(ftPostRing[ringSlot], ftPostCursor, ftPostCap, 2, &batch, sizeof(batch));
			}
			if (doSkin && boundJointOffset != lastJointRingOffset)
			{
#ifdef _WIN32
				if (gl.BindBufferRange)
					gl.BindBufferRange(0x90D2 /* GL_SHADER_STORAGE_BUFFER */, 0, jointBuffer, static_cast<GLsizeiptr>(lastJointRingOffset), static_cast<GLsizeiptr>(jointStride));
				else
					gl.BindBufferBase(0x90D2 /* GL_SHADER_STORAGE_BUFFER */, 0, jointBuffer);
#else
				if (gl.BindBufferRange)
					gl.BindBufferRange(GL_UNIFORM_BUFFER, 5, jointBuffer, static_cast<GLsizeiptr>(lastJointRingOffset), static_cast<GLsizeiptr>(jointStride));
				else
					gl.BindBufferBase(GL_UNIFORM_BUFFER, 5, jointBuffer);
#endif
				boundJointOffset = lastJointRingOffset;
			}
		}
		else
		{
			// mainProgram path: shadowPass, contourPass, or GL 3.3 fallback — ZERO glGetUniformLocation calls!
			if (boundProgram != mainProgram)
			{
				gl.UseProgram(mainProgram);
				boundProgram = mainProgram;
				mainPassHeaderUploaded = false;
				boundJointOffset = SIZE_MAX;
			}
			if (doSkin && boundJointOffset != lastJointRingOffset)
			{
				if (gl.BindBufferRange)
					gl.BindBufferRange(GL_UNIFORM_BUFFER, 0, jointBuffer, static_cast<GLsizeiptr>(lastJointRingOffset), static_cast<GLsizeiptr>(jointStride));
				else
					gl.BindBufferBase(GL_UNIFORM_BUFFER, 0, jointBuffer);
				boundJointOffset = lastJointRingOffset;
			}
			if (!mainPassHeaderUploaded)
			{
				gl.UniformMatrix4fv(mainLocs.u_ViewProj, 1, GL_FALSE, shadowPass ? &shadowVP[0][0] : &curViewProj[0][0]);
				gl.Uniform1i(mainLocs.u_ShadowPass, contourPass ? 2 : int(shadowPass));
				if (contourPass)
					gl.UniformMatrix4fv(mainLocs.u_ContourView, 1, GL_FALSE, &curView[0][0]);
				mainPassHeaderUploaded = true;
			}
			gl.UniformMatrix4fv(mainLocs.u_World, 1, GL_FALSE, &xf.world[0][0]);
			gl.Uniform1i(mainLocs.u_UseSkinning, doSkin ? 1 : 0);
			if (doSkin)
				gl.Uniform1i(mainLocs.u_JointCount, static_cast<int>(uploadedJointCount));
			gl.Uniform1i(mainLocs.u_PunchThrough, mat.punchThrough ? 1 : 0);
			gl.Uniform1i(mainLocs.u_ShaderMode, mat.shaderMode);
			const bool meshHasLdrColor = !isCharacter && mesh.hasVertexColor && !mesh.hasHdrVertexColor;
			gl.Uniform1i(mainLocs.u_UseVertexColor, (mat.useVertexColor || meshHasLdrColor || mat.shaderMode == 16) ? 1 : 0);
			gl.Uniform4fv(mainLocs.u_DiffuseColor, 1, &mat.diffuseColor.x);

			if (shadowPass || contourPass)
			{
				const bool needAlphaTex = mat.punchThrough || (shadowPass && mat.shaderMode == 2) || mat.transparencyTex != 0;
				if (needAlphaTex)
				{
					gl.UniformMatrix4fv(mainLocs.u_UVMat0, 1, GL_FALSE, &effUv0[0][0]);
					gl.UniformMatrix4fv(mainLocs.u_UVMat1, 1, GL_FALSE, &effUv1[0][0]);
					bindTex2D(0, effDiffTex ? effDiffTex : whiteTex);
					const i32 hasDiff = effDiffTex ? 1 : 0;
					if (mainLastHasDiffuse != hasDiff) { gl.Uniform1i(mainLocs.u_HasDiffuse, hasDiff); mainLastHasDiffuse = hasDiff; }
					bindTex2D(1, effMaskTex ? effMaskTex : whiteTex);
					const i32 hasMask = effMaskTex ? 1 : 0;
					if (mainLastHasMask != hasMask) { gl.Uniform1i(mainLocs.u_HasMask, hasMask); mainLastHasMask = hasMask; }
					bindTex2D(4, mat.transparencyTex ? mat.transparencyTex : whiteTex);
					const i32 hasTrans = mat.transparencyTex ? 1 : 0;
					if (mainLastHasTrans != hasTrans) { gl.Uniform1i(mainLocs.u_HasTrans, hasTrans); mainLastHasTrans = hasTrans; }
					gl.Uniform1i(mainLocs.u_MaskBlendMode, static_cast<GLint>(mat.maskBlendMode));
					gl.Uniform1i(mainLocs.u_MaskUvIndex, static_cast<GLint>(mat.maskUvIndex));
				}
				else
				{
					if (mainLastHasDiffuse != 0) { gl.Uniform1i(mainLocs.u_HasDiffuse, 0); mainLastHasDiffuse = 0; }
					if (mainLastHasMask != 0) { gl.Uniform1i(mainLocs.u_HasMask, 0); mainLastHasMask = 0; }
					if (mainLastHasTrans != 0) { gl.Uniform1i(mainLocs.u_HasTrans, 0); mainLastHasTrans = 0; }
				}
			}
			else
			{
				// Full GL 3.3 fallback lighting path
				gl.UniformMatrix4fv(mainLocs.u_UVMat0, 1, GL_FALSE, &effUv0[0][0]);
				gl.UniformMatrix4fv(mainLocs.u_UVMat1, 1, GL_FALSE, &effUv1[0][0]);
				bindTex2D(0, effDiffTex ? effDiffTex : whiteTex);
				gl.Uniform1i(mainLocs.u_HasDiffuse, effDiffTex ? 1 : 0);
				bindTex2D(1, effMaskTex ? effMaskTex : whiteTex);
				gl.Uniform1i(mainLocs.u_HasMask, effMaskTex ? 1 : 0);
				bindTex2D(2, mat.normalTex ? mat.normalTex : flatNormalTex);
				gl.Uniform1i(mainLocs.u_HasNormal, mat.normalTex ? 1 : 0);
				bindTex2D(3, mat.specularTex ? mat.specularTex : whiteTex);
				gl.Uniform1i(mainLocs.u_HasSpecular, mat.specularTex ? 1 : 0);
				bindTex2D(4, mat.transparencyTex ? mat.transparencyTex : whiteTex);
				gl.Uniform1i(mainLocs.u_HasTrans, mat.transparencyTex ? 1 : 0);
				bindTex2D(5, receiveShadow ? shadowDepth : whiteTex);
				gl.Uniform1i(mainLocs.u_HasShadow, receiveShadow ? 1 : 0);

				if (lastBoundTexCube[6] != mat.envCubeTex)
				{
					gl.ActiveTexture(GL_TEXTURE0 + 6);
					glBindTexture(GL_TEXTURE_CUBE_MAP, mat.envCubeTex);
					lastBoundTexCube[6] = mat.envCubeTex;
				}
				gl.Uniform1i(mainLocs.u_HasEnvironment, mat.envCubeTex != 0 ? 1 : 0);
				gl.Uniform1i(mainLocs.u_NormalIsBC5, mat.normalIsBC5 ? 1 : 0);
				gl.Uniform1i(mainLocs.u_AnisoDirection, mat.anisoDirection);
				gl.Uniform1i(mainLocs.u_NoFog, mat.noFog ? 1 : 0);
				const bool useMap = fogMapReady && (mat.mappedFog || isCharacter);
				const bool useHeight = curLight.fogHeightDensity > 0.0001f && (mat.heightFog || useMap || curLight.fogDensity <= 0.0001f);
				const vec4 height(useHeight ? curLight.fogHeightDensity : 0.f,
					curLight.fogHeightStart, curLight.fogHeightEnd, useMap ? 1.f : 0.f);
				gl.Uniform4fv(mainLocs.u_HeightFog, 1, &height.x);
				bindTex2D(14, fogMapReady ? fogMapTex : 0);
				gl.Uniform1i(mainLocs.u_MaskBlendMode, static_cast<GLint>(mat.maskBlendMode));
				gl.Uniform1i(mainLocs.u_MaskUvIndex, static_cast<GLint>(mat.maskUvIndex));

				gl.Uniform4fv(mainLocs.u_AmbientColor, 1, &mat.ambientColor.x);
				gl.Uniform4fv(mainLocs.u_SpecularColor, 1, &mat.specularColor.x);
				gl.Uniform4fv(mainLocs.u_EmissionColor, 1, &mat.emissionColor.x);
				gl.Uniform1f(mainLocs.u_Shininess, mat.shininess);
				gl.Uniform1f(mainLocs.u_Reflectivity, mat.reflectivity);
				gl.Uniform1f(mainLocs.u_BumpDepth, mat.bumpDepth);

				if (lastBoundTexCube[9] != cubes[0]) {
                    for (int i = 0; i < 5; ++i) {
                        gl.ActiveTexture(GL_TEXTURE0 + 9 + i);
                        glBindTexture(GL_TEXTURE_CUBE_MAP, cubes[i]);
                        lastBoundTexCube[9 + i] = cubes[i];
                    }
                    gl.ActiveTexture(GL_TEXTURE0);
                }
                if (!mainProgramPerFrameReady || mainProgramLastIsChar != isCharacter)
                {
                    gl.Uniform1i(mainLocs.u_HasIbl, cubes[0] != 0 ? 1 : 0);
                    if (!mainProgramPerFrameReady)
                    {
                        gl.UniformMatrix4fv(mainLocs.u_ShadowVP, 1, GL_FALSE, &shadowVP[0][0]);
						gl.Uniform3fv(mainLocs.u_HeightColor, 1, &curLight.fogHeightColor.x);
						gl.Uniform3fv(mainLocs.u_CameraPos, 1, &curCam.eye.x);
						gl.Uniform3fv(mainLocs.u_SkyZenith, 1, &curLight.skyZenith.x);
						gl.Uniform3fv(mainLocs.u_SkyHorizon, 1, &curLight.skyHorizon.x);
						gl.Uniform3fv(mainLocs.u_GroundBounce, 1, &curLight.groundBounce.x);
						gl.Uniform1f(mainLocs.u_FogDensity, curLight.fogDensity);
						gl.Uniform1f(mainLocs.u_FogStart, curLight.fogStart);
						gl.Uniform1f(mainLocs.u_FogEnd, curLight.fogEnd);
						gl.Uniform3fv(mainLocs.u_FogColor, 1, &curLight.fogColor.x);
						gl.Uniform1i(mainLocs.u_NprType, curLight.nprType);
					}
					const vec3 lDir = isCharacter ? curLight.charaLightDir : curLight.stageLightDir;
					const vec3 lDiff = isCharacter ? curLight.charaDiffuse : curLight.stageDiffuse;
					const vec3 lAmb = isCharacter ? curLight.charaAmbient : curLight.stageAmbient;
					const vec3 lSpec = isCharacter ? curLight.charaSpecular : curLight.stageSpecular;
					gl.Uniform3fv(mainLocs.u_LightDir, 1, &lDir.x);
					gl.Uniform3fv(mainLocs.u_LightDiffuse, 1, &lDiff.x);
					gl.Uniform3fv(mainLocs.u_LightAmbient, 1, &lAmb.x);
					gl.Uniform3fv(mainLocs.u_LightSpecular, 1, &lSpec.x);
					gl.Uniform1i(mainLocs.u_Character, isCharacter ? 1 : 0);
					mainProgramPerFrameReady = true;
					mainProgramLastIsChar = isCharacter;
				}
			}
		}

		const bool primaryUV = lucency ? !mat.translucencyUvIndex : (effMaskTex && !isCharacter && !mat.maskUvIndex);
		const bool usePrimaryVao = primaryUV && (mesh.vaoPrimaryUv != 0);
		const u32 targetVao = usePrimaryVao ? mesh.vaoPrimaryUv : mesh.vao;
		if (boundVao != targetVao)
		{
			gl.BindVertexArray(targetVao);
			boundVao = targetVao;
			boundEbo = 0;
		}
		if (morphing)
		{
			gl.BindBuffer(GL_ARRAY_BUFFER, morphVbo);
			auto attr = [&](u32 slot, int size, size_t offset) {
				gl.EnableVertexAttribArray(slot);
				gl.VertexAttribPointer(slot, size, GL_FLOAT, GL_FALSE, sizeof(DivaVertex), reinterpret_cast<const void*>(offset));
			};
			attr(10, 3, offsetof(DivaVertex, pos));
			attr(11, 3, offsetof(DivaVertex, normal));
			attr(12, 4, offsetof(DivaVertex, tangent));
			attr(13, 2, offsetof(DivaVertex, uv0));
			attr(14, 2, mat.maskUvIndex ? offsetof(DivaVertex, uv1) : offsetof(DivaVertex, uv0));
			attr(15, 4, offsetof(DivaVertex, color));
		}
		if (gl.DisableVertexAttribArray)
		{
			const bool picture = matOverride && !mat.diffuseTexName.empty() && matOverride->texSwapByName.count(mat.diffuseTexName);
			// SEGA AFT/DivaGL always binds Color0 when present in the mesh vertex buffer;
			// many stages (e.g. Two-Sided Lovers stgpv082) paint the entire stage via Color0
			// with ColorSourceType=0 and a solid white texture. Only suppress HDR Color0 (>1.5,
			// e.g. STGNS013's pCube349 with 70.0) on non-additive MaterialColor meshes.
			const bool meshHasLdrColor = !isCharacter && mesh.hasVertexColor && !mesh.hasHdrVertexColor;
			const bool gradient = stageCard && (mat.blendDst == GL_ONE);
			const bool wantColorAttr = (mat.useVertexColor || meshHasLdrColor || gradient || mat.shaderMode == 16 || (morphing && !picture));
			// A draw using the array leaves the current generic attribute undefined.
			// Re-establish white for the first uncoloured draw, even on a different VAO.
			if (!wantColorAttr && needsConstantColor && gl.VertexAttrib4f)
				gl.VertexAttrib4f(5, 1.f, 1.f, 1.f, 1.f);
			needsConstantColor = wantColorAttr;
			bool& curColorAttr = usePrimaryVao ? mesh.vaoPrimaryColorEnabled : mesh.vaoColorEnabled;
			if (curColorAttr != wantColorAttr)
			{
				if (wantColorAttr) gl.EnableVertexAttribArray(5);
				else gl.DisableVertexAttribArray(5);
				curColorAttr = wantColorAttr;
			}
		}
		if (boundEbo != sub.ebo)
		{
			gl.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, sub.ebo);
			boundEbo = sub.ebo;
		}
#ifdef _WIN32
		if (sub.glPrimitive == GL_TRIANGLE_STRIP && gl.PrimitiveRestartIndex)
		{
			if (primRestartState != 1) { glEnable(GL_PRIMITIVE_RESTART); primRestartState = 1; }
			const GLuint restartIdx = (sub.glIndexType == GL_UNSIGNED_INT) ? 0xFFFFFFFFu
				: (sub.glIndexType == GL_UNSIGNED_BYTE) ? 0xFFu : 0xFFFFu;
			if (lastPrimRestartIdx != restartIdx)
			{
				gl.PrimitiveRestartIndex(restartIdx);
				lastPrimRestartIdx = restartIdx;
			}
		}
		else if (primRestartState != 0)
		{
			glDisable(GL_PRIMITIVE_RESTART);
			primRestartState = 0;
		}
#else
		const i32 wantPrimRestart = (sub.glPrimitive == GL_TRIANGLE_STRIP) ? 1 : 0;
		if (primRestartState != wantPrimRestart)
		{
			if (wantPrimRestart) glEnable(GL_PRIMITIVE_RESTART_FIXED_INDEX);
			else glDisable(GL_PRIMITIVE_RESTART_FIXED_INDEX);
			primRestartState = wantPrimRestart;
		}
#endif
		glDrawElements(sub.glPrimitive, static_cast<GLsizei>(sub.indexCount), sub.glIndexType, nullptr);
		++lastFrameDrawCount;
		if (morphing) for (int slot = 10; slot <= 15; ++slot) gl.DisableVertexAttribArray(slot);
		if (envValidateFt)
		{
			GLenum err = glGetError();
			if (err) std::fprintf(stderr, "[FT] GL error %u drawing %s\n", err, mat.name.c_str());
		}
	}

	void Diva3DRenderer::DrawSingleObj(
		const GpuObj& obj,
		const mat4& worldMatrix,
		bool isCharacter,
		const std::vector<mat4>* skinPalette,
		const ObjMaterialOverride* matOverride)
	{
		static const GpuMaterial kDefaultMat {};
		const i32 xfIdx = PushFrameTransform(worldMatrix);
		const i32 skinIdx = (skinPalette && !skinPalette->empty()) ? PushFrameSkinPalette(*skinPalette) : -1;
		const i32 ovIdx = (matOverride && !matOverride->Empty()) ? PushFrameMatOverride(*matOverride) : -1;
		const vec3& camFwd = curCamFwd;

		const f32 worldScale = std::max({
			glm::length(vec3(worldMatrix[0])),
			glm::length(vec3(worldMatrix[1])),
			glm::length(vec3(worldMatrix[2]))
		});
		for (size_t mi = 0; mi < obj.meshes.size(); ++mi)
		{
			const auto& mesh = obj.meshes[mi];
			u32 morphVbo = 0;
			if (matOverride && matOverride->morphTarget && mi < matOverride->morphTarget->meshes.size())
			{
				const auto& target = matOverride->morphTarget->meshes[mi];
				if (target.vertexCount == mesh.vertexCount) morphVbo = target.vbo;
			}
			for (const auto& sub : mesh.subMeshes)
			{
				const GpuMaterial& mat = (sub.materialIndex < obj.materials.size())
					? obj.materials[sub.materialIndex] : kDefaultMat;
				if (mat.noRendering) continue;
				const vec3 wp = vec3(worldMatrix * vec4(sub.center, 1.0f));
				if (!isCharacter && !sub.hasSkinning && !morphVbo && sub.radius > 0.0f &&
					!IsSphereInFrustum(wp, sub.radius * worldScale * 1.15f))
					continue;
				if (sub.transparent || isCharacter || shadowFbo)
				{
					TransparentDraw td {};
					td.obj = &obj;
					td.mesh = &mesh;
					td.sub = &sub;
					td.mat = &mat;
					td.transformIdx = xfIdx;
					td.skinPaletteIdx = skinIdx;
					td.matOverrideIdx = ovIdx;
					td.morphVbo = morphVbo;
					td.isCharacter = isCharacter;
					td.performerColor = performerColorEnabled;
					td.distSq = glm::dot(wp - curCam.eye, camFwd);
					(sub.transparent ? transparentQueue : (isCharacter ? characterOpaque : stageOpaque)).push_back(td);
				}
				else
				{
					glDisable(GL_BLEND);
					glDepthMask(GL_TRUE);
					DrawSubMeshImmediate(mesh, sub, mat, frameTransforms[static_cast<size_t>(xfIdx)], isCharacter, skinIdx,
						ovIdx >= 0 ? &frameMatOverrides[static_cast<size_t>(ovIdx)] : nullptr, morphVbo);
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
		const vec3& camFwd = curCamFwd;
		const i32 baseXfIdx = (!perObjTransforms) ? PushFrameTransform(worldMatrix) : -1;

		for (size_t oi = 0; oi < gpuSet.objects.size(); ++oi)
		{
			const auto& obj = gpuSet.objects[oi];
			const std::string& lowerName = obj.lowerName;

			if (perObjVisibility)
			{
				auto it = perObjVisibility->find(lowerName);
				if (it == perObjVisibility->end()) it = perObjVisibility->find(obj.name);
				if (it != perObjVisibility->end())
				{
					if (!it->second) continue;
				}
				else if (obj.isEffectObj)
				{
					continue;
				}
			}
			else if (obj.isEffectObj)
			{
				continue;
			}
			mat4 objWorld = worldMatrix;
			i32 xfIdx = baseXfIdx;
			if (perObjTransforms)
			{
				auto it = perObjTransforms->find(lowerName);
				if (it == perObjTransforms->end()) it = perObjTransforms->find(obj.name);
				if (it != perObjTransforms->end()) objWorld = worldMatrix * it->second;
				xfIdx = PushFrameTransform(objWorld);
			}
			const std::vector<mat4>* skinPal = (perObjSkinPalettes && oi < perObjSkinPalettes->size())
				? &(*perObjSkinPalettes)[oi] : nullptr;
			const i32 skinIdx = (skinPal && !skinPal->empty()) ? PushFrameSkinPalette(*skinPal) : -1;

			const f32 objScale = std::max({
				glm::length(vec3(objWorld[0])),
				glm::length(vec3(objWorld[1])),
				glm::length(vec3(objWorld[2]))
			});
			for (const auto& mesh : obj.meshes)
			{
				for (const auto& sub : mesh.subMeshes)
				{
					const GpuMaterial& mat = (sub.materialIndex < obj.materials.size())
						? obj.materials[sub.materialIndex] : kDefaultMat;
					if (mat.noRendering) continue;
					const vec3 wp = vec3(objWorld * vec4(sub.center, 1.0f));
					if (!isCharacter && !sub.hasSkinning && sub.radius > 0.0f &&
						!IsSphereInFrustum(wp, sub.radius * objScale * 1.15f))
						continue;
					if (sub.transparent || isCharacter || shadowFbo)
					{
						TransparentDraw td {};
						td.obj = &obj;
						td.mesh = &mesh;
						td.sub = &sub;
						td.mat = &mat;
						td.transformIdx = xfIdx;
						td.skinPaletteIdx = skinIdx;
						td.isCharacter = isCharacter;
						td.performerColor = performerColorEnabled;
						td.distSq = glm::dot(wp - curCam.eye, camFwd);
						(sub.transparent ? transparentQueue : (isCharacter ? characterOpaque : stageOpaque)).push_back(td);
					}
					else
					{
						glDisable(GL_BLEND);
						glDepthMask(GL_TRUE);
						DrawSubMeshImmediate(mesh, sub, mat, frameTransforms[static_cast<size_t>(xfIdx)], isCharacter, skinIdx);
					}
				}
			}
		}
	}

	void Diva3DRenderer::FilterShadowDepth()
	{
		esmReady = (qualityLevel >= 1) && esmFbo[0] != 0 && !envRawShadow;
		if (!esmReady) return;
		glDisable(GL_DEPTH_TEST);
		glDisable(GL_CULL_FACE);
		gl.BindVertexArray(quadVao);
		gl.ActiveTexture(GL_TEXTURE0);
		vec4 scene[] = { vec4(0), vec4(1) };
		FtBlock(0, scene, 2);
		vec4 batch[3] = {};
		for (int i = 0; i < 8; i++) batch[1 + i / 4][i % 4] = std::exp(-.5f * i * i / (1.6f * 1.6f));
		const float step = 2.f / activeShadowSize;
		const vec4 params[] = {
			vec4(step, 0, 0, .005f / shadowDepthSpan), vec4(0, step, 0, .005f / shadowDepthSpan),
			vec4(step, step, 0, 0), vec4(1.5f * step, 1.5f * step, 0, 0)
		};
		for (int i = 0; i < 4; i++)
		{
			int dim = activeShadowSize / (i < 2 ? 2 : 4);
			gl.BindFramebuffer(GL_FRAMEBUFFER, esmFbo[i]);
			InvalidateColor0();
			glViewport(0, 0, dim, dim);
			gl.UseProgram(i < 2 ? ftEsmGauss : i == 2 ? ftEsmMin : ftEsmErode);
			glBindTexture(GL_TEXTURE_2D, i ? esmTex[i - 1] : shadowDepth);
			batch[0] = params[i];
			FtBlock(1, batch, 3);
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
		}
		glEnable(GL_DEPTH_TEST);
		ResetFrameStateCache();
		if (envTraceScene)
			std::printf("[FT_SHADOW] esm_gauss x2 esm_filter_min esm_filter_erosion\n");
	}

	void Diva3DRenderer::DrawCharacterShadows()
	{
		static const bool kProf = (std::getenv("PV_PROFILE") != nullptr);
		using Clock = std::chrono::high_resolution_clock;
		auto ms = [](Clock::time_point a, Clock::time_point b) {
			return std::chrono::duration<double, std::milli>(b - a).count();
		};
		Clock::time_point p0, p1, p2, p3, p4, p5, p6;
		if (kProf) { glFinish(); p0 = Clock::now(); }
		auto drawItem = [&](const TransparentDraw& d, bool isChar) {
			DrawSubMeshImmediate(*d.mesh, *d.sub, *d.mat, frameTransforms[static_cast<size_t>(d.transformIdx)],
				isChar, d.skinPaletteIdx,
				d.matOverrideIdx >= 0 ? &frameMatOverrides[static_cast<size_t>(d.matOverrideIdx)] : nullptr,
				d.morphVbo, &d);
		};
		const bool willHaveShadows = shadowFbo && !shadowCenters.empty() && glm::length(curLight.charaLightDir) > 0.001f;
		// Sort all queues + bulk-upload ALL skinning, FtBatch, and Shader flag UBOs ONCE before any draw!
		vec3 focus = curCam.target;
		if (!shadowCenters.empty() && glm::distance(focus, shadowCenters[0]) > 1.25f &&
			(shadowCenters.size() == 1 || glm::distance(focus, shadowCenters[1]) > 1.25f))
			focus = shadowCenters[0];
		const float halfFovTan = std::max(0.0001f, std::tan(curCam.verticalFovRad * 0.5f));
		const float projectedScale = std::max(0.25f, halfFovTan * 5.f) * std::max(0.25f, glm::distance(curCam.eye, focus));
		const float inverseScale = 1.f / std::clamp(projectedScale, 0.25f, 100.f);
		skinStrength = 0.6f * std::clamp((inverseScale - 0.02f) * 8.f, 0.f, 1.f);
		// Lossless mobile GPU optimization: when non-NPR and camera is far enough that skinStrength==0,
		// the SSS shader contribution is identically 0.0 — skip the 4-pass SSS prepass/blur completely!
		const bool willHaveSss = scatterFbo[0] && skinHalfFbo && iblTextures[0] &&
			(curLight.nprType == 1 || skinStrength > 0.001f) &&
			std::any_of(characterOpaque.begin(), characterOpaque.end(),
				[&](const auto& d) { return ScattersLight(*d.mat, curLight.nprType == 1); });
		PrepareFrameUbos(willHaveShadows, willHaveSss);

		glDisable(GL_BLEND);
		glDepthMask(GL_TRUE);
		if (willHaveShadows)
		{
			// Fit only performers whose bounding sphere intersects the camera.
			// Distant doubles staged for another cut dilute facial shadow detail.
			vec3 lo = shadowCenters.front(), hi = lo;
			bool found = false;
			for (vec3 p : shadowCenters) if (IsSphereInFrustum(p, 1.35f)) {
				lo = found ? glm::min(lo, p) : p;
				hi = found ? glm::max(hi, p) : p;
				found = true;
			}
			if (found) {
			const vec3 center = 0.5f * (lo + hi), light = glm::normalize(curLight.charaLightDir);
			const float r = 1.35f + 0.5f * glm::length(hi - lo);
			shadowDepthSpan = 4.f * r - .01f;
			const vec3 up = std::abs(light.y) > 0.98f ? vec3(1, 0, 0) : vec3(0, 1, 0);
			shadowVP = glm::ortho(-r, r, -r, r, 0.01f, 4 * r) * glm::lookAt(center + light * (2 * r), center, up);
			gl.BindFramebuffer(GL_FRAMEBUFFER, shadowFbo);
			glViewport(0, 0, activeShadowSize, activeShadowSize);
			glClear(GL_DEPTH_BUFFER_BIT);
			glEnable(GL_POLYGON_OFFSET_FILL);
			glPolygonOffset(0.75f, 2.0f);
			shadowPass = true;
			ResetFrameStateCache();
			for (const auto& d : characterOpaque) drawItem(d, true);
			for (const auto& d : transparentQueue)
				if (d.isCharacter && d.mat->shaderMode == 2) drawItem(d, true);
			shadowPass = false;
			glDisable(GL_POLYGON_OFFSET_FILL);
			if (kProf) { glFinish(); p1 = Clock::now(); }
			FilterShadowDepth();
			gl.BindFramebuffer(GL_FRAMEBUFFER, hdrFbo);
			glViewport(0, 0, fbWidth, fbHeight);
			shadowsReady = true;
			} else if (kProf) { p1 = p0; }
		}
		else if (kProf) { p1 = p0; }
		if (kProf) { glFinish(); p2 = Clock::now(); }
		ResetFrameStateCache();
		for (const auto& d : stageOpaque) drawItem(d, false);
		if (kProf) { glFinish(); p3 = Clock::now(); }

		skinReady = false;
		if (willHaveSss)
		{
			const bool halfResSss = curLight.nprType != 1 || !skinDepth || !ftReduce;
			gl.BindFramebuffer(GL_FRAMEBUFFER, halfResSss ? skinHalfFbo : skinFbo);
			glViewport(0, 0, halfResSss ? 640 : fbWidth, halfResSss ? 360 : fbHeight);
			glClearColor(0, 0, 0, 0);
			glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
			skinPass = true;
			ResetFrameStateCache();
			for (const auto& d : characterOpaque) if (curLight.nprType == 1 || ScattersLight(*d.mat, false)) drawItem(d, true);
			skinPass = false;
			// NPR packs the outline normals in GB and the skin mask in A.
			// Preserve its depth until the outline pass has sampled it.
			if (halfResSss) InvalidateDepthStencil();
			glDisable(GL_CULL_FACE);
			glDisable(GL_DEPTH_TEST);
			gl.BindVertexArray(quadVao);
			gl.ActiveTexture(GL_TEXTURE0);
			vec4 quad[4] = { vec4(0.5f), vec4(0), vec4(1), vec4(0) };
			if (!halfResSss) {
				gl.BindFramebuffer(GL_FRAMEBUFFER, skinHalfFbo);
				InvalidateColor0();
				glViewport(0, 0, 640, 360);
				glBindTexture(GL_TEXTURE_2D, skinTex);
				quad[1] = vec4(1.f / fbWidth, 1.f / fbHeight, fbWidth, fbHeight);
				FtBlock(0, quad, 4);
				gl.UseProgram(ftReduce);
				glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
			}
			glViewport(0, 0, 320, 180);
			gl.BindFramebuffer(GL_FRAMEBUFFER, scatterFbo[0]);
			InvalidateColor0();
			glBindTexture(GL_TEXTURE_2D, skinHalfTex);
			gl.UseProgram(curLight.nprType == 1 ? ftMinNpr : ftMin);
			quad[1] = vec4(1.f / 640, 1.f / 360, 640, 360);
			FtBlock(0, quad, 4);
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
			gl.BindFramebuffer(GL_FRAMEBUFFER, scatterFbo[1]);
			InvalidateColor0();
			glBindTexture(GL_TEXTURE_2D, scatterTex[0]);
			gl.UseProgram(ftScatter);
			// The FT shader expands one quadrant of a 6x6 kernel symmetrically.
			// Cache the diffusion profile weights whenever camera distance is unchanged.
			static float cachedSssInvScale = -1.0f;
			static vec4 cachedSssWeights[65] = {};
			if (std::abs(inverseScale - cachedSssInvScale) > 1e-4f) {
				std::fill_n(cachedSssWeights, 65, vec4(0));
				cachedSssWeights[0] = vec4(5, 0, 1, 1);
				const vec3 radii[] = { vec3(1,.2,.3), vec3(2,.4,.7), vec3(5,1.2,2) };
				for (int layer = 0; layer < 3; ++layer) {
					vec3 kernel[6], sum(0);
					for (int i = 0; i < 6; ++i) {
						const vec3 distance = float(i) / (inverseScale * radii[layer]);
						kernel[i] = glm::exp(-0.5f * distance * distance);
						sum += kernel[i];
					}
					const vec3 gain = (layer == 0 ? 0.4f : 0.3f) / (sum * sum);
					for (int y = 0; y < 6; ++y) for (int x = 0; x < 6; ++x)
						cachedSssWeights[1 + 6*y + x] += vec4(gain * kernel[y] * kernel[x], 0);
				}
				cachedSssInvScale = inverseScale;
			}
			quad[1] = vec4(1.f / 320, 1.f / 180, 320, 180);
			quad[2] = vec4(1, .96f, 1, 0);
			FtBlock(0, quad, 4);
			FtBlock(1, cachedSssWeights, 65);
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
			gl.BindFramebuffer(GL_FRAMEBUFFER, hdrFbo);
			glViewport(0, 0, fbWidth, fbHeight);
			glEnable(GL_DEPTH_TEST);
			skinReady = true;
		}
		ResetFrameStateCache();
		if (kProf) { glFinish(); p4 = Clock::now(); }
		for (const auto& d : characterOpaque) drawItem(d, true);
		if (kProf) { glFinish(); p5 = Clock::now(); }
		if (curLight.nprType == 1 && ftContour && ftContourNpr && aaFbo && skinDepth && hdrColorOnlyFbo && !characterOpaque.empty() && !envDisableContour)
		{
			// Reuse the original sss_skin output. A separate normal pass is
			// only needed if the FT prepass was unavailable.
			if (!willHaveSss || !ftReduce) {
				gl.BindFramebuffer(GL_FRAMEBUFFER, skinFbo);
				glClearColor(0, 0, 0, 0);
				glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
				contourPass = true;
				ResetFrameStateCache();
				for (const auto& d : characterOpaque) drawItem(d, true);
				contourPass = false;
			}
			glDisable(GL_CULL_FACE);
			gl.BindVertexArray(quadVao);
			gl.BindFramebuffer(GL_FRAMEBUFFER, aaFbo);
			InvalidateColor0();
			glDepthFunc(GL_ALWAYS);
			auto bind = [](int unit, u32 tex) {
				gl.ActiveTexture(GL_TEXTURE0 + unit);
				glBindTexture(GL_TEXTURE_2D, tex);
			};
			const float n = curCam.nearPlane, f = curCam.farPlane;
			const vec4 clip(f / (f - n), -n * f / (f - n), n, f);
			const vec3 look = curCam.target - curCam.eye;
			const float slope = std::abs(look.y) / std::max(1e-6f, glm::length(look));
			const float threshold = .0027f + .004f * std::max(0.f, slope - .1f);
			vec4 params[] = { vec4(threshold, .003f, .35f / halfFovTan, .0008f), clip };
			vec4 quad[] = { vec4(.5f), vec4(1.f / fbWidth, 1.f / fbHeight, 0, 0), vec4(1), vec4(0) };
			FtBlock(0, quad, 4);
			FtBlock(2, params, 2);
			gl.UseProgram(ftContour);
			bind(0, skinTex); bind(1, skinDepth);
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
			glDepthFunc(GL_LEQUAL);
			glDisable(GL_DEPTH_TEST);
			// Use hdrColorOnlyFbo so hdrDepthTex can be sampled without mutating hdrFbo attachments!
			gl.BindFramebuffer(GL_FRAMEBUFFER, hdrColorOnlyFbo ? hdrColorOnlyFbo : hdrFbo);
			gl.UseProgram(ftContourNpr);
			FtBlock(2, &clip, 1);
			bind(14, hdrDepthTex); bind(16, aaTex); bind(17, contourDepth);
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_FALSE);
			glEnable(GL_BLEND);
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
			glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
			glDisable(GL_BLEND);
			glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
			bind(14, 0); bind(16, 0); bind(17, 0);
			gl.ActiveTexture(GL_TEXTURE0);
			gl.BindFramebuffer(GL_FRAMEBUFFER, hdrFbo);
			glEnable(GL_DEPTH_TEST);
			if (envTraceScene) std::printf("[CONTOUR] NPR draws=%zu\n", characterOpaque.size());
		}
		ResetFrameStateCache();
		if (kProf)
		{
			glFinish();
			p6 = Clock::now();
			std::printf("[PROF_PASS] shadow=%.2fms esm=%.2fms stage=%.2fms sss=%.2fms chara=%.2fms contour=%.2fms\n",
				ms(p0, p1), ms(p1, p2), ms(p2, p3), ms(p3, p4), ms(p4, p5), ms(p5, p6));
		}
	}

	void Diva3DRenderer::FtPostProcess(u32 source,bool adapt)
	{
		auto bind=[](int unit,u32 tex) {
			gl.ActiveTexture(GL_TEXTURE0+unit);
			glBindTexture(GL_TEXTURE_2D,tex);
		};
		auto passTo=[&](u32 program,u32 fbo,int target,u32 src,vec2 texel,vec4 color) {
			gl.BindFramebuffer(GL_FRAMEBUFFER,fbo);
			InvalidateColor0();
			glViewport(0,0,meterW[target],meterH[target]);
			gl.UseProgram(program);
			bind(0,src);
			vec4 params[]={vec4(.5f),vec4(texel,0,0),color,vec4(0)};
			FtBlock(0,params,4);
			glDrawArrays(GL_TRIANGLE_STRIP,0,4);
		};
		auto pass=[&](u32 program,int target,u32 src,vec2 texel,vec4 color) {
			passTo(program,meterFbo[target],target,src,texel,color);
		};
		auto size=[](int i) {return vec2(meterW[i],meterH[i]);};
		pass(ftExtract,0,source,vec2(1.f/fbWidth,1.f/fbHeight),vec4(1.1f,1.1f,1.1f,0));
		for (int i=1;i<=3;++i) pass(ftReduce,i,meterTex[i-1],vec2(.75f)/size(i-1),vec4(1));
		if (!adapt) exposureTick=-1;
		else if (
#ifdef _WIN32
			exposureTick!=curLight.frameTick || exposureField!=curLight.fieldId
#else
			// Update 32-frame rolling auto-exposure at 15 Hz on mobile (eliminates 75% of glCopyTexSubImage2D sync stalls!)
			exposureTick<0 || curLight.frameTick<exposureTick || (curLight.frameTick - exposureTick) >= 4 || exposureField!=curLight.fieldId
#endif
		) {
			pass(ftMinify,4,meterTex[3],vec2(1)/size(3),vec4(1));
			vec4 spots[33]={};
			const vec3 taps[]={{0,.1f,4},{0,-.3f,4},{-.5f,-.5f,3},{-.6f,-.1f,2},{.6f,-.1f,2},{.5f,-.5f,3},{0,-.8f,3}};
			for (size_t i=0;i<exposureHeads.size() && i<4;i++) {
				mat4 view=curView*exposureHeads[i];
				vec4 p=curProj*view*vec4(.05f,0,-.04f,1);
				if (p.w<=0 || std::abs(p.x)>=p.w || std::abs(p.y)>=p.w) continue;
				vec2 ndc=vec2(p)/p.w;
				float radius=.25f*curProj[1][1]/(3.4f*p.w);
				float coverage=std::clamp(std::min((radius-.035f)*50.f,(.8f-radius)/.3f),0.f,1.f);
				float edge=std::min(1.f,3.f-2.5f*std::max(std::abs(ndc.x),std::abs(ndc.y)));
				float facing=std::min(.8f,(view[0].z+1)*.5f);
				if (facing<.2f) continue;
				spots[0][i]=1.6f*coverage*edge*facing;
				for (int j=0;j<7;j++) {
					vec2 offset=vec2(taps[j])*radius*vec2(float(fbHeight)/fbWidth,1);
					spots[1+i*8+j]=vec4((ndc+offset)*.5f+.5f,0,taps[j].z);
				}
			}
			FtBlock(1,spots,33);
			// Render ftMeasure directly into historyFbo with glScissor instead of glCopyTexSubImage2D:
			// glCopyTexSubImage2D on GL_RGBA16F fails with GL_INVALID_OPERATION in OpenGL ES 3.0 (iOS Metal/ANGLE),
			// which left historyTex at 0.0 and caused 2.5x-3.3x overexposure in every auto-exposure scene!
			gl.BindFramebuffer(GL_FRAMEBUFFER, historyFbo);
			glViewport(0, 0, 32, 1);
			gl.UseProgram(ftMeasure);
			bind(1, meterTex[2]);
			bind(0, meterTex[4]);
			int steps=exposureTick<0 || curLight.frameTick<exposureTick || exposureField!=curLight.fieldId?
				32:std::min(32,curLight.frameTick-exposureTick);
			if (steps >= 32) {
				InvalidateColor0();
				glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
				historyPos = 0;
			} else {
				glEnable(GL_SCISSOR_TEST);
				while (steps>0) {
					int n=std::min(steps,32-historyPos);
					glScissor(historyPos, 0, n, 1);
					glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
					historyPos=(historyPos+n)%32;
					steps-=n;
				}
				glDisable(GL_SCISSOR_TEST);
			}
			pass(ftAverage,6,historyTex,vec2(0),vec4(1));
			exposureTick=curLight.frameTick;
			exposureField=curLight.fieldId;
		}
		// Exposure still needs the luminance pyramid even when the scene disables glow.
		if (curLight.bloomGain == vec3(0)) {
			gl.BindFramebuffer(GL_FRAMEBUFFER, bloomFbo[0]);
			glClearColor(0, 0, 0, 0);
			glClear(GL_COLOR_BUFFER_BIT);
			return;
		}
		// Proper symmetric Gaussian normalization (center + 2*side taps) and apply bloomGain ONCE
		// (vertical pass only, matching ftCone's bloomGain*0.5f). Cache weights across static frames.
		static vec3 cachedBloomSigma(-1.0f), cachedBloomGain(-1.0f);
		static vec4 weightsH[8] = {}, weightsV[8] = {};
		if (cachedBloomSigma != curLight.bloomSigma || cachedBloomGain != curLight.bloomGain) {
			vec3 norm(0), sigma = glm::max(curLight.bloomSigma * .8f, vec3(.01f));
			for (int j = 0; j < 7; j++) {
				vec3 w = glm::exp(vec3(-.5f * j * j) / (sigma * sigma));
				weightsH[j] = vec4(w, 0);
				norm += w * (j ? 2.0f : 1.0f);
			}
			for (int j = 0; j < 7; j++) {
				const vec3 unit = vec3(weightsH[j]) / norm;
				weightsH[j] = vec4(unit, 0);
				weightsV[j] = vec4(unit * (curLight.bloomGain * 0.5f), 0);
			}
			cachedBloomSigma = curLight.bloomSigma;
			cachedBloomGain = curLight.bloomGain;
		}
		// Ping-pong directly between meterFbo[i] and meterScratchFbo[i] (zero glCopyTexSubImage2D stalls!)
		FtBlock(1, weightsH, 8);
		for (int i=1;i<=3;i++)
			passTo(ftGaussian,meterScratchFbo[i],i,meterTex[i],vec2(1)/size(i),vec4(1,0,1,0));
		FtBlock(1, weightsV, 8);
		for (int i=1;i<=3;i++)
			passTo(ftGaussian,meterFbo[i],i,meterScratchTex[i],vec2(1)/size(i),vec4(0,1,0,1));
		passTo(ftCone,meterScratchFbo[0],0,meterTex[0],vec2(1)/size(0),vec4(curLight.bloomGain*.5f,1));
		gl.BindFramebuffer(GL_FRAMEBUFFER,bloomFbo[0]);
		InvalidateColor0();
		glViewport(0,0,bloomW,bloomH);
		for (int i=3;i>=1;i--) bind(i,meterTex[i]);
		bind(0,meterScratchTex[0]);
		vec4 params[]={vec4(.5f),vec4(vec2(.25f)/size(3),0,0),vec4(.15f,.25f,.25f,.25f),vec4(0)};
		FtBlock(0,params,4);
		gl.UseProgram(ftComposite);
		glDrawArrays(GL_TRIANGLE_STRIP,0,4);
		if (envTraceScene)
			std::printf("[FT_POST] exposure=%d history=32 heads=%zu bloom=4\n",adapt,exposureHeads.size());
	}

	void Diva3DRenderer::DrawMlaa()
	{
		// HDR and skin targets are free after tone mapping. Preserve the AET back layer
		// by deferring its alpha composite until the blend pass.
		vec4 quad[]={vec4(.5f),vec4(1.f/fbWidth,1.f/fbHeight,0,0),vec4(1),vec4(0)};
		FtBlock(0,quad,4);
		auto pass=[&](u32 dst,u32 program,u32 src,u32 aux,bool offscreen) {
			gl.BindFramebuffer(GL_FRAMEBUFFER,dst);
			if (offscreen) InvalidateColor0();
			gl.UseProgram(program);
			gl.ActiveTexture(GL_TEXTURE0+1);
			glBindTexture(GL_TEXTURE_2D,aux);
			gl.ActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D,src);
			glDrawArrays(GL_TRIANGLE_STRIP,0,4);
		};
		pass(hdrFbo,ftEdge,aaTex,0,true);
		pass(skinFbo,ftArea,hdrColorTex,aaTable,true);
		if (NeedsCoverCrop() && EnsureBgCacheFbo())
		{
			glViewport(0, 0, fbWidth, fbHeight);
			pass(bgCacheFbo, ftBlend, aaTex, skinTex, true);
			bgCacheValid = true;
			gl.BindFramebuffer(GL_FRAMEBUFFER, outputFramebuffer);
			PresentCachedOutput(curTransparentBg);
		}
		else
		{
			if (curTransparentBg) {
				glEnable(GL_BLEND);
				glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
			}
			glViewport(0, 0, outputWidth, outputHeight);
			pass(outputFramebuffer,ftBlend,aaTex,skinTex,false);
		}
		if (envTraceScene) std::printf("[MLAA] edge area02 blend\n");
	}

	void Diva3DRenderer::EndFrame()
	{
		static const bool kProf = (std::getenv("PV_PROFILE") != nullptr);
		using Clock = std::chrono::high_resolution_clock;
		auto ms = [](Clock::time_point a, Clock::time_point b) {
			return std::chrono::duration<double, std::milli>(b - a).count();
		};
		Clock::time_point t0, t1, t2, t3, t4, t5;
		if (kProf) { glFinish(); t0 = Clock::now(); }
		DrawCharacterShadows();
		if (kProf) { glFinish(); t1 = Clock::now(); }
		// Transparent submeshes are already sorted back-to-front in PrepareFrameUbos()
		glEnable(GL_BLEND);
		glDepthMask(GL_FALSE);
		u32 lastBlendSrc = 0xFFFFFFFFu, lastBlendDst = 0xFFFFFFFFu;
		for (const auto& item : transparentQueue)
		{
			if (item.mat->blendSrc != lastBlendSrc || item.mat->blendDst != lastBlendDst)
			{
				glBlendFunc(item.mat->blendSrc, item.mat->blendDst);
				lastBlendSrc = item.mat->blendSrc;
				lastBlendDst = item.mat->blendDst;
			}
			DrawSubMeshImmediate(*item.mesh, *item.sub, *item.mat,
				frameTransforms[static_cast<size_t>(item.transformIdx)],
				item.isCharacter, item.skinPaletteIdx,
				item.matOverrideIdx >= 0 ? &frameMatOverrides[static_cast<size_t>(item.matOverrideIdx)] : nullptr,
				item.morphVbo, &item);
		}
		DrawWeather(curLight.rain,1);
		DrawWeather(curLight.snow,3);
		DrawWeather(curLight.snow,2);
		glDepthMask(GL_TRUE);
		glDisable(GL_BLEND);
		glDisable(GL_CULL_FACE);
		glDisable(GL_DEPTH_TEST);
		if (kProf) { glFinish(); t2 = Clock::now(); }

		// The skin scatter target is free after the character pass.
		u32 postSource=hdrColorTex;
		const bool hasGrade = (std::abs(curLight.grade.x - 2.0f) > 0.001f ||
			std::abs(curLight.grade.y - 2.0f) > 0.001f ||
			std::abs(curLight.grade.z - 2.0f) > 0.001f ||
			std::abs(curLight.grade.w) > 0.001f);
		const bool wantFocus = skinFbo && focusProgram &&
			((qualityLevel >= 1 && curLight.focus.w > 0.01f) || hasGrade);
		// If Focus pass won't read hdrDepthTex, discard hdrFbo's depth/stencil on TBDR GPUs to save DRAM store bandwidth!
		if (!wantFocus)
			InvalidateDepthStencil();
		if (wantFocus) {
			gl.BindFramebuffer(GL_FRAMEBUFFER,skinFbo);
			InvalidateColor0();
			glViewport(0,0,fbWidth,fbHeight);
			gl.UseProgram(focusProgram);
			gl.BindVertexArray(quadVao);
			gl.ActiveTexture(GL_TEXTURE0+1);
			glBindTexture(GL_TEXTURE_2D,hdrDepthTex);
			gl.ActiveTexture(GL_TEXTURE0);
			glBindTexture(GL_TEXTURE_2D,hdrColorTex);
			const vec4 camera(curCam.nearPlane,curCam.farPlane,0.015f*fbHeight/fbWidth,0.015f);
			gl.Uniform4fv(focusLocs.camera,1,&camera.x);
			gl.Uniform4fv(focusLocs.focus,1,&curLight.focus.x);
			gl.Uniform4fv(focusLocs.grade,1,&curLight.grade.x);
			glDrawArrays(GL_TRIANGLES,0,3);
			// Discard hdrFbo's depth/stencil after focus pass is done sampling it
			gl.BindFramebuffer(GL_FRAMEBUFFER, hdrFbo);
			InvalidateDepthStencil();
			postSource=skinTex;
		}
		// Post-process Pass 1: Bloom bright-pass extract
		gl.BindVertexArray(quadVao);
        vec4 quad[4] = {vec4(0.5f),vec4(1.0f/fbWidth,1.0f/fbHeight,0,0),vec4(1),vec4(0)};
        // Forced toon is a character material option. Only authored NPR cuts
        // use the full-screen NPR curve, which bypasses adaptive exposure.
        const bool nprPost = curLight.nprType == 1 && !curLight.useToonProbe;
        const bool adapt=curLight.autoExposure && curLight.toneMethod==0 && !nprPost;
        // The four glow levels and exposure meter use fixed-size targets. Switching
        // render resolution must not change the exposure model or the glow radius.
        const bool fullPost=ftReduce && ftExtract && ftGaussian && ftMinify && ftMeasure && ftAverage && ftCone && ftComposite &&
            meterFbo[0] && meterScratchFbo[0] && historyFbo && bloomW>=256 && bloomH>=144 && (curLight.toneMethod>=0 || nprPost);
        if (fullPost) FtPostProcess(postSource,adapt);
        else {
		gl.BindFramebuffer(GL_FRAMEBUFFER, bloomFbo[0]);
		InvalidateColor0();
		glViewport(0, 0, bloomW, bloomH);
		gl.ActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, postSource);
        if (ftExtract) {
            gl.UseProgram(ftExtract);
            FtBlock(0,quad,4);
            glDrawArrays(GL_TRIANGLE_STRIP,0,4);
        } else {
            gl.UseProgram(bloomBrightProgram);
            glDrawArrays(GL_TRIANGLES, 0, 3);
        }

		if (!adapt || !exposureFbo[0]) exposureTick = -1;
		if (adapt && exposureFbo[0] && (exposureTick!=curLight.frameTick || exposureField!=curLight.fieldId))
		{
			const int advance = exposureTick<0 || curLight.frameTick<exposureTick || exposureField!=curLight.fieldId ?
				16 : std::min(16,curLight.frameTick-exposureTick);
			gl.BindFramebuffer(GL_FRAMEBUFFER,exposureFbo[1-exposureIndex]);
			InvalidateColor0();
			glViewport(0,0,16,1);
			gl.UseProgram(exposureProgram);
			glBindTexture(GL_TEXTURE_2D,bloomTex[0]);
			gl.ActiveTexture(GL_TEXTURE0+1);
			glBindTexture(GL_TEXTURE_2D,exposureTex[exposureIndex]);
			gl.Uniform1i(exposureLocs.u_Advance,advance);
			float spots[6] = {};
			for (size_t i=0;i<shadowCenters.size() && i<2;++i)
			{
				vec4 point = curViewProj*vec4(shadowCenters[i]+vec3(0,0.4f,0),1);
				if (point.w<=0 || std::abs(point.x)>point.w || std::abs(point.y)>point.w) continue;
				spots[i*3]=point.x/point.w*0.5f+0.5f;
				spots[i*3+1]=point.y/point.w*0.5f+0.5f;
				spots[i*3+2]=0.5f;
			}
			gl.Uniform3fv(exposureLocs.u_Spot,2,spots);
			glDrawArrays(GL_TRIANGLES,0,3);
			exposureIndex=1-exposureIndex;
			exposureTick=curLight.frameTick;
			exposureField=curLight.fieldId;
			gl.ActiveTexture(GL_TEXTURE0);
			glViewport(0,0,bloomW,bloomH);
		}
		// pp_gauss: seven symmetric taps per side including the center.
		gl.UseProgram(bloomBlurProgram);
		const GLint dirLoc = bloomBlurLocs.u_Direction;
		vec3 taps[7], norm(0);
		for (int i=0;i<7;++i)
		{
			const vec3 x = vec3(float(i))/curLight.bloomSigma;
			taps[i] = glm::exp(-0.5f*x*x);
			norm += taps[i]*(i ? 2.0f : 1.0f);
		}
		float weights[21];
		for (int i=0;i<7;++i) for (int c=0;c<3;++c) weights[3*i+c] = taps[i][c]/norm[c];
		gl.Uniform3fv(bloomBlurLocs.u_Gaussian,7,weights);
		{
			const vec3 hDir(1.0f / static_cast<f32>(bloomW), 0.0f, 0.0f);
			gl.BindFramebuffer(GL_FRAMEBUFFER, bloomFbo[1]);
			InvalidateColor0();
			glBindTexture(GL_TEXTURE_2D, bloomTex[0]);
			const u32 tone = nprPost ? ftNpr : curLight.toneMethod==0 ? ftYcc : curLight.toneMethod==1 ? ftLinear : curLight.toneMethod==2 ? ftLinear2 : 0;
            auto blur = [&](vec3 dir, bool last) {
                if (!ftGaussian || !tone) {
                    gl.Uniform3fv(dirLoc,1,&dir.x);
                    glDrawArrays(GL_TRIANGLES,0,3);
                    return;
                }
                gl.UseProgram(ftGaussian);
                vec4 coef[8] = {};
                for (int i=0;i<7;++i) coef[i]=vec4(taps[i]/norm*(last ? curLight.bloomGain*curLight.bloomIntensity : vec3(1)),0);
                quad[1]=vec4(dir,0);
                quad[2]=vec4(1);
                FtBlock(0,quad,4);
                FtBlock(1,coef,8);
                glDrawArrays(GL_TRIANGLE_STRIP,0,4);
            };
            blur(hDir,false);

			const vec3 vDir(0.0f, 1.0f / static_cast<f32>(bloomH), 0.0f);
			gl.BindFramebuffer(GL_FRAMEBUFFER, bloomFbo[0]);
			InvalidateColor0();
			glBindTexture(GL_TEXTURE_2D, bloomTex[1]);
			blur(vDir,true);
		}

		}
		if (kProf) { glFinish(); t3 = Clock::now(); }
		// Tone map before edge detection so the MLAA threshold is in display space.
		const bool aa = (antiAliasing==3 || (antiAliasing==0 && qualityLevel>=2)) && ftEdge && ftArea && ftBlend && aaFbo && !envDisableMlaa;
		const bool needFrameTex = !frameTextureNames.empty() || frameUsedLiveTex;
		const bool writeBgCache = !aa && (antiAliasing==2 || cacheOutputRequested || NeedsCoverCrop() || needFrameTex) && EnsureBgCacheFbo();
		gl.BindFramebuffer(GL_FRAMEBUFFER, aa ? aaFbo : (writeBgCache ? bgCacheFbo : outputFramebuffer));
		if (aa || writeBgCache) InvalidateColor0();
        if (aa || writeBgCache)
        {
            glViewport(0, 0, fbWidth, fbHeight);
        }
        else
        {
            glViewport(0, 0, outputWidth, outputHeight);
        }
		if (!aa && !writeBgCache && curTransparentBg)
		{
			glEnable(GL_BLEND);
			glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
		}
		const u32 tone = nprPost ? ftNpr : curLight.toneMethod==0 ? ftYcc : curLight.toneMethod==1 ? ftLinear : curLight.toneMethod==2 ? ftLinear2 : 0;
        if (tone && ftGaussian) {
            if (tone == ftYcc) UpdateToneMapLut();
            gl.UseProgram(tone);
            gl.ActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D,postSource);
            gl.ActiveTexture(GL_TEXTURE0+1);
            glBindTexture(GL_TEXTURE_2D,bloomTex[0]);
            gl.ActiveTexture(GL_TEXTURE0+2);
            glBindTexture(GL_TEXTURE_2D,toneMapLutTex ? toneMapLutTex : whiteTex);
            gl.ActiveTexture(GL_TEXTURE0+3);
            glBindTexture(GL_TEXTURE_2D,fullPost && adapt ? meterTex[6] : exposureTex[exposureIndex]);
            const vec3 scale=vec3(1)/glm::max(curLight.toneMax-curLight.toneMin,vec3(1e-5f));
            const f32 expVal = (nprPost || curLight.toneMethod == 0) ? curLight.nprExposure : curLight.exposure;
            // tone_map.vert: g_exposure = (manual_exp, 1/16 for YCC LUT, auto_exp_coef, auto_exp_enable)
            vec4 fade=curLight.fadeColor;
            if (curLight.fadeMode!=0) fade=vec4(vec3(fade)*fade.a,fade.a);
            vec4 params[8]={
                vec4(expVal, 1.0f / 16.0f, expVal * 0.5f, adapt ? 1.0f : 0.0f),
                fade,
                vec4(scale, float(curLight.fadeMode)),
                vec4(-scale * curLight.toneMin, 2.f/(3.f*std::max(.05f,curLight.toneGamma))),
                vec4(0), vec4(0)
            };
            FtBlock(0,quad,4);
            FtBlock(1,params,8);
            glDrawArrays(GL_TRIANGLE_STRIP,0,4);
            gl.ActiveTexture(GL_TEXTURE0);
        } else {
        gl.UseProgram(tonemapProgram);
		gl.ActiveTexture(GL_TEXTURE0+2);
		glBindTexture(GL_TEXTURE_2D, exposureTex[exposureIndex]);
		gl.Uniform1i(tonemapLocs.u_AutoExposure,adapt);
		gl.ActiveTexture(GL_TEXTURE0);
		glBindTexture(GL_TEXTURE_2D, postSource);
		gl.ActiveTexture(GL_TEXTURE0 + 1);
		glBindTexture(GL_TEXTURE_2D, bloomTex[0]);
		gl.Uniform1i(tonemapLocs.u_NprType, nprPost ? 1 : 0);
		gl.Uniform1f(tonemapLocs.u_Exposure,
			(nprPost || curLight.toneMethod == 0) ? curLight.nprExposure : curLight.exposure);
		gl.Uniform1i(tonemapLocs.u_ToneMethod, curLight.toneMethod);
		gl.Uniform1i(tonemapLocs.u_SaturationPower, curLight.saturationPower);
		gl.Uniform1f(tonemapLocs.u_ToneGamma, curLight.toneGamma);
		gl.Uniform1f(tonemapLocs.u_Saturation, curLight.saturation);
		gl.Uniform4fv(tonemapLocs.u_Fade,1,&curLight.fadeColor.x);
		gl.Uniform1i(tonemapLocs.u_FadeMode,curLight.fadeMode);
		gl.Uniform3fv(tonemapLocs.u_ToneMin, 1, &curLight.toneMin.x);
		gl.Uniform3fv(tonemapLocs.u_ToneMax, 1, &curLight.toneMax.x);
		gl.Uniform1f(tonemapLocs.u_BloomIntensity, curLight.bloomIntensity);
		gl.Uniform3fv(tonemapLocs.u_BloomGain,1,&curLight.bloomGain.x);
		gl.Uniform1i(tonemapLocs.u_TransparentBg, curTransparentBg ? 1 : 0);
		glDrawArrays(GL_TRIANGLES, 0, 3);
		}
		if (kProf) { glFinish(); t4 = Clock::now(); }
        if (writeBgCache)
        {
            bgCacheValid = true;
            if (needFrameTex) { activeFrameTex = bgCacheTex; frameTexValid = (bgCacheTex != 0); }
            gl.BindFramebuffer(GL_FRAMEBUFFER, outputFramebuffer);
            PresentCachedOutput(curTransparentBg);
        }
        else if (aa)
        {
            if (needFrameTex) { activeFrameTex = aaTex; frameTexValid = (aaTex != 0); }
            DrawMlaa();
        }
        // Single opaque GLSurfaceView on Android no longer uses PixelFormat.TRANSLUCENT,
        // so we skip the old full-screen alpha-clear RMW pass that stalled mobile TBDR GPUs!
        if (kProf)
        {
            glFinish();
            t5 = Clock::now();
            std::printf("[PROF_GPU] %s (%dx%d->%dx%d) draws(stg=%zu,chr=%zu,tr=%zu) shadow+opaque=%.2fms transp=%.2fms post=%.2fms tone=%.2fms mlaa=%.2fms TOTAL=%.2fms\n",
                glRendererStr.c_str(), fbWidth, fbHeight, outputWidth, outputHeight,
                stageOpaque.size(), characterOpaque.size(), transparentQueue.size(),
                ms(t0, t1), ms(t1, t2), ms(t2, t3), ms(t3, t4), ms(t4, t5), ms(t0, t5));
        }
        gl.BindVertexArray(0);
        gl.UseProgram(0);
        gl.BindBuffer(GL_ARRAY_BUFFER, 0);
        gl.BindBuffer(GL_ELEMENT_ARRAY_BUFFER, 0);
        gl.ActiveTexture(GL_TEXTURE0);
        glViewport(0, 0, outputWidth, outputHeight);
#ifdef _WIN32
        glDisable(GL_PRIMITIVE_RESTART);
#else
        glDisable(0x8D69 /* GL_PRIMITIVE_RESTART_FIXED_INDEX */);
#endif
		if (curTransparentBg) glDisable(GL_BLEND);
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
