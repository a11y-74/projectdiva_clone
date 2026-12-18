#include "VideoPlayer.h"
#import <QuartzCore/QuartzCore.h>
#include <algorithm>
#include <cmath>
namespace Comfy::IOS {
VideoPlayer::~VideoPlayer() { Close(); }
void VideoPlayer::Close() {
    Pause();
    [player_.currentItem removeOutput:output_];
    [player_ replaceCurrentItemWithPlayerItem:nil];
    player_ = nil; output_ = nil;
    if (texture_) { CFRelease(texture_); texture_ = nullptr; }
    if (cache_) { CFRelease(cache_); cache_ = nullptr; }
    seeking_->store(false, std::memory_order_relaxed);
    currentRate_ = 1.0f;
    lastSyncHostTime_ = 0.0;
}
bool VideoPlayer::Open(NSURL* url, EAGLContext* context) {
    Close();
    if (!url || !context) return false;
    [EAGLContext setCurrentContext:context];
    if (CVOpenGLESTextureCacheCreate(kCFAllocatorDefault, nullptr, context,
                                     nullptr, &cache_) != kCVReturnSuccess) return false;
    AVURLAsset* asset = [AVURLAsset URLAssetWithURL:url options:nil];
    if (![asset tracksWithMediaType:AVMediaTypeVideo].count) { Close(); return false; }
    NSDictionary* attrs = @{
        (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA),
        (id)kCVPixelBufferOpenGLESCompatibilityKey: @YES
    };
    output_ = [[AVPlayerItemVideoOutput alloc] initWithPixelBufferAttributes:attrs];
    AVPlayerItem* item = [AVPlayerItem playerItemWithAsset:asset];
    [item addOutput:output_];
    player_ = [AVPlayer playerWithPlayerItem:item];
    player_.muted = YES;
    player_.automaticallyWaitsToMinimizeStalling = NO;
    paused_ = true;
    seeking_->store(false, std::memory_order_relaxed);
    currentRate_ = 1.0f;
    lastSyncHostTime_ = 0.0;
    return player_ != nil;
}
void VideoPlayer::Pause() {
    paused_ = true;
    currentRate_ = 1.0f;
    [player_ pause];
}
void VideoPlayer::Resume() {
    if (player_) {
        paused_ = false;
        currentRate_ = 1.0f;
        player_.rate = 1.0f;
        lastSyncHostTime_ = 0.0;
    }
}
void VideoPlayer::Seek(double seconds) {
    if (!player_) return;
    const double clamped = std::max(0.0, seconds);
    seeking_->store(true, std::memory_order_relaxed);
    currentRate_ = 1.0f;
    lastSyncHostTime_ = CACurrentMediaTime();
    if (texture_) { CFRelease(texture_); texture_ = nullptr; }
    auto seekingFlag = seeking_;
    __weak AVPlayer* weakPlayer = player_;
    const bool pausedAtSeek = paused_;
    [player_ seekToTime:CMTimeMakeWithSeconds(clamped, 600)
        toleranceBefore:kCMTimeZero
         toleranceAfter:kCMTimeZero
      completionHandler:^(BOOL) {
          seekingFlag->store(false, std::memory_order_relaxed);
          AVPlayer* strongPlayer = weakPlayer;
          if (strongPlayer && !pausedAtSeek && strongPlayer.rate == 0.0f)
              strongPlayer.rate = 1.0f;
      }];
}
GLuint VideoPlayer::Frame(double seconds, int& width, int& height) {
    if (!output_ || !cache_) return 0;
    const double nowHost = CACurrentMediaTime();
    // Hard PLL sync: AVPlayer runs on host time independently from AudioUnit samples,
    // so MP4 tends to drift ahead of music unless continuously locked to `seconds`.
    if (!paused_ && !seeking_->load(std::memory_order_relaxed) && seconds >= 0.0 && (nowHost - lastSyncHostTime_) >= 0.08) {
        lastSyncHostTime_ = nowHost;
        const double movieTime = CMTimeGetSeconds(player_.currentTime);
        if (std::isfinite(movieTime)) {
            const double drift = seconds - movieTime; // negative => MP4 is ahead of audio
            if (std::abs(drift) > 0.22) {
                Seek(seconds);
            } else if (std::abs(drift) > 0.020) {
                const float targetRate = static_cast<float>(std::clamp(1.0 + drift * 1.5, 0.85, 1.15));
                if (std::abs(targetRate - currentRate_) > 0.005f) {
                    currentRate_ = targetRate;
                    player_.rate = targetRate;
                }
            } else if (std::abs(currentRate_ - 1.0f) > 0.001f) {
                currentRate_ = 1.0f;
                player_.rate = 1.0f;
            }
        }
    }
    CMTime itemTime = [output_ itemTimeForHostTime:nowHost];
    if (![output_ hasNewPixelBufferForItemTime:itemTime])
        return texture_ ? CVOpenGLESTextureGetName(texture_) : 0;
    CVPixelBufferRef pixel = [output_ copyPixelBufferForItemTime:itemTime itemTimeForDisplay:nullptr];
    if (!pixel) return texture_ ? CVOpenGLESTextureGetName(texture_) : 0;
    const int w = static_cast<int>(CVPixelBufferGetWidth(pixel));
    const int h = static_cast<int>(CVPixelBufferGetHeight(pixel));
    CVOpenGLESTextureRef next = nullptr;
    const CVReturn result = CVOpenGLESTextureCacheCreateTextureFromImage(
        kCFAllocatorDefault, cache_, pixel, nullptr, GL_TEXTURE_2D,
        GL_RGBA, w, h, GL_BGRA_EXT, GL_UNSIGNED_BYTE, 0, &next);
    CFRelease(pixel);
    if (result == kCVReturnSuccess && next) {
        if (texture_) {
            CFRelease(texture_);
            CVOpenGLESTextureCacheFlush(cache_, 0);
        }
        texture_ = next;
        width = w; height = h;
        // CoreVideo creates a 1-level NPOT GL_TEXTURE_2D whose default min filter is
        // GL_NEAREST_MIPMAP_LINEAR (texture-incomplete in ES 3.0 unless overridden!).
        // Set LINEAR + CLAMP_TO_EDGE immediately so 3D stage materials sample it cleanly.
        GLint prevTex = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTex);
        glBindTexture(GL_TEXTURE_2D, CVOpenGLESTextureGetName(texture_));
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTex));
    }
    return texture_ ? CVOpenGLESTextureGetName(texture_) : 0;
}
}
