#import "GameViewController.h"
#import "EAGLView.h"
#import <AVFoundation/AVFoundation.h>
#import <GameController/GameController.h>
#import <OpenGLES/ES3/gl.h>
#import <mach/mach_time.h>
#include "FileSystem_iOS.h"
#include "GameRuntime.h"
#include "Layout.h"
#include "PortableRenderSession.h"
#include "AudioUnitPlayer.h"
#include "VideoPlayer.h"
#include "VideoQuad.h"
#include "UsmPlayer.h"
#include "MobileStageVideo.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>
#include <zlib.h>

namespace {
struct HeldSongArrow { int direction; double elapsed = 0.0, next = 0.35; };

uint16_t ZipLE16(const uint8_t* p) { return uint16_t(p[0]) | (uint16_t(p[1]) << 8); }
uint32_t ZipLE32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

int ExtractZipArchive(const std::string& zipPath, const std::string& destDir) {
    namespace fs = std::filesystem;
    std::ifstream in(zipPath, std::ios::binary | std::ios::ate);
    if (!in) return -1;
    const size_t fileSize = static_cast<size_t>(in.tellg());
    if (fileSize < 22) return -1;
    // Locate End of Central Directory (EOCD 0x06054b50)
    const size_t searchLen = std::min<size_t>(fileSize, 65557);
    std::vector<uint8_t> tail(searchLen);
    in.seekg(static_cast<std::streamoff>(fileSize - searchLen), std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(tail.data()), static_cast<std::streamsize>(searchLen))) return -1;
    size_t eocdOff = std::string::npos;
    for (size_t i = searchLen - 22; ; --i) {
        if (ZipLE32(tail.data() + i) == 0x06054b50u) { eocdOff = i; break; }
        if (i == 0) break;
    }
    if (eocdOff == std::string::npos) return -1;
    const uint32_t cdSize = ZipLE32(tail.data() + eocdOff + 12);
    const uint32_t cdOffset = ZipLE32(tail.data() + eocdOff + 16);
    if (uint64_t(cdOffset) + cdSize > fileSize) return -1;

    std::vector<uint8_t> cd(cdSize);
    in.seekg(static_cast<std::streamoff>(cdOffset), std::ios::beg);
    if (!in.read(reinterpret_cast<char*>(cd.data()), static_cast<std::streamsize>(cdSize))) return -1;

    std::error_code ec;
    fs::create_directories(destDir, ec);
    const fs::path baseCanon = fs::weakly_canonical(destDir, ec);
    int extracted = 0;
    size_t pos = 0;
    std::vector<uint8_t> compBuf, outBuf;
    while (pos + 46 <= cd.size()) {
        if (ZipLE32(cd.data() + pos) != 0x02014b50u) break;
        const uint16_t method = ZipLE16(cd.data() + pos + 10);
        const uint32_t compSize = ZipLE32(cd.data() + pos + 20);
        const uint32_t uncompSize = ZipLE32(cd.data() + pos + 24);
        const uint16_t nameLen = ZipLE16(cd.data() + pos + 28);
        const uint16_t extraLen = ZipLE16(cd.data() + pos + 30);
        const uint16_t commentLen = ZipLE16(cd.data() + pos + 32);
        const uint32_t localOff = ZipLE32(cd.data() + pos + 42);
        if (pos + 46 + nameLen + extraLen + commentLen > cd.size()) break;
        std::string name(reinterpret_cast<const char*>(cd.data() + pos + 46), nameLen);
        pos += 46 + nameLen + extraLen + commentLen;

        std::replace(name.begin(), name.end(), '\\', '/');
        while (!name.empty() && name.front() == '/') name.erase(name.begin());
        if (name.empty() || name.find("..") != std::string::npos) continue;
        const fs::path outPath = fs::path(destDir) / name;
        if (name.back() == '/') {
            fs::create_directories(outPath, ec);
            continue;
        }
        if (uint64_t(localOff) + 30 > fileSize) continue;
        uint8_t lfh[30];
        in.seekg(static_cast<std::streamoff>(localOff), std::ios::beg);
        if (!in.read(reinterpret_cast<char*>(lfh), 30) || ZipLE32(lfh) != 0x04034b50u) continue;
        const uint64_t dataOff = uint64_t(localOff) + 30 + ZipLE16(lfh + 26) + ZipLE16(lfh + 28);
        if (dataOff + compSize > fileSize) continue;

        fs::create_directories(outPath.parent_path(), ec);
        compBuf.resize(compSize);
        in.seekg(static_cast<std::streamoff>(dataOff), std::ios::beg);
        if (compSize > 0 && !in.read(reinterpret_cast<char*>(compBuf.data()), static_cast<std::streamsize>(compSize)))
            continue;
        std::ofstream out(outPath, std::ios::binary | std::ios::trunc);
        if (!out) continue;
        if (method == 0) {
            if (compSize > 0) out.write(reinterpret_cast<const char*>(compBuf.data()), static_cast<std::streamsize>(compSize));
            extracted++;
        } else if (method == 8) {
            outBuf.resize(std::max<size_t>(1, uncompSize));
            z_stream zs {};
            zs.next_in = compBuf.data();
            zs.avail_in = static_cast<uInt>(compSize);
            zs.next_out = outBuf.data();
            zs.avail_out = static_cast<uInt>(outBuf.size());
            if (inflateInit2(&zs, -MAX_WBITS) == Z_OK) {
                const int rc = inflate(&zs, Z_FINISH);
                const size_t produced = zs.total_out;
                inflateEnd(&zs);
                if (rc == Z_STREAM_END || produced == uncompSize) {
                    if (produced > 0) out.write(reinterpret_cast<const char*>(outBuf.data()), static_cast<std::streamsize>(produced));
                    extracted++;
                }
            }
        }
    }
    return extracted;
}
}

@interface DmaStoreViewController : UITableViewController <UISearchBarDelegate>
@property (nonatomic, copy) NSString* modsRoot;
@property (nonatomic, copy) void (^onInstalled)(void);
@end

