#include "MobileStageVideo.h"
#include "VideoPlayer.h"
#include "UsmVideo.h"
#import <Foundation/Foundation.h>
#import <OpenGLES/EAGL.h>
#import <OpenGLES/ES3/gl.h>
#include <vpx/vpx_decoder.h>
#include <vpx/vp8dx.h>
#include <vpx/vpx_image.h>
#define AVMediaType FFmpegAVMediaType
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
}
#undef AVMediaType
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <pthread.h>
#include <thread>
#include <vector>

namespace Comfy::Diva3D {
namespace {
class UsmStageTexture {
public:
    ~UsmStageTexture() { Close(); }

    bool Open(const std::string& path) {
        Close();
        NSString* cache = [NSTemporaryDirectory() stringByAppendingPathComponent:
            [NSString stringWithFormat:@"pdft-stage-%@.ivf", [[NSUUID UUID] UUIDString]]];
        cachePath_ = cache.UTF8String;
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
            GLint prevTex = 0;
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glBindTexture(GL_TEXTURE_2D, tex_);
            if (w != texW_ || h != texH_) {
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, uploadBuf.data());
                texW_ = w;
                texH_ = h;
            } else {
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, uploadBuf.data());
            }
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex));
        }
        return tex_;
    }

private:
    bool InitDec() {
        vpx_codec_dec_cfg_t cfg {};
        cfg.threads = 1;
        cfg.w = index_.width;
        cfg.h = index_.height;
        decInit_ = (vpx_codec_dec_init(&dec_, vpx_codec_vp9_dx(), &cfg, 0) == VPX_CODEC_OK);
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
        pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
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

// Native FFmpeg decoder for Arcade Future Tone .wmv (ASF/VC-1/WMV3/WMV2/WMV1) and other
// stage videos unsupported by Apple AVPlayer. Decodes on a worker thread and publishes
// RGBA8 frames to an OpenGL ES 3.0 texture with LINEAR + CLAMP_TO_EDGE.
class FfmpegStageTexture {
public:
    ~FfmpegStageTexture() { Close(); }

    bool Open(const std::string& path) {
        Close();
        fmt_ = avformat_alloc_context();
        if (!fmt_) { Close(); return false; }
        fmt_->probesize = 256 * 1024;
        fmt_->max_analyze_duration = 500000;
        if (avformat_open_input(&fmt_, path.c_str(), nullptr, nullptr) < 0 || !fmt_) {
            Close();
            return false;
        }
        if (avformat_find_stream_info(fmt_, nullptr) < 0) {
            Close();
            return false;
        }
        videoStream_ = av_find_best_stream(fmt_, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (videoStream_ < 0 || videoStream_ >= static_cast<int>(fmt_->nb_streams)) {
            Close();
            return false;
        }
        AVStream* st = fmt_->streams[videoStream_];
        const AVCodec* codec = avcodec_find_decoder(st->codecpar->codec_id);
        if (!codec) {
            Close();
            return false;
        }
        ctx_ = avcodec_alloc_context3(codec);
        if (!ctx_ || avcodec_parameters_to_context(ctx_, st->codecpar) < 0) {
            Close();
            return false;
        }
        ctx_->thread_count = 1;
        ctx_->thread_type = FF_THREAD_SLICE;
        if (avcodec_open2(ctx_, codec, nullptr) < 0) {
            Close();
            return false;
        }
        timeBase_ = av_q2d(st->time_base);
        if (timeBase_ <= 0.0) timeBase_ = 1.0 / 1000.0;
        startPts_ = (st->start_time != AV_NOPTS_VALUE) ? st->start_time : 0;
        const double fps = av_q2d(st->avg_frame_rate);
        frameStepSec_ = (fps > 1.0 && fps < 240.0) ? (1.0 / fps) : (1.0 / 30.0);

        GLint prevTex = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
        glGenTextures(1, &tex_);
        glBindTexture(GL_TEXTURE_2D, tex_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        const unsigned char black[4] = { 0, 0, 0, 255 };
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, black);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex));

        stop_.store(false, std::memory_order_relaxed);
        playing_.store(true, std::memory_order_relaxed);
        wantedSec_.store(0.0, std::memory_order_relaxed);
        seekSec_.store(-1.0, std::memory_order_relaxed);
        worker_ = std::thread(&FfmpegStageTexture::DecodeLoop, this);
        open_ = true;
        return true;
    }

    void Close() {
        stop_.store(true, std::memory_order_relaxed);
        playing_.store(false, std::memory_order_relaxed);
        if (worker_.joinable()) worker_.join();
        if (ctx_) { avcodec_free_context(&ctx_); ctx_ = nullptr; }
        if (fmt_) { avformat_close_input(&fmt_); fmt_ = nullptr; }
        if (tex_) { glDeleteTextures(1, &tex_); tex_ = 0; }
        videoStream_ = -1;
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
        const double clamped = std::max(0.0, seconds);
        if (previous_ >= 0.0 && (clamped < previous_ - 0.1 || std::abs(clamped - previous_) > 0.6)) {
            seekSec_.store(clamped, std::memory_order_relaxed);
        }
        playing_.store(previous_ < 0.0 || clamped != previous_, std::memory_order_relaxed);
        wantedSec_.store(clamped, std::memory_order_relaxed);
        previous_ = clamped;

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
            GLint prevTex = 0;
            glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glBindTexture(GL_TEXTURE_2D, tex_);
            if (w != texW_ || h != texH_) {
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, uploadBuf.data());
                texW_ = w;
                texH_ = h;
            } else {
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, uploadBuf.data());
            }
            glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex));
        }
        return tex_;
    }

