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
