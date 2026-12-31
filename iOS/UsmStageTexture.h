#pragma once
#include "UsmVideo.h"
#ifdef __APPLE__
#include <OpenGLES/ES3/gl.h>
#include <pthread.h>
#else
#include <GLES3/gl3.h>
#endif
#include <vpx/vpx_decoder.h>
#include <vpx/vp8dx.h>
#include <vpx/vpx_image.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <vector>

namespace Comfy::Diva3D {
class UsmStageTexture {
public:
    ~UsmStageTexture() { Close(); }

    bool Open(const std::string& path, const std::string& cachePath) {
        Close();
        cachePath_ = cachePath;
        std::string err;
        if (!IOS::ExtractUsmIvf(path, cachePath_, index_, err)) {
            Close();
            return false;
        }
        input_.open(cachePath_, std::ios::binary);
        if (!input_) {
            Close();
            return false;
        }
        glGenTextures(1, &tex_);
        glBindTexture(GL_TEXTURE_2D, tex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        const unsigned char black[4] = { 0, 0, 0, 255 };
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, black);
        glBindTexture(GL_TEXTURE_2D, 0);

        stop_.store(false, std::memory_order_relaxed);
        playing_.store(true, std::memory_order_relaxed);
        wantedSec_.store(0.0, std::memory_order_relaxed);
        seekSec_.store(-1.0, std::memory_order_relaxed);
        worker_ = std::thread(&UsmStageTexture::DecodeLoop, this);
        open_ = true;
        return true;
    }

    void Close() {
        stop_.store(true, std::memory_order_relaxed);
        playing_.store(false, std::memory_order_relaxed);
        if (worker_.joinable()) worker_.join();
        if (decInit_) { vpx_codec_destroy(&dec_); decInit_ = false; }
        input_.close();
        if (tex_) { glDeleteTextures(1, &tex_); tex_ = 0; }
        if (!cachePath_.empty()) {
            std::error_code ec;
            std::filesystem::remove(cachePath_, ec);
            cachePath_.clear();
        }
        index_ = {};
        texW_ = texH_ = 0;
        open_ = false;
        previous_ = -1.0;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            hasFrame_ = false;
            pendingRgba_.clear();
        }
    }

    unsigned Frame(double seconds) {
        if (!open_ || !tex_) return 0;
        if (previous_ >= 0.0 && (seconds < previous_ - 0.1 || std::abs(seconds - previous_) > 0.5)) {
            seekSec_.store(std::max(0.0, seconds), std::memory_order_relaxed);
        }
        playing_.store(previous_ < 0.0 || seconds != previous_, std::memory_order_relaxed);
        wantedSec_.store(std::max(0.0, seconds), std::memory_order_relaxed);
        previous_ = seconds;

        std::vector<unsigned char> uploadBuf;
        int w = 0, h = 0;
        const auto nowUpload = std::chrono::steady_clock::now();
        const bool uploadDue = !hasUploadedOnce_ ||
            std::chrono::duration<double>(nowUpload - lastUploadAt_).count() >= (1.0 / 30.0);
        if (uploadDue) {
            std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
            if (lock.owns_lock() && hasFrame_ && pendingW_ > 0 && pendingH_ > 0) {
                uploadBuf.swap(pendingRgba_);
                w = pendingW_;
                h = pendingH_;
                hasFrame_ = false;
                lastUploadAt_ = nowUpload;
                hasUploadedOnce_ = true;
            }
        }
        if (!uploadBuf.empty()) {
            GLint prevActive = GL_TEXTURE0;
            GLint prevTex = 0;
            GLint prevRowLen = 0;
            GLint prevAlign = 4;
            glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActive);
            glActiveTexture(GL_TEXTURE0);
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
            glGetIntegerv(GL_UNPACK_ROW_LENGTH, &prevRowLen);
            glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlign);
            glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glBindTexture(GL_TEXTURE_2D, tex_);
            if (w != texW_ || h != texH_) {
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, uploadBuf.data());
                texW_ = w;
                texH_ = h;
            } else {
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, uploadBuf.data());
            }
            glPixelStorei(GL_UNPACK_ROW_LENGTH, prevRowLen);
            glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex));
            glActiveTexture(static_cast<GLenum>(prevActive));
        }
        return tex_;
    }

