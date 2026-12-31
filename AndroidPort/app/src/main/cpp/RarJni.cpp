#include <jni.h>
#include <android/log.h>

#include <cstdio>
#include <cstring>
#include <cerrno>
#include <memory>
#include <string>
#include <vector>
#include <algorithm>
#include <sys/stat.h>

#define _UNIX 1
#define RARDLL 1
#include "unrar/dll.hpp"

#define RAR_LOG_TAG "ComfyUnRAR"
#define RAR_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, RAR_LOG_TAG, __VA_ARGS__)

namespace {

std::string WideToUtf8(const wchar_t* wstr) {
    if (!wstr) return {};
    std::string out;
    for (const wchar_t* p = wstr; *p; ++p) {
        uint32_t cp = static_cast<uint32_t>(*p);
        if (cp < 0x80u) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800u) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp < 0x10000u) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp <= 0x10FFFFu) {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }
    return out;
}

std::string HeaderEntryPath(const RARHeaderDataEx& hdr) {
    std::string name;
    if (hdr.FileNameW[0] != 0) {
        name = WideToUtf8(hdr.FileNameW);
    }
    if (name.empty()) {
        name = hdr.FileName;
    }
    for (char& c : name) {
        if (c == '\\') c = '/';
    }
    size_t start = 0;
    while (start < name.size() && name[start] == '/') ++start;
    if (start > 0) name.erase(0, start);
    return name;
}

bool EndsWithIgnoreCase(const std::string& str, const char* suffix) {
    const size_t slen = std::strlen(suffix);
    if (str.size() < slen) return false;
    const size_t off = str.size() - slen;
    for (size_t i = 0; i < slen; ++i) {
        char a = str[off + i];
        char b = suffix[i];
        if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
        if (a != b) return false;
    }
    return true;
}

bool IsUnsafeRelativePath(const std::string& rel) {
    if (rel.empty()) return false;
    if (rel[0] == '/' || rel[0] == '\\') return true;
    size_t pos = 0;
    while (pos <= rel.size()) {
        size_t slash = rel.find('/', pos);
        const size_t len = (slash == std::string::npos) ? (rel.size() - pos) : (slash - pos);
        if (len == 2 && rel[pos] == '.' && rel[pos + 1] == '.') {
            return true;
        }
        if (slash == std::string::npos) break;
        pos = slash + 1;
    }
    return false;
}

bool MakeDirs(const std::string& dirPath) {
    if (dirPath.empty()) return true;
    std::string cur;
    cur.reserve(dirPath.size());
    for (size_t i = 0; i < dirPath.size(); ++i) {
        const char c = dirPath[i];
        cur.push_back(c);
        if ((c == '/' && cur.size() > 1) || i + 1 == dirPath.size()) {
            struct stat st {};
            if (stat(cur.c_str(), &st) != 0) {
                if (mkdir(cur.c_str(), 0755) != 0 && errno != EEXIST) {
                    return false;
                }
            } else if (!S_ISDIR(st.st_mode)) {
                return false;
            }
        }
    }
    return true;
}

const char* RarErrorText(int code) {
    switch (code) {
        case ERAR_SUCCESS: return "Success";
        case ERAR_END_ARCHIVE: return "End of archive";
        case ERAR_NO_MEMORY: return "Out of memory while extracting RAR";
        case ERAR_BAD_DATA: return "Corrupted RAR archive data (CRC/BLAKE2 error)";
        case ERAR_BAD_ARCHIVE: return "Invalid or damaged RAR archive";
        case ERAR_UNKNOWN_FORMAT: return "Unsupported RAR format";
        case ERAR_EOPEN: return "Cannot open RAR archive";
        case ERAR_ECREATE: return "Cannot create output file";
        case ERAR_ECLOSE: return "Cannot close file";
        case ERAR_EREAD: return "Read error while extracting RAR";
        case ERAR_EWRITE: return "Write error (storage full?)";
        case ERAR_SMALL_BUF: return "Internal buffer too small";
        case ERAR_MISSING_PASSWORD: return "RAR archive is password-protected";
        case ERAR_BAD_PASSWORD: return "Wrong RAR password";
        case ERAR_LARGE_DICT: return "RAR dictionary too large for available RAM";
        default: return "RAR extraction error";
    }
}

