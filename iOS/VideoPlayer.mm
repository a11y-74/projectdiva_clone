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
    nextDriftCheck_ = 0.0;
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
    return player_ != nil;
}
void VideoPlayer::Pause() { paused_ = true; [player_ pause]; }
void VideoPlayer::Resume() { if (player_) { paused_ = false; [player_ play]; } }
void VideoPlayer::Seek(double seconds) {
    if (!player_) return;
    if (texture_) { CFRelease(texture_); texture_ = nullptr; }
    [player_ seekToTime:CMTimeMakeWithSeconds(std::max(0.0, seconds), 600)
      toleranceBefore:kCMTimeZero toleranceAfter:kCMTimeZero];
    nextDriftCheck_ = std::max(0.0, seconds) + 5.0;
}
GLuint VideoPlayer::Frame(double seconds, int& width, int& height) {
    if (!output_ || !cache_) return 0;
    // Repeated exact seeks on the display-link thread stall hardware decode.
    // Keep audio as the clock and let the video drop late frames.
    if (!paused_ && seconds >= nextDriftCheck_) {
        const double movieTime = CMTimeGetSeconds(player_.currentTime);
        if (std::isfinite(movieTime) && std::abs(movieTime - seconds) > 0.9)
            Seek(seconds);
        nextDriftCheck_ = seconds + 5.0;
    }
    CMTime itemTime = [output_ itemTimeForHostTime:CACurrentMediaTime()];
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
        if (texture_) CFRelease(texture_);
        texture_ = next;
        width = w; height = h;
    }
    return texture_ ? CVOpenGLESTextureGetName(texture_) : 0;
}
}
