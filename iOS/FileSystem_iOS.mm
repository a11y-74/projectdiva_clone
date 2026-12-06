#import <Foundation/Foundation.h>
#include "FileSystem_iOS.h"
#include <cstring>
namespace Comfy::IOS {
std::string DocumentsPath() {
    NSURL* url = [[[NSFileManager defaultManager] URLsForDirectory:NSDocumentDirectory
        inDomains:NSUserDomainMask] firstObject];
    return url ? url.fileSystemRepresentation : "";
}
std::string BundledPath(const char* relative) {
    if (!relative || relative[0] == '/' || strstr(relative, "..")) return "";
    NSString* path = [[[NSBundle mainBundle] resourcePath]
        stringByAppendingPathComponent:[NSString stringWithUTF8String:relative]];
    return path ? path.fileSystemRepresentation : "";
}
bool PrepareDocuments() {
    NSString* root = [NSString stringWithUTF8String:DocumentsPath().c_str()];
    if (!root.length) return false;
    NSFileManager* fm = [NSFileManager defaultManager];
    for (NSString* folder in @[@"mods", @"songs", @"config"]) {
        NSError* error = nil;
        if (![fm createDirectoryAtPath:[root stringByAppendingPathComponent:folder]
            withIntermediateDirectories:YES attributes:nil error:&error]) return false;
    }
    NSString* readme = [root stringByAppendingPathComponent:@"README_MODS.txt"];
    if (![fm fileExistsAtPath:readme]) {
        NSString* contents = @"ProjectDiva files\nmods/<name>/rom/ - extracted mod packs with pv_db.txt\nsongs/ - additional user files\nconfig/pv_aspect_fit.txt - write 1 for PV Aspect Fit; default is Aspect Fill\n";
        return [contents writeToFile:readme atomically:YES encoding:NSUTF8StringEncoding error:nil];
    }
    return true;
}
}
