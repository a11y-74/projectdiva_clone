#include "Video.h"
#include "VideoQuad.h"
#include "MobileStageVideo.h"
#include "UsmStageTexture.h"
#include "UsmDemux.h"
#include <SDL2/SDL.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>

#if defined(COMFY_LINUX_HAS_FFMPEG)
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libavutil/avutil.h>
}
#endif

namespace fs = std::filesystem;
namespace Comfy::LinuxVideo {
namespace {
// USM demuxing writes both a .partial and a completed file. Keep each
// process's files private even if multiple games share the same assets.
struct Cache {
    fs::path directory;
    Cache() {
        std::error_code ec;
        auto temp = fs::temp_directory_path(ec);
        if (ec) return;
        auto pattern = (temp / "pdft-XXXXXX").string();
        if (mkdtemp(pattern.data())) directory = pattern;
    }
    ~Cache() {
        std::error_code ec;
        if (!directory.empty()) fs::remove_all(directory, ec);
    }
};

std::string cacheDir() {
    static Cache cache;
    return cache.directory.string();
}

std::string cachePath() {
    static std::atomic<unsigned> next{0};
    const auto dir = cacheDir();
    if (dir.empty()) return {};
    return (fs::path(dir) / (std::to_string(next++) + ".ivf")).string();
}

std::string usmPath(const std::string& input) {
    if (input.empty()) return {};
    fs::path path(input);
    if (SDL_strcasecmp(path.extension().c_str(), ".usm") == 0) return input;
    std::error_code ec;
    for (auto ext : {".usm", ".USM"})
        if (fs::is_regular_file(path.replace_extension(ext), ec)) return path.string();
    return {};
}

class UsmVideoPlayer final : public Player {
public:
    explicit UsmVideoPlayer(std::unique_ptr<IOS::UsmPlayer> inner) : inner_(std::move(inner)) {}
    void Seek(double seconds) override { inner_->Seek(seconds); }
    void Pause() override { inner_->Pause(); }
    void Resume() override { inner_->Resume(); }
    bool Frame(double seconds) override { return inner_->Frame(seconds); }
    void Draw(int sw, int sh, int mode) override { inner_->Draw(sw, sh, mode); }
    bool Ready() const override { return inner_->Ready(); }
    bool Failed() const override { return inner_->Failed(); }
    std::string Error() const override { return inner_->Error(); }
private:
    std::unique_ptr<IOS::UsmPlayer> inner_;
};

#if defined(COMFY_LINUX_HAS_FFMPEG)
class FfmpegLinuxDecoder {
public:
    ~FfmpegLinuxDecoder() { Close(); }

    bool Open(const std::string& path, std::string& outError) {
        Close();
        std::string openPath = path;
        if (PortableDsc::IsUsmVideoPath(path)) {
            std::string prepared, usmErr;
            if (!PortableDsc::PrepareUsmVideoFile(path, cacheDir(), prepared, usmErr)) {
                outError = usmErr.empty() ? "USM demux failed" : usmErr;
                return false;
            }
            openPath = std::move(prepared);
        }
        fmt_ = avformat_alloc_context();
        if (!fmt_) { outError = "avformat_alloc_context failed"; Close(); return false; }
        fmt_->probesize = 512 * 1024;
        fmt_->max_analyze_duration = 1000000;
        if (avformat_open_input(&fmt_, openPath.c_str(), nullptr, nullptr) < 0 || !fmt_) {
            outError = "FFmpeg cannot open video";
            Close(); return false;
        }
        if (avformat_find_stream_info(fmt_, nullptr) < 0) {
            outError = "FFmpeg stream info failed";
            Close(); return false;
        }
        videoStream_ = av_find_best_stream(fmt_, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        if (videoStream_ < 0 || videoStream_ >= static_cast<int>(fmt_->nb_streams)) {
            outError = "No video stream found";
            Close(); return false;
        }
        AVStream* st = fmt_->streams[videoStream_];
        const AVCodec* codec = avcodec_find_decoder(st->codecpar->codec_id);
        if (!codec) { outError = "FFmpeg decoder missing"; Close(); return false; }
        ctx_ = avcodec_alloc_context3(codec);
        if (!ctx_ || avcodec_parameters_to_context(ctx_, st->codecpar) < 0) {
            outError = "FFmpeg codec params failed";
            Close(); return false;
        }
        ctx_->thread_count = 3;
        ctx_->thread_type = FF_THREAD_FRAME | FF_THREAD_SLICE;
        if (avcodec_open2(ctx_, codec, nullptr) < 0) {
            outError = "avcodec_open2 failed";
            Close(); return false;
        }
        timeBase_ = av_q2d(st->time_base);
        if (timeBase_ <= 0.0) timeBase_ = 1.0 / 1000.0;
        startPts_ = (st->start_time != AV_NOPTS_VALUE) ? st->start_time : 0;
        const double fps = av_q2d(st->avg_frame_rate);
        frameStepSec_ = (fps > 1.0 && fps < 240.0) ? (1.0 / fps) : (1.0 / 30.0);

        GLint prevActive = GL_TEXTURE0, prevTex = 0;
        glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActive);
        glActiveTexture(GL_TEXTURE0);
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
        glActiveTexture(static_cast<GLenum>(prevActive));

        stop_.store(false, std::memory_order_relaxed);
        playing_.store(true, std::memory_order_relaxed);
        wantedSec_.store(0.0, std::memory_order_relaxed);
        seekSec_.store(-1.0, std::memory_order_relaxed);
        worker_ = std::thread(&FfmpegLinuxDecoder::DecodeLoop, this);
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
        hasUploadedOnce_ = false;
        previous_ = -1.0;
        std::lock_guard<std::mutex> lock(mutex_);
        hasFrame_ = false;
        pendingRgba_.clear();
    }

