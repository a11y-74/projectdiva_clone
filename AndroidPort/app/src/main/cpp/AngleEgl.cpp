#include "AngleEgl.h"
#include "Diva3DRenderer.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <android/log.h>
#include <dlfcn.h>
#include <jni.h>
#include <cstring>
#include <sstream>
#include <string>

#ifndef EGL_PLATFORM_ANGLE_ANGLE
#define EGL_PLATFORM_ANGLE_ANGLE 0x3202
#endif
#ifndef EGL_PLATFORM_ANGLE_TYPE_ANGLE
#define EGL_PLATFORM_ANGLE_TYPE_ANGLE 0x3203
#endif
#ifndef EGL_PLATFORM_ANGLE_TYPE_VULKAN_ANGLE
#define EGL_PLATFORM_ANGLE_TYPE_VULKAN_ANGLE 0x3450
#endif
#ifndef EGL_OPENGL_ES3_BIT_KHR
#define EGL_OPENGL_ES3_BIT_KHR 0x0040
#endif
#ifndef GL_NUM_PROGRAM_BINARY_FORMATS
#define GL_NUM_PROGRAM_BINARY_FORMATS 0x87FE
#endif

namespace Comfy::Android
{
    namespace
    {
        using PFNEGLGETPLATFORMDISPLAYEXT = EGLDisplay(EGLAPIENTRY*)(EGLenum, void*, const EGLint*);

        bool ContainsCI(const std::string& haystack, const char* needle)
        {
            if (!needle || !*needle) return false;
            const size_t nlen = std::strlen(needle);
            if (haystack.size() < nlen) return false;
            for (size_t i = 0; i + nlen <= haystack.size(); ++i)
            {
                bool match = true;
                for (size_t j = 0; j < nlen; ++j)
                {
                    const char a = static_cast<char>(std::tolower(static_cast<unsigned char>(haystack[i + j])));
                    const char b = static_cast<char>(std::tolower(static_cast<unsigned char>(needle[j])));
                    if (a != b) { match = false; break; }
                }
                if (match) return true;
            }
            return false;
        }
    }

    AngleReport InspectCurrentContext()
    {
        AngleReport r {};
        if (const char* v = reinterpret_cast<const char*>(glGetString(GL_VENDOR))) r.vendor = v;
        if (const char* g = reinterpret_cast<const char*>(glGetString(GL_RENDERER))) r.renderer = g;
        if (const char* ver = reinterpret_cast<const char*>(glGetString(GL_VERSION))) r.version = ver;
        glGetIntegerv(GL_MAJOR_VERSION, &r.majorVersion);
        glGetIntegerv(GL_MINOR_VERSION, &r.minorVersion);
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &r.maxTextureSize);

