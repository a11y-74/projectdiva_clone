#pragma once
#ifdef __APPLE__
#import <OpenGLES/ES3/gl.h>
#else
#include <GLES3/gl3.h>
#endif
namespace Comfy::IOS {
class VideoQuad {
public:
    ~VideoQuad();
    void Draw(GLuint texture, int videoW, int videoH, int screenW, int screenH, int mode);
private:
    GLuint program_ = 0, vao_ = 0, buffer_ = 0;
};
}
