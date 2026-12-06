#import "GameViewController.h"
#import "EAGLView.h"
#import <AVFoundation/AVFoundation.h>
#import <OpenGLES/ES3/gl.h>
#import <mach/mach_time.h>
#include "FileSystem_iOS.h"
#include "GameRuntime.h"
#include "Layout.h"
#include "AudioUnitPlayer.h"
#include "VideoPlayer.h"
#include "VideoQuad.h"
#include "UsmPlayer.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <unordered_map>

namespace {
struct PendingLaneTap { float x, y; double time; };
}

@implementation GameViewController {
    EAGLView* _glView;
    CADisplayLink* _displayLink;
    UIView* _menu;
    UILabel* _status;
    std::unique_ptr<Comfy::IOS::GameRuntime> _runtime;
    Comfy::IOS::AudioUnitPlayer _audio;
    Comfy::IOS::VideoPlayer _video;
    std::unique_ptr<Comfy::IOS::VideoQuad> _videoQuad;
    std::unique_ptr<Comfy::IOS::UsmPlayer> _usmPlayer;
    Comfy::IOS::GameOffsets _offsets;
    bool _paused, _videoActive, _usmActive, _pvAspectFill;
    bool _loading;
    bool _loadingPlayable;
    double _loadingElapsed;
    std::string _previewPath;
    double _previewDebounce;
    bool _previewLoaded;
    int _videoWidth, _videoHeight;
    double _chartTime;
    double _prerollRemaining;
    uint64_t _lastTick;
    std::unordered_map<int, float> _touchX;
    std::unordered_map<int, float> _touchY;
    std::unordered_map<int, PendingLaneTap> _pendingLaneTaps;
}
- (void)loadView {
    _glView = [[EAGLView alloc] initWithFrame:UIScreen.mainScreen.bounds];
    self.view = _glView;
}
- (void)viewDidLoad {
    [super viewDidLoad];
    _paused = true;
    NSString* fitConfig = [NSString stringWithUTF8String:Comfy::IOS::DocumentsPath().c_str()];
    fitConfig = [fitConfig stringByAppendingPathComponent:@"config/pv_aspect_fit.txt"];
    NSString* value = [[NSString stringWithContentsOfFile:fitConfig
        encoding:NSUTF8StringEncoding error:nil] lowercaseString];
    _pvAspectFill = [value hasPrefix:@"fill"];
    _audio.Open();
    NSString* effectsPath = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"sfx"];
    _audio.LoadEffects(effectsPath.UTF8String);
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(audioInterrupted:)
        name:AVAudioSessionInterruptionNotification object:nil];
    [NSNotificationCenter.defaultCenter addObserver:self selector:@selector(audioRouteChanged:)
        name:AVAudioSessionRouteChangeNotification object:nil];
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
- (void)makeMenu {
    _menu = [[UIView alloc] initWithFrame:self.view.bounds];
    _menu.autoresizingMask = UIViewAutoresizingFlexibleWidth | UIViewAutoresizingFlexibleHeight;
    _menu.backgroundColor = UIColor.blackColor;
    [self.view addSubview:_menu];
    _status = [[UILabel alloc] initWithFrame:CGRectZero];
    _status.text = @"Loading game resources…";
    _status.font = [UIFont systemFontOfSize:20 weight:UIFontWeightMedium];
    _status.textColor = UIColor.whiteColor;
    _status.textAlignment = NSTextAlignmentCenter;
    _status.translatesAutoresizingMaskIntoConstraints = NO;
    [_menu addSubview:_status];
    [NSLayoutConstraint activateConstraints:@[
        [_status.centerYAnchor constraintEqualToAnchor:_menu.centerYAnchor],
        [_status.centerXAnchor constraintEqualToAnchor:_menu.centerXAnchor],
        [_status.widthAnchor constraintLessThanOrEqualToAnchor:_menu.widthAnchor multiplier:0.9]
    ]];
    UILongPressGestureRecognizer* reload = [[UILongPressGestureRecognizer alloc]
        initWithTarget:self action:@selector(refreshGesture:)];
    reload.minimumPressDuration = 1.5;
    [_glView addGestureRecognizer:reload];
}
- (void)initializeEngine {
    if (_runtime || ![_glView makeCurrent] || !_glView.framebufferWidth) return;
    _runtime = std::make_unique<Comfy::IOS::GameRuntime>();
    std::string error;
    const std::string bundle = NSBundle.mainBundle.resourcePath.UTF8String;
    if (!_runtime->Initialize(bundle, Comfy::IOS::DocumentsPath(), error)) {
        _status.text = [NSString stringWithUTF8String:error.c_str()];
    } else {
        // Original dev_rom SE bank (button/se_ft/slide archives) first, then
        // the supplied menu WAV overrides, matching the Android load order.
        _audio.LoadDevRomBank();
        NSString* effectsPath = [NSBundle.mainBundle.resourcePath stringByAppendingPathComponent:@"sfx"];
        _audio.LoadEffects(effectsPath.UTF8String);
        NSString* menuMusic = [NSBundle.mainBundle.resourcePath
            stringByAppendingPathComponent:@"menu_vox_ipad.mp3"];
        if (!_audio.LoadMenuMusic(menuMusic.UTF8String))
            NSLog(@"Menu music failed to decode: %@", menuMusic);
        [self resizeEngine];
        _menu.hidden = YES;
    }
}
- (void)refreshGesture:(UILongPressGestureRecognizer*)gesture {
    if (gesture.state == UIGestureRecognizerStateBegan) [self refreshMods];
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
    _audio.StopPreview();
    _previewPath.clear();
    _previewLoaded = false;
    _previewDebounce = 0.0;
}
- (void)updateMenuAudio:(double)dt {
    if (!_runtime) return;
    _audio.SetVolumes(_runtime->ButtonVolume(), _runtime->SeVolume());
    // Only the main mode-selection menu (1) plays the looping VOX BGM;
    // song select (2) switches to the highlighted song's instrumental+vocal preview.
    const int screen = _runtime->Screen();
    const bool onMenuMusic = !_runtime->Playing() && screen == 1;
    if (onMenuMusic) {
        if (_previewLoaded || !_previewPath.empty()) [self stopPreview];
        _audio.SetMenuMusicGain(0.42f);
        if (!_audio.MenuMusicPlaying()) _audio.PlayMenuMusic();
    } else {
        _audio.StopMenuMusic();
    }
    if (_runtime->Playing() || screen != 2) {
        if (_previewLoaded || !_previewPath.empty()) [self stopPreview];
        return;
    }
    const std::string path = _runtime->PreviewAudio();
    if (path != _previewPath) {
        _previewPath = path;
        _previewDebounce = 0.0;
        _previewLoaded = false;
        _audio.StopPreview();
    }
    if (path.empty() || _previewLoaded) return;
    _previewDebounce += dt;
    if (_previewDebounce < 0.35) return;
    // Matches the Android port: preview from 30 s (clamped for short tracks)
    // for 12 s, at a lower gain than the song itself.
    if (_audio.LoadPreview(path.c_str(), 30.0, 12.0)) {
        _audio.SetPreviewGain(0.55f);
        _audio.PlayPreview();
    }
    // Either way the path is marked handled so a bad file is not retried.
    _previewLoaded = true;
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
    _audio.StopMenuMusic();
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
    _audio.SetVocals(true);
    _videoActive = _usmActive = false;
    std::string videoMessage = "The PV decoder could not open this file.";
    if (!choice.video.empty() && [_glView makeCurrent]) {
        NSString* moviePath = [NSString stringWithUTF8String:choice.video.c_str()];
        if ([moviePath.pathExtension caseInsensitiveCompare:@"usm"] == NSOrderedSame) {
            _usmPlayer = std::make_unique<Comfy::IOS::UsmPlayer>();
            NSString* cache = [NSTemporaryDirectory() stringByAppendingPathComponent:
                [NSString stringWithFormat:@"projectdiva-%@.ivf", [[NSUUID UUID] UUIDString]]];
            _usmActive = _usmPlayer->Open(choice.video, cache.UTF8String, videoMessage);
            if (!_usmActive) _usmPlayer.reset();
        } else {
            _videoActive = _video.Open([NSURL fileURLWithPath:moviePath], _glView.context);
        }
    }
    const bool videoError = !choice.video.empty() && !_videoActive && !_usmActive;
    if (videoError) {
        UIAlertController* notice = [UIAlertController alertControllerWithTitle:@"PV unavailable"
            message:[NSString stringWithUTF8String:videoMessage.c_str()]
            preferredStyle:UIAlertControllerStyleAlert];
        [notice addAction:[UIAlertAction actionWithTitle:@"OK" style:UIAlertActionStyleDefault handler:nil]];
        [self presentViewController:notice animated:YES completion:nil];
    }
    if (_videoActive) { _video.Seek(std::max(0.0, _offsets.movie)); _video.Resume(); }
    if (_usmActive) { _usmPlayer->Seek(std::max(0.0, _offsets.movie)); _usmPlayer->Resume(); }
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
    _displayLink = [CADisplayLink displayLinkWithTarget:self selector:@selector(draw:)];
    _displayLink.preferredFramesPerSecond = 60;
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
    [_glView bindFramebuffer];
    const uint64_t now = mach_absolute_time();
    mach_timebase_info_data_t tb; mach_timebase_info(&tb);
    const double dt = std::clamp((now - _lastTick) * (double)tb.numer / tb.denom * 1e-9, 0.0, 0.25);
    _lastTick = now;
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
                if (_videoActive) _video.Resume();
                if (_usmActive) _usmPlayer->Resume();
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
                _chartTime = std::max(0.0, _audio.Position() - _offsets.song);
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
    glViewport(0, 0, _glView.framebufferWidth, _glView.framebufferHeight);
    // The full 4:3 surface belongs to the game; video occupies a centered,
    // uniformly scaled 16:9 region and the extension stays themed, not black.
    glClearColor(0.004f, 0.035f, 0.075f, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    bool videoVisible = false;
    if (_videoActive && _runtime && _runtime->Playing() &&
        _chartTime + _offsets.movie >= 0.0) {
        const GLuint frame = _video.Frame(_chartTime + _offsets.movie,
                                          _videoWidth, _videoHeight);
        if (frame) {
            if (!_videoQuad) _videoQuad = std::make_unique<Comfy::IOS::VideoQuad>();
            _videoQuad->Draw(frame, _videoWidth, _videoHeight, _glView.framebufferWidth,
                             _glView.framebufferHeight, _pvAspectFill);
            videoVisible = true;
        }
    }
    if (_usmActive && _runtime && _runtime->Playing() &&
        _chartTime + _offsets.movie >= 0.0 &&
        _usmPlayer->Frame(_chartTime + _offsets.movie)) {
        _usmPlayer->Draw(_glView.framebufferWidth, _glView.framebufferHeight, _pvAspectFill);
        videoVisible = true;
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
    _pendingLaneTaps.clear();
    _touchX.clear();
    _loading = NO;
    [self stopPreview];
    _video.Close(); _videoActive = NO;
    _usmPlayer.reset(); _usmActive = NO;
    if (_runtime) _runtime->Stop();
}
- (void)togglePause {
    if (!_runtime || !_runtime->Playing()) return;
    if (_paused) _runtime->Resume(); else _runtime->Pause();
    [self applyCommands];
}
- (void)suspendGame {
    _pendingLaneTaps.clear();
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
- (void)handleTouches:(NSSet<UITouch*>*)touches began:(BOOL)began {
    if (!_runtime || _loading) return;
    const auto layout = Comfy::IOS::Layout::FromFramebuffer(_glView.framebufferWidth,
                                                               _glView.framebufferHeight);
    for (UITouch* touch in touches) {
        const CGPoint p = [touch locationInView:_glView];
        const float x = layout.TouchX(p.x * _glView.contentScaleFactor, _glView.framebufferWidth);
        const float y = layout.TouchY(p.y * _glView.contentScaleFactor, _glView.framebufferHeight);
        const int id = static_cast<int>(reinterpret_cast<uintptr_t>((__bridge void*)touch) & 0x3fffffff);
        if (!_runtime->Playing()) {
            if (began) { _touchX[id] = x; _touchY[id] = y; continue; }
            auto it = _touchX.find(id);
            const float dx = it == _touchX.end() ? 0 : x - it->second;
            auto iy = _touchY.find(id);
            const float dy = iy == _touchY.end() ? 0 : y - iy->second;
            _touchX.erase(id);
            _touchY.erase(id);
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
        const double touchTime = _prerollRemaining > 0 ? _chartTime :
            std::max(0.0, _audio.Position() - _offsets.song);
        const float band = std::max(0.0f, layout.height - 1080.0f) * 0.5f;
        const bool overlap = !_runtime->Paused() && !_runtime->Finished() &&
            x >= 0.0f && x <= 1920.0f &&
            y >= band + Comfy::IOS::Layout::LaneStartStageY &&
            y < band + Comfy::IOS::Layout::SlideEndStageY;
        if (began) {
            _touchX[id] = x;
            if (overlap) {
                _pendingLaneTaps[id] = {x, y, touchTime};
                continue;
            }
        } else {
            _touchX.erase(id);
            auto pending = _pendingLaneTaps.find(id);
            if (pending != _pendingLaneTaps.end()) {
                // Only a stationary gesture becomes a button press; use its
                // original timestamp so arbitration does not shift judgment.
                const auto tap = pending->second;
                _pendingLaneTaps.erase(pending);
                if (!_runtime->Paused() && !_runtime->Finished())
                    _runtime->Touch(tap.x, tap.y, id, true, tap.time);
            }
        }
        _runtime->Touch(x, y, id, began, touchTime);
    }
    [self applyCommands];
    // A pause-menu tap can request "return to song selection" while transport
    // is stopped; consume it here as well as in the display callback so the
    // exit is never left queued behind a paused run loop.
    if (_runtime->ExitRequest()) [self returnToSongs];
}
- (void)touchesBegan:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { [self handleTouches:touches began:YES]; }
- (void)touchesMoved:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    if (_paused || !_runtime || !_runtime->Playing()) return;
    const auto layout = Comfy::IOS::Layout::FromFramebuffer(_glView.framebufferWidth,
                                                              _glView.framebufferHeight);
    for (UITouch* touch in touches) {
        const int id = static_cast<int>(reinterpret_cast<uintptr_t>((__bridge void*)touch) & 0x3fffffff);
        auto it = _touchX.find(id);
        if (it == _touchX.end()) continue;
        const CGPoint p = [touch locationInView:_glView];
        const float x = layout.TouchX(p.x * _glView.contentScaleFactor, _glView.framebufferWidth);
        const float y = layout.TouchY(p.y * _glView.contentScaleFactor, _glView.framebufferHeight);
        const float band = std::max(0.0f, layout.height - 1080.0f) * 0.5f;
        auto pending = _pendingLaneTaps.find(id);
        if (pending != _pendingLaneTaps.end()) {
            const float dx = x - pending->second.x;
            const float dy = y - pending->second.y;
            if (std::abs(dx) < 48.0f || std::abs(dx) <= std::abs(dy)) continue;
            _pendingLaneTaps.erase(pending);
            // This finger is now exclusively a slide; no button was pressed.
            const double touchTime = _prerollRemaining > 0 ? _chartTime :
                std::max(0.0, _audio.Position() - _offsets.song);
            _runtime->Slide(id, dx > 0.0f, touchTime);
            it->second = x;
            continue;
        }
        // Swipes are accepted through the overlap, but never in the lower
        // button-only region. A stationary finger never generates a slide.
        if (x < 0.0f || x > 1920.0f || y < 35.0f ||
            y >= band + Comfy::IOS::Layout::SlideEndStageY) {
            it->second = x;
            continue;
        }
        const float delta = x - it->second;
        if (std::abs(delta) < 48.0f) continue;
        const double touchTime = _prerollRemaining > 0 ? _chartTime :
            std::max(0.0, _audio.Position() - _offsets.song);
        _runtime->Slide(id, delta > 0, touchTime);
        it->second = x;
    }
}
- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { [self handleTouches:touches began:NO]; }
- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event {
    if (_runtime && _runtime->Playing()) {
        for (UITouch* touch in touches) {
            const int id = static_cast<int>(reinterpret_cast<uintptr_t>((__bridge void*)touch) & 0x3fffffff);
            _pendingLaneTaps.erase(id);
        }
        [self handleTouches:touches began:NO];
        return;
    }
    for (UITouch* touch in touches) {
        const int id = static_cast<int>(reinterpret_cast<uintptr_t>((__bridge void*)touch) & 0x3fffffff);
        _touchX.erase(id); _touchY.erase(id);
    }
}
- (void)dealloc {
    [NSNotificationCenter.defaultCenter removeObserver:self];
    [self suspendGame];
    if ([_glView makeCurrent]) {
        _video.Close(); _usmPlayer.reset(); _videoQuad.reset(); _runtime.reset();
    }
}
@end
