#import <UIKit/UIKit.h>
#import <OpenGLES/EAGL.h>
@interface EAGLView : UIView
@property(nonatomic, readonly) int framebufferWidth;
@property(nonatomic, readonly) int framebufferHeight;
@property(nonatomic, readonly) EAGLContext* context;
- (BOOL)makeCurrent;
- (BOOL)resizeDrawable;
- (void)bindFramebuffer;
- (void)presentFrame;
- (void)finishGL;
@end