@implementation DmaStoreViewController {
    NSMutableArray<NSDictionary*>* _packs;
    UISearchBar* _searchBar;
    NSInteger _offset;
    NSString* _query;
    BOOL _loading;
}
- (void)viewDidLoad {
    [super viewDidLoad];
    self.title = @"DMA Song Packs";
    _packs = [NSMutableArray array];
    _offset = 0;
    _query = @"";
    self.navigationItem.leftBarButtonItem = [[UIBarButtonItem alloc]
        initWithBarButtonSystemItem:UIBarButtonSystemItemClose target:self action:@selector(closeTapped)];
    self.navigationItem.rightBarButtonItem = [[UIBarButtonItem alloc]
        initWithTitle:@"Next Page" style:UIBarButtonItemStylePlain target:self action:@selector(nextPageTapped)];
    _searchBar = [[UISearchBar alloc] initWithFrame:CGRectMake(0, 0, self.view.bounds.size.width, 48)];
    _searchBar.placeholder = @"Search Song Pack or Author...";
    _searchBar.delegate = self;
    self.tableView.tableHeaderView = _searchBar;
    [self fetchPage];
}
- (void)closeTapped { [self dismissViewControllerAnimated:YES completion:nil]; }
- (void)nextPageTapped { _offset += 80; [self fetchPage]; }
- (void)searchBarSearchButtonClicked:(UISearchBar*)searchBar {
    [searchBar resignFirstResponder];
    _query = searchBar.text ?: @"";
    _offset = 0;
    [self fetchPage];
}
- (void)fetchPage {
    if (_loading) return;
    _loading = YES;
    self.title = @"Loading DMA...";
    NSString* urlStr = [NSString stringWithFormat:@"https://divamodarchive.com/api/v1/posts?limit=80&offset=%ld", (long)_offset];
    NSURL* url = [NSURL URLWithString:urlStr];
    __weak DmaStoreViewController* weakSelf = self;
    [[NSURLSession.sharedSession dataTaskWithURL:url completionHandler:^(NSData* data, NSURLResponse*, NSError* err) {
        NSMutableArray* parsed = [NSMutableArray array];
        if (!err && data) {
            id json = [NSJSONSerialization JSONObjectWithData:data options:0 error:nil];
            if ([json isKindOfClass:[NSArray class]]) {
                NSString* qLow = [weakSelf ? _query : @"" lowercaseString];
                for (NSDictionary* post in (NSArray*)json) {
                    if (![post isKindOfClass:[NSDictionary class]]) continue;
                    NSString* ptype = [post[@"post_type"] isKindOfClass:[NSString class]] ? post[@"post_type"] : @"";
                    if ([ptype caseInsensitiveCompare:@"Song"] != NSOrderedSame) continue;
                    NSString* name = [post[@"name"] isKindOfClass:[NSString class]] ? post[@"name"] : @"";
                    NSArray* files = [post[@"files"] isKindOfClass:[NSArray class]] ? post[@"files"] : @[];
                    NSArray* fnames = [post[@"file_names"] isKindOfClass:[NSArray class]] ? post[@"file_names"] : @[];
                    NSString* chosenUrl = @"";
                    NSString* chosenName = @"";
                    for (NSUInteger i = 0; i < files.count; ++i) {
                        NSString* u = [files[i] isKindOfClass:[NSString class]] ? files[i] : @"";
                        NSString* fn = (i < fnames.count && [fnames[i] isKindOfClass:[NSString class]]) ? fnames[i] : @"";
                        if (u.length == 0) continue;
                        if ([[fn lowercaseString] hasSuffix:@".zip"]) { chosenUrl = u; chosenName = fn; break; }
                        if (chosenUrl.length == 0) { chosenUrl = u; chosenName = fn.length ? fn : @"pack.zip"; }
                    }
                    if (chosenUrl.length == 0) continue;
                    NSString* author = @"";
                    NSArray* authors = [post[@"authors"] isKindOfClass:[NSArray class]] ? post[@"authors"] : @[];
                    if (authors.count > 0 && [authors[0] isKindOfClass:[NSDictionary class]]) {
                        id dn = authors[0][@"display_name"];
                        if ([dn isKindOfClass:[NSString class]]) author = dn;
                    }
                    if (qLow.length > 0 && ![[name lowercaseString] containsString:qLow] && ![[author lowercaseString] containsString:qLow])
                        continue;
                    [parsed addObject:@{
                        @"id": post[@"id"] ?: @0,
                        @"name": name,
                        @"author": author,
                        @"fileName": chosenName,
                        @"url": chosenUrl
                    }];
                }
            }
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            DmaStoreViewController* s = weakSelf;
            if (!s) return;
            s->_loading = NO;
            s.title = [NSString stringWithFormat:@"DMA Song Packs (%lu)", (unsigned long)parsed.count];
            [s->_packs setArray:parsed];
            [s.tableView reloadData];
        });
    }] resume];
}
- (NSInteger)tableView:(UITableView*)tv numberOfRowsInSection:(NSInteger)section { return _packs.count; }
- (UITableViewCell*)tableView:(UITableView*)tv cellForRowAtIndexPath:(NSIndexPath*)ip {
    UITableViewCell* cell = [tv dequeueReusableCellWithIdentifier:@"dma"];
    if (!cell) cell = [[UITableViewCell alloc] initWithStyle:UITableViewCellStyleSubtitle reuseIdentifier:@"dma"];
    NSDictionary* p = _packs[ip.row];
    cell.textLabel.text = p[@"name"];
    NSString* author = p[@"author"];
    cell.detailTextLabel.text = [NSString stringWithFormat:@"%@%@%@", author.length ? [@"by " stringByAppendingString:author] : @"", author.length ? @" • " : @"", p[@"fileName"]];
    return cell;
}
- (void)tableView:(UITableView*)tv didSelectRowAtIndexPath:(NSIndexPath*)ip {
    [tv deselectRowAtIndexPath:ip animated:YES];
    NSDictionary* p = _packs[ip.row];
    NSString* fname = p[@"fileName"];
    if (![[fname lowercaseString] hasSuffix:@".zip"]) {
        UIAlertController* a = [UIAlertController alertControllerWithTitle:p[@"name"]
            message:[NSString stringWithFormat:@"Only .zip archives auto-extract on iOS (%@).", fname]
            preferredStyle:UIAlertControllerStyleAlert];
        [a addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
        [self presentViewController:a animated:YES completion:nil];
        return;
    }
    UIAlertController* confirm = [UIAlertController alertControllerWithTitle:p[@"name"]
        message:[NSString stringWithFormat:@"Download and install %@ into mods/?", fname]
        preferredStyle:UIAlertControllerStyleAlert];
    [confirm addAction:[UIAlertAction actionWithTitle:@"Cancel" style:UIAlertActionStyleCancel handler:nil]];
    [confirm addAction:[UIAlertAction actionWithTitle:@"Download" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
        [self downloadPack:p];
    }]];
    [self presentViewController:confirm animated:YES completion:nil];
}
- (void)downloadPack:(NSDictionary*)p {
    UIAlertController* prog = [UIAlertController alertControllerWithTitle:p[@"name"]
        message:@"Downloading from DivaModArchive..." preferredStyle:UIAlertControllerStyleAlert];
    [self presentViewController:prog animated:YES completion:nil];
    NSURL* url = [NSURL URLWithString:p[@"url"]];
    NSString* modsDir = self.modsRoot;
    __weak DmaStoreViewController* weakSelf = self;
    [[NSURLSession.sharedSession downloadTaskWithURL:url completionHandler:^(NSURL* location, NSURLResponse*, NSError* err) {
        int count = -1;
        NSString* errMsg = err ? err.localizedDescription : nil;
        if (!err && location) {
            NSString* rawName = p[@"name"];
            NSCharacterSet* bad = [[NSCharacterSet alphanumericCharacterSet] invertedSet];
            NSString* safe = [[rawName componentsSeparatedByCharactersInSet:bad] componentsJoinedByString:@"_"];
            if (safe.length == 0) safe = [NSString stringWithFormat:@"dma_%@", p[@"id"]];
            if (safe.length > 48) safe = [safe substringToIndex:48];
            NSString* dest = [modsDir stringByAppendingPathComponent:safe];
            count = ExtractZipArchive(location.path.UTF8String, dest.UTF8String);
            if (count <= 0) errMsg = @"Failed to extract ZIP archive.";
        }
        dispatch_async(dispatch_get_main_queue(), ^{
            DmaStoreViewController* s = weakSelf;
            if (!s) return;
            [prog dismissViewControllerAnimated:YES completion:^{
                NSString* msg = (count > 0)
                    ? [NSString stringWithFormat:@"Installed %d files!", count]
                    : (errMsg ?: @"Download failed.");
                UIAlertController* done = [UIAlertController alertControllerWithTitle:p[@"name"]
                    message:msg preferredStyle:UIAlertControllerStyleAlert];
                [done addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:^(UIAlertAction*) {
                    if (count > 0 && s.onInstalled) s.onInstalled();
                }]];
                [s presentViewController:done animated:YES completion:nil];
            }];
        });
    }] resume];
}
@end

