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

#include "AndroidGl.h"
#include <android/native_window_jni.h>
#include <memory>
#include <mutex>
#include <unistd.h>

namespace Comfy::Android {
    thread_local bool bundledAngle = false;

    void* AngleProc(const char* name) {
        // AOSP's EGL shim forwards to EGL_* exports in this same DSO.
        // Keep it loaded for the lifetime of cached GL function pointers.
        static void* module = []() -> void* {
            // The pinned AOSP builds use 4 KiB ELF segment alignment.
            if (sysconf(_SC_PAGESIZE) > 4096) return nullptr;
            auto h = dlopen("libGLESv2_angle.so", RTLD_NOW | RTLD_LOCAL);
            if (!h) __android_log_print(ANDROID_LOG_WARN, "ComfyANGLE", "%s", dlerror());
            return h;
        }();
        return module ? dlsym(module, name) : nullptr;
    }

    namespace {
        std::mutex displayLock;
        unsigned users[2] = {};
        #define DRIVER(name) SelectGL<&::egl##name>("EGL_" #name)
        struct Session {
            EGLDisplay display = EGL_NO_DISPLAY;
            EGLSurface surface = EGL_NO_SURFACE;
            EGLContext context = EGL_NO_CONTEXT;
            ANativeWindow* window = nullptr;
            bool initialized = false;

            bool open(bool angle, ANativeWindow* target = nullptr) {
                window = target;
                bundledAngle = angle;
                if (angle) {
                    auto get = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(
                        AngleProc("EGL_GetPlatformDisplayEXT"));
                    if (!get) return false;
                    const EGLint opts[] = {EGL_PLATFORM_ANGLE_TYPE_ANGLE,
                        EGL_PLATFORM_ANGLE_TYPE_VULKAN_ANGLE, EGL_NONE};
                    display = get(EGL_PLATFORM_ANGLE_ANGLE, nullptr, opts);
                } else display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
                if (display == EGL_NO_DISPLAY) return false;
                {
                    std::lock_guard<std::mutex> lock(displayLock);
                    if (!DRIVER(Initialize)(display, nullptr, nullptr)) return false;
                    ++users[angle];
                    initialized = true;
                }
                const EGLint cfg[] = { EGL_SURFACE_TYPE, target ? EGL_WINDOW_BIT : EGL_PBUFFER_BIT,
                    EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8,
                    EGL_BLUE_SIZE, 8, EGL_ALPHA_SIZE, 8, EGL_NONE };
                EGLConfig config = nullptr;
                EGLint count = 0;
                if (!DRIVER(ChooseConfig)(display, cfg, &config, 1, &count) || !count) return false;
                const EGLint ctx[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
                context = DRIVER(CreateContext)(display, config, EGL_NO_CONTEXT, ctx);
                if (!context) return false;
                const EGLint pb[] = {EGL_WIDTH, 64, EGL_HEIGHT, 64, EGL_NONE};
                surface = target ? DRIVER(CreateWindowSurface)(display, config, target, nullptr)
                                 : DRIVER(CreatePbufferSurface)(display, config, pb);
                if (!surface || !DRIVER(MakeCurrent)(display, surface, surface, context)) return false;
                GLint version = 0;
                glGetIntegerv(GL_MAJOR_VERSION, &version);
                return version >= 3;
            }
            ~Session() {
                if (initialized) {
                    DRIVER(MakeCurrent)(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
                    if (surface) DRIVER(DestroySurface)(display, surface);
                    if (context) DRIVER(DestroyContext)(display, context);
                    std::lock_guard<std::mutex> lock(displayLock);
                    if (--users[bundledAngle] == 0) DRIVER(Terminate)(display);
                }
                if (window) ANativeWindow_release(window);
                bundledAngle = false;
            }
        };
        thread_local std::unique_ptr<Session> game;

        std::unique_ptr<Session> offscreen(bool preferAngle) {
            if (preferAngle) {
                auto s = std::make_unique<Session>();
                if (s->open(true)) return s;
            }
            auto s = std::make_unique<Session>();
            if (s->open(false)) return s;
            return nullptr;
        }
    }

    extern "C" JNIEXPORT jboolean JNICALL
    Java_org_comfy_port_MainActivity_openAngle(JNIEnv* env, jobject, jobject surface) {
        auto target = ANativeWindow_fromSurface(env, surface);
        if (!target) return false;
        game.reset();
        game = std::make_unique<Session>();
        if (!game->open(true, target)) {
            game.reset();
            __android_log_print(ANDROID_LOG_WARN, "ComfyANGLE", "Using system GLES for gameplay");
            return false;
        }
        __android_log_print(ANDROID_LOG_INFO, "ComfyANGLE", "Game window: %s", glGetString(GL_RENDERER));
        return true;
    }

    extern "C" JNIEXPORT jboolean JNICALL
    Java_org_comfy_port_MainActivity_swapAngle(JNIEnv*, jobject) {
        return game && DRIVER(SwapBuffers)(game->display, game->surface);
    }

    extern "C" JNIEXPORT void JNICALL
    Java_org_comfy_port_MainActivity_closeAngle(JNIEnv*, jobject) {
        game.reset();
    }
    namespace
    {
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

        const char* clientExts = DRIVER(QueryString)(EGL_NO_DISPLAY, EGL_EXTENSIONS);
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

    #undef DRIVER

    std::string RunAngleGraphicsCheck(bool preferAngleVulkan)
    {
        auto session = offscreen(preferAngleVulkan);
        if (!session) return "Unable to create an OpenGL ES 3 context.";
        std::ostringstream out;
        try {
            const AngleReport rep = InspectCurrentContext();
            glClearColor(0.25f, 0.5f, 0.75f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            unsigned char px[4] = {};
            glReadPixels(0, 0, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, px);
            const bool drewOk = (glGetError() == GL_NO_ERROR) && (px[1] >= 120 && px[1] <= 136);

            out << "GPU: " << (rep.renderer.empty() ? "Unknown" : rep.renderer) << "\n"
                << "Driver: " << (rep.version.empty() ? "Unknown" : rep.version) << "\n"
                << "ANGLE API (Vulkan): "
                << (bundledAngle ? "Bundled ANGLE active" : "System GLES") << "\n"
                << "GLES Version: " << rep.majorVersion << "." << rep.minorVersion
                << " | Max Texture: " << rep.maxTextureSize << "px\n"
                << "HDR Half-Float FBO: " << (rep.hasColorBufferHalfFloat ? "Yes" : "Fallback RGBA8")
                << " | Float FBO: " << (rep.hasColorBufferFloat ? "Yes" : "No") << "\n"
                << "ETC2 Textures: " << (rep.hasEtc2 ? "Yes" : "No")
                << " | Binary Shader Cache: " << (rep.hasProgramBinary ? "Yes" : "No") << "\n\n"
                << (drewOk ? "Off-screen clear and readback passed."
                           : "Off-screen test failed.");
        }
        catch (...)
        {
            out << "Graphics compatibility probe threw an exception.";
        }

        return out.str();
    }

    int PrecompileDeviceShaders(const std::string& cacheDir, bool preferAngleVulkan)
    {
        auto session = offscreen(preferAngleVulkan);
        if (!session) return 0;
        InspectCurrentContext();
        Comfy::Diva3D::Diva3DRenderer warm;
        warm.SetShaderCacheDirectory(cacheDir);
        warm.SetQuality(0);
        if (!warm.InitGL(64, 64)) return 0;
        int compiled = warm.PrecompileCoreShaders();
        warm.DestroyGL();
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