void ThrowException(JNIEnv* env, const char* className, const std::string& msg) {
    if (env->ExceptionCheck()) return;
    jclass cls = env->FindClass(className);
    if (cls) {
        env->ThrowNew(cls, msg.c_str());
        env->DeleteLocalRef(cls);
    }
}

struct ExtractCallbackCtx {
    FILE* outFile = nullptr;
    bool writeError = false;
    bool needsPassword = false;
    bool needsVolume = false;
};

int CALLBACK RarCallback(UINT msg, LPARAM userData, LPARAM p1, LPARAM p2) {
    auto* ctx = reinterpret_cast<ExtractCallbackCtx*>(userData);
    switch (msg) {
        case UCM_PROCESSDATA: {
            if (ctx && ctx->outFile && p1 != 0 && p2 > 0) {
                const auto* buf = reinterpret_cast<const unsigned char*>(p1);
                const size_t sz = static_cast<size_t>(p2);
                if (std::fwrite(buf, 1, sz, ctx->outFile) != sz) {
                    ctx->writeError = true;
                    return -1;
                }
            }
            return 1;
        }
        case UCM_LARGEDICT:
            return 1; // Allow modern RAR5 large dictionaries
        case UCM_NEEDPASSWORD:
        case UCM_NEEDPASSWORDW:
            if (ctx) ctx->needsPassword = true;
            return -1;
        case UCM_CHANGEVOLUME:
        case UCM_CHANGEVOLUMEW:
            if (ctx) ctx->needsVolume = true;
            return -1;
        default:
            return 1;
    }
}

} // namespace

extern "C" JNIEXPORT jobjectArray JNICALL
Java_org_comfy_port_NativeRar_nativeListEntries(JNIEnv* env, jclass, jstring jPath) {
    if (!jPath) {
        ThrowException(env, "java/io/IOException", "Null RAR path");
        return nullptr;
    }
    const char* rawPath = env->GetStringUTFChars(jPath, nullptr);
    std::string pathStr(rawPath ? rawPath : "");
    env->ReleaseStringUTFChars(jPath, rawPath);

    ExtractCallbackCtx cbCtx {};
    RAROpenArchiveDataEx openData {};
    openData.ArcName = const_cast<char*>(pathStr.c_str());
    openData.OpenMode = RAR_OM_LIST;
    openData.Callback = RarCallback;
    openData.UserData = reinterpret_cast<LPARAM>(&cbCtx);

    HANDLE hArc = RAROpenArchiveEx(&openData);
    if (!hArc || openData.OpenResult != ERAR_SUCCESS) {
        if (hArc) RARCloseArchive(hArc);
        std::string msg = cbCtx.needsPassword
            ? "RAR archive is password-protected"
            : std::string(RarErrorText(static_cast<int>(openData.OpenResult)));
        ThrowException(env, "java/io/IOException", msg);
        return nullptr;
    }

    std::vector<std::string> entries;
    auto hdr = std::make_unique<RARHeaderDataEx>();
    while (true) {
        std::memset(hdr.get(), 0, sizeof(RARHeaderDataEx));
        const int rh = RARReadHeaderEx(hArc, hdr.get());
        if (rh == ERAR_END_ARCHIVE) break;
        if (rh != ERAR_SUCCESS) {
            RARCloseArchive(hArc);
            std::string msg = cbCtx.needsPassword
                ? "RAR archive is password-protected"
                : std::string(RarErrorText(rh));
            ThrowException(env, "java/io/IOException", msg);
            return nullptr;
        }
        std::string rel = HeaderEntryPath(*hdr);
        const bool isDir = (hdr->Flags & RHDF_DIRECTORY) != 0;
        if (!rel.empty()) {
            if (isDir && rel.back() != '/') rel.push_back('/');
            entries.push_back(std::move(rel));
        }
        const int pf = RARProcessFile(hArc, RAR_SKIP, nullptr, nullptr);
        if (pf != ERAR_SUCCESS && pf != ERAR_END_ARCHIVE) {
            RARCloseArchive(hArc);
            ThrowException(env, "java/io/IOException", RarErrorText(pf));
            return nullptr;
        }
    }
    RARCloseArchive(hArc);

    jclass strCls = env->FindClass("java/lang/String");
    jobjectArray arr = env->NewObjectArray(static_cast<jsize>(entries.size()), strCls, nullptr);
    for (size_t i = 0; i < entries.size(); ++i) {
        jstring s = env->NewStringUTF(entries[i].c_str());
        env->SetObjectArrayElement(arr, static_cast<jsize>(i), s);
        env->DeleteLocalRef(s);
    }
    env->DeleteLocalRef(strCls);
    return arr;
}

