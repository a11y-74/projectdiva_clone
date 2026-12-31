#include "VideoQuad.h"
#include <algorithm>
namespace Comfy::IOS {
namespace {
GLuint Shader(GLenum type, const char* text) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &text, nullptr);
    glCompileShader(shader);
    GLint good = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &good);
    if (!good) { glDeleteShader(shader); return 0; }
    return shader;
}
}
VideoQuad::~VideoQuad() {
    if (buffer_) glDeleteBuffers(1, &buffer_);
    if (vao_) glDeleteVertexArrays(1, &vao_);
    if (program_) glDeleteProgram(program_);
}
void VideoQuad::Draw(GLuint texture, int vw, int vh, int sw, int sh, int mode) {
    if (!texture || vw <= 0 || vh <= 0 || sw <= 0 || sh <= 0) return;
    if (!program_) {
        GLuint v = Shader(GL_VERTEX_SHADER, R"(#version 300 es
            layout(location=0) in vec4 vertex;
            out vec2 uv;
            void main() { gl_Position=vec4(vertex.xy,0.,1.); uv=vertex.zw; })");
        GLuint f = Shader(GL_FRAGMENT_SHADER, R"(#version 300 es
            precision highp float;
            in vec2 uv;
            uniform sampler2D frameTex;
            out vec4 color;
            void main() { color=texture(frameTex,uv); })");
        if (!v || !f) { if (v) glDeleteShader(v); if (f) glDeleteShader(f); return; }
        program_ = glCreateProgram();
        glAttachShader(program_, v); glAttachShader(program_, f); glLinkProgram(program_);
        glDeleteShader(v); glDeleteShader(f);
        GLint good = 0; glGetProgramiv(program_, GL_LINK_STATUS, &good);
        if (!good) { glDeleteProgram(program_); program_ = 0; return; }
        glGenVertexArrays(1, &vao_);
        glGenBuffers(1, &buffer_);
        glBindVertexArray(vao_);
        glBindBuffer(GL_ARRAY_BUFFER, buffer_);
        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(float), nullptr);
    }
    const float videoAspect = float(vw) / vh;
    const float screenAspect = float(sw) / sh;
    const float x = mode == 2 ? 1.0f : mode == 1 ? std::max(1.0f, videoAspect / screenAspect)
                         : std::min(1.0f, videoAspect / screenAspect);
    const float y = mode == 2 ? 1.0f : mode == 1 ? std::max(1.0f, screenAspect / videoAspect)
                         : std::min(1.0f, screenAspect / videoAspect);
    // The PV is centred exactly like the 1920x1080 chart stage it sits behind,
    // so notes stay over the video on a 4:3 display.
    const float verts[] = {
        -x,-y,0,1,  x,-y,1,1, -x,y,0,0,
         x,-y,1,1,  x, y,1,0, -x,y,0,0
    };
    glViewport(0, 0, sw, sh);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glUseProgram(program_);
    glActiveTexture(GL_TEXTURE0); glBindTexture(GL_TEXTURE_2D, texture);
    glUniform1i(glGetUniformLocation(program_, "frameTex"), 0);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, buffer_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    glBindVertexArray(0);
    glUseProgram(0);
}
}
