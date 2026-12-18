#import "EAGLView.h"
#import <QuartzCore/CAEAGLLayer.h>
#import <OpenGLES/EAGL.h>
#import <OpenGLES/ES3/gl.h>
#include <algorithm>
@implementation EAGLView {
    EAGLContext* _context;
    GLuint _color, _depthStencil, _fbo;
    int _framebufferWidth, _framebufferHeight;
}
+ (Class)layerClass { return [CAEAGLLayer class]; }
- (CGFloat)clampedDrawableScale {
    const CGFloat native = (self.window.screen.nativeScale > 0.0) ? self.window.screen.nativeScale
        : (UIScreen.mainScreen.nativeScale > 0.0 ? UIScreen.mainScreen.nativeScale : UIScreen.mainScreen.scale);
    // Use full native Retina resolution on iPhone & iPad for razor-sharp 2D UI, notes, and 3D PV!
    return native > 0.0 ? native : 1.0;
}
- (instancetype)initWithFrame:(CGRect)frame {
    if ((self = [super initWithFrame:frame])) {
        self.multipleTouchEnabled = YES;
        self.contentScaleFactor = [self clampedDrawableScale];
        CAEAGLLayer* layer = (CAEAGLLayer*)self.layer;
        layer.contentsScale = self.contentScaleFactor;
        layer.opaque = YES;
        layer.drawableProperties = @{kEAGLDrawablePropertyRetainedBacking: @NO,
            kEAGLDrawablePropertyColorFormat: kEAGLColorFormatRGBA8};
        _context = [[EAGLContext alloc] initWithAPI:kEAGLRenderingAPIOpenGLES3];
        if (!_context) NSLog(@"OpenGL ES 3 unavailable");
    }
    return self;
}
- (int)framebufferWidth { return _framebufferWidth; }
- (int)framebufferHeight { return _framebufferHeight; }
- (EAGLContext*)context { return _context; }
- (BOOL)makeCurrent { return _context && [EAGLContext setCurrentContext:_context]; }
- (BOOL)resizeDrawable {
    if (![self makeCurrent]) return NO;
    const CGFloat scale = [self clampedDrawableScale];
    if (scale > 0.0) {
        self.contentScaleFactor = scale;
        self.layer.contentsScale = scale;
    }
    if (_fbo) glDeleteFramebuffers(1, &_fbo);
    if (_color) glDeleteRenderbuffers(1, &_color);
    if (_depthStencil) glDeleteRenderbuffers(1, &_depthStencil);
    _fbo = _color = _depthStencil = 0;
    glGenFramebuffers(1, &_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, _fbo);
    glGenRenderbuffers(1, &_color);
    glBindRenderbuffer(GL_RENDERBUFFER, _color);
    if (![_context renderbufferStorage:GL_RENDERBUFFER fromDrawable:(CAEAGLLayer*)self.layer]) return NO;
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_WIDTH, &_framebufferWidth);
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_HEIGHT, &_framebufferHeight);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, _color);
    glGenRenderbuffers(1, &_depthStencil);
    glBindRenderbuffer(GL_RENDERBUFFER, _depthStencil);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, _framebufferWidth, _framebufferHeight);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, _depthStencil);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, _depthStencil);
    glViewport(0, 0, _framebufferWidth, _framebufferHeight);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}
- (void)layoutSubviews {
    [super layoutSubviews];
    if (UIApplication.sharedApplication.applicationState != UIApplicationStateBackground)
        [self resizeDrawable];
}
- (void)presentFrame {
    if (![self makeCurrent]) return;
    // Discard Retina depth/stencil renderbuffer on Apple TBDR GPU before present (saves ~16-22 MB/frame DRAM store!)
    const GLenum discards[] = { GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT };
    glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, discards);
    glBindRenderbuffer(GL_RENDERBUFFER, _color);
    [_context presentRenderbuffer:GL_RENDERBUFFER];
}
- (void)bindFramebuffer {
    if (![self makeCurrent]) return;
    glBindFramebuffer(GL_FRAMEBUFFER, _fbo);
    glViewport(0, 0, _framebufferWidth, _framebufferHeight);
}
- (void)finishGL { if ([self makeCurrent]) glFinish(); }
- (void)dealloc {
    if ([self makeCurrent]) {
        if (_fbo) glDeleteFramebuffers(1, &_fbo);
        if (_color) glDeleteRenderbuffers(1, &_color);
        if (_depthStencil) glDeleteRenderbuffers(1, &_depthStencil);
        [EAGLContext setCurrentContext:nil];
    }
}
@end