extern "C" JNIEXPORT jint JNICALL
Java_org_comfy_port_NativeRar_nativeExtract(
    JNIEnv* env,
    jclass,
    jstring jPath,
    jstring jDestDir,
    jstring jStripPrefix,
    jobject jListener
) {
    if (!jPath || !jDestDir) {
        ThrowException(env, "java/io/IOException", "Null RAR path or destination");
        return 0;
    }
    const char* rawPath = env->GetStringUTFChars(jPath, nullptr);
    const char* rawDest = env->GetStringUTFChars(jDestDir, nullptr);
    const char* rawStrip = jStripPrefix ? env->GetStringUTFChars(jStripPrefix, nullptr) : nullptr;
    std::string pathStr(rawPath ? rawPath : "");
    std::string destDir(rawDest ? rawDest : "");
    std::string stripPrefix(rawStrip ? rawStrip : "");
    env->ReleaseStringUTFChars(jPath, rawPath);
    env->ReleaseStringUTFChars(jDestDir, rawDest);
    if (jStripPrefix) env->ReleaseStringUTFChars(jStripPrefix, rawStrip);

    while (!destDir.empty() && destDir.back() == '/') destDir.pop_back();
    if (!MakeDirs(destDir)) {
        ThrowException(env, "java/io/IOException", "Cannot create destination directory: " + destDir);
        return 0;
    }

    jmethodID onProgressMid = nullptr;
    if (jListener) {
        jclass lcls = env->GetObjectClass(jListener);
        if (lcls) {
            onProgressMid = env->GetMethodID(lcls, "onProgress", "(I)V");
            env->DeleteLocalRef(lcls);
        }
    }

    ExtractCallbackCtx cbCtx {};
    RAROpenArchiveDataEx openData {};
    openData.ArcName = const_cast<char*>(pathStr.c_str());
    openData.OpenMode = RAR_OM_EXTRACT;
    openData.Callback = RarCallback;
    openData.UserData = reinterpret_cast<LPARAM>(&cbCtx);

    HANDLE hArc = RAROpenArchiveEx(&openData);
    if (!hArc || openData.OpenResult != ERAR_SUCCESS) {
        if (hArc) RARCloseArchive(hArc);
        std::string msg = cbCtx.needsPassword
            ? "RAR archive is password-protected"
            : std::string(RarErrorText(static_cast<int>(openData.OpenResult)));
        ThrowException(env, "java/io/IOException", msg);
        return 0;
    }

    int extracted = 0;
    auto hdr = std::make_unique<RARHeaderDataEx>();
    while (true) {
        std::memset(hdr.get(), 0, sizeof(RARHeaderDataEx));
        const int rh = RARReadHeaderEx(hArc, hdr.get());
        if (rh == ERAR_END_ARCHIVE) break;
        if (rh != ERAR_SUCCESS) {
            RARCloseArchive(hArc);
            std::string msg = cbCtx.needsPassword
                ? "RAR archive is password-protected"
                : std::string(RarErrorText(rh));
            ThrowException(env, "java/io/IOException", msg);
            return extracted;
        }

        std::string rel = HeaderEntryPath(*hdr);
        if (!stripPrefix.empty() && rel.rfind(stripPrefix, 0) == 0) {
            rel.erase(0, stripPrefix.size());
        }
        while (!rel.empty() && rel.front() == '/') rel.erase(0, 1);

        const bool isDir = (hdr->Flags & RHDF_DIRECTORY) != 0;
        const bool skip = rel.empty()
            || rel.rfind("__MACOSX/", 0) == 0
            || EndsWithIgnoreCase(rel, "/.DS_Store")
            || rel == ".DS_Store"
            || EndsWithIgnoreCase(rel, ".dll");

        if (skip) {
            cbCtx.outFile = nullptr;
            const int pf = RARProcessFile(hArc, RAR_SKIP, nullptr, nullptr);
            if (pf != ERAR_SUCCESS && pf != ERAR_END_ARCHIVE) {
                RARCloseArchive(hArc);
                ThrowException(env, "java/io/IOException", RarErrorText(pf));
                return extracted;
            }
            continue;
        }

        if (IsUnsafeRelativePath(rel)) {
            RARCloseArchive(hArc);
            ThrowException(env, "java/lang/SecurityException", "Blocked unsafe RAR entry: " + rel);
            return extracted;
        }

        const std::string outPath = destDir + "/" + rel;
        if (isDir) {
            MakeDirs(outPath);
            cbCtx.outFile = nullptr;
            const int pf = RARProcessFile(hArc, RAR_SKIP, nullptr, nullptr);
            if (pf != ERAR_SUCCESS && pf != ERAR_END_ARCHIVE) {
                RARCloseArchive(hArc);
                ThrowException(env, "java/io/IOException", RarErrorText(pf));
                return extracted;
            }
            continue;
        }

        const size_t lastSlash = outPath.rfind('/');
        if (lastSlash != std::string::npos) {
            if (!MakeDirs(outPath.substr(0, lastSlash))) {
                RARCloseArchive(hArc);
                ThrowException(env, "java/io/IOException", "Cannot create directory for: " + rel);
                return extracted;
            }
        }

        const std::string tmpPath = outPath + ".rartmp";
        FILE* fp = std::fopen(tmpPath.c_str(), "wb");
        if (!fp) {
            RARCloseArchive(hArc);
            ThrowException(env, "java/io/IOException", "Cannot create file: " + rel + " (" + std::strerror(errno) + ")");
            return extracted;
        }

        cbCtx.outFile = fp;
        cbCtx.writeError = false;
        const int pf = RARProcessFile(hArc, RAR_TEST, nullptr, nullptr);
        cbCtx.outFile = nullptr;
        const int flushErr = std::fflush(fp);
        std::fclose(fp);

        if (pf != ERAR_SUCCESS || cbCtx.writeError || flushErr != 0) {
            std::remove(tmpPath.c_str());
            RARCloseArchive(hArc);
            std::string msg;
            if (cbCtx.needsPassword) msg = "RAR archive is password-protected";
            else if (cbCtx.needsVolume) msg = "Multi-part RAR archive: missing next volume";
            else if (cbCtx.writeError || flushErr != 0) msg = rel + " — write error (storage full?)";
            else msg = rel + " — " + RarErrorText(pf);
            RAR_LOGE("RAR extract failed on %s: %s (code=%d)", rel.c_str(), msg.c_str(), pf);
            ThrowException(env, "java/io/IOException", msg);
            return extracted;
        }

        std::remove(outPath.c_str());
        if (std::rename(tmpPath.c_str(), outPath.c_str()) != 0) {
            std::remove(tmpPath.c_str());
            RARCloseArchive(hArc);
            ThrowException(env, "java/io/IOException", "Cannot replace file: " + rel);
            return extracted;
        }

        extracted++;
        if (jListener && onProgressMid && (extracted % 10 == 0)) {
            env->CallVoidMethod(jListener, onProgressMid, static_cast<jint>(extracted));
            if (env->ExceptionCheck()) {
                RARCloseArchive(hArc);
                return extracted;
            }
        }
    }

    RARCloseArchive(hArc);
    if (jListener && onProgressMid) {
        env->CallVoidMethod(jListener, onProgressMid, static_cast<jint>(extracted));
    }
    return extracted;
}
