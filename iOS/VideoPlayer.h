#pragma once
#import <CoreVideo/CoreVideo.h>
#import <OpenGLES/ES3/gl.h>
#import <OpenGLES/ES3/glext.h>
#import <OpenGLES/ES2/glext.h>
#import <OpenGLES/EAGL.h>
#import <AVFoundation/AVFoundation.h>
#import <VideoToolbox/VideoToolbox.h>
namespace Comfy::IOS {
// MP4/H.264/HEVC supported by AVAssetReader/VideoToolbox; USM demux is not included.
class VideoPlayer {
public:
    ~VideoPlayer();
    bool Open(NSURL* url, EAGLContext* context);
    void Pause();
    void Resume();
    void Seek(double seconds);
    // Call on GL thread only; returns a texture retained until next Frame/Close.
    GLuint Frame(double seconds, int& width, int& height);
    void Close();
private:
    static void DidDecode(void*, void*, OSStatus, VTDecodeInfoFlags, CVImageBufferRef, CMTime, CMTime);
    AVAssetReader* reader_ = nil;
    AVAssetReaderTrackOutput* output_ = nil;
    VTDecompressionSessionRef decoder_ = nullptr;
    CVOpenGLESTextureCacheRef cache_ = nullptr;
    CVOpenGLESTextureRef texture_ = nullptr;
    CVPixelBufferRef decoded_ = nullptr;
    CMFormatDescriptionRef format_ = nullptr;
    NSURL* url_ = nil;
    CMSampleBufferRef pending_ = nullptr;
    bool paused_ = true;
};
}
