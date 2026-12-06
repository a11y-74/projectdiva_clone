#include "UsmPlayer.h"
#include <vpx/vp8dx.h>
#include <vpx/vpx_image.h>
#include <algorithm>
#include <cmath>
#include <filesystem>
namespace Comfy::IOS {
namespace {
GLuint Compile(GLenum type, const char* text) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &text, nullptr);
    glCompileShader(s);
    GLint good = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &good);
    if (!good) { glDeleteShader(s); return 0; }
    return s;
}
}
UsmPlayer::~UsmPlayer() { Close(); }
bool UsmPlayer::InitDecoder() {
    vpx_codec_dec_cfg_t config {};
    config.threads = 2;
    config.w = index_.width;
    config.h = index_.height;
    decoderInitialized_ = vpx_codec_dec_init(&decoder_, vpx_codec_vp9_dx(), &config, 0) == VPX_CODEC_OK;
    return decoderInitialized_;
}
bool UsmPlayer::Open(const std::string& path, const std::string& cache, std::string& error) {
    Close();
    error_.clear();
    if (!ExtractUsmIvf(path, cache, index_, error)) return false;
    cachePath_ = cache;
    input_.open(cache, std::ios::binary);
    if (!input_ || !InitDecoder()) {
        error = "Cannot initialize VP9 decoder";
        Close(); return false;
    }
    glGenTextures(3, textures_);
    for (GLuint tex : textures_) {
        glBindTexture(GL_TEXTURE_2D, tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    const GLuint v = Compile(GL_VERTEX_SHADER, R"(#version 300 es
        layout(location=0) in vec4 vertex;
        out vec2 uv;
        void main() { gl_Position=vec4(vertex.xy,0.,1.); uv=vertex.zw; })");
    const GLuint f = Compile(GL_FRAGMENT_SHADER, R"(#version 300 es
        precision highp float;
        in vec2 uv;
        uniform sampler2D luma, chromaU, chromaV;
        out vec4 color;
        void main() {
            float y = 1.16438356 * (texture(luma,uv).r - 16.0/255.0);
            float u = texture(chromaU,uv).r - 0.5;
            float v = texture(chromaV,uv).r - 0.5;
            color = vec4(y+1.792741*v, y-0.213249*u-0.532909*v,
                         y+2.112402*u, 1.0);
        })");
    if (!v || !f) {
        if (v) glDeleteShader(v); if (f) glDeleteShader(f);
        error = "VP9 shader compilation failed"; Close(); return false;
    }
    program_ = glCreateProgram();
    glAttachShader(program_, v); glAttachShader(program_, f);
    glLinkProgram(program_);
    glDeleteShader(v); glDeleteShader(f);
    GLint good = 0; glGetProgramiv(program_, GL_LINK_STATUS, &good);
    if (!good) { error = "VP9 shader link failed"; Close(); return false; }
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vertices_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vertices_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    glBindVertexArray(0);
    Seek(0);
    Resume();
    if (!Frame(index_.frames.front().seconds)) {
        error = "VP9 frame decode failed or unsupported pixel format";
        Close(); return false;
    }
    Pause();
    return true;
}
void UsmPlayer::Close() {
    Pause();
    if (decoderInitialized_) { vpx_codec_destroy(&decoder_); decoderInitialized_ = false; }
    if (vertices_) { glDeleteBuffers(1, &vertices_); vertices_ = 0; }
    if (vao_) { glDeleteVertexArrays(1, &vao_); vao_ = 0; }
    if (program_) { glDeleteProgram(program_); program_ = 0; }
    if (textures_[0]) { glDeleteTextures(3, textures_); textures_[0] = textures_[1] = textures_[2] = 0; }
    input_.close();
    if (!cachePath_.empty()) {
        std::error_code ec;
        std::filesystem::remove(cachePath_, ec);
        cachePath_.clear();
    }
    index_ = {}; compressed_.clear(); ready_ = false; error_.clear();
    cursor_ = 0; previousSeconds_ = -1;
}
void UsmPlayer::Seek(double seconds) {
    if (index_.frames.empty()) return;
    Pause();
    if (decoderInitialized_) { vpx_codec_destroy(&decoder_); decoderInitialized_ = false; }
    if (!InitDecoder()) return;
    cursor_ = 0;
    for (size_t i = 0; i < index_.frames.size() && index_.frames[i].seconds <= seconds; ++i)
        if (index_.frames[i].keyframe) cursor_ = i;
    previousSeconds_ = -1;
    ready_ = false;
}
bool UsmPlayer::Upload(const vpx_image_t& image) {
    if (image.fmt != VPX_IMG_FMT_I420 || !image.d_w || !image.d_h ||
        image.d_w > 4096 || image.d_h > 2304) return false;
    const bool changed = videoWidth_ != static_cast<int>(image.d_w) ||
                         videoHeight_ != static_cast<int>(image.d_h);
    videoWidth_ = static_cast<int>(image.d_w);
    videoHeight_ = static_cast<int>(image.d_h);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (int plane = 0; plane < 3; ++plane) {
        const int w = plane ? (videoWidth_ + 1) / 2 : videoWidth_;
        const int h = plane ? (videoHeight_ + 1) / 2 : videoHeight_;
        if (image.stride[plane] < w || !image.planes[plane]) return false;
        glActiveTexture(GL_TEXTURE0 + plane);
        glBindTexture(GL_TEXTURE_2D, textures_[plane]);
        glPixelStorei(GL_UNPACK_ROW_LENGTH, image.stride[plane]);
        if (changed)
            glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED,
                         GL_UNSIGNED_BYTE, image.planes[plane]);
        else
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RED,
                            GL_UNSIGNED_BYTE, image.planes[plane]);
    }
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    return glGetError() == GL_NO_ERROR;
}
bool UsmPlayer::Frame(double seconds) {
    if (paused_ || !decoderInitialized_ || !input_) return ready_;
    bool jump = previousSeconds_ > seconds + 0.05;
    if (!jump && cursor_ < index_.frames.size() &&
        index_.frames[cursor_].seconds < seconds - 2.0)
        for (size_t i = cursor_ + 1; i < index_.frames.size() &&
             index_.frames[i].seconds <= seconds; ++i)
            if (index_.frames[i].keyframe) { jump = true; break; }
    if (jump) { Seek(seconds); if (!decoderInitialized_) return false; Resume(); }
    int budget = 2; // Never decode an unbounded GOP on the display-link callback.
    while (cursor_ < index_.frames.size() && budget-- &&
           index_.frames[cursor_].seconds <= seconds + 0.02) {
        const auto frame = index_.frames[cursor_++];
        compressed_.resize(frame.size);
        input_.clear();
        input_.seekg(static_cast<std::streamoff>(frame.fileOffset));
        if (!input_.read(reinterpret_cast<char*>(compressed_.data()), frame.size) ||
            vpx_codec_decode(&decoder_, compressed_.data(), frame.size, nullptr, 0) != VPX_CODEC_OK) {
            error_ = "USM VP9 frame decode failed";
            paused_ = true; return ready_;
        }
        vpx_codec_iter_t iter = nullptr;
        vpx_image_t* decoded = nullptr;
        while (vpx_image_t* image = vpx_codec_get_frame(&decoder_, &iter)) decoded = image;
        if (decoded && !(ready_ = Upload(*decoded))) {
            error_ = "USM VP9 pixel format or GL upload unsupported";
            paused_ = true; return false;
        }
    }
    previousSeconds_ = seconds;
    return ready_;
}
void UsmPlayer::Draw(int sw, int sh, bool fill) {
    if (!ready_ || !program_ || sw <= 0 || sh <= 0) return;
    const float videoAspect = float(videoWidth_) / videoHeight_;
    const float screenAspect = float(sw) / sh;
    const float x = fill ? std::max(1.0f, videoAspect / screenAspect)
                         : std::min(1.0f, videoAspect / screenAspect);
    const float y = fill ? std::max(1.0f, screenAspect / videoAspect)
                         : std::min(1.0f, screenAspect / videoAspect);
    const float quad[] = {
        -x,-y,0,1,  x,-y,1,1, -x,y,0,0,
         x,-y,1,1,  x, y,1,0, -x,y,0,0
    };
    glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST);
    glViewport(0, 0, sw, sh);
    glUseProgram(program_);
    const char* names[] = {"luma", "chromaU", "chromaV"};
    for (int p = 0; p < 3; ++p) {
        glActiveTexture(GL_TEXTURE0 + p);
        glBindTexture(GL_TEXTURE_2D, textures_[p]);
        glUniform1i(glGetUniformLocation(program_, names[p]), p);
    }
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vertices_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
}
}
