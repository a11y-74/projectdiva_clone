#include "VideoPlayer.h"
#import <OpenGLES/EAGL.h>
#include <algorithm>
namespace Comfy::IOS {
VideoPlayer::~VideoPlayer() { Close(); }
void VideoPlayer::Close() {
    Pause();
    [reader_ cancelReading];
    reader_ = nil; output_ = nil;
    if (decoder_) { VTDecompressionSessionWaitForAsynchronousFrames(decoder_);
                    VTDecompressionSessionInvalidate(decoder_); CFRelease(decoder_); decoder_ = nullptr; }
    if (texture_) { CFRelease(texture_); texture_ = nullptr; }
    if (decoded_) { CFRelease(decoded_); decoded_ = nullptr; }
    if (cache_) { CFRelease(cache_); cache_ = nullptr; }
    if (format_) { CFRelease(format_); format_ = nullptr; }
    if (pending_) { CFRelease(pending_); pending_ = nullptr; }
}
bool VideoPlayer::Open(NSURL* url, EAGLContext* context) {
    Close();
    url_ = url;
    [EAGLContext setCurrentContext:context];
    if (!url || !context ||
        CVOpenGLESTextureCacheCreate(kCFAllocatorDefault, nullptr, context, nullptr, &cache_) != kCVReturnSuccess)
        return false;
    AVURLAsset* asset = [AVURLAsset URLAssetWithURL:url options:nil];
    AVAssetTrack* track = [[asset tracksWithMediaType:AVMediaTypeVideo] firstObject];
    if (!track) return false;
    format_ = (__bridge_retained CMFormatDescriptionRef)[[track formatDescriptions] firstObject];
    if (!format_) return false;
    NSDictionary* attrs = @{(id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA),
        (id)kCVPixelBufferOpenGLESCompatibilityKey: @YES};
    VTDecompressionOutputCallbackRecord callback = {DidDecode, this};
    if (VTDecompressionSessionCreate(kCFAllocatorDefault, format_, nullptr,
          (__bridge CFDictionaryRef)attrs, &callback, &decoder_) != noErr) return false;
    Seek(0);
    return reader_ != nil;
}
void VideoPlayer::Pause() { paused_ = true; }
void VideoPlayer::Resume() { if (reader_) paused_ = false; }
void VideoPlayer::Seek(double seconds) {
    [reader_ cancelReading]; reader_ = nil; output_ = nil;
    if (pending_) { CFRelease(pending_); pending_ = nullptr; }
    if (decoded_) { CFRelease(decoded_); decoded_ = nullptr; }
    if (texture_) { CFRelease(texture_); texture_ = nullptr; }
    if (!url_ || !decoder_) return;
    AVURLAsset* asset = [AVURLAsset URLAssetWithURL:url_ options:nil];
    AVAssetTrack* track = [[asset tracksWithMediaType:AVMediaTypeVideo] firstObject];
    if (!track) return;
    NSError* error = nil;
    reader_ = [[AVAssetReader alloc] initWithAsset:asset error:&error];
    output_ = [[AVAssetReaderTrackOutput alloc] initWithTrack:track outputSettings:nil];
    if (!reader_ || ![reader_ canAddOutput:output_]) { reader_ = nil; return; }
    [reader_ addOutput:output_];
    const CMTime start = CMTimeMakeWithSeconds(std::max(0.0, seconds), 600);
    const CMTime duration = CMTIME_IS_NUMERIC(asset.duration) && CMTimeCompare(asset.duration, start) > 0
        ? CMTimeSubtract(asset.duration, start) : kCMTimePositiveInfinity;
    reader_.timeRange = CMTimeRangeMake(start, duration);
    if (![reader_ startReading]) reader_ = nil;
    paused_ = true;
}
void VideoPlayer::DidDecode(void* opaque, void*, OSStatus status, VTDecodeInfoFlags,
                            CVImageBufferRef image, CMTime, CMTime) {
    auto* self = static_cast<VideoPlayer*>(opaque);
    if (status == noErr && image) {
        if (self->decoded_) CFRelease(self->decoded_);
        self->decoded_ = (CVPixelBufferRef)CFRetain(image);
    }
}
GLuint VideoPlayer::Frame(double seconds, int& width, int& height) {
    if (paused_ || !reader_ || !cache_) return texture_ ? CVOpenGLESTextureGetName(texture_) : 0;
    // Bounded work per display frame; compressed samples are decoded by VideoToolbox.
    for (int i = 0; i < 4; ++i) {
        CMSampleBufferRef sample = pending_ ? pending_ : [output_ copyNextSampleBuffer];
        pending_ = nullptr;
        if (!sample) break;
        const double pts = CMTimeGetSeconds(CMSampleBufferGetPresentationTimeStamp(sample));
        if (pts > seconds + 0.02) { pending_ = sample; break; }
        VTDecompressionSessionDecodeFrame(decoder_, sample, 0, nullptr, nullptr);
        VTDecompressionSessionWaitForAsynchronousFrames(decoder_);
        CFRelease(sample);
    }
    if (decoded_) {
        if (texture_) { CFRelease(texture_); texture_ = nullptr; }
        width = (int)CVPixelBufferGetWidth(decoded_);
        height = (int)CVPixelBufferGetHeight(decoded_);
        CVOpenGLESTextureCacheCreateTextureFromImage(kCFAllocatorDefault, cache_, decoded_,
            nullptr, GL_TEXTURE_2D, GL_RGBA, width, height, GL_BGRA_EXT, GL_UNSIGNED_BYTE, 0, &texture_);
        CFRelease(decoded_); decoded_ = nullptr;
    }
    return texture_ ? CVOpenGLESTextureGetName(texture_) : 0;
}
}
