#include "MobileStageVideo.h"
#include <jni.h>
namespace {
JavaVM* vm = nullptr;
jclass videoClass = nullptr;
JNIEnv* Environment() {
    JNIEnv* env = nullptr;
    return vm && vm->GetEnv(reinterpret_cast<void**>(&env),JNI_VERSION_1_6)==JNI_OK ? env : nullptr;
}
class AndroidStageVideo final : public Comfy::Diva3D::MobileStageVideo {
    jobject instance = nullptr;
public:
    ~AndroidStageVideo() override {
        auto* env=Environment();
        if (!env || !instance) return;
        env->CallVoidMethod(instance,env->GetMethodID(videoClass,"close","()V"));
        if (env->ExceptionCheck()) env->ExceptionClear();
        env->DeleteGlobalRef(instance);
    }
    bool Open(const std::string& path) override {
        auto* env=Environment();
        if (!env || !videoClass) return false;
        auto local=env->NewObject(videoClass,env->GetMethodID(videoClass,"<init>","()V"));
        if (!local) return false;
        instance=env->NewGlobalRef(local);
        env->DeleteLocalRef(local);
        auto text=env->NewStringUTF(path.c_str());
        bool ok=env->CallBooleanMethod(instance,env->GetMethodID(videoClass,"open","(Ljava/lang/String;)Z"),text);
        env->DeleteLocalRef(text);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return false; }
        return ok;
    }
    unsigned Frame(double seconds) override {
        auto* env=Environment();
        if (!env || !instance) return 0;
        const auto texture=env->CallIntMethod(instance,env->GetMethodID(videoClass,"frame","(D)I"),seconds);
        if (env->ExceptionCheck()) { env->ExceptionClear(); return 0; }
        return texture;
    }
};
}
extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* javaVM,void*) {
    vm=javaVM;
    auto* env=Environment();
    if (!env) return JNI_ERR;
    auto local=env->FindClass("org/comfy/port/StageVideoTexture");
    if (!local) return JNI_ERR;
    videoClass=static_cast<jclass>(env->NewGlobalRef(local));
    env->DeleteLocalRef(local);
    return JNI_VERSION_1_6;
}
namespace Comfy::Diva3D {
std::unique_ptr<MobileStageVideo> CreateMobileStageVideo() { return std::make_unique<AndroidStageVideo>(); }
}

#include "AndroidGl.h"

extern "C" JNIEXPORT jboolean JNICALL
Java_org_comfy_port_StageVideoTexture_isBundled(JNIEnv*, jobject) {
    return Comfy::Android::bundledAngle;
}

extern "C" JNIEXPORT jint JNICALL
Java_org_comfy_port_StageVideoTexture_uploadFrame(JNIEnv* env, jobject, jint id,
                                                 jint width, jint height, jobject buffer) {
    auto pixels = env->GetDirectBufferAddress(buffer);
    if (!pixels || width <= 0 || height <= 0 ||
        env->GetDirectBufferCapacity(buffer) < jlong(width) * height * 4) return 0;
    GLint old;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &old);
    GLuint texture = id;
    if (!texture) glGenTextures(1, &texture);
    glBindTexture(GL_TEXTURE_2D, texture);
    if (!id) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    } else glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    glBindTexture(GL_TEXTURE_2D, old);
    return texture;
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_StageVideoTexture_freeFrame(JNIEnv*, jobject, jint id) {
    GLuint texture = id;
    glDeleteTextures(1, &texture);
}