    void Seek(double seconds) {
        const double clamped = std::max(0.0, seconds);
        seekSec_.store(clamped, std::memory_order_relaxed);
        wantedSec_.store(clamped, std::memory_order_relaxed);
        previous_ = -1.0;
    }

    void SetPlaying(bool play) { playing_.store(play, std::memory_order_relaxed); }

    GLuint Frame(double seconds, int& outW, int& outH) {
        if (!open_ || !tex_) return 0;
        const double clamped = std::max(0.0, seconds);
        if (previous_ >= 0.0 && (clamped < previous_ - 0.1 || std::abs(clamped - previous_) > 0.6))
            seekSec_.store(clamped, std::memory_order_relaxed);
        wantedSec_.store(clamped, std::memory_order_relaxed);
        previous_ = clamped;

        std::vector<unsigned char> uploadBuf;
        int w = 0, h = 0;
        {
            std::unique_lock<std::mutex> lock(mutex_, std::try_to_lock);
            if (lock.owns_lock() && hasFrame_ && pendingW_ > 0 && pendingH_ > 0) {
                uploadBuf.swap(pendingRgba_);
                w = pendingW_;
                h = pendingH_;
                hasFrame_ = false;
                hasUploadedOnce_ = true;
            }
        }
        if (!uploadBuf.empty()) {
            GLint prevActive = GL_TEXTURE0, prevTex = 0, prevRowLen = 0, prevAlign = 4;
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
        outW = texW_;
        outH = texH_;
        return hasUploadedOnce_ ? tex_ : 0;
    }

    bool Ready() const { return hasUploadedOnce_; }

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
        const bool isYuv444 = (fmt == AV_PIX_FMT_YUV444P || fmt == AV_PIX_FMT_YUVJ444P);
        if (!isYuv420 && !isNv12 && !isYuv422 && !isYuv444) return;

        const int w = frame->width;
        const int h = frame->height;
        scratchRgba_.resize(static_cast<size_t>(w) * h * 4);
        const unsigned char* pY = frame->data[0];
        const unsigned char* pU = frame->data[1];
        const unsigned char* pV = frame->data[2];
        const int sY = frame->linesize[0], sU = frame->linesize[1], sV = frame->linesize[2];
        const bool fullRange = (fmt == AV_PIX_FMT_YUVJ420P || fmt == AV_PIX_FMT_YUVJ422P ||
                                fmt == AV_PIX_FMT_YUVJ444P || frame->color_range == AVCOL_RANGE_JPEG);
        const bool bt709 = (frame->colorspace == AVCOL_SPC_BT709) ||
                           (frame->colorspace == AVCOL_SPC_UNSPECIFIED && (w >= 1280 || h >= 720));
        const int yOff = fullRange ? 0 : 16;
        const int cY  = fullRange ? 256 : 298;
        const int cRV = bt709 ? (fullRange ? 403 : 459) : (fullRange ? 359 : 409);
        const int cGU = bt709 ? (fullRange ?  48 :  55) : (fullRange ?  88 : 100);
        const int cGV = bt709 ? (fullRange ? 120 : 136) : (fullRange ? 183 : 208);
        const int cBU = bt709 ? (fullRange ? 475 : 541) : (fullRange ? 454 : 516);

        for (int y = 0; y < h; ++y) {
            const unsigned char* rowY = pY + y * sY;
            const int cy = isYuv420 || isNv12 ? (y >> 1) : y;
            const unsigned char* rowU = pU + cy * sU;
            const unsigned char* rowV = isNv12 ? nullptr : (pV + cy * sV);
            unsigned char* out = scratchRgba_.data() + static_cast<size_t>(y) * w * 4;
            for (int x = 0; x < w; ++x) {
                const int cx = isYuv444 ? x : (x >> 1);
                const int c = cY * (static_cast<int>(rowY[x]) - yOff);
                const int d = static_cast<int>(isNv12 ? rowU[cx * 2] : rowU[cx]) - 128;
                const int e = static_cast<int>(isNv12 ? rowU[cx * 2 + 1] : rowV[cx]) - 128;
                out[x * 4 + 0] = ClampByte((c + cRV * e + 128) >> 8);
                out[x * 4 + 1] = ClampByte((c - cGU * d - cGV * e + 128) >> 8);
                out[x * 4 + 2] = ClampByte((c + cBU * d + 128) >> 8);
                out[x * 4 + 3] = 255;
            }
        }
        std::lock_guard<std::mutex> lock(mutex_);
        pendingRgba_.swap(scratchRgba_);
        pendingW_ = w;
        pendingH_ = h;
        hasFrame_ = true;
    }