@implementation GameViewController {
    EAGLView* _glView;
    CADisplayLink* _displayLink;
    UIView* _menu;
    UILabel* _status;
    UIActivityIndicatorView* _spinner;
    UIButton* _reloadButton;
    UIButton* _filesButton;
    UILabel* _creditsLabel;
    std::unique_ptr<Comfy::IOS::GameRuntime> _runtime;
    Comfy::IOS::AudioUnitPlayer _audio;
    Comfy::IOS::VideoPlayer _video;
    std::unique_ptr<Comfy::IOS::VideoQuad> _videoQuad;
    std::unique_ptr<Comfy::IOS::UsmPlayer> _usmPlayer;
    std::unique_ptr<Comfy::Diva3D::MobileStageVideo> _wmvPlayer;
    Comfy::IOS::GameOffsets _offsets;
    bool _paused, _videoActive, _usmActive, _wmvActive;
    int _videoScaleMode;
    bool _loading;
    bool _loadingPlayable;
    double _loadingElapsed;
    std::string _previewPath;
    double _previewDebounce;
    bool _previewLoaded;
    bool _previewDecoding;
    dispatch_queue_t _previewQueue;
    std::atomic<uint64_t> _previewGen;
    std::vector<std::pair<std::string, std::vector<float>>> _previewCache;
    int _videoWidth, _videoHeight;
    double _chartTime;
    double _prerollRemaining;
    uint64_t _lastTick;
    std::unordered_map<int, float> _touchX;
    std::unordered_map<int, float> _touchY;
    std::unordered_map<int, float> _slideTouchX;
    std::unordered_map<int, int> _slideTouchDir;
    std::unordered_map<int, HeldSongArrow> _heldSongArrows;
    int _menuDragTouchId;
    float _menuDragLastY;
    double _menuDragLastTime;
    float _menuDragVelY;
    float _menuDragAccumY;
    bool _menuDragScrolled;
    float _menuMomentumY;
    float _menuMomentumAccum;
    bool _gpStickLeft;
    bool _gpStickRight;
    bool _gpL2Down;
    bool _gpR2Down;
    int _lastFpsLimit;
    int _loadedSoundTheme;
    double _menuUnlockTime;
}
- (void)loadView {
    _glView = [[EAGLView alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.view = _glView;
}
- (void)viewDidLoad {
    [super viewDidLoad];
    _paused = true;
    _previewQueue = dispatch_queue_create("org.comfy.preview", DISPATCH_QUEUE_SERIAL);
    _previewGen.store(0);
    _previewDecoding = false;
    _menuDragTouchId = -1;
    _menuDragLastY = 0.0f;
    _menuDragLastTime = 0.0;
    _menuDragVelY = 0.0f;
    _menuDragAccumY = 0.0f;
    _menuDragScrolled = false;
    _menuMomentumY = 0.0f;
    _menuMomentumAccum = 0.0f;
    _gpStickLeft = false;
    _gpStickRight = false;
    _gpL2Down = false;
    _gpR2Down = false;
    _menuUnlockTime = 0.0;
    NSString* fitConfig = [NSString stringWithUTF8String:Comfy::IOS::DocumentsPath().c_str()];
    fitConfig = [fitConfig stringByAppendingPathComponent:@"config/pv_aspect_fit.txt"];
    NSString* value = [[NSString stringWithContentsOfFile:fitConfig
        encoding:NSUTF8StringEncoding error:nil] lowercaseString];
    _videoScaleMode = [value hasPrefix:@"fill"] ? 1 : 0;
    if ([NSUserDefaults.standardUserDefaults objectForKey:@"videoScaleMode"])
        _videoScaleMode = (int)[NSUserDefaults.standardUserDefaults integerForKey:@"videoScaleMode"];
    _audio.Open();
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(audioInterrupted:)
        name:AVAudioSessionInterruptionNotification object:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(audioRouteChanged:)
        name:AVAudioSessionRouteChangeNotification object:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(controllerDidConnect:)
        name:GCControllerDidConnectNotification object:nil];
    for (GCController* controller in [GCController controllers])
        [self configureGamepad:controller];
    [self makeMenu];
    [self restorePausedGame];
}
- (void)audioInterrupted:(NSNotification*)notification {
    if ([notification.userInfo[AVAudioSessionInterruptionTypeKey] integerValue] ==
        AVAudioSessionInterruptionTypeBegan) {
        if (_runtime) _runtime->Pause();
        [self pauseGame];
    } else {
        [AVAudioSession.sharedInstance setActive:YES error:nil];
    }
}
- (void)audioRouteChanged:(NSNotification*)notification {
    // Route changes invalidate output latency/sample-rate assumptions.
    if (_runtime) _runtime->Pause();
    [self pauseGame];
}
- (double)cbfInputTime:(NSTimeInterval)eventTimestamp {
    const double timingOff = _runtime ? _runtime->TimingOffsetSeconds() : 0.0;
    if (_prerollRemaining > 0) return _chartTime;
    double age = 0.0;
    if (eventTimestamp > 0.0) {
        const double now = CACurrentMediaTime();
        if (now >= eventTimestamp && (now - eventTimestamp) < 0.05)
            age = std::clamp(now - eventTimestamp, 0.0, 0.025);
    }
    return std::max(0.0, _audio.Position() - _offsets.song + timingOff - age);
}
- (void)controllerDidConnect:(NSNotification*)notification {
    GCController* controller = notification.object;
    if ([controller isKindOfClass:[GCController class]])
        [self configureGamepad:controller];
}
- (void)configureGamepad:(GCController*)controller {
    GCExtendedGamepad* pad = controller.extendedGamepad;
    if (!pad) return;
    __weak GameViewController* weakSelf = self;
    auto handleNote = ^(int bindId, int noteBit, uint16_t classicMask, BOOL pressed) {
        dispatch_async(dispatch_get_main_queue(), ^{
            GameViewController* s = weakSelf;
            if (!s || !s->_runtime) return;
            if (!s->_runtime->Playing()) {
                if (!pressed) return;
                [s->_glView makeCurrent];
                if (noteBit == 2) {
                    if (s->_runtime->Screen() == 2) { [s uiSound:"se_ft_music_selector_enter_01"]; [s startSelectedSong]; }
                    else { s->_runtime->MenuAction(4); [s uiSound:"se_ft_sys_select_01"]; }
                } else if (noteBit == 3) {
                    s->_runtime->MenuBack(); [s uiSound:"se_ft_sys_cansel_01"];
                } else if (noteBit == 1 && s->_runtime->Screen() == 2) {
                    s->_runtime->MenuAction(6); [s uiSound:"se_ft_music_selector_sortfilter_change_01"];
                } else if (noteBit == 0 && s->_runtime->Screen() == 2) {
                    s->_runtime->MenuAction(8); [s uiSound:"se_ft_music_selector_select_01"];
                }
                return;
            }
            const double t = [s cbfInputTime:0.0];
            if (pressed) s->_runtime->Press(bindId, 1 << noteBit, t, classicMask);
            else s->_runtime->Release(bindId, t);
            [s applyCommands];
        });
    };
    pad.buttonY.pressedChangedHandler = ^(GCControllerButtonInput*, float, BOOL pressed) { handleNote(40000, 0, 1u << 4, pressed); };
    pad.buttonX.pressedChangedHandler = ^(GCControllerButtonInput*, float, BOOL pressed) { handleNote(40001, 1, 1u << 5, pressed); };
    pad.buttonA.pressedChangedHandler = ^(GCControllerButtonInput*, float, BOOL pressed) { handleNote(40002, 2, 1u << 6, pressed); };
    pad.buttonB.pressedChangedHandler = ^(GCControllerButtonInput*, float, BOOL pressed) { handleNote(40003, 3, 1u << 7, pressed); };
    pad.dpad.up.pressedChangedHandler = ^(GCControllerButtonInput*, float, BOOL pressed) {
        dispatch_async(dispatch_get_main_queue(), ^{
            GameViewController* s = weakSelf;
            if (!s || !s->_runtime) return;
            if (!s->_runtime->Playing()) { if (pressed) { [s->_glView makeCurrent]; s->_runtime->MenuAction(0); [s uiSound:"se_ft_music_selector_select_01"]; } return; }
            const double t = [s cbfInputTime:0.0];
            if (pressed) s->_runtime->Press(40004, 1 << 0, t, 1u << 0); else s->_runtime->Release(40004, t);
        });
    };
    pad.dpad.left.pressedChangedHandler = ^(GCControllerButtonInput*, float, BOOL pressed) {
        dispatch_async(dispatch_get_main_queue(), ^{
            GameViewController* s = weakSelf;
            if (!s || !s->_runtime) return;
            if (!s->_runtime->Playing()) { if (pressed) { [s->_glView makeCurrent]; s->_runtime->MenuAction(2); [s uiSound:"se_ft_music_selector_difficulty_change_01"]; } return; }
            const double t = [s cbfInputTime:0.0];
            if (pressed) s->_runtime->Press(40005, 1 << 1, t, 1u << 1); else s->_runtime->Release(40005, t);
        });
    };
    pad.dpad.down.pressedChangedHandler = ^(GCControllerButtonInput*, float, BOOL pressed) {
        dispatch_async(dispatch_get_main_queue(), ^{
            GameViewController* s = weakSelf;
            if (!s || !s->_runtime) return;
            if (!s->_runtime->Playing()) { if (pressed) { [s->_glView makeCurrent]; s->_runtime->MenuAction(1); [s uiSound:"se_ft_music_selector_select_01"]; } return; }
            const double t = [s cbfInputTime:0.0];
            if (pressed) s->_runtime->Press(40006, 1 << 2, t, 1u << 2); else s->_runtime->Release(40006, t);
        });
    };
    pad.dpad.right.pressedChangedHandler = ^(GCControllerButtonInput*, float, BOOL pressed) {
        dispatch_async(dispatch_get_main_queue(), ^{
            GameViewController* s = weakSelf;
            if (!s || !s->_runtime) return;
            if (!s->_runtime->Playing()) { if (pressed) { [s->_glView makeCurrent]; s->_runtime->MenuAction(3); [s uiSound:"se_ft_music_selector_difficulty_change_01"]; } return; }
            const double t = [s cbfInputTime:0.0];
            if (pressed) s->_runtime->Press(40007, 1 << 3, t, 1u << 3); else s->_runtime->Release(40007, t);
        });
    };
    pad.leftShoulder.pressedChangedHandler = ^(GCControllerButtonInput*, float, BOOL pressed) {
        dispatch_async(dispatch_get_main_queue(), ^{
            GameViewController* s = weakSelf;
            if (!s || !s->_runtime) return;
            if (!s->_runtime->Playing()) {
                if (pressed) {
                    if (s->_runtime->Screen() == 2) {
                        s->_runtime->MenuAction(9);
                        [s uiSound:"se_ft_music_selector_sortfilter_change_01"];
                    } else {
                        s->_runtime->MenuAction(2);
                        [s uiSound:"se_ft_sys_select_01"];
                    }
                }
                return;
            }
            const double t = [s cbfInputTime:0.0];
            s->_runtime->TriggerBindInput(0, pressed, t);
        });
    };
    pad.rightShoulder.pressedChangedHandler = ^(GCControllerButtonInput*, float, BOOL pressed) {
        dispatch_async(dispatch_get_main_queue(), ^{
            GameViewController* s = weakSelf;
            if (!s || !s->_runtime) return;
            if (!s->_runtime->Playing()) {
                if (pressed) {
                    if (s->_runtime->Screen() == 2) {
                        s->_runtime->MenuAction(10);
                        [s uiSound:"se_ft_music_selector_sortfilter_change_01"];
                    } else {
                        s->_runtime->MenuAction(3);
                        [s uiSound:"se_ft_sys_select_01"];
                    }
                }
                return;
            }
            const double t = [s cbfInputTime:0.0];
            s->_runtime->TriggerBindInput(1, pressed, t);
        });
    };
    pad.leftTrigger.valueChangedHandler = ^(GCControllerButtonInput*, float value, BOOL) {
        dispatch_async(dispatch_get_main_queue(), ^{
            GameViewController* s = weakSelf;
            if (!s || !s->_runtime || !s->_runtime->Playing()) return;
            const bool down = value > 0.5f;
            if (down == s->_gpL2Down) return;
            s->_gpL2Down = down;
            const double t = [s cbfInputTime:0.0];
            s->_runtime->TriggerBindInput(2, down, t);
        });
    };
    pad.rightTrigger.valueChangedHandler = ^(GCControllerButtonInput*, float value, BOOL) {
        dispatch_async(dispatch_get_main_queue(), ^{
            GameViewController* s = weakSelf;
            if (!s || !s->_runtime || !s->_runtime->Playing()) return;
            const bool down = value > 0.5f;
            if (down == s->_gpR2Down) return;
            s->_gpR2Down = down;
            const double t = [s cbfInputTime:0.0];
            s->_runtime->TriggerBindInput(3, down, t);
        });
    };
    auto handleStick = ^(float lx, float rx) {
        dispatch_async(dispatch_get_main_queue(), ^{
            GameViewController* s = weakSelf;
            if (!s || !s->_runtime || !s->_runtime->Playing()) return;
            const bool left = (lx < -0.45f || rx < -0.45f);
            const bool right = (lx > 0.45f || rx > 0.45f);
            const double t = [s cbfInputTime:0.0];
            if (left != s->_gpStickLeft) {
                s->_gpStickLeft = left;
                if (left) s->_runtime->Slide(40012, false, t); else s->_runtime->Release(40012, t);
            }
            if (right != s->_gpStickRight) {
                s->_gpStickRight = right;
                if (right) s->_runtime->Slide(40013, true, t); else s->_runtime->Release(40013, t);
            }
        });
    };
    pad.leftThumbstick.valueChangedHandler = ^(GCControllerDirectionPad*, float xValue, float) {
        handleStick(xValue, pad.rightThumbstick.xAxis.value);
    };
    pad.rightThumbstick.valueChangedHandler = ^(GCControllerDirectionPad*, float xValue, float) {
        handleStick(pad.leftThumbstick.xAxis.value, xValue);
    };
    if (@available(iOS 13.0, *)) {
        pad.buttonMenu.pressedChangedHandler = ^(GCControllerButtonInput*, float, BOOL pressed) {
            if (!pressed) return;
            dispatch_async(dispatch_get_main_queue(), ^{
                GameViewController* s = weakSelf;
                if (!s || !s->_runtime) return;
                if (s->_runtime->Playing()) {
                    if (s->_runtime->Paused()) s->_runtime->Resume();
                    else s->_runtime->Pause();
                    [s applyCommands];
                } else {
                    if (s->_runtime->Screen() == 2) { [s uiSound:"se_ft_music_selector_enter_01"]; [s startSelectedSong]; }
                    else { s->_runtime->MenuAction(4); [s uiSound:"se_ft_sys_select_01"]; }
                }
            });
        };
    }
}
- (void)makeMenu {
    _menu = [[UIView alloc] initWithFrame:self.view.bounds];
    _menu.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    _menu.backgroundColor = [UIColor colorWithRed:0.06 green:0.09 blue:0.11 alpha:1.0];
    [self.view addSubview:_menu];

    _status = [[UILabel alloc] initWithFrame:CGRectZero];
    _status.text = @"Loading Project Diva Future Tone…";
    _status.font = [UIFont systemFontOfSize:17 weight:UIFontWeightMedium];
    _status.textColor = UIColor.whiteColor;
    _status.textAlignment = NSTextAlignmentCenter;
    _status.numberOfLines = 0;
    _status.translatesAutoresizingMaskIntoConstraints = NO;
    [_menu addSubview:_status];

    _spinner = [[UIActivityIndicatorView alloc] initWithActivityIndicatorStyle:UIActivityIndicatorViewStyleLarge];
    _spinner.color = [UIColor colorWithRed:0.41 green:0.84 blue:0.89 alpha:1.0];
    _spinner.translatesAutoresizingMaskIntoConstraints = NO;
    [_spinner startAnimating];
    [_menu addSubview:_spinner];

    _reloadButton = [UIButton buttonWithType:UIButtonTypeSystem];
    [_reloadButton setTitle:@"Reload" forState:UIControlStateNormal];
    _reloadButton.titleLabel.font = [UIFont systemFontOfSize:16 weight:UIFontWeightSemibold];
    [_reloadButton setTitleColor:UIColor.whiteColor forState:UIControlStateNormal];
    _reloadButton.backgroundColor = [UIColor colorWithRed:10.0/255.0 green:115.0/255.0 blue:127.0/255.0 alpha:1.0];
    _reloadButton.layer.cornerRadius = 20.0;
    _reloadButton.contentEdgeInsets = UIEdgeInsetsMake(10, 22, 10, 22);
    _reloadButton.translatesAutoresizingMaskIntoConstraints = NO;
    _reloadButton.hidden = YES;
    [_reloadButton addTarget:self action:@selector(refreshMods) forControlEvents:UIControlEventTouchUpInside];
    [_menu addSubview:_reloadButton];

    _filesButton = [UIButton buttonWithType:UIButtonTypeSystem];
    [_filesButton setTitle:@"Open Files" forState:UIControlStateNormal];
    _filesButton.titleLabel.font = [UIFont systemFontOfSize:15 weight:UIFontWeightMedium];
    [_filesButton setTitleColor:[UIColor colorWithRed:0.45 green:0.88 blue:0.95 alpha:1.0] forState:UIControlStateNormal];
    _filesButton.layer.cornerRadius = 20.0;
    _filesButton.layer.borderWidth = 1.0;
    _filesButton.layer.borderColor = [UIColor colorWithRed:0.45 green:0.88 blue:0.95 alpha:0.65].CGColor;
    _filesButton.contentEdgeInsets = UIEdgeInsetsMake(10, 20, 10, 20);
    _filesButton.translatesAutoresizingMaskIntoConstraints = NO;
    _filesButton.hidden = YES;
    [_filesButton addTarget:self action:@selector(openFilesFolder) forControlEvents:UIControlEventTouchUpInside];
    [_menu addSubview:_filesButton];

    _creditsLabel = [[UILabel alloc] initWithFrame:CGRectZero];
    _creditsLabel.text = @"Project Diva FT  •  Development & Ports: quwerix  •  Core: samyuu (GPLv3)  •  TG/YT: @qwrxw";
    _creditsLabel.font = [UIFont systemFontOfSize:12 weight:UIFontWeightRegular];
    _creditsLabel.textColor = [UIColor colorWithWhite:0.72 alpha:1.0];
    _creditsLabel.textAlignment = NSTextAlignmentCenter;
    _creditsLabel.numberOfLines = 0;
    _creditsLabel.translatesAutoresizingMaskIntoConstraints = NO;
    [_menu addSubview:_creditsLabel];

    [NSLayoutConstraint activateConstraints:@[
        [_spinner.bottomAnchor constraintEqualToAnchor:_status.topAnchor constant:-16],
        [_spinner.centerXAnchor constraintEqualToAnchor:_menu.centerXAnchor],

        [_status.centerYAnchor constraintEqualToAnchor:_menu.centerYAnchor constant:-20],
        [_status.centerXAnchor constraintEqualToAnchor:_menu.centerXAnchor],
        [_status.widthAnchor constraintLessThanOrEqualToAnchor:_menu.widthAnchor multiplier:0.85],

        [_reloadButton.topAnchor constraintEqualToAnchor:_status.bottomAnchor constant:20],
        [_reloadButton.trailingAnchor constraintEqualToAnchor:_menu.centerXAnchor constant:-8],

        [_filesButton.topAnchor constraintEqualToAnchor:_status.bottomAnchor constant:20],
        [_filesButton.leadingAnchor constraintEqualToAnchor:_menu.centerXAnchor constant:8],

        [_creditsLabel.bottomAnchor constraintEqualToAnchor:_menu.safeAreaLayoutGuide.bottomAnchor constant:-14],
        [_creditsLabel.centerXAnchor constraintEqualToAnchor:_menu.centerXAnchor],
        [_creditsLabel.widthAnchor constraintLessThanOrEqualToAnchor:_menu.widthAnchor multiplier:0.9]
    ]];
    UILongPressGestureRecognizer* reload = [[UILongPressGestureRecognizer alloc]
        initWithTarget:self action:@selector(refreshGesture:)];
    reload.minimumPressDuration = 1.5;
    [_glView addGestureRecognizer:reload];
}
- (void)openFilesFolder {
    NSString* docs = [NSString stringWithUTF8String:Comfy::IOS::DocumentsPath().c_str()];
    NSURL* url = [NSURL URLWithString:[@"shareddocuments://" stringByAppendingString:docs]];
    if (url) [UIApplication.sharedApplication openURL:url options:@{} completionHandler:nil];
}
- (void)loadSoundTheme {
    _loadedSoundTheme = _runtime->SoundTheme();
    _audio.StopMenuMusic();
    NSString* assetsRoot = [NSString stringWithUTF8String:Comfy::IOS::ResolveAssetsRoot().c_str()];
    _audio.LoadResultFailMusic([assetsRoot stringByAppendingPathComponent:@"result_fail_bgm.mp3"].UTF8String);
    if (_loadedSoundTheme) {
        NSString* root = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"music"];
        const bool ft = _loadedSoundTheme == 2;
        _audio.LoadMenuMusic([root stringByAppendingPathComponent:(ft ? @"deadheat.mp3" : @"ironia.mp3")].UTF8String);
        _audio.LoadResultMusic([root stringByAppendingPathComponent:(ft ? @"doitagain.mp3" : @"shine.mp3")].UTF8String);
    } else {
        NSString* menuMusic = [assetsRoot stringByAppendingPathComponent:@"menu_vox_ipad.mp3"];
        if (![NSFileManager.defaultManager fileExistsAtPath:menuMusic])
            menuMusic = [assetsRoot stringByAppendingPathComponent:@"menu_vox.mp3"];
        if (!_audio.LoadMenuMusic(menuMusic.UTF8String))
            NSLog(@"Menu music failed to decode: %@", menuMusic);
        NSString* resultMusic = [assetsRoot stringByAppendingPathComponent:@"result_bgm.mp3"];
        _audio.LoadResultMusic(resultMusic.UTF8String);
    }
}
- (void)initializeEngine {
    if (_runtime || ![_glView makeCurrent] || !_glView.framebufferWidth) return;
    _runtime = std::make_unique<Comfy::IOS::GameRuntime>();
    std::string error;
    const std::string bundle = NSBundle.mainBundle.resourcePath.UTF8String;
    if (!_runtime->Initialize(bundle, Comfy::IOS::DocumentsPath(), error)) {
        _runtime.reset();
        [_spinner stopAnimating];
        _spinner.hidden = YES;
        _status.text = [NSString stringWithUTF8String:error.c_str()];
        _reloadButton.hidden = NO;
        _filesButton.hidden = NO;
        _menu.hidden = NO;
    } else {
        if (GCController.controllers.count > 0)
            _runtime->SetStandardModeForGamepad();
        const std::string assetsRootStr = Comfy::IOS::ResolveAssetsRoot();
        NSString* assetsRoot = [NSString stringWithUTF8String:assetsRootStr.c_str()];
        // Original dev_rom SE bank (button/se_ft/slide archives) first, then
        // user-supplied menu WAV overrides from Files -> Project Diva FT -> Assets.
        _audio.LoadDevRomBank();
        _runtime->SetHitSoundNames(_audio.HitSoundNames());
        _runtime->SetSlideNames(_audio.SlideSoundNames(),_audio.ChainSoundNames());
        _audio.SetHitSoundIndex(_runtime->HitSoundIndex());
        _audio.LoadEffects([assetsRoot stringByAppendingPathComponent:@"sfx"].UTF8String);
        _audio.LoadEffects([assetsRoot stringByAppendingPathComponent:@"menu_sfx"].UTF8String);
        [self loadSoundTheme];
        [self resizeEngine];
        [_spinner stopAnimating];
        _spinner.hidden = YES;
        _reloadButton.hidden = YES;
        _filesButton.hidden = YES;
        _menu.hidden = YES;
    }
}
- (void)refreshGesture:(UILongPressGestureRecognizer*)gesture {
    if (gesture.state == UIGestureRecognizerStateBegan) [self refreshMods];
}

