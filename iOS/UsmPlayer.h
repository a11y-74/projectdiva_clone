#pragma once
#include "UsmVideo.h"
#include <OpenGLES/ES3/gl.h>
#include <vpx/vpx_decoder.h>
#include <fstream>
#include <string>
#include <vector>
namespace Comfy::IOS {
// VP9 USM fallback: CRI demux -> libvpx -> GLES3 YUV planes.
// The CPU decoder is necessary when iPadOS does not expose VP9 via VT.
class UsmPlayer {
public:
    ~UsmPlayer();
    bool Open(const std::string& path, const std::string& cachePath, std::string& error);
    void Close();
    void Pause() { paused_ = true; }
    void Resume() { paused_ = false; }
    void Seek(double seconds);
    bool Frame(double seconds);
    void Draw(int screenWidth, int screenHeight, bool aspectFill);
    bool Ready() const { return ready_; }
    bool Failed() const { return !error_.empty(); }
    const std::string& Error() const { return error_; }
private:
    bool Upload(const vpx_image_t& image);
    bool InitDecoder();
    IvfIndex index_;
    std::ifstream input_;
    std::string cachePath_;
    std::string error_;
    vpx_codec_ctx_t decoder_ {};
    bool decoderInitialized_ = false, paused_ = true, ready_ = false;
    size_t cursor_ = 0;
    double previousSeconds_ = -1;
    std::vector<unsigned char> compressed_;
    GLuint textures_[3] {}, program_ = 0, vao_ = 0, vertices_ = 0;
    int videoWidth_ = 0, videoHeight_ = 0;
};
}
