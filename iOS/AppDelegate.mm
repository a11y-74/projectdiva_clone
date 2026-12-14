#import "AppDelegate.h"
#import "GameViewController.h"
#include "FileSystem_iOS.h"
@implementation AppDelegate
- (BOOL)application:(UIApplication*)app didFinishLaunchingWithOptions:(NSDictionary*)options {
    if (!Comfy::IOS::PrepareDocuments()) NSLog(@"Documents initialization failed");
    self.window = [[UIWindow alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.window.rootViewController = [[GameViewController alloc] init];
    [self.window makeKeyAndVisible];
    return YES;
}
- (UIInterfaceOrientationMask)application:(UIApplication*)application supportedInterfaceOrientationsForWindow:(UIWindow*)window {
    return UIInterfaceOrientationMaskLandscape;
}
- (void)applicationWillResignActive:(UIApplication*)app {
    [(GameViewController*)self.window.rootViewController suspendGame];
}
- (void)applicationDidEnterBackground:(UIApplication*)app {
    [(GameViewController*)self.window.rootViewController suspendGame];
}
- (void)applicationDidBecomeActive:(UIApplication*)app {
    [(GameViewController*)self.window.rootViewController restorePausedGame];
}
@end