    void DecodeLoop() {
        AVPacket* pkt = av_packet_alloc();
        AVFrame* frame = av_frame_alloc();
        if (!pkt || !frame) {
            if (pkt) av_packet_free(&pkt);
            if (frame) av_frame_free(&frame);
            return;
        }
        double lastPtsSec = -1.0;
        bool atEof = false;
        while (!stop_.load(std::memory_order_relaxed)) {
            const double reqSeek = seekSec_.exchange(-1.0, std::memory_order_relaxed);
            if (reqSeek >= 0.0) {
                const int64_t ts = startPts_ + static_cast<int64_t>(reqSeek / timeBase_);
                av_seek_frame(fmt_, videoStream_, ts, AVSEEK_FLAG_BACKWARD);
                avcodec_flush_buffers(ctx_);
                lastPtsSec = -1.0;
                atEof = false;
            }
            const double wanted = wantedSec_.load(std::memory_order_relaxed);
            if (atEof || (!playing_.load(std::memory_order_relaxed) && lastPtsSec >= 0.0) ||
                (lastPtsSec >= 0.0 && lastPtsSec > wanted + 0.02)) {
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
                continue;
            }
            const int ret = av_read_frame(fmt_, pkt);
            if (ret < 0) {
                atEof = true;
                std::this_thread::sleep_for(std::chrono::milliseconds(8));
                continue;
            }
            if (pkt->stream_index != videoStream_) {
                av_packet_unref(pkt);
                continue;
            }
            if (avcodec_send_packet(ctx_, pkt) == 0) {
                while (avcodec_receive_frame(ctx_, frame) == 0) {
                    const int64_t bestPts = (frame->best_effort_timestamp != AV_NOPTS_VALUE)
                        ? frame->best_effort_timestamp : frame->pts;
                    double ptsSec = (bestPts != AV_NOPTS_VALUE)
                        ? std::max(0.0, static_cast<double>(bestPts - startPts_) * timeBase_)
                        : (lastPtsSec >= 0.0 ? lastPtsSec + frameStepSec_ : 0.0);
                    lastPtsSec = ptsSec;
                    if (ptsSec + 0.08 < wanted && seekSec_.load(std::memory_order_relaxed) < 0.0)
                        continue;
                    ConvertAndPublish(frame);
                }
            }
            av_packet_unref(pkt);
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
    GLuint tex_ = 0;
    int texW_ = 0, texH_ = 0;
    bool open_ = false;
    bool hasUploadedOnce_ = false;
    double previous_ = -1.0;
    std::atomic<bool> stop_{false};
    std::atomic<bool> playing_{false};
    std::atomic<double> wantedSec_{0.0};
    std::atomic<double> seekSec_{-1.0};
    std::thread worker_;
    std::mutex mutex_;
    std::vector<unsigned char> scratchRgba_, pendingRgba_;
    int pendingW_ = 0, pendingH_ = 0;
    bool hasFrame_ = false;
};

class FfmpegVideoPlayer final : public Player {
public:
    explicit FfmpegVideoPlayer(std::unique_ptr<FfmpegLinuxDecoder> dec) : dec_(std::move(dec)) {}
    void Seek(double seconds) override { dec_->Seek(seconds); }
    void Pause() override { paused_ = true; dec_->SetPlaying(false); }
    void Resume() override { paused_ = false; dec_->SetPlaying(true); }
    bool Frame(double seconds) override {
        if (paused_) return curTex_ != 0;
        const GLuint t = dec_->Frame(seconds, vw_, vh_);
        if (t) curTex_ = t;
        return curTex_ != 0;
    }
    void Draw(int sw, int sh, int mode) override {
        if (curTex_ && vw_ > 0 && vh_ > 0)
            quad_.Draw(curTex_, vw_, vh_, sw, sh, mode);
    }
    bool Ready() const override { return dec_->Ready(); }
    bool Failed() const override { return false; }
    std::string Error() const override { return {}; }
private:
    std::unique_ptr<FfmpegLinuxDecoder> dec_;
    IOS::VideoQuad quad_;
    GLuint curTex_ = 0;
    int vw_ = 0, vh_ = 0;
    bool paused_ = true;
};
#endif
}

std::unique_ptr<Player> open(const std::string& path) {
    if (path.empty()) return {};
    // 1. Try direct VP9/VP8 USM via libvpx when the file is (or has a sibling) .usm
    const auto usm = usmPath(path);
    if (!usm.empty()) {
        const auto cache = cachePath();
        std::string error;
        auto player = std::make_unique<IOS::UsmPlayer>();
        if (!cache.empty() && player->Open(usm, cache, error))
            return std::make_unique<UsmVideoPlayer>(std::move(player));
        SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO, "Direct libvpx USM failed for %s: %s",
                    usm.c_str(), cache.empty() ? "cannot create cache" : error.c_str());
    }
#if defined(COMFY_LINUX_HAS_FFMPEG)
    // 2. Decode .mp4 / .wmv / .asf / .webm / non-IVF .usm via FFmpeg
    std::error_code ec;
    if (fs::is_regular_file(path, ec)) {
        auto dec = std::make_unique<FfmpegLinuxDecoder>();
        std::string ffErr;
        if (dec->Open(path, ffErr))
            return std::make_unique<FfmpegVideoPlayer>(std::move(dec));
        SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO, "FFmpeg open failed for %s: %s", path.c_str(), ffErr.c_str());
    }
#endif
    return {};
}
}

