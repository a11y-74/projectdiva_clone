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
#include <memory>
#include <unordered_map>

@implementation GameViewController {
    EAGLView* _glView;
    CADisplayLink* _displayLink;
    UIView* _menu;
    UILabel* _status;
    UIScrollView* _songList;
    UIStackView* _songStack;
    UIButton* _pauseButton;
    UIStackView* _pauseMenu;
    std::unique_ptr<Comfy::IOS::GameRuntime> _runtime;
    Comfy::IOS::AudioUnitPlayer _audio;
    Comfy::IOS::VideoPlayer _video;
    std::unique_ptr<Comfy::IOS::VideoQuad> _videoQuad;
    std::unique_ptr<Comfy::IOS::UsmPlayer> _usmPlayer;
    Comfy::IOS::GameOffsets _offsets;
    bool _paused, _videoActive, _usmActive, _pvAspectFill;
    int _videoWidth, _videoHeight;
    double _chartTime;
    double _prerollRemaining;
    uint64_t _lastTick;
    std::unordered_map<int, float> _touchX;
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
    _pvAspectFill = ![value hasPrefix:@"1"] && ![value hasPrefix:@"true"];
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
    _menu.backgroundColor = [UIColor colorWithRed:0.03 green:0.04 blue:0.09 alpha:0.92];
    [self.view addSubview:_menu];
    _status = [[UILabel alloc] initWithFrame:CGRectZero];
    _status.text = @"Loading game resources…";
    _status.font = [UIFont systemFontOfSize:20 weight:UIFontWeightMedium];
    _status.textColor = UIColor.whiteColor;
    _status.textAlignment = NSTextAlignmentCenter;
    _status.translatesAutoresizingMaskIntoConstraints = NO;
    [_menu addSubview:_status];
    UIButton* refresh = [UIButton buttonWithType:UIButtonTypeSystem];
    [refresh setTitle:@"Refresh mods" forState:UIControlStateNormal];
    [refresh addTarget:self action:@selector(refreshMods) forControlEvents:UIControlEventTouchUpInside];
    refresh.translatesAutoresizingMaskIntoConstraints = NO;
    [_menu addSubview:refresh];
    _songList = [[UIScrollView alloc] initWithFrame:CGRectZero];
    _songList.translatesAutoresizingMaskIntoConstraints = NO;
    [_menu addSubview:_songList];
    [NSLayoutConstraint activateConstraints:@[
        [_status.topAnchor constraintEqualToAnchor:_menu.safeAreaLayoutGuide.topAnchor constant:24],
        [_status.centerXAnchor constraintEqualToAnchor:_menu.centerXAnchor],
        [_status.widthAnchor constraintLessThanOrEqualToAnchor:_menu.widthAnchor multiplier:0.9],
        [refresh.trailingAnchor constraintEqualToAnchor:_menu.safeAreaLayoutGuide.trailingAnchor constant:-24],
        [refresh.topAnchor constraintEqualToAnchor:_menu.safeAreaLayoutGuide.topAnchor constant:12],
        [refresh.heightAnchor constraintEqualToConstant:48],
        [_songList.topAnchor constraintEqualToAnchor:_status.bottomAnchor constant:20],
        [_songList.bottomAnchor constraintEqualToAnchor:_menu.safeAreaLayoutGuide.bottomAnchor constant:-16],
        [_songList.centerXAnchor constraintEqualToAnchor:_menu.centerXAnchor],
        [_songList.widthAnchor constraintEqualToAnchor:_menu.widthAnchor multiplier:0.75]
    ]];
    _pauseButton = [UIButton buttonWithType:UIButtonTypeSystem];
    [_pauseButton setTitle:@"Ⅱ / ▶" forState:UIControlStateNormal];
    _pauseButton.titleLabel.font = [UIFont boldSystemFontOfSize:28];
    [_pauseButton addTarget:self action:@selector(togglePause) forControlEvents:UIControlEventTouchUpInside];
    _pauseButton.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:_pauseButton];
    [NSLayoutConstraint activateConstraints:@[
        [_pauseButton.trailingAnchor constraintEqualToAnchor:self.view.safeAreaLayoutGuide.trailingAnchor constant:-12],
        [_pauseButton.topAnchor constraintEqualToAnchor:self.view.safeAreaLayoutGuide.topAnchor constant:8],
        [_pauseButton.widthAnchor constraintEqualToConstant:90],
        [_pauseButton.heightAnchor constraintEqualToConstant:54]
    ]];
    _pauseButton.hidden = YES;
    _pauseMenu = [[UIStackView alloc] initWithFrame:CGRectZero];
    _pauseMenu.axis = UILayoutConstraintAxisVertical;
    _pauseMenu.spacing = 16;
    _pauseMenu.translatesAutoresizingMaskIntoConstraints = NO;
    [self.view addSubview:_pauseMenu];
    [NSLayoutConstraint activateConstraints:@[
        [_pauseMenu.centerXAnchor constraintEqualToAnchor:self.view.centerXAnchor],
        [_pauseMenu.centerYAnchor constraintEqualToAnchor:self.view.centerYAnchor],
        [_pauseMenu.widthAnchor constraintEqualToConstant:290]
    ]];
    const NSArray<NSString*>* labels = @[@"Continue", @"Retry", @"Songs"];
    const SEL actions[] = {@selector(togglePause), @selector(retrySong), @selector(returnToSongs)};
    for (NSInteger i = 0; i < labels.count; ++i) {
        UIButton* button = [UIButton buttonWithType:UIButtonTypeSystem];
        [button setTitle:labels[i] forState:UIControlStateNormal];
        button.titleLabel.font = [UIFont boldSystemFontOfSize:28];
        button.backgroundColor = [UIColor colorWithRed:0.03 green:0.09 blue:0.16 alpha:0.90];
        [button addTarget:self action:actions[i] forControlEvents:UIControlEventTouchUpInside];
        [_pauseMenu addArrangedSubview:button];
        [button.heightAnchor constraintEqualToConstant:66].active = YES;
    }
    _pauseMenu.hidden = YES;
}
- (void)initializeEngine {
    if (_runtime || ![_glView makeCurrent] || !_glView.framebufferWidth) return;
    _runtime = std::make_unique<Comfy::IOS::GameRuntime>();
    std::string error;
    const std::string bundle = NSBundle.mainBundle.resourcePath.UTF8String;
    if (!_runtime->Initialize(bundle, Comfy::IOS::DocumentsPath(), error)) {
        _status.text = [NSString stringWithUTF8String:error.c_str()];
    } else {
        [self resizeEngine];
        _status.text = @"Choose a chart";
        [_songStack removeFromSuperview];
        const auto songs = _runtime->Songs();
        UIStackView* stack = [[UIStackView alloc] initWithFrame:CGRectZero];
        _songStack = stack;
        stack.axis = UILayoutConstraintAxisVertical;
        stack.spacing = 12;
        stack.translatesAutoresizingMaskIntoConstraints = NO;
        [_songList addSubview:stack];
        [NSLayoutConstraint activateConstraints:@[
            [stack.topAnchor constraintEqualToAnchor:_songList.contentLayoutGuide.topAnchor],
            [stack.bottomAnchor constraintEqualToAnchor:_songList.contentLayoutGuide.bottomAnchor],
            [stack.leadingAnchor constraintEqualToAnchor:_songList.contentLayoutGuide.leadingAnchor],
            [stack.trailingAnchor constraintEqualToAnchor:_songList.contentLayoutGuide.trailingAnchor],
            [stack.widthAnchor constraintEqualToAnchor:_songList.frameLayoutGuide.widthAnchor]
        ]];
        for (size_t i = 0; i < songs.size(); ++i) {
            UIButton* button = [UIButton buttonWithType:UIButtonTypeSystem];
            NSString* name = [NSString stringWithUTF8String:songs[i].title.c_str()];
            [button setTitle:[NSString stringWithFormat:@"%@ • level %d", name, songs[i].difficulty]
                    forState:UIControlStateNormal];
            button.tag = (NSInteger)i;
            button.titleLabel.font = [UIFont systemFontOfSize:24];
            button.contentHorizontalAlignment = UIControlContentHorizontalAlignmentLeft;
            [button addTarget:self action:@selector(selectSong:) forControlEvents:UIControlEventTouchUpInside];
            [stack addArrangedSubview:button];
            [button.heightAnchor constraintEqualToConstant:64].active = YES;
        }
    }
}
- (void)refreshMods {
    if (_runtime && _runtime->Playing()) return;
    if (![_glView makeCurrent]) return;
    _runtime.reset();
    [self initializeEngine];
}
- (void)selectSong:(UIButton*)sender {
    if (!_runtime) return;
    const auto songs = _runtime->Songs();
    if (sender.tag < 0 || sender.tag >= static_cast<NSInteger>(songs.size())) return;
    const auto& choice = songs[sender.tag];
    std::string error;
    if (!_runtime->Start(choice, _offsets, error)) {
        _status.text = [NSString stringWithUTF8String:error.c_str()]; return;
    }
    if (!_audio.Load(choice.audio.c_str())) {
        _status.text = @"Audio format unavailable — playback not started"; return;
    }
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
    if (!videoError && _prerollRemaining == 0) _audio.Play();
    _chartTime = 0;
    _paused = videoError;
    if (videoError) _runtime->Pause();
    _menu.hidden = YES;
    _pauseButton.hidden = NO;
    _pauseMenu.hidden = !videoError;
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
    const float unit = 1080.0f / _glView.bounds.size.height;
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
    _pauseMenu.hidden = !(_runtime->Playing() && _paused);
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
        if (_runtime->Finished() && !_paused) [self pauseGame];
        _pauseMenu.hidden = !_paused || (!_runtime->Paused() && !_runtime->Finished());
        for (const auto& sound : _runtime->Sounds()) _audio.Effect(sound.name, sound.volume);
        [self applyCommands];
        if (_runtime->ExitRequest()) {
            [self returnToSongs];
        }
    }
    glViewport(0, 0, _glView.framebufferWidth, _glView.framebufferHeight);
    glClearColor(0, 0, 0, 1);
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
    if (_runtime && _runtime->Playing()) _runtime->Draw(!videoVisible);
    [_glView presentFrame];
}
- (void)pauseGame {
    _paused = true; _audio.Pause(); _video.Pause();
    if (_usmPlayer) _usmPlayer->Pause();
    _pauseMenu.hidden = !_runtime || !_runtime->Playing();
}
- (void)resumeGame {
    if (_runtime && _runtime->Playing()) {
        _paused = false;
        if (_prerollRemaining <= 0) _audio.Play();
        if (_videoActive) _video.Resume();
        if (_usmActive) _usmPlayer->Resume();
        _pauseMenu.hidden = YES;
    }
}
- (void)retrySong {
    if (!_runtime || !_runtime->Playing()) return;
    _runtime->Retry();
    [self applyCommands];
    if (_runtime) for (const auto& sound : _runtime->Sounds()) _audio.Effect(sound.name, sound.volume);
    _audio.Seek(std::max(0.0, _offsets.song));
    _prerollRemaining = std::max(0.0, -_offsets.song);
    if (_videoActive) _video.Seek(std::max(0.0, _offsets.movie));
    if (_usmActive) _usmPlayer->Seek(std::max(0.0, _offsets.movie));
    _chartTime = 0;
    [self resumeGame];
}
- (void)returnToSongs {
    [self pauseGame];
    _video.Close(); _videoActive = NO;
    _usmPlayer.reset(); _usmActive = NO;
    if (_runtime) _runtime->Stop();
    _menu.hidden = NO;
    _pauseButton.hidden = YES;
    _pauseMenu.hidden = YES;
}
- (void)togglePause {
    if (!_runtime || !_runtime->Playing()) return;
    if (_paused) _runtime->Resume(); else _runtime->Pause();
    [self applyCommands];
}
- (void)suspendGame {
    if (_displayLink) { [_displayLink invalidate]; _displayLink = nil; }
    if (_runtime) _runtime->Pause();
    [self pauseGame];
    [_glView finishGL];
}
- (void)restorePausedGame {
    NSError* error = nil;
    [AVAudioSession.sharedInstance setActive:YES error:&error];
    _paused = true;
    [_glView resizeDrawable];
    [self resizeEngine];
    _lastTick = mach_absolute_time();
    [self startDisplayLink];
}
- (void)handleTouches:(NSSet<UITouch*>*)touches began:(BOOL)began {
    if (!_runtime || !_runtime->Playing()) return;
    const auto layout = Comfy::IOS::Layout::FromFramebuffer(_glView.framebufferWidth,
                                                              _glView.framebufferHeight);
    for (UITouch* touch in touches) {
        const CGPoint p = [touch locationInView:_glView];
        const float x = layout.TouchX(p.x * _glView.contentScaleFactor, _glView.framebufferWidth);
        const float y = layout.TouchY(p.y * _glView.contentScaleFactor, _glView.framebufferHeight);
        const int id = static_cast<int>(reinterpret_cast<uintptr_t>((__bridge void*)touch) & 0x3fffffff);
        if (began) _touchX[id] = x;
        else _touchX.erase(id);
        const double touchTime = _prerollRemaining > 0 ? _chartTime :
            std::max(0.0, _audio.Position() - _offsets.song);
        _runtime->Touch(x, y, id, began, touchTime);
    }
    [self applyCommands];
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
        const float delta = x - it->second;
        if (std::abs(delta) < 48.0f) continue;
        const double touchTime = _prerollRemaining > 0 ? _chartTime :
            std::max(0.0, _audio.Position() - _offsets.song);
        _runtime->Slide(id, delta > 0, touchTime);
        it->second = x;
    }
}
- (void)touchesEnded:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { [self handleTouches:touches began:NO]; }
- (void)touchesCancelled:(NSSet<UITouch*>*)touches withEvent:(UIEvent*)event { [self handleTouches:touches began:NO]; }
- (void)dealloc {
    [NSNotificationCenter.defaultCenter removeObserver:self];
    [self suspendGame];
    if ([_glView makeCurrent]) {
        _video.Close(); _usmPlayer.reset(); _videoQuad.reset(); _runtime.reset();
    }
}
@end
