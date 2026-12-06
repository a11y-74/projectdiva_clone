#pragma once
#import <OpenGLES/ES3/gl.h>
namespace Comfy::IOS {
class VideoQuad {
public:
    ~VideoQuad();
    void Draw(GLuint texture, int videoW, int videoH, int screenW, int screenH, bool fill);
private:
    GLuint program_ = 0, vao_ = 0, buffer_ = 0;
};
}