namespace Comfy::Diva3D {
class LinuxStageVideo final : public MobileStageVideo {
    UsmStageTexture usm_;
    bool useUsm_ = false;
#if defined(COMFY_LINUX_HAS_FFMPEG)
    LinuxVideo::FfmpegLinuxDecoder ff_;
    bool useFf_ = false;
#endif
public:
    bool Open(const std::string& path) override {
        useUsm_ = false;
#if defined(COMFY_LINUX_HAS_FFMPEG)
        useFf_ = false;
#endif
        const auto source = LinuxVideo::usmPath(path);
        if (!source.empty()) {
            const auto cache = LinuxVideo::cachePath();
            if (!cache.empty() && usm_.Open(source, cache)) {
                useUsm_ = true;
                return true;
            }
        }
#if defined(COMFY_LINUX_HAS_FFMPEG)
        std::string err;
        if (ff_.Open(path, err)) {
            useFf_ = true;
            return true;
        }
#endif
        return false;
    }
    unsigned Frame(double seconds) override {
        if (useUsm_) return usm_.Frame(seconds);
#if defined(COMFY_LINUX_HAS_FFMPEG)
        if (useFf_) {
            int w = 0, h = 0;
            return ff_.Frame(seconds, w, h);
        }
#endif
        return 0;
    }
};
std::unique_ptr<MobileStageVideo> CreateMobileStageVideo() {
    return std::make_unique<LinuxStageVideo>();
}
}
