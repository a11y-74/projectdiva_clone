#include "PlayPairs.h"
#include "AssetStore.h"
#include "PortableComfyPlatform.h"
#include <android/asset_manager_jni.h>
#include <jni.h>
#include <iomanip>
#include <sstream>

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_setAssetManager(JNIEnv* env, jobject, jobject manager)
{
    Comfy::Android::SetAssetManager(AAssetManager_fromJava(env, manager));
    Comfy::PortableDsc::SetAssetReader([](std::string_view path, std::vector<u8>& output)
    {
        return Comfy::Android::ReadAsset(path, output);
    });
}

extern "C" JNIEXPORT void JNICALL
Java_org_comfy_port_MainActivity_setExternalAssetsDir(JNIEnv* env, jobject, jstring directory)
{
    if (!directory) return;
    const char* chars = env->GetStringUTFChars(directory, nullptr);
    if (!chars) return;
    std::string dir(chars);
    env->ReleaseStringUTFChars(directory, chars);
    Comfy::Android::SetExternalAssetsDir(dir);
    Comfy::PortableDsc::SetDevRomRoot(dir + "/dev_rom");
}

extern "C" JNIEXPORT jboolean JNICALL
Java_org_comfy_port_MainActivity_hasGameAssets(JNIEnv*, jobject)
{
    constexpr const char* required[] = {
        "dev_rom/2d/aet_gam_cmn.bin",
        "dev_rom/2d/aet_ps4_game.bin",
        "dev_rom/2d/spr_gam_cmn.farc",
        "dev_rom/2d/spr_ps4_game.farc",
        "dev_rom/2d/spr_fnt_36.farc",
        "dev_rom/fontmap.farc",
        "dev_rom/gm_btn_se_tbl.farc",
        "dev_rom/sound/button.farc",
    };
    std::vector<std::uint8_t> bytes;
    for (const char* path : required)
        if (!Comfy::Android::ReadAsset(path, bytes) || bytes.empty())
            return JNI_FALSE;
    return JNI_TRUE;
}

extern "C" JNIEXPORT jstring JNICALL
Java_org_comfy_port_MainActivity_inspect(JNIEnv* env, jobject, jbyteArray input)
{
    const jsize length = env->GetArrayLength(input);
    std::vector<u8> bytes(static_cast<std::size_t>(length));
    if (length)
        env->GetByteArrayRegion(input, 0, length, reinterpret_cast<jbyte*>(bytes.data()));
    Comfy::PortableDsc::Chart chart;
    std::string error;
    if (!Comfy::PortableDsc::Parse(bytes.data(), bytes.size(), chart, error))
        return env->NewStringUTF(error.c_str());
    Comfy::PortableDsc::ImportedGameChart gameChart;
    if (!Comfy::PortableDsc::ImportChart(chart, gameChart, error))
        return env->NewStringUTF(error.c_str());
    std::vector<Comfy::PortableDsc::PlayPair> pairs;
    if (!Comfy::PortableDsc::BuildPlayPairs(gameChart, pairs, error))
        return env->NewStringUTF(error.c_str());
    std::ostringstream text;
    text << "DSC version 0x" << std::hex << chart.version << std::dec
         << "\nCommands: " << chart.commands.size()
         << "\nTargets: " << chart.notes.size() << "\n\n"
         << "Game targets (original tempo map, sync/chain flags): " << gameChart.targets.size()
         << "\nPlaytest sync pairs: " << pairs.size() << "\n\n"
         << std::fixed << std::setprecision(5);
    for (const auto& note : chart.notes)
        text << "TARGET " << static_cast<i32>(note.target.Type)
             << " spawn=" << note.targetSeconds << " hit=" << note.buttonSeconds
             << " x=" << note.target.PositionX << " y=" << note.target.PositionY
             << " angle=" << note.target.Angle << " distance=" << note.target.Distance
             << " amplitude=" << note.target.Amplitude << " frequency=" << note.target.Frequency << '\n';
    return env->NewStringUTF(text.str().c_str());
}