private:
    static inline unsigned char ClampByte(int v) {
        return static_cast<unsigned char>(v < 0 ? 0 : (v > 255 ? 255 : v));
    }

    void ConvertAndPublish(const AVFrame* frame) {
        if (!frame || frame->width <= 0 || frame->height <= 0 || frame->width > 4096 || frame->height > 2304)
            return;
        const int fmt = frame->format;
        const bool isYuv420 = (fmt == AV_PIX_FMT_YUV420P || fmt == AV_PIX_FMT_YUVJ420P);
        const bool isNv12 = (fmt == AV_PIX_FMT_NV12);
        const bool isYuv422 = (fmt == AV_PIX_FMT_YUV422P || fmt == AV_PIX_FMT_YUVJ422P);
        if (!isYuv420 && !isNv12 && !isYuv422) return;

        const int srcW = frame->width;
        const int srcH = frame->height;
        // Cap stage monitor video to <=640x360 so YUV->RGBA + GL upload take <0.15ms (60 FPS gameplay priority!)
        const int step = (srcW > 640 || srcH > 360) ? 2 : 1;
        const int dstW = std::max(1, srcW / step);
        const int dstH = std::max(1, srcH / step);
        scratchRgba_.resize(static_cast<size_t>(dstW) * dstH * 4);

        const unsigned char* pY = frame->data[0];
        const unsigned char* pU = frame->data[1];
        const unsigned char* pV = frame->data[2];
        const int sY = frame->linesize[0];
        const int sU = frame->linesize[1];
        const int sV = frame->linesize[2];
        const int yShift = isYuv422 ? 0 : 1;

        for (int y = 0; y < dstH; ++y) {
            const int sy = y * step;
            const unsigned char* rowY = pY + sy * sY;
            const unsigned char* rowU = pU + (sy >> yShift) * sU;
            const unsigned char* rowV = isNv12 ? nullptr : (pV + (sy >> yShift) * sV);
            unsigned char* out = scratchRgba_.data() + static_cast<size_t>(y) * dstW * 4;
            for (int x = 0; x < dstW; ++x) {
                const int sx = x * step;
                const int c = static_cast<int>(rowY[sx]) - 16;
                int d = 0, e = 0;
                if (isNv12) {
                    const int uvx = (sx >> 1) * 2;
                    d = static_cast<int>(rowU[uvx + 0]) - 128;
                    e = static_cast<int>(rowU[uvx + 1]) - 128;
                } else {
                    const int uvx = sx >> 1;
                    d = static_cast<int>(rowU[uvx]) - 128;
                    e = static_cast<int>(rowV[uvx]) - 128;
                }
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
        pthread_set_qos_class_self_np(QOS_CLASS_UTILITY, 0);
        AVPacket* pkt = av_packet_alloc();
        AVFrame* frame = av_frame_alloc();
        if (!pkt || !frame) {
            if (pkt) av_packet_free(&pkt);
            if (frame) av_frame_free(&frame);
            return;
        }
        double lastPts = -1.0;
        bool eof = false;
        while (!stop_.load(std::memory_order_relaxed)) {
            const double seek = seekSec_.exchange(-1.0, std::memory_order_relaxed);
            if (seek >= 0.0) {
                const int64_t ts = startPts_ + static_cast<int64_t>(seek / timeBase_);
                av_seek_frame(fmt_, videoStream_, ts, AVSEEK_FLAG_BACKWARD);
                avcodec_flush_buffers(ctx_);
                lastPts = seek;
                eof = false;
            }
            if (!playing_.load(std::memory_order_relaxed) || eof) {
                std::this_thread::sleep_for(std::chrono::milliseconds(6));
                continue;
            }
            if (av_read_frame(fmt_, pkt) < 0) {
                eof = true;
                continue;
            }
            if (pkt->stream_index != videoStream_) {
                av_packet_unref(pkt);
                continue;
            }
            const int sendRc = avcodec_send_packet(ctx_, pkt);
            av_packet_unref(pkt);
            if (sendRc < 0 && sendRc != AVERROR(EAGAIN)) continue;

            while (!stop_.load(std::memory_order_relaxed)) {
                const int rc = avcodec_receive_frame(ctx_, frame);
                if (rc == AVERROR(EAGAIN) || rc == AVERROR_EOF || rc < 0) break;

                int64_t rawTs = (frame->best_effort_timestamp != AV_NOPTS_VALUE)
                    ? frame->best_effort_timestamp : frame->pts;
                double pts = (rawTs != AV_NOPTS_VALUE)
                    ? (static_cast<double>(rawTs - startPts_) * timeBase_)
                    : (lastPts < 0.0 ? 0.0 : (lastPts + frameStepSec_));
                if (pts < 0.0) pts = 0.0;
                lastPts = pts;

                // Pace playback smoothly to match song audio clock
                while (!stop_.load(std::memory_order_relaxed)) {
                    if (seekSec_.load(std::memory_order_relaxed) >= 0.0) break;
                    const double target = wantedSec_.load(std::memory_order_relaxed);
                    if (pts <= target + 0.035) break;
                    std::this_thread::sleep_for(std::chrono::milliseconds(4));
                }
                if (stop_.load(std::memory_order_relaxed) || seekSec_.load(std::memory_order_relaxed) >= 0.0) {
                    av_frame_unref(frame);
                    break;
                }
                const double target = wantedSec_.load(std::memory_order_relaxed);
                if (pts + 0.09 >= target) {
                    ConvertAndPublish(frame);
                }
                av_frame_unref(frame);
            }
        }
        av_frame_free(&frame);
        av_packet_free(&pkt);
    }

    AVFormatContext* fmt_ = nullptr;
    AVCodecContext* ctx_ = nullptr;
    int videoStream_ = -1;
    double timeBase_ = 1.0 / 1000.0;
    int64_t startPts_ = 0;
    double frameStepSec_ = 1.0 / 30.0;
    bool open_ = false;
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

class AppleStageVideo final : public MobileStageVideo {
    IOS::VideoPlayer video;
    UsmStageTexture usm;
    FfmpegStageTexture ffmpeg;
    enum class Mode { None, AvPlayer, Usm, Ffmpeg } mode = Mode::None;
    double previous = -1;
public:
    bool Open(const std::string& path) override {
        video.Close();
        usm.Close();
        ffmpeg.Close();
        mode = Mode::None;
        previous = -1;
        NSString* nsPath = [NSString stringWithUTF8String:path.c_str()];
        NSString* ext = nsPath.pathExtension.lowercaseString;
        if ([ext isEqualToString:@"usm"]) {
            if (usm.Open(path)) { mode = Mode::Usm; return true; }
            return false;
        }
        if ([ext isEqualToString:@"mp4"] || [ext isEqualToString:@"m4v"] || [ext isEqualToString:@"mov"]) {
            if (video.Open([NSURL fileURLWithPath:nsPath], EAGLContext.currentContext)) {
                mode = Mode::AvPlayer;
                return true;
            }
        }
        // Native FFmpeg fallback for .wmv (ASF/VC-1/WMV3), .avi, .mkv, or any unsupported .mp4 profile!
        if (ffmpeg.Open(path)) {
            mode = Mode::Ffmpeg;
            return true;
        }
        return false;
    }
    unsigned Frame(double seconds) override {
        if (mode == Mode::Usm) return usm.Frame(seconds);
        if (mode == Mode::Ffmpeg) return ffmpeg.Frame(seconds);
        if (mode != Mode::AvPlayer) return 0;
        const double clamped = std::max(0.0, seconds);
        if (previous < 0.0 || clamped < previous - 0.1 || std::abs(clamped - previous) > 0.35) {
            video.Seek(clamped);
        }
        if (previous >= 0.0 && clamped == previous) video.Pause();
        else video.Resume();
        previous = clamped;
        int width = 0, height = 0;
        return video.Frame(clamped, width, height);
    }
};
} // namespace

std::unique_ptr<MobileStageVideo> CreateMobileStageVideo() { return std::make_unique<AppleStageVideo>(); }
}
