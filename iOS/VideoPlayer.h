#pragma once
#import <AVFoundation/AVFoundation.h>
#import <CoreVideo/CoreVideo.h>
#import <OpenGLES/EAGL.h>
#import <OpenGLES/ES3/gl.h>
#import <OpenGLES/ES2/glext.h>
namespace Comfy::IOS {
// AVPlayer decodes on its own threads; Frame only obtains an already decoded
// pixel buffer. Chart/audio remain authoritative over the movie's clock.
class VideoPlayer {
public:
    ~VideoPlayer();
    bool Open(NSURL* url, EAGLContext* context);
    void Pause();
    void Resume();
    void Seek(double seconds);
    GLuint Frame(double seconds, int& width, int& height);
    void Close();
private:
    AVPlayer* player_ = nil;
    AVPlayerItemVideoOutput* output_ = nil;
    CVOpenGLESTextureCacheRef cache_ = nullptr;
    CVOpenGLESTextureRef texture_ = nullptr;
    bool paused_ = true;
    double nextDriftCheck_ = 0.0;
};
}
