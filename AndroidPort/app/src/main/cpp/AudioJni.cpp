#include "NativeAudio.h"
#include <jni.h>
#include <memory>
#include <sys/mman.h>
#include <sys/stat.h>
#include <climits>

namespace
{
    using Comfy::Android::NativeAudio;
    using Comfy::Android::NativeSong;
    NativeAudio* Get(jlong handle) { return reinterpret_cast<NativeAudio*>(handle); }
}

extern "C" JNIEXPORT jlong JNICALL
Java_org_comfy_port_ButtonSoundPlayer_create(JNIEnv*, jobject, jint rate, jint burst, jboolean captureSafe)
{
    try
    {
        auto out = std::make_unique<NativeAudio>(rate, burst, captureSafe == JNI_TRUE);
        if (!out->Open()) return 0;
        return reinterpret_cast<jlong>(out.release());
    }
    catch (...) { return 0; }
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_ButtonSoundPlayer_setCaptureSafe(JNIEnv*, jobject, jlong handle, jboolean enabled)
{
    if (auto* out = Get(handle)) out->SetCaptureSafe(enabled == JNI_TRUE);
}

// Borrow the descriptor for the duration of this call. Local songs need
// neither a Java byte array nor a second full compressed copy in native RAM.
extern "C" JNIEXPORT jlong JNICALL
Java_org_comfy_port_ButtonSoundPlayer_decodeFd(JNIEnv*, jobject, jlong handle, jint fd)
{
    auto* out = Get(handle);
    struct stat st {};
    if (!out || fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > INT_MAX)
        return 0;
    const auto size = static_cast<size_t>(st.st_size);
    void* data = mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (data == MAP_FAILED) return 0;
    NativeSong* song = nullptr;
    try { song = out->Decode(static_cast<const uint8_t*>(data), size); }
    catch (...) { song = nullptr; }
    munmap(data, size);
    return reinterpret_cast<jlong>(song);
}

extern "C" JNIEXPORT jlong JNICALL
Java_org_comfy_port_ButtonSoundPlayer_decode(JNIEnv* env, jobject, jlong handle, jbyteArray input)
{
    auto* out = Get(handle);
    if (!out || !input) return 0;
    try
    {
        std::vector<uint8_t> bytes(env->GetArrayLength(input));
        env->GetByteArrayRegion(input, 0, static_cast<jsize>(bytes.size()),
            reinterpret_cast<jbyte*>(bytes.data()));
        return reinterpret_cast<jlong>(out->Decode(bytes.data(), bytes.size()));
    }
    catch (...) { return 0; }
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_ButtonSoundPlayer_install(JNIEnv*, jobject, jlong handle, jlong song)
{
    if (auto* out = Get(handle)) out->Install(reinterpret_cast<NativeSong*>(song));
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_ButtonSoundPlayer_discard(JNIEnv*, jobject, jlong song)
{
    delete reinterpret_cast<NativeSong*>(song);
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_ButtonSoundPlayer_event(JNIEnv* env, jobject, jlong handle,
    jint type, jint slot, jint index, jfloat volume, jstring name)
{
    auto* out = Get(handle);
    if (!out) return;
    std::string source;
    if (name)
    {
        const auto* utf = env->GetStringUTFChars(name, nullptr);
        if (!utf) return;
        source = utf;
        env->ReleaseStringUTFChars(name, utf);
    }
    out->Event(type, slot, index, volume, source);
}

extern "C" JNIEXPORT jdouble JNICALL
Java_org_comfy_port_ButtonSoundPlayer_position(JNIEnv*, jobject, jlong handle, jlong eventNs)
{
    auto* out = Get(handle);
    return out ? out->Position(eventNs) : 0.0;
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_ButtonSoundPlayer_seek(JNIEnv*, jobject, jlong handle, jdouble seconds)
{
    if (auto* out = Get(handle)) out->Seek(seconds);
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_ButtonSoundPlayer_play(JNIEnv*, jobject, jlong handle, jboolean playing)
{
    if (auto* out = Get(handle)) out->Play(playing == JNI_TRUE);
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_ButtonSoundPlayer_volumes(JNIEnv*, jobject, jlong handle, jfloat bgm, jfloat buttons, jfloat effects)
{
    if (auto* out = Get(handle)) out->Volumes(bgm, buttons, effects);
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_ButtonSoundPlayer_vocals(JNIEnv*, jobject, jlong handle, jboolean enabled)
{
    if (auto* out = Get(handle)) out->Vocals(enabled == JNI_TRUE);
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_comfy_port_ButtonSoundPlayer_service(JNIEnv*, jobject, jlong handle)
{
    if (auto* out = Get(handle)) { out->Service(); return out->Healthy(); }
    return JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_ButtonSoundPlayer_metronome(JNIEnv*, jobject, jlong handle, jboolean enabled)
{
    if (auto* out = Get(handle)) out->Metronome(enabled == JNI_TRUE);
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_ButtonSoundPlayer_destroy(JNIEnv*, jobject, jlong handle)
{
    delete Get(handle);
}