- (void)openDmaStore {
    if (self.presentedViewController) return;
    DmaStoreViewController* store = [[DmaStoreViewController alloc] initWithStyle:UITableViewStylePlain];
    NSString* docsDir = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, YES).firstObject;
    std::string modsPath = (docsDir ? std::string(docsDir.UTF8String) : std::string()) + "/mods";
    std::error_code ec;
    std::filesystem::create_directories(modsPath, ec);
    store.modsRoot = [NSString stringWithUTF8String:modsPath.c_str()];
    __weak GameViewController* weakSelf = self;
    store.onInstalled = ^{
        [weakSelf refreshMods];
    };
    UINavigationController* nav = [[UINavigationController alloc] initWithRootViewController:store];
    nav.modalPresentationStyle = UIModalPresentationFormSheet;
    [self presentViewController:nav animated:YES completion:nil];
}

- (void)refreshMods {
    if (_runtime && _runtime->Playing()) return;
    if (![_glView makeCurrent]) return;
    _loading = NO;
    _runtime.reset();
    [self initializeEngine];
}
- (void)uiSound:(const char*)name {
    _audio.Effect(name, 1.0f);
}
- (void)stopPreview {
    _previewGen.fetch_add(1, std::memory_order_relaxed);
    _audio.StopPreview();
    _previewPath.clear();
    _previewLoaded = false;
    _previewDecoding = false;
    _previewDebounce = 0.0;
}
- (void)updateMenuAudio:(double)dt {
    if (!_runtime) return;
    if (_loadedSoundTheme != _runtime->SoundTheme()) [self loadSoundTheme];
    _audio.SetVolumes(_runtime->ButtonVolume(), _runtime->SeVolume());
    _audio.SetHitSoundIndex(_runtime->HitSoundIndex());
    // Only the main mode-selection menu (1) plays the looping VOX BGM;
    // song select (2) switches to the highlighted song's instrumental+vocal preview.
    const int screen = _runtime->Screen();
    const bool inResult = _runtime->Playing() && _runtime->Finished();
    if (inResult) {
        if (_previewLoaded || _previewDecoding || !_previewPath.empty()) [self stopPreview];
        _audio.StopMenuMusic();
        _audio.SetResultMusicGain(0.55f);
        if (_runtime->ResultFailed()) {
            _audio.StopResultMusic();
            if (!_audio.ResultFailMusicPlaying()) _audio.PlayResultFailMusic();
        } else {
            _audio.StopResultFailMusic();
            if (!_audio.ResultMusicPlaying()) _audio.PlayResultMusic();
        }
        return;
    } else {
        _audio.StopResultMusic();
        _audio.StopResultFailMusic();
    }
    const bool onMenuMusic = !_runtime->Playing() && (screen == 1 || screen == 3 || screen == 6);
    if (onMenuMusic) {
        if (_previewLoaded || _previewDecoding || !_previewPath.empty()) [self stopPreview];
        _audio.SetMenuMusicGain(0.42f);
        if (!_audio.MenuMusicPlaying()) _audio.PlayMenuMusic();
    } else {
        _audio.StopMenuMusic();
    }
    if (_runtime->Playing() || screen != 2) {
        if (_previewLoaded || _previewDecoding || !_previewPath.empty()) [self stopPreview];
        return;
    }
    const std::string path = _runtime->PreviewAudio();
    if (path != _previewPath) {
        // Instant stop of previous song preview, cancel any in-flight async decode
        _previewGen.fetch_add(1, std::memory_order_relaxed);
        _previewPath = path;
        _previewDebounce = 0.0;
        _previewLoaded = false;
        _previewDecoding = false;
        _audio.StopPreview();
    }
    if (path.empty() || _previewLoaded || _previewDecoding) return;

    // Fast path: already decoded in LRU cache -> play instantaneously with zero hitch!
    for (auto it = _previewCache.begin(); it != _previewCache.end(); ++it) {
        if (it->first == path) {
            auto entry = std::move(*it);
            _previewCache.erase(it);
            _audio.InstallPreview(entry.second);
            _audio.SetPreviewGain(0.55f);
            _audio.PlayPreview();
            _previewCache.push_back(std::move(entry));
            _previewLoaded = true;
            return;
        }
    }

    // While user is actively dragging/coasting through the song list, defer decode
    // so the 60/120fps scroll animation never hitches.
    const bool scrolling = (_menuDragTouchId >= 0) || (std::abs(_menuMomentumY) > 120.0f);
    if (scrolling) {
        _previewDebounce = 0.0;
        return;
    }
    _previewDebounce += dt;
    if (_previewDebounce < 0.07) return;

    _previewDecoding = true;
    const uint64_t gen = _previewGen.load(std::memory_order_relaxed);
    std::string decodePath = path;
    __weak GameViewController* weakSelf = self;
    dispatch_async(_previewQueue, ^{
        GameViewController* strongCheck = weakSelf;
        if (!strongCheck || strongCheck->_previewGen.load(std::memory_order_relaxed) != gen) return;
        std::vector<float> decoded;
        const bool ok = strongCheck->_audio.DecodePreviewSamples(decodePath.c_str(), 30.0, 12.0, decoded);
        dispatch_async(dispatch_get_main_queue(), ^{
            GameViewController* s = weakSelf;
            if (!s) return;
            if (s->_previewGen.load(std::memory_order_relaxed) != gen) return;
            s->_previewDecoding = false;
            s->_previewLoaded = true;
            if (!ok || decoded.size() < 2) return;
            if (s->_runtime && !s->_runtime->Playing() && s->_runtime->Screen() == 2) {
                s->_audio.InstallPreview(decoded);
                s->_audio.SetPreviewGain(0.55f);
                s->_audio.PlayPreview();
            }
            // Keep last 4 decoded previews in RAM to avoid wasting ~55 MB on iOS
            if (s->_previewCache.size() >= 4) s->_previewCache.erase(s->_previewCache.begin());
            s->_previewCache.emplace_back(decodePath, std::move(decoded));
        });
    });
}
- (void)openGameFiles {
    // iOS has no public folder-picker API for an app's own Documents, but the
    // Files app exposes it because UIFileSharingEnabled is on. The private
    // shareddocuments scheme opens Files directly; fall back to the path.
    NSURL* url = [NSURL URLWithString:@"shareddocuments://"];
    if ([[UIApplication sharedApplication] canOpenURL:url]) {
        [[UIApplication sharedApplication] openURL:url options:@{} completionHandler:nil];
        return;
    }
    NSString* path = [NSString stringWithUTF8String:Comfy::IOS::DocumentsPath().c_str()];
    UIAlertController* notice = [UIAlertController alertControllerWithTitle:@"Game files"
        message:[NSString stringWithFormat:@"Open the Files app, then On My iPad → Project Diva.\n\n%@", path]
        preferredStyle:UIAlertControllerStyleAlert];
    [notice addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
    [self presentViewController:notice animated:YES completion:nil];
}
- (void)startSelectedSong {
    if (!_runtime) return;
    [self stopPreview];
    _previewCache.clear();
    _previewCache.shrink_to_fit();
    _audio.StopMenuMusic();
    [_glView makeCurrent];
    const auto choice = _runtime->SelectedSong();
    if (choice.chart.empty()) return;
    _runtime->SetLoading();
    // Paint the loading composition before the blocking chart/audio decode so
    // a large OGG does not look like a frozen menu.
    if ([_glView makeCurrent] && _glView.framebufferWidth) {
        glViewport(0, 0, _glView.framebufferWidth, _glView.framebufferHeight);
        [_glView bindFramebuffer];
        _runtime->Draw(true);
        [_glView presentFrame];
    }
    std::string error;
    if (!_runtime->Start(choice, _offsets, error)) {
        _runtime->Stop();
        UIAlertController* notice = [UIAlertController alertControllerWithTitle:@"Chart unavailable"
            message:[NSString stringWithUTF8String:error.c_str()]
            preferredStyle:UIAlertControllerStyleAlert];
        [notice addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
        [self presentViewController:notice animated:YES completion:nil];
        return;
    }
    if (!_audio.Load(choice.audio.c_str())) {
        _runtime->Stop();
        UIAlertController* notice = [UIAlertController alertControllerWithTitle:@"Audio unavailable"
            message:@"The selected song audio could not be decoded."
            preferredStyle:UIAlertControllerStyleAlert];
        [notice addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
        [self presentViewController:notice animated:YES completion:nil];
        return;
    }
    if (_audio.Duration() > 0.0)
        _runtime->SetSongAudioDuration(std::max(0.0, _audio.Duration() - _offsets.song));
    _audio.SetVocals(true);
    _videoActive = _usmActive = _wmvActive = false;
    _wmvPlayer.reset();
    std::string videoMessage = "The PV decoder could not open this file.";
    // If this song has a 3D PV (including 3D PVs with a stage-screen video like 2D Dream Fever),
    // let Diva3DPvPlayer drive both the 3D stage and its stage-monitor video texture instead of
    // opening a conflicting fullscreen 2D video player!
    const bool willUse3D = _runtime->WillPlay3DPv(choice, false);
    if (!willUse3D && !choice.video.empty() && [_glView makeCurrent]) {
        NSString* moviePath = [NSString stringWithUTF8String:choice.video.c_str()];
        if ([moviePath.pathExtension caseInsensitiveCompare:@"usm"] == NSOrderedSame) {
            _usmPlayer = std::make_unique<Comfy::IOS::UsmPlayer>();
            NSString* cache = [NSTemporaryDirectory() stringByAppendingPathComponent:
                [NSString stringWithFormat:@"projectdiva-%@.ivf", [[NSUUID UUID] UUIDString]]];
            _usmActive = _usmPlayer->Open(choice.video, cache.UTF8String, videoMessage);
            if (!_usmActive) _usmPlayer.reset();
        } else if ([moviePath.pathExtension caseInsensitiveCompare:@"wmv"] == NSOrderedSame ||
                   [moviePath.pathExtension caseInsensitiveCompare:@"asf"] == NSOrderedSame) {
            _wmvPlayer = Comfy::Diva3D::CreateMobileStageVideo();
            _wmvActive = _wmvPlayer && _wmvPlayer->Open(choice.video);
            if (!_wmvActive) _wmvPlayer.reset();
        } else {
            _videoActive = _video.Open([NSURL fileURLWithPath:moviePath], _glView.context);
        }
    }
    const bool fallback3D = !willUse3D && !_videoActive && !_usmActive && !_wmvActive && _runtime->WillPlay3DPv(choice, true);
    _runtime->SetExternalVideoActive(_videoActive || _usmActive || _wmvActive);
    const bool videoError = !willUse3D && !fallback3D && !choice.video.empty() && !_videoActive && !_usmActive && !_wmvActive;
    if (videoError) {
        UIAlertController* notice = [UIAlertController alertControllerWithTitle:@"PV unavailable"
            message:[NSString stringWithUTF8String:videoMessage.c_str()]
            preferredStyle:UIAlertControllerStyleAlert];
        [notice addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
        [self presentViewController:notice animated:YES completion:nil];
    }
    // Keep video paused at initial movieOffset during Loading so AVPlayer never runs ahead before transport starts.
    if (_videoActive) { _video.Seek(std::max(0.0, _offsets.movie)); _video.Pause(); }
    if (_usmActive) { _usmPlayer->Seek(std::max(0.0, _offsets.movie)); _usmPlayer->Pause(); }
    _audio.Seek(std::max(0.0, _offsets.song));
    _prerollRemaining = std::max(0.0, -_offsets.song);
    _chartTime = 0;
    // Keep the AET loading screen up while the first PV frame and the audio
    // stream warm up, then release transport from the display callback.
    _loading = true;
    _loadingPlayable = !videoError;
    _loadingElapsed = 0;
    _paused = true;
    if (_videoActive) _video.Pause();
    if (_usmActive) _usmPlayer->Pause();
    if (videoError) _runtime->Pause();
}
- (void)viewDidLayoutSubviews {
    [super viewDidLayoutSubviews];
    if (UIApplication.sharedApplication.applicationState == UIApplicationStateBackground) return;
    [_glView resizeDrawable];
    [self resizeEngine];
}
- (void)resizeEngine {
    if (!_runtime || _glView.bounds.size.height <= 0) return;
    const UIEdgeInsets insets = _glView.safeAreaInsets;
    const float unit = 1920.0f / _glView.bounds.size.width;
    _runtime->Resize(_glView.framebufferWidth, _glView.framebufferHeight,
        insets.left * unit, insets.right * unit,
        insets.top * unit, insets.bottom * unit);
}
- (BOOL)prefersStatusBarHidden { return YES; }
- (UIRectEdge)preferredScreenEdgesDeferringSystemGestures { return UIRectEdgeAll; }
- (UIInterfaceOrientationMask)supportedInterfaceOrientations { return UIInterfaceOrientationMaskLandscape; }
- (BOOL)shouldAutorotate { return YES; }
- (void)startDisplayLink {
    if (_displayLink) return;
    _lastTick = mach_absolute_time();
    _lastFpsLimit = -1;
    _displayLink = [CADisplayLink displayLinkWithTarget:self selector:@selector(draw:)];
    if (@available(iOS 15.0, *)) {
        _displayLink.preferredFrameRateRange = CAFrameRateRangeMake(60, 120, 120);
    } else {
        _displayLink.preferredFramesPerSecond = 60;
    }
    [_displayLink addToRunLoop:NSRunLoop.mainRunLoop forMode:NSRunLoopCommonModes];
}
- (void)applyCommands {
    if (!_runtime) return;
    for (const auto& command : _runtime->Commands()) {
        switch (command.type) {
        case 0: if (_paused) [self resumeGame]; else [self pauseGame]; break;
        case 1: if (command.flag) [self resumeGame]; else [self pauseGame]; break;
        case 2: _audio.Seek(command.time + _offsets.song); _chartTime = command.time; break;
        case 3:
            if (_videoActive) _video.Seek(std::max(0.0, command.time + _offsets.movie));
            if (_usmActive) _usmPlayer->Seek(std::max(0.0, command.time + _offsets.movie));
            break;
        case 4:
            if (_videoActive) { if (command.flag) _video.Resume(); else _video.Pause(); }
            if (_usmActive) { if (command.flag) _usmPlayer->Resume(); else _usmPlayer->Pause(); }
            break;
        }
    }
}
- (void)draw:(CADisplayLink*)link {
    if (UIApplication.sharedApplication.applicationState != UIApplicationStateActive) return;
    if (![_glView makeCurrent] || !_glView.framebufferWidth || !_glView.framebufferHeight) return;
    [self initializeEngine];
    if (_runtime && !_runtime->Playing() && _runtime->TakeRefreshModsRequest()) {
        [self refreshMods];
        return;
    }
    if (_runtime && !_runtime->Playing() && _runtime->TakeOpenStoreRequest()) {
        [self openDmaStore];
        return;
    }
    if (_runtime) _videoScaleMode = _runtime->VideoScaling();
    const int limit = _runtime ? _runtime->FpsLimit() : 0;
    if (limit != _lastFpsLimit) {
        _lastFpsLimit = limit;
        const int maximum = (int)UIScreen.mainScreen.maximumFramesPerSecond;
        const int target = limit ? std::min(limit, maximum) : maximum;
        if (@available(iOS 15.0, *)) {
            _displayLink.preferredFrameRateRange = CAFrameRateRangeMake(std::min(60, target), target, target);
        } else {
            _displayLink.preferredFramesPerSecond = target;
        }
    }
    [_glView bindFramebuffer];
    const uint64_t now = mach_absolute_time();
    mach_timebase_info_data_t tb; mach_timebase_info(&tb);
    const double dt = std::clamp((now - _lastTick) * (double)tb.numer / tb.denom * 1e-9, 0.0, 0.25);
    _lastTick = now;
    if (_runtime && _runtime->Screen() == 2) {
        for (auto& [id, arrow] : _heldSongArrows) {
            arrow.elapsed += dt;
            while (arrow.elapsed >= arrow.next) {
                _runtime->MenuScroll(arrow.direction);
                [self uiSound:"se_ft_music_selector_select_01"];
                arrow.next += 0.12;
            }
        }
        // Smooth inertial momentum scrolling after finger flick in SongSelect
        if (_menuDragTouchId < 0 && std::abs(_menuMomentumY) > 35.0f) {
            _menuMomentumAccum += _menuMomentumY * static_cast<float>(dt);
            constexpr float kMomentumStepPx = 62.0f;
            int steps = 0;
            while (std::abs(_menuMomentumAccum) >= kMomentumStepPx && steps < 4) {
                const int dir = (_menuMomentumAccum < 0.0f) ? 1 : -1;
                _runtime->MenuScroll(dir);
                [self uiSound:"se_ft_music_selector_select_01"];
                _menuMomentumAccum -= (_menuMomentumAccum < 0.0f ? -kMomentumStepPx : kMomentumStepPx);
                ++steps;
            }
            _menuMomentumY *= std::exp(-5.5f * static_cast<float>(dt));
            if (std::abs(_menuMomentumY) <= 35.0f) {
                _menuMomentumY = 0.0f;
                _menuMomentumAccum = 0.0f;
            }
        }
    } else {
        _heldSongArrows.clear();
        _menuMomentumY = 0.0f;
        _menuMomentumAccum = 0.0f;
    }
    if (_loading && _runtime) {
        _loadingElapsed += dt;
        if (_loadingElapsed >= 0.9) {
            _loading = false;
            _runtime->EndLoading();
            // If the app was backgrounded during the loading window the pause
            // menu is already open; never resume transport underneath it.
            const bool pauseMenuOpen = _runtime->Paused();
            _paused = !_loadingPlayable || pauseMenuOpen;
            if (!_paused) {
                if (_prerollRemaining <= 0) _audio.Play();
                if (_videoActive) { _video.Seek(std::max(0.0, _offsets.movie)); _video.Resume(); }
                if (_usmActive) { _usmPlayer->Seek(std::max(0.0, _offsets.movie)); _usmPlayer->Resume(); }
            }
        }
    }
    if (_runtime && _runtime->Playing()) {
        if (!_paused) {
            if (_prerollRemaining > 0) {
                const double step = std::min(dt, _prerollRemaining);
                _chartTime += step;
                _prerollRemaining -= step;
                if (_prerollRemaining <= 0) _audio.Play();
            } else {
                const double timingSec = _runtime->TimingOffsetSeconds();
                const double position = _audio.Position();
                const double audioTime = std::max(0.0, position - _offsets.song + timingSec);
                // The transport cursor stops at the last PCM sample, while
                // the result transition deliberately follows the song tail.
                // Keep chart time moving once the soundtrack reaches EOF.
                _chartTime = _audio.Duration() > 0.0 &&
                    position >= _audio.Duration() - 0.02
                    ? std::max(audioTime, _chartTime + dt) : audioTime;
            }
        }
        _runtime->Update(_chartTime, dt);
        _audio.SetVocals(_runtime->VocalsActive());
        if (_runtime->Finished() && !_paused) [self pauseGame];
        for (const auto& event : _runtime->TakeSoundEvents()) _audio.Handle(event);
        [self applyCommands];
        if (_runtime->ExitRequest()) {
            [self returnToSongs];
        }
    }
    if (_runtime && !_runtime->Playing()) _runtime->Update(0, dt);
    [self updateMenuAudio:dt];
    if (_runtime) {
        _audio.SetHitSoundIndex(_runtime->HitSoundIndex());
        _audio.SetSlideSounds(_runtime->SlideIndex(),_runtime->ChainIndex());
        Comfy::PortableDsc::SoundEvent preview {};
        if (_runtime->TakePreview(preview)) _audio.Handle(preview);
    }
    glViewport(0, 0, _glView.framebufferWidth, _glView.framebufferHeight);
    glClearColor(0.004f, 0.035f, 0.075f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    bool videoVisible = false;
    // Hard-lock video presentation to audio-master media time (independent of user hit-timing offset).
    const double mediaTime = _runtime ? (_chartTime - _runtime->TimingOffsetSeconds()) : _chartTime;
    if (_videoActive && _runtime && _runtime->Playing() &&
        mediaTime + _offsets.movie >= 0.0) {
        const GLuint frame = _video.Frame(mediaTime + _offsets.movie,
                                          _videoWidth, _videoHeight);
        if (frame) {
            if (!_videoQuad) _videoQuad = std::make_unique<Comfy::IOS::VideoQuad>();
            _videoQuad->Draw(frame, _videoWidth, _videoHeight, _glView.framebufferWidth,
                             _glView.framebufferHeight, _videoScaleMode);
            videoVisible = true;
        }
    }
    if (_usmActive && _runtime && _runtime->Playing() &&
        mediaTime + _offsets.movie >= 0.0 &&
        _usmPlayer->Frame(mediaTime + _offsets.movie)) {
        _usmPlayer->Draw(_glView.framebufferWidth, _glView.framebufferHeight, _videoScaleMode);
        videoVisible = true;
    }
    if (_wmvActive && _wmvPlayer && _runtime && _runtime->Playing() &&
        mediaTime + _offsets.movie >= 0.0) {
        const GLuint wmvTex = _wmvPlayer->Frame(mediaTime + _offsets.movie);
        if (wmvTex) {
            if (!_videoQuad) _videoQuad = std::make_unique<Comfy::IOS::VideoQuad>();
            _videoQuad->Draw(wmvTex, 1280, 720, _glView.framebufferWidth,
                             _glView.framebufferHeight, _videoScaleMode);
            videoVisible = true;
        }
    }
    if (_usmActive && _usmPlayer->Failed()) {
        NSString* message = [NSString stringWithUTF8String:_usmPlayer->Error().c_str()];
        _usmPlayer.reset(); _usmActive = NO;
        if (_runtime) _runtime->Pause();
        [self pauseGame];
        UIAlertController* notice = [UIAlertController alertControllerWithTitle:@"USM playback failed"
            message:message preferredStyle:UIAlertControllerStyleAlert];
        [notice addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
        [self presentViewController:notice animated:YES completion:nil];
    }
    if (_runtime) _runtime->Draw(!videoVisible);
    [_glView presentFrame];
}
- (void)pauseGame {
    _paused = true; _audio.Pause(); _video.Pause();
    if (_usmPlayer) _usmPlayer->Pause();
}
- (void)resumeGame {
    if (_runtime && _runtime->Playing()) {
        _paused = false;
        if (_prerollRemaining <= 0) _audio.Play();
        if (_videoActive) _video.Resume();
        if (_usmActive) _usmPlayer->Resume();
    }
}
- (void)retrySong {
    if (!_runtime || !_runtime->Playing()) return;
    _runtime->Retry();
    [self applyCommands];
    if (_runtime) for (const auto& event : _runtime->TakeSoundEvents()) _audio.Handle(event);
    _audio.Seek(std::max(0.0, _offsets.song));
    _prerollRemaining = std::max(0.0, -_offsets.song);
    if (_videoActive) _video.Seek(std::max(0.0, _offsets.movie));
    if (_usmActive) _usmPlayer->Seek(std::max(0.0, _offsets.movie));
    _chartTime = 0;
    [self resumeGame];
}
- (void)returnToSongs {
    [self pauseGame];
    _slideTouchX.clear();
    _slideTouchDir.clear();
    _touchX.clear();
    _touchY.clear();
    _heldSongArrows.clear();
    _menuMomentumY = 0.0f;
    _menuMomentumAccum = 0.0f;
    _loading = NO;
    [self stopPreview];
    _audio.UnloadSong();
    [_glView makeCurrent];
    _video.Close(); _videoActive = NO;
    _usmPlayer.reset(); _usmActive = NO;
    _wmvPlayer.reset(); _wmvActive = NO;
    _menuUnlockTime = CACurrentMediaTime() + 0.25;
    if (_runtime) _runtime->Stop();
}
- (void)togglePause {
    if (!_runtime || !_runtime->Playing()) return;
    if (_paused) _runtime->Resume(); else _runtime->Pause();
    [self applyCommands];
}
- (void)suspendGame {
    _slideTouchX.clear();
    _slideTouchDir.clear();
    _heldSongArrows.clear();
    _menuMomentumY = 0.0f;
    _menuMomentumAccum = 0.0f;
    if (_displayLink) { [_displayLink invalidate]; _displayLink = nil; }
    if (_runtime) _runtime->Pause();
    [self pauseGame];
    // Background: the requirement is to stop render, audio and video. Pause()
    // only stops the song transport, so the output unit needs an explicit stop.
    _audio.Suspend();
    [_glView finishGL];
}
- (void)restorePausedGame {
    NSError* error = nil;
    [AVAudioSession.sharedInstance setActive:YES error:&error];
    _audio.ResumeOutput();
    _paused = true;
    [_glView resizeDrawable];
    [self resizeEngine];
    _lastTick = mach_absolute_time();
    [self startDisplayLink];
}
- (void)worldCoordsForTouch:(UITouch*)touch outX:(float*)outX outY:(float*)outY {
    const auto vp = Comfy::PortableDsc::AdaptiveViewport::FromFramebuffer(
        _glView.framebufferWidth, _glView.framebufferHeight);
    const CGPoint p = [touch locationInView:_glView];
    const float w = static_cast<float>(_glView.bounds.size.width);
    const float h = static_cast<float>(_glView.bounds.size.height);
    const float normX = w > 0.0f ? static_cast<float>(p.x) / w : 0.0f;
    const float normY = h > 0.0f ? static_cast<float>(p.y) / h : 0.0f;
    *outX = vp.left + normX * vp.width();
    *outY = vp.top + normY * vp.height();
}
- (void)handleTouches:(NSSet<UITouch*>*)touches began:(BOOL)began {
    if (!_runtime || _loading) return;
    [_glView makeCurrent];
    const auto vp = Comfy::PortableDsc::AdaptiveViewport::FromFramebuffer(
        _glView.framebufferWidth, _glView.framebufferHeight);
    for (UITouch* touch in touches) {
        float x = 0.0f, y = 0.0f;
        [self worldCoordsForTouch:touch outX:&x outY:&y];
        const int id = static_cast<int>(reinterpret_cast<uintptr_t>((__bridge void*)touch) & 0x3fffffff);
        if (!_runtime->Playing()) {
            if (!began && _heldSongArrows.erase(id)) {
                _touchX.erase(id); _touchY.erase(id);
                continue;
            }
            if (began && _runtime->Screen() == 2) {
                if (y >= 900.0f && y <= 1040.0f) {
                    const int direction = x >= 1470.0f && x <= 1630.0f ? -1 :
                        x >= 1660.0f && x <= 1820.0f ? 1 : 0;
                    if (direction) {
                        _menuMomentumY = 0.0f;
                        _heldSongArrows[id] = {direction};
                        _runtime->MenuScroll(direction);
                        [self uiSound:"se_ft_music_selector_select_01"];
                        continue;
                    }
                }
            }
            if (began) {
                if (CACurrentMediaTime() < _menuUnlockTime) continue;
                if (_menuDragTouchId < 0 && _runtime->MenuPointerDown(x, y)) {
                    _menuDragTouchId = id;
                    _menuDragScrolled = true;
                    [self uiSound:"se_ft_sys_select_01"];
                    continue;
                }
                _touchX[id] = x; _touchY[id] = y;
                _menuMomentumY = 0.0f;
                _menuMomentumAccum = 0.0f;
                if (_runtime->Screen() == 2 && _menuDragTouchId < 0 &&
                    x < 940.0f && y >= 110.0f && y <= 980.0f &&
                    !(x <= vp.left + 150.0f && y >= vp.bottom - 130.0f)) {
                    _menuDragTouchId = id;
                    _menuDragLastY = y;
                    _menuDragLastTime = CACurrentMediaTime();
                    _menuDragVelY = 0.0f;
                    _menuDragAccumY = 0.0f;
                    _menuDragScrolled = false;
                }
                continue;
            }
            if (_runtime->IsModDragging() && id == _menuDragTouchId) {
                _runtime->MenuPointerUp();
                _menuDragTouchId = -1;
                _menuDragScrolled = false;
                [self uiSound:"se_ft_sys_enter_01"];
                continue;
            }
            const bool wasDragged = (id == _menuDragTouchId && _menuDragScrolled);
            if (id == _menuDragTouchId) {
                if (wasDragged && std::abs(_menuDragVelY) > 180.0f) {
                    _menuMomentumY = std::clamp(_menuDragVelY, -2800.0f, 2800.0f);
                    _menuMomentumAccum = 0.0f;
                }
                _menuDragTouchId = -1;
                _menuDragAccumY = 0.0f;
                _menuDragVelY = 0.0f;
                _menuDragScrolled = false;
            }
            auto it = _touchX.find(id);
            auto iy = _touchY.find(id);
            const bool hadOrigin = (it != _touchX.end() && iy != _touchY.end());
            const float dx = hadOrigin ? x - it->second : 0.0f;
            const float dy = hadOrigin ? y - iy->second : 0.0f;
            _touchX.erase(id);
            _touchY.erase(id);
            // Ignore touches that did not begin in the menu (e.g. finger-lift after
            // tapping Pause -> Exit to Song Select, which would otherwise land on Start!).
            if (!hadOrigin || wasDragged) continue;
            if (std::abs(dy) > 65.0f && std::abs(dy) > std::abs(dx)) {
                _runtime->MenuScroll(-static_cast<int>(std::clamp(std::round(dy / 55.0f), -6.0f, 6.0f)));
                [self uiSound:"se_ft_music_selector_select_01"];
            } else if (std::abs(dx) > 85.0f) {
                _runtime->MenuAction(dx < 0 ? 3 : 2);
                [self uiSound:"se_ft_music_selector_difficulty_change_01"];
            } else {
                switch (_runtime->MenuTouch(x, y)) {
                case 1:
                    [self uiSound:"se_ft_music_selector_enter_01"];
                    [self startSelectedSong];
                    break;
                case 2: case 6: [self uiSound:"se_ft_music_selector_select_01"]; break;
                case 3: [self uiSound:"se_ft_music_selector_difficulty_change_01"]; break;
                case 7: [self uiSound:"se_ft_main_enter_01"]; break;
                case 9:
                    [self uiSound:"se_ft_sys_select_01"];
                    _runtime->TakeOpenDocumentsRequest();
                    [self openGameFiles];
                    break;
                case 4: [self uiSound:"se_ft_sys_select_01"]; break;
                case 5: [self uiSound:"se_ft_sys_cansel_01"]; break;
                default: break;
                }
            }
            continue;
        }
        // Gameplay touch: immediate response on touch-down (no laggy lift-deferral!)
        const double touchTime = [self cbfInputTime:touch.timestamp];
        if (began) {
            const int hitRes = _runtime->Touch(x, y, id, true, touchTime);
            // Only slide-zone touches (2) track horizontal slides; Classic Mode face
            // buttons (1) never accidentally morph into slides when held.
            if (hitRes == 2) {
                _slideTouchX[id] = x;
                _slideTouchDir[id] = 0;
            }
        } else {
            _slideTouchX.erase(id);
            _slideTouchDir.erase(id);
            _runtime->Touch(x, y, id, false, touchTime);
        }
    }
    [self applyCommands];
    // A pause-menu tap can request "return to song selection" while transport
    // is stopped; consume it here as well as in the display callback so the
    // exit is never left queued behind a paused run loop.
    if (_runtime->ExitRequest()) [self returnToSongs];
}
- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { [self handleTouches:touches began:YES]; }
- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    if (!_runtime) return;
    if (!_runtime->Playing()) {
        if (_runtime->IsModDragging() && _menuDragTouchId >= 0) {
            for (UITouch* touch in touches) {
                const int id = static_cast<int>(reinterpret_cast<uintptr_t>((__bridge void*)touch) & 0x3fffffff);
                if (id != _menuDragTouchId) continue;
                float x = 0.0f, y = 0.0f;
                [self worldCoordsForTouch:touch outX:&x outY:&y];
                _runtime->MenuPointerMove(x, y);
            }
            return;
        }
        if (_runtime->Screen() == 2 && _menuDragTouchId >= 0) {
            const double now = CACurrentMediaTime();
            for (UITouch* touch in touches) {
                const int id = static_cast<int>(reinterpret_cast<uintptr_t>((__bridge void*)touch) & 0x3fffffff);
                if (id != _menuDragTouchId) continue;
                float x = 0.0f, y = 0.0f;
                [self worldCoordsForTouch:touch outX:&x outY:&y];
                const float dy = y - _menuDragLastY;
                const double dtMove = std::max(0.004, now - _menuDragLastTime);
                const float instVel = dy / static_cast<float>(dtMove);
                _menuDragVelY = _menuDragVelY * 0.45f + instVel * 0.55f;
                _menuDragLastY = y;
                _menuDragLastTime = now;
                _menuDragAccumY += dy;
                constexpr float kStepPx = 62.0f;
                while (std::abs(_menuDragAccumY) >= kStepPx) {
                    const int step = (_menuDragAccumY < 0.0f) ? 1 : -1;
                    _runtime->MenuScroll(step);
                    [self uiSound:"se_ft_music_selector_select_01"];
                    _menuDragAccumY -= (_menuDragAccumY < 0.0f ? -kStepPx : kStepPx);
                    _menuDragScrolled = true;
                }
            }
        }
        return;
    }
    if (_paused || _runtime->Paused() || _runtime->Finished()) return;
    for (UITouch* touch in touches) {
        const int id = static_cast<int>(reinterpret_cast<uintptr_t>((__bridge void*)touch) & 0x3fffffff);
        auto it = _slideTouchX.find(id);
        if (it == _slideTouchX.end()) continue;
        float x = 0.0f, y = 0.0f;
        [self worldCoordsForTouch:touch outX:&x outY:&y];
        const float delta = x - it->second;
        constexpr float kSlideThreshold = 26.0f;
        if (std::abs(delta) < kSlideThreshold) continue;
        const int dir = delta > 0.0f ? 1 : -1;
        const double touchTime = [self cbfInputTime:touch.timestamp];
        if (_slideTouchDir[id] != dir) {
            _slideTouchDir[id] = dir;
            _runtime->Slide(id, dir > 0, touchTime);
        }
        it->second = x;
    }
}
- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { [self handleTouches:touches began:NO]; }
- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    if (_runtime && _runtime->Playing()) {
        [self handleTouches:touches began:NO];
        return;
    }
    for (UITouch* touch in touches) {
        const int id = static_cast<int>(reinterpret_cast<uintptr_t>((__bridge void*)touch) & 0x3fffffff);
        _heldSongArrows.erase(id);
        _touchX.erase(id); _touchY.erase(id);
        if (id == _menuDragTouchId) {
            if (_runtime && _runtime->IsModDragging()) _runtime->MenuPointerUp();
            _menuDragTouchId = -1;
            _menuDragAccumY = 0.0f;
            _menuDragVelY = 0.0f;
            _menuDragScrolled = false;
        }
    }
}
- (void)dealloc {
    [NSNotificationCenter.defaultCenter removeObserver:self];
    [self suspendGame];
    if ([_glView makeCurrent]) {
        _video.Close(); _usmPlayer.reset(); _wmvPlayer.reset(); _videoQuad.reset(); _runtime.reset();
    }
}
@end
