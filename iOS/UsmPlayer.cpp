#include "UsmPlayer.h"
#include <vpx/vp8dx.h>
#include <vpx/vpx_image.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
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
    if (!input_) {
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
    stop_ = false;
    seekSeconds_ = -1.0;
    worker_ = std::thread(&UsmPlayer::DecodeLoop, this);
    return true;
}
void UsmPlayer::Close() {
    Pause();
    stop_ = true;
    if (worker_.joinable()) worker_.join();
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
    index_ = {}; compressed_.clear(); ready_ = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        error_.clear(); hasPrepared_ = false; prepared_ = {};
    }
    failed_ = false; seekSeconds_ = -1; wantedSeconds_ = 0;
    cursor_ = 0; previousSeconds_ = -1;
}
void UsmPlayer::Seek(double seconds) {
    if (index_.frames.empty()) return;
    seekSeconds_ = std::max(0.0, seconds);
    wantedSeconds_ = std::max(0.0, seconds);
    previousSeconds_ = -1;
    ready_ = false;
    std::lock_guard<std::mutex> lock(mutex_);
    hasPrepared_ = false;
}
bool UsmPlayer::CopyPlanes(const vpx_image_t& image, Planes& planes) {
    if (image.fmt != VPX_IMG_FMT_I420 || !image.d_w || !image.d_h ||
        image.d_w > 4096 || image.d_h > 2304) return false;
    planes.width = static_cast<int>(image.d_w);
    planes.height = static_cast<int>(image.d_h);
    for (int plane = 0; plane < 3; ++plane) {
        const int w = plane ? (planes.width + 1) / 2 : planes.width;
        const int h = plane ? (planes.height + 1) / 2 : planes.height;
        if (image.stride[plane] < w || !image.planes[plane]) return false;
        planes.data[plane].resize(static_cast<size_t>(w) * h);
        for (int row = 0; row < h; ++row)
            std::copy_n(image.planes[plane] + row * image.stride[plane], w,
                        planes.data[plane].data() + static_cast<size_t>(row) * w);
    }
    return true;
}
bool UsmPlayer::Upload(const Planes& planes) {
    const bool changed = videoWidth_ != planes.width || videoHeight_ != planes.height;
    videoWidth_ = planes.width; videoHeight_ = planes.height;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (int plane = 0; plane < 3; ++plane) {
        const int w = plane ? (videoWidth_ + 1) / 2 : videoWidth_;
        const int h = plane ? (videoHeight_ + 1) / 2 : videoHeight_;
        glActiveTexture(GL_TEXTURE0 + plane);
        glBindTexture(GL_TEXTURE_2D, textures_[plane]);
        if (changed)
            glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, w, h, 0, GL_RED,
                         GL_UNSIGNED_BYTE, planes.data[plane].data());
        else
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RED,
                            GL_UNSIGNED_BYTE, planes.data[plane].data());
    }
    return glGetError() == GL_NO_ERROR;
}
void UsmPlayer::DecodeLoop() {
    if (!InitDecoder()) {
        { std::lock_guard<std::mutex> lock(mutex_); error_ = "VP9 decoder unavailable"; }
        failed_ = true; return;
    }
    while (!stop_) {
        const double seek = seekSeconds_.exchange(-1.0);
        if (seek >= 0) {
            vpx_codec_destroy(&decoder_); decoderInitialized_ = false;
            if (!InitDecoder()) {
                { std::lock_guard<std::mutex> lock(mutex_); error_ = "VP9 seek failed"; }
                failed_ = true; return;
            }
            cursor_ = 0;
            for (size_t i = 0; i < index_.frames.size() &&
                 index_.frames[i].seconds <= seek; ++i)
                if (index_.frames[i].keyframe) cursor_ = i;
            std::lock_guard<std::mutex> lock(mutex_);
            hasPrepared_ = false;
        }
        const double seconds = wantedSeconds_;
        if (cursor_ >= index_.frames.size() || !playing_ ||
            index_.frames[cursor_].seconds > seconds + 0.05) {
            std::this_thread::sleep_for(std::chrono::milliseconds(4)); continue;
        }
        bool pending;
        { std::lock_guard<std::mutex> lock(mutex_); pending = hasPrepared_; }
        if (pending) { std::this_thread::sleep_for(std::chrono::milliseconds(2)); continue; }
        if (index_.frames[cursor_].seconds + 1.0 < seconds) {
            size_t keyframe = cursor_;
            for (size_t i = cursor_ + 1; i < index_.frames.size() &&
                 index_.frames[i].seconds <= seconds; ++i)
                if (index_.frames[i].keyframe) keyframe = i;
            if (keyframe != cursor_) {
                vpx_codec_destroy(&decoder_); decoderInitialized_ = false;
                if (!InitDecoder()) {
                    { std::lock_guard<std::mutex> lock(mutex_); error_ = "VP9 resync failed"; }
                    failed_ = true; return;
                }
                cursor_ = keyframe;
            }
        }
        const auto frame = index_.frames[cursor_++];
        compressed_.resize(frame.size);
        input_.clear();
        input_.seekg(static_cast<std::streamoff>(frame.fileOffset));
        if (!input_.read(reinterpret_cast<char*>(compressed_.data()), frame.size) ||
            vpx_codec_decode(&decoder_, compressed_.data(), frame.size, nullptr, 0) != VPX_CODEC_OK) {
            { std::lock_guard<std::mutex> lock(mutex_); error_ = "USM VP9 frame decode failed"; }
            failed_ = true; return;
        }
        vpx_codec_iter_t iter = nullptr;
        vpx_image_t* decoded = nullptr;
        while (vpx_image_t* image = vpx_codec_get_frame(&decoder_, &iter)) decoded = image;
        if (decoded) {
            Planes next;
            next.seconds = frame.seconds;
            if (!CopyPlanes(*decoded, next)) {
                { std::lock_guard<std::mutex> lock(mutex_); error_ = "USM VP9 pixel format unsupported"; }
                failed_ = true; return;
            }
            std::lock_guard<std::mutex> lock(mutex_);
            if (seekSeconds_ < 0) { prepared_ = std::move(next); hasPrepared_ = true; }
        }
    }
}
bool UsmPlayer::Frame(double seconds) {
    if (paused_ || !input_) return ready_;
    if (previousSeconds_ > seconds + 0.05) Seek(seconds);
    wantedSeconds_ = seconds;
    Planes next;
    bool available = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (hasPrepared_ && prepared_.seconds <= seconds + 0.02) {
            next = std::move(prepared_);
            hasPrepared_ = false; available = true;
        }
    }
    if (available) ready_ = Upload(next);
    if (available && !ready_) {
        { std::lock_guard<std::mutex> lock(mutex_); error_ = "USM GL texture upload failed"; }
        failed_ = true;
    }
    previousSeconds_ = seconds;
    return ready_;
}
void UsmPlayer::Draw(int sw, int sh, int mode) {
    if (!ready_ || !program_ || sw <= 0 || sh <= 0) return;
    const float videoAspect = float(videoWidth_) / videoHeight_;
    const float screenAspect = float(sw) / sh;
    const float x = mode == 2 ? 1.0f : mode == 1 ? std::max(1.0f, videoAspect / screenAspect)
                         : std::min(1.0f, videoAspect / screenAspect);
    const float y = mode == 2 ? 1.0f : mode == 1 ? std::max(1.0f, screenAspect / videoAspect)
                         : std::min(1.0f, screenAspect / videoAspect);
    // The PV is centred exactly like the 1920x1080 chart stage it sits behind,
    // so notes stay over the video on a 4:3 display.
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