        GLint binFmts = 0;
        glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &binFmts);
        r.hasProgramBinary = (binFmts > 0);
        r.hasEtc2 = (r.majorVersion >= 3);

        GLint extCount = 0;
        glGetIntegerv(GL_NUM_EXTENSIONS, &extCount);
        for (GLint i = 0; i < extCount; ++i)
        {
            const char* ext = reinterpret_cast<const char*>(glGetStringi(GL_EXTENSIONS, static_cast<GLuint>(i)));
            if (!ext) continue;
            if (std::strstr(ext, "EXT_color_buffer_float")) r.hasColorBufferFloat = true;
            if (std::strstr(ext, "EXT_color_buffer_half_float")) r.hasColorBufferHalfFloat = true;
            if (std::strstr(ext, "OES_texture_float_linear")) r.hasFloatLinear = true;
        }
        if (r.hasColorBufferFloat) r.hasColorBufferHalfFloat = true;

        const char* clientExts = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
        if (clientExts)
        {
            r.eglExtensions = clientExts;
            r.angleVulkanAvailable = (std::strstr(clientExts, "EGL_ANGLE_platform_angle_vulkan") != nullptr);
        }

        r.angleActive = ContainsCI(r.renderer, "ANGLE") || ContainsCI(r.version, "ANGLE");
        __android_log_print(ANDROID_LOG_INFO, "ComfyANGLE",
            "GL='%s' Ver='%s' ANGLE=%d VulkanExt=%d FloatFBO=%d HalfFBO=%d ProgBin=%d MaxTex=%d",
            r.renderer.c_str(), r.version.c_str(),
            r.angleActive ? 1 : 0, r.angleVulkanAvailable ? 1 : 0,
            r.hasColorBufferFloat ? 1 : 0, r.hasColorBufferHalfFloat ? 1 : 0,
            r.hasProgramBinary ? 1 : 0, r.maxTextureSize);
        return r;
    }

    std::string RunAngleGraphicsCheck(bool preferAngleVulkan)
    {
        EGLDisplay display = EGL_NO_DISPLAY;
        bool usedExplicitAngleVulkan = false;

        if (preferAngleVulkan)
        {
            const char* clientExts = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
            if (clientExts && std::strstr(clientExts, "EGL_ANGLE_platform_angle_vulkan"))
            {
                auto getPlatformDisplay = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXT>(
                    eglGetProcAddress("eglGetPlatformDisplayEXT"));
                if (getPlatformDisplay)
                {
                    const EGLint attribs[] = {
                        EGL_PLATFORM_ANGLE_TYPE_ANGLE, EGL_PLATFORM_ANGLE_TYPE_VULKAN_ANGLE,
                        EGL_NONE
                    };
                    display = getPlatformDisplay(EGL_PLATFORM_ANGLE_ANGLE,
                        reinterpret_cast<void*>(EGL_DEFAULT_DISPLAY), attribs);
                    if (display != EGL_NO_DISPLAY)
                        usedExplicitAngleVulkan = true;
                }
            }
        }

        if (display == EGL_NO_DISPLAY)
            display = eglGetDisplay(EGL_DEFAULT_DISPLAY);

        if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr))
            return "Could not initialize EGL graphics driver.";

        EGLContext context = EGL_NO_CONTEXT;
        EGLSurface surface = EGL_NO_SURFACE;
        std::ostringstream out;
        try
        {
            const EGLint cfgAttribs[] = {
                EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
                EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
                EGL_DEPTH_SIZE, 24,
                EGL_NONE
            };
            EGLConfig config = nullptr;
            EGLint numCfg = 0;
            if (!eglChooseConfig(display, cfgAttribs, &config, 1, &numCfg) || numCfg == 0)
            {
                eglTerminate(display);
                return "OpenGL ES 3.0 framebuffer configuration is unavailable.";
            }
            const EGLint ctxAttribs[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
            context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctxAttribs);
            const EGLint pbAttribs[] = { EGL_WIDTH, 256, EGL_HEIGHT, 256, EGL_NONE };
            surface = eglCreatePbufferSurface(display, config, pbAttribs);
            if (context == EGL_NO_CONTEXT || surface == EGL_NO_SURFACE ||
                !eglMakeCurrent(display, surface, surface, context))
            {
                if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
                if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
                eglTerminate(display);
                return "Could not create OpenGL ES 3.0 context.";
            }

            const AngleReport rep = InspectCurrentContext();
            glClearColor(0.25f, 0.5f, 0.75f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            unsigned char px[4] = {};
            glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
            const bool drewOk = (glGetError() == GL_NO_ERROR) && (px[1] >= 120 && px[1] <= 136);

            out << "GPU: " << (rep.renderer.empty() ? "Unknown" : rep.renderer) << "\n"
                << "Driver: " << (rep.version.empty() ? "Unknown" : rep.version) << "\n"
                << "ANGLE API (Vulkan): "
                << (rep.angleActive || usedExplicitAngleVulkan ? "ACTIVE" : "System GLES (ANGLE requested via manifest)") << "\n"
                << "GLES Version: " << rep.majorVersion << "." << rep.minorVersion
                << " | Max Texture: " << rep.maxTextureSize << "px\n"
                << "HDR Half-Float FBO: " << (rep.hasColorBufferHalfFloat ? "Yes" : "Fallback RGBA8")
                << " | Float FBO: " << (rep.hasColorBufferFloat ? "Yes" : "No") << "\n"
                << "ETC2 Textures: " << (rep.hasEtc2 ? "Yes" : "No")
                << " | Binary Shader Cache: " << (rep.hasProgramBinary ? "Yes" : "No") << "\n\n"
                << (drewOk ? "Off-screen 3D test passed. Ready for 3D PV rendering."
                           : "Off-screen test failed.");
        }
        catch (...)
        {
            out << "Graphics compatibility probe threw an exception.";
        }

        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
        if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
        eglTerminate(display);
        return out.str();
    }

    int PrecompileDeviceShaders(const std::string& cacheDir, bool preferAngleVulkan)
    {
        EGLDisplay display = EGL_NO_DISPLAY;
        if (preferAngleVulkan)
        {
            const char* clientExts = eglQueryString(EGL_NO_DISPLAY, EGL_EXTENSIONS);
            if (clientExts && std::strstr(clientExts, "EGL_ANGLE_platform_angle_vulkan"))
            {
                auto getPlatformDisplay = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXT>(
                    eglGetProcAddress("eglGetPlatformDisplayEXT"));
                if (getPlatformDisplay)
                {
                    const EGLint attribs[] = {
                        EGL_PLATFORM_ANGLE_TYPE_ANGLE, EGL_PLATFORM_ANGLE_TYPE_VULKAN_ANGLE,
                        EGL_NONE
                    };
                    display = getPlatformDisplay(EGL_PLATFORM_ANGLE_ANGLE,
                        reinterpret_cast<void*>(EGL_DEFAULT_DISPLAY), attribs);
                }
            }
        }
        if (display == EGL_NO_DISPLAY)
            display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr))
            return 0;

        int compiled = 0;
        const EGLint cfgAttribs[] = {
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR,
            EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8,
            EGL_DEPTH_SIZE, 24,
            EGL_NONE
        };
        EGLConfig config = nullptr;
        EGLint numCfg = 0;
        if (eglChooseConfig(display, cfgAttribs, &config, 1, &numCfg) && numCfg > 0)
        {
            const EGLint ctxAttribs[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
            EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, ctxAttribs);
            const EGLint pbAttribs[] = { EGL_WIDTH, 64, EGL_HEIGHT, 64, EGL_NONE };
            EGLSurface surface = eglCreatePbufferSurface(display, config, pbAttribs);
            if (context != EGL_NO_CONTEXT && surface != EGL_NO_SURFACE &&
                eglMakeCurrent(display, surface, surface, context))
            {
                InspectCurrentContext();
                Comfy::Diva3D::Diva3DRenderer warm;
                warm.SetShaderCacheDirectory(cacheDir);
                warm.SetQuality(0);
                if (warm.InitGL(64, 64))
                {
                    compiled = warm.PrecompileCoreShaders();
                    warm.DestroyGL();
                }
                eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            }
            if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
            if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
        }
        eglTerminate(display);
        __android_log_print(ANDROID_LOG_INFO, "ComfyANGLE",
            "On-device shader precompilation finished: %d core shaders cached in %s",
            compiled, cacheDir.c_str());
        return compiled;
    }
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_comfy_port_GraphicsCheck_nativeRun(JNIEnv* env, jobject, jboolean preferAngle)
{
    const std::string report = Comfy::Android::RunAngleGraphicsCheck(preferAngle == JNI_TRUE);
    return env->NewStringUTF(report.c_str());
}

extern "C" JNIEXPORT jint JNICALL
Java_org_comfy_port_GraphicsCheck_nativePrecompileShaders(JNIEnv* env, jobject, jstring cacheDir, jboolean preferAngle)
{
    if (!cacheDir) return 0;
    const char* utf = env->GetStringUTFChars(cacheDir, nullptr);
    if (!utf) return 0;
    const std::string dir(utf);
    env->ReleaseStringUTFChars(cacheDir, utf);
    return static_cast<jint>(Comfy::Android::PrecompileDeviceShaders(dir, preferAngle == JNI_TRUE));
}
