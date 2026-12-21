#pragma once
#include "UsmVideo.h"
#ifdef __APPLE__
#include <OpenGLES/ES3/gl.h>
#else
#include <GLES3/gl3.h>
#endif
#include <vpx/vpx_decoder.h>
#include <fstream>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
namespace Comfy::IOS {
// VP9 USM fallback: CRI demux -> libvpx -> GLES3 YUV planes.
// The CPU decoder is necessary when iPadOS does not expose VP9 via VT.
class UsmPlayer {
public:
    ~UsmPlayer();
    bool Open(const std::string& path, const std::string& cachePath, std::string& error);
    void Close();
    void Pause() { paused_ = true; playing_ = false; }
    void Resume() { paused_ = false; playing_ = true; }
    void Seek(double seconds);
    bool Frame(double seconds);
    void Draw(int screenWidth, int screenHeight, int mode);
    bool Ready() const { return ready_; }
    bool Failed() const { return failed_; }
    std::string Error() const { std::lock_guard<std::mutex> lock(mutex_); return error_; }
private:
    bool InitDecoder();
    void DecodeLoop();
    struct Planes {
        int width = 0, height = 0;
        double seconds = 0;
        std::vector<unsigned char> data[3];
    };
    bool Upload(const Planes& planes);
    static bool CopyPlanes(const vpx_image_t& image, Planes& planes);
    IvfIndex index_;
    std::ifstream input_;
    std::string cachePath_;
    std::string error_;
    vpx_codec_ctx_t decoder_ {};
    bool decoderInitialized_ = false, paused_ = true, ready_ = false;
    size_t cursor_ = 0;
    double previousSeconds_ = -1;
    mutable std::mutex mutex_;
    std::thread worker_;
    std::atomic<bool> stop_ {false}, playing_ {false}, failed_ {false};
    std::atomic<double> wantedSeconds_ {0};
    std::atomic<double> seekSeconds_ {-1};
    Planes prepared_;
    bool hasPrepared_ = false;
    std::vector<unsigned char> compressed_;
    GLuint textures_[3] {}, program_ = 0, vao_ = 0, vertices_ = 0;
    int videoWidth_ = 0, videoHeight_ = 0;
};
}