private:
    bool InitDec() {
        vpx_codec_dec_cfg_t cfg {};
        cfg.threads = 1;
        cfg.w = index_.width;
        cfg.h = index_.height;
#if defined(__APPLE__)
        if (index_.isVp8) return false;
        vpx_codec_iface_t* iface = vpx_codec_vp9_dx();
#else
        vpx_codec_iface_t* iface = index_.isVp8 ? vpx_codec_vp8_dx() : vpx_codec_vp9_dx();
#endif
        decInit_ = (vpx_codec_dec_init(&dec_, iface, &cfg, 0) == VPX_CODEC_OK);
        return decInit_;
    }

    static inline unsigned char ClampByte(int v) {
        return static_cast<unsigned char>(v < 0 ? 0 : (v > 255 ? 255 : v));
    }

    void ConvertAndPublish(const vpx_image_t& img) {
        if (img.fmt != VPX_IMG_FMT_I420 || !img.d_w || !img.d_h || img.d_w > 4096 || img.d_h > 2304) return;
        const int srcW = static_cast<int>(img.d_w);
        const int srcH = static_cast<int>(img.d_h);
        // Downsample 2x for large >640px stage monitor videos so CPU YUV->RGBA & upload stay <0.5 ms!
        const int step = (srcW > 640 || srcH > 360) ? 2 : 1;
        const int dstW = std::max(1, srcW / step);
        const int dstH = std::max(1, srcH / step);
        scratchRgba_.resize(static_cast<size_t>(dstW) * dstH * 4);
        const unsigned char* pY = img.planes[0];
        const unsigned char* pU = img.planes[1];
        const unsigned char* pV = img.planes[2];
        const int sY = img.stride[0], sU = img.stride[1], sV = img.stride[2];
        for (int y = 0; y < dstH; ++y) {
            const int sy = y * step;
            const unsigned char* rowY = pY + sy * sY;
            const unsigned char* rowU = pU + (sy >> 1) * sU;
            const unsigned char* rowV = pV + (sy >> 1) * sV;
            unsigned char* out = scratchRgba_.data() + static_cast<size_t>(y) * dstW * 4;
            for (int x = 0; x < dstW; ++x) {
                const int sx = x * step;
                const int c = static_cast<int>(rowY[sx]) - 16;
                const int d = static_cast<int>(rowU[sx >> 1]) - 128;
                const int e = static_cast<int>(rowV[sx >> 1]) - 128;
                out[x * 4 + 0] = ClampByte((298 * c + 409 * e + 128) >> 8);
                out[x * 4 + 1] = ClampByte((298 * c - 100 * d - 208 * e + 128) >> 8);
                out[x * 4 + 2] = ClampByte((298 * c + 516 * d + 128) >> 8);
                out[x * 4 + 3] = 255;
            }
        }
        std::lock_guard<std::mutex> lock(mutex_);
        pendingRgba_.swap(scratchRgba_);
        pendingW_ = dstW;
        pendingH_ = dstH;
        hasFrame_ = true;
    }

    void DecodeLoop() {
#ifdef __APPLE__
        pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
#endif
        if (!InitDec()) return;
        std::vector<unsigned char> packet;
        while (!stop_.load(std::memory_order_relaxed)) {
            const double seek = seekSec_.exchange(-1.0, std::memory_order_relaxed);
            if (seek >= 0.0) {
                vpx_codec_destroy(&dec_);
                decInit_ = false;
                if (!InitDec()) return;
                cursor_ = 0;
                for (size_t i = 0; i < index_.frames.size() && index_.frames[i].seconds <= seek; ++i)
                    if (index_.frames[i].keyframe) cursor_ = i;
            }
            const double target = wantedSec_.load(std::memory_order_relaxed);
            if (!playing_.load(std::memory_order_relaxed) || cursor_ >= index_.frames.size() ||
                index_.frames[cursor_].seconds > target + 0.04) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }
            if (index_.frames[cursor_].seconds + 1.0 < target) {
                size_t kf = cursor_;
                for (size_t i = cursor_ + 1; i < index_.frames.size() && index_.frames[i].seconds <= target; ++i)
                    if (index_.frames[i].keyframe) kf = i;
                cursor_ = kf;
            }
            const auto& f = index_.frames[cursor_++];
            packet.resize(f.size);
            input_.clear();
            input_.seekg(static_cast<std::streamoff>(f.fileOffset), std::ios::beg);
            if (!input_.read(reinterpret_cast<char*>(packet.data()), static_cast<std::streamsize>(f.size))) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
                continue;
            }
            if (vpx_codec_decode(&dec_, packet.data(), static_cast<unsigned int>(packet.size()), nullptr, 0) != VPX_CODEC_OK)
                continue;
            vpx_codec_iter_t iter = nullptr;
            while (const vpx_image_t* img = vpx_codec_get_frame(&dec_, &iter)) {
                if (f.seconds + 0.06 >= target || cursor_ >= index_.frames.size())
                    ConvertAndPublish(*img);
            }
        }
    }

    IOS::IvfIndex index_;
    std::ifstream input_;
    std::string cachePath_;
    vpx_codec_ctx_t dec_ {};
    bool decInit_ = false;
    bool open_ = false;
    size_t cursor_ = 0;
    double previous_ = -1.0;
    GLuint tex_ = 0;
    int texW_ = 0, texH_ = 0;
    std::thread worker_;
    std::atomic<bool> stop_ { false }, playing_ { false };
    std::atomic<double> wantedSec_ { 0.0 }, seekSec_ { -1.0 };
    std::mutex mutex_;
    std::vector<unsigned char> pendingRgba_, scratchRgba_;
    int pendingW_ = 0, pendingH_ = 0;
    bool hasFrame_ = false;
    bool hasUploadedOnce_ = false;
    std::chrono::steady_clock::time_point lastUploadAt_ {};
};
}
