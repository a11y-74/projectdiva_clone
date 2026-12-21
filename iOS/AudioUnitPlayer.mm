#include "AudioUnitPlayer.h"
#include "VorbisDecode.h"
#include "PortableSfxEngine.h"
#import <AVFoundation/AVFoundation.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
namespace Comfy::IOS {
namespace {
bool DecodeFile(const char* path, int rate, std::vector<float>& out,
                std::vector<float>* vocals = nullptr) {
    if ([[[NSString stringWithUTF8String:path] pathExtension] caseInsensitiveCompare:@"ogg"] == NSOrderedSame)
        return DecodeOgg(path, rate, out, vocals);
    ExtAudioFileRef file = nullptr;
    NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path]];
    if (ExtAudioFileOpenURL((__bridge CFURLRef)url, &file) != noErr) return false;
    AudioStreamBasicDescription fmt = {};
    fmt.mSampleRate = rate;
    fmt.mFormatID = kAudioFormatLinearPCM;
    fmt.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    fmt.mChannelsPerFrame = 2;
    fmt.mBitsPerChannel = 32;
    fmt.mFramesPerPacket = 1;
    fmt.mBytesPerFrame = fmt.mBytesPerPacket = 8;
    bool ok = ExtAudioFileSetProperty(file, kExtAudioFileProperty_ClientDataFormat, sizeof(fmt), &fmt) == noErr;
    out.clear();
    std::vector<float> block(4096 * 2);
    while (ok) {
        UInt32 frames = 4096;
        AudioBufferList buffers = {1, {{2, static_cast<UInt32>(block.size() * sizeof(float)), block.data()}}};
        ok = ExtAudioFileRead(file, &frames, &buffers) == noErr;
        if (!ok || !frames) break;
        out.insert(out.end(), block.begin(), block.begin() + frames * 2);
    }
    ExtAudioFileDispose(file);
    return ok && !out.empty();
}
bool ReadAllBytes(const char* path, std::vector<u8>& out) {
    std::ifstream input(path, std::ios::binary);
    if (!input) return false;
    out.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    return !out.empty();
}
}
AudioUnitPlayer::~AudioUnitPlayer() {
    Suspend();
    if (unit_) { AudioUnitUninitialize(unit_); AudioComponentInstanceDispose(unit_); }
}
bool AudioUnitPlayer::Open() {
    AVAudioSession* session = AVAudioSession.sharedInstance;
    NSError* error = nil;
    if (![session setCategory:AVAudioSessionCategoryPlayback error:&error] ||
        ![session setPreferredIOBufferDuration:0.005 error:&error] ||
        ![session setActive:YES error:&error]) return false;
    sampleRate_ = session.sampleRate;
    AudioComponentDescription desc = {kAudioUnitType_Output, kAudioUnitSubType_RemoteIO,
                                      kAudioUnitManufacturer_Apple, 0, 0};
    AudioComponent comp = AudioComponentFindNext(nullptr, &desc);
    if (!comp || AudioComponentInstanceNew(comp, &unit_) != noErr) return false;
    AudioStreamBasicDescription fmt = {};
    fmt.mSampleRate = sampleRate_;
    fmt.mFormatID = kAudioFormatLinearPCM;
    fmt.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
    fmt.mChannelsPerFrame = 2;
    fmt.mBitsPerChannel = 32;
    fmt.mFramesPerPacket = 1;
    fmt.mBytesPerFrame = fmt.mBytesPerPacket = 8;
    AURenderCallbackStruct cb = {Render, this};
    const bool ok =
        AudioUnitSetProperty(unit_, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input,
               0, &fmt, sizeof(fmt)) == noErr &&
        AudioUnitSetProperty(unit_, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input,
               0, &cb, sizeof(cb)) == noErr && AudioUnitInitialize(unit_) == noErr;
    mixBuffer_.assign(8192 * 2, 0);
    // Start the output immediately so menu SFX and previews are audible before
    // any song is loaded; the transport flag alone decides whether the song
    // stream advances.
    if (ok && AudioOutputUnitStart(unit_) == noErr) running_ = true;
    return ok;
}
bool AudioUnitPlayer::Load(const char* path) {
    UnloadSong();
    if (!path) return false;
    std::vector<float> nextPcm, nextVocals;
    if (!DecodeFile(path, static_cast<int>(sampleRate_), nextPcm, &nextVocals)) return false;
    std::lock_guard<std::mutex> lock(bufferMutex_);
    cursor_.store(0, std::memory_order_relaxed);
    pcm_ = std::move(nextPcm);
    vocals_ = std::move(nextVocals);
    vocalGain_ = 1.0f;
    vocalTarget_.store(true, std::memory_order_relaxed);
    return true;
}
void AudioUnitPlayer::UnloadSong() {
    Pause();
    StopSounds();
    std::lock_guard<std::mutex> lock(bufferMutex_);
    cursor_.store(0, std::memory_order_relaxed);
    pcm_.clear();
    pcm_.shrink_to_fit();
    vocals_.clear();
    vocals_.shrink_to_fit();
}
void AudioUnitPlayer::SetVocals(bool enabled) {
    vocalTarget_.store(enabled, std::memory_order_relaxed);
}
void AudioUnitPlayer::SetVolumes(float buttons, float effects) {
    game_.SetVolumes(std::clamp(buttons, 0.0f, 1.0f), std::clamp(effects, 0.0f, 1.0f));
}
void AudioUnitPlayer::Handle(const PortableDsc::SoundEvent& event) {
    const unsigned write = write_.load(std::memory_order_relaxed);
    if (write - read_.load(std::memory_order_acquire) >= events_.size()) return;
    auto& dst = events_[write % events_.size()];
    dst.type = event.type;
    dst.slot = event.slot;
    dst.sliderTouchIndex = event.sliderTouchIndex;
    dst.volume = event.volume;
    dst.time = event.time;
    const size_t n = std::min<size_t>(event.oneShotName.size(), sizeof(dst.oneShotName) - 1);
    if (n > 0) std::memcpy(dst.oneShotName, event.oneShotName.data(), n);
    dst.oneShotName[n] = '\0';
    write_.store(write + 1, std::memory_order_release);
}
void AudioUnitPlayer::Effect(const std::string& name, float gain) {
    PortableDsc::SoundEvent event {};
    event.type = PortableDsc::SoundEventType::OneShot;
    event.oneShotName = name;
    event.volume = gain;
    Handle(event);
}
void AudioUnitPlayer::StopSounds() {
    resetSounds_.store(true, std::memory_order_relaxed);
}
bool AudioUnitPlayer::DecodePreviewSamples(const char* path, double startSeconds, double seconds,
                                           std::vector<float>& outSamples) const {
    if (!path || !*path) return false;
    return DecodeOggWindow(path, static_cast<int>(sampleRate_), startSeconds, seconds, outSamples);
}
void AudioUnitPlayer::InstallPreview(const std::vector<float>& samples) {
    StopPreview();
    if (samples.size() < 2) return;
    std::lock_guard<std::mutex> lock(bufferMutex_);
    const int inactive = 1 - previewIndex_.load(std::memory_order_relaxed);
    preview_[inactive] = samples;
    previewFrames_.store(preview_[inactive].size() / 2, std::memory_order_relaxed);
    previewCursor_.store(0, std::memory_order_relaxed);
    previewIndex_.store(inactive, std::memory_order_release);
}
bool AudioUnitPlayer::LoadPreview(const char* path, double startSeconds, double seconds) {
    if (!path || !*path) return false;
    StopPreview();
    std::vector<float> decoded;
    if (!DecodeOggWindow(path, static_cast<int>(sampleRate_), startSeconds, seconds, decoded))
        return false;
    std::lock_guard<std::mutex> lock(bufferMutex_);
    const int inactive = 1 - previewIndex_.load(std::memory_order_relaxed);
    preview_[inactive] = std::move(decoded);
    previewFrames_.store(preview_[inactive].size() / 2, std::memory_order_relaxed);
    previewCursor_.store(0, std::memory_order_relaxed);
    previewIndex_.store(inactive, std::memory_order_release);
    return true;
}
void AudioUnitPlayer::PlayPreview() {
    if (!previewFrames_.load(std::memory_order_relaxed)) return;
    previewCursor_.store(0, std::memory_order_relaxed);
    previewActive_.store(true, std::memory_order_relaxed);
}
void AudioUnitPlayer::StopPreview() {
    previewActive_.store(false, std::memory_order_relaxed);
}
void AudioUnitPlayer::SetPreviewGain(float gain) {
    previewGain_.store(std::clamp(gain, 0.0f, 1.0f), std::memory_order_relaxed);
}
bool AudioUnitPlayer::LoadMenuMusic(const char* path) {
    StopMenuMusic();
    if (!path || !*path) return false;
    std::vector<float> decoded;
    if (!DecodeFile(path, static_cast<int>(sampleRate_), decoded)) return false;
    std::lock_guard<std::mutex> lock(bufferMutex_);
    menuMusic_ = std::move(decoded);
    menuMusicCursor_.store(0, std::memory_order_relaxed);
    return true;
}
void AudioUnitPlayer::PlayMenuMusic() {
    if (menuMusic_.size() < 2) return;
    menuMusicCursor_.store(0, std::memory_order_relaxed);
    menuMusicActive_.store(true, std::memory_order_relaxed);
}
void AudioUnitPlayer::StopMenuMusic() {
    menuMusicActive_.store(false, std::memory_order_relaxed);
}
void AudioUnitPlayer::SetMenuMusicGain(float gain) {
    menuMusicGain_.store(std::clamp(gain, 0.0f, 1.0f), std::memory_order_relaxed);
}
bool AudioUnitPlayer::LoadResultMusic(const char* path) {
    StopResultMusic();
    if (!path || !*path) return false;
    std::vector<float> decoded;
    if (!DecodeFile(path, static_cast<int>(sampleRate_), decoded)) return false;
    std::lock_guard<std::mutex> lock(bufferMutex_);
    resultMusic_ = std::move(decoded);
    resultMusicCursor_.store(0, std::memory_order_relaxed);
    return true;
}
void AudioUnitPlayer::PlayResultMusic() {
    if (resultMusic_.size() < 2) return;
    resultMusicCursor_.store(0, std::memory_order_relaxed);
    resultMusicActive_.store(true, std::memory_order_relaxed);
}
void AudioUnitPlayer::StopResultMusic() {
    resultMusicActive_.store(false, std::memory_order_relaxed);
}
void AudioUnitPlayer::SetResultMusicGain(float gain) {
    resultMusicGain_.store(std::clamp(gain, 0.0f, 1.0f), std::memory_order_relaxed);
}
bool AudioUnitPlayer::LoadResultFailMusic(const char* path) {
    StopResultFailMusic();
    if (!path || !*path) return false;
    std::vector<float> decoded;
    if (!DecodeFile(path, static_cast<int>(sampleRate_), decoded)) return false;
    std::lock_guard<std::mutex> lock(bufferMutex_);
    resultFailMusic_ = std::move(decoded);
    resultFailMusicCursor_.store(0, std::memory_order_relaxed);
    return true;
}
void AudioUnitPlayer::PlayResultFailMusic() {
    if (resultFailMusic_.size() < 2) return;
    resultFailMusicCursor_.store(0, std::memory_order_relaxed);
    resultFailMusicActive_.store(true, std::memory_order_relaxed);
}
void AudioUnitPlayer::StopResultFailMusic() {
    resultFailMusicActive_.store(false, std::memory_order_relaxed);
}
bool AudioUnitPlayer::LoadEffects(const char* directory) {
    if (!directory) return false;
    NSString* base = [NSString stringWithUTF8String:directory];
    NSArray<NSString*>* files = [NSFileManager.defaultManager contentsOfDirectoryAtPath:base error:nil];
    std::vector<u8> bytes;
    for (NSString* file in files) {
        if ([file.pathExtension caseInsensitiveCompare:@"wav"] != NSOrderedSame) continue;
        std::string name = file.stringByDeletingPathExtension.UTF8String;
        // Android's menu_sfx files ship as "name (1).wav"; the logical name
        // is the part before the duplicate suffix.
        const std::string duplicateSuffix = " (1)";
        if (name.size() > duplicateSuffix.size() &&
            name.compare(name.size() - duplicateSuffix.size(), duplicateSuffix.size(),
                duplicateSuffix) == 0)
            name.erase(name.size() - duplicateSuffix.size());
        NSString* path = [base stringByAppendingPathComponent:file];
        // The dev_rom bank already carries most samples, except explicit custom overrides like Chance Success.
        if (game_.HasSource(name) && name != "se_ft_game_chance_success_01") continue;
        if (!ReadAllBytes(path.UTF8String, bytes)) continue;
        game_.LoadWav(name, bytes.data(), bytes.size(), 1.0f);
    }
    return game_.SourceCount() > 0;
}
bool AudioUnitPlayer::LoadDevRomBank() {
    if (!sfxBank_.LoadFromDevRom(game_)) return false;
    hitSoundIDs_.clear();
    for (unsigned id = 0; id < sfxBank_.buttonNames.size(); ++id)
        if (!sfxBank_.buttonNames[id].empty() && game_.HasSource(sfxBank_.buttonNames[id]) &&
            (hitSoundIDs_.empty() || sfxBank_.buttonNames[hitSoundIDs_.back()] != sfxBank_.buttonNames[id]))
            hitSoundIDs_.push_back(id);
    return game_.SourceCount() > 0;
}
std::vector<std::string> AudioUnitPlayer::HitSoundNames() const {
    std::vector<std::string> names;
    for (unsigned id : hitSoundIDs_) names.push_back(sfxBank_.buttonNames[id]);
    return names;
}
std::vector<std::string> AudioUnitPlayer::SlideSoundNames() const {
    return sfxBank_.slideNames;
}
std::vector<std::string> AudioUnitPlayer::ChainSoundNames() const {
    std::vector<std::string> names;
    for(const auto& set:sfxBank_.chainSlideNames) names.push_back(set[0]);
    return names;
}
void AudioUnitPlayer::SetSlideSounds(int slide,int chain) {
    selectedSlide_.store(slide,std::memory_order_relaxed);
    selectedChain_.store(chain,std::memory_order_relaxed);
}
void AudioUnitPlayer::SetHitSoundIndex(int index) {
    selectedHitSound_.store(index, std::memory_order_relaxed);
}
OSStatus AudioUnitPlayer::Render(void* opaque, AudioUnitRenderActionFlags*, const AudioTimeStamp*,
                                 UInt32, UInt32 frames, AudioBufferList* output) {
    auto* player = static_cast<AudioUnitPlayer*>(opaque);
    // AudioUnit output configured as interleaved Float32 stereo.
    for (UInt32 b = 0; b < output->mNumberBuffers; ++b)
        std::memset(output->mBuffers[b].mData, 0, output->mBuffers[b].mDataByteSize);
    if (output->mNumberBuffers != 1) return noErr;
    // Non-blocking try_lock guarantees zero real-time stalls while preventing any
    // data race against main-thread Load()/UnloadSong()/InstallPreview() swaps!
    std::unique_lock<std::mutex> lock(player->bufferMutex_, std::try_to_lock);
    if (!lock.owns_lock()) return noErr;
    float* dest = static_cast<float*>(output->mBuffers[0].mData);
    const uint64_t available = player->pcm_.size() / 2;
    const uint64_t cursor = player->cursor_.load(std::memory_order_relaxed);
    const uint64_t count = player->transport_.load(std::memory_order_relaxed) ?
        std::min<uint64_t>(frames, available > cursor ? available - cursor : 0) : 0;
    if (count) std::memcpy(dest, player->pcm_.data() + cursor * 2, count * 2 * sizeof(float));
    // Four channel source: channels 2/3 are the guide vocal. Fade between
    // on/off states so toggling vocals never clicks.
    const float target = player->vocalTarget_.load(std::memory_order_relaxed) ? 1.0f : 0.0f;
    const uint64_t vocalAvailable = player->vocals_.size() / 2;
    if (count && vocalAvailable == available) {
        const float step = 1.0f / (0.02f * static_cast<float>(player->sampleRate_));
        for (UInt32 i = 0; i < count; ++i) {
            if (player->vocalGain_ < target)
                player->vocalGain_ = std::min(target, player->vocalGain_ + step);
            else if (player->vocalGain_ > target)
                player->vocalGain_ = std::max(target, player->vocalGain_ - step);
            const size_t at = (cursor + i) * 2;
            dest[i * 2] += player->vocals_[at] * player->vocalGain_;
            dest[i * 2 + 1] += player->vocals_[at + 1] * player->vocalGain_;
        }
    }
    player->cursor_.store(cursor + count, std::memory_order_release);
    // Main-menu BGM loops independently and is silenced as soon as the host
    // leaves the menu, so it never overlaps the song or the song preview.
    if (player->menuMusicActive_.load(std::memory_order_relaxed)) {
        const uint64_t musicFrames = player->menuMusic_.size() / 2;
        if (musicFrames) {
            const float gain = player->menuMusicGain_.load(std::memory_order_relaxed);
            uint64_t at = player->menuMusicCursor_.load(std::memory_order_relaxed);
            for (UInt32 i = 0; i < frames; ++i) {
                if (at >= musicFrames) at = 0;
                dest[i * 2] += player->menuMusic_[at * 2] * gain;
                dest[i * 2 + 1] += player->menuMusic_[at * 2 + 1] * gain;
                ++at;
            }
            player->menuMusicCursor_.store(at, std::memory_order_relaxed);
        }
    }
    // Result-screen BGM loops while the Result screen is visible.
    if (player->resultMusicActive_.load(std::memory_order_relaxed)) {
        const uint64_t musicFrames = player->resultMusic_.size() / 2;
        if (musicFrames) {
            const float gain = player->resultMusicGain_.load(std::memory_order_relaxed);
            uint64_t at = player->resultMusicCursor_.load(std::memory_order_relaxed);
            for (UInt32 i = 0; i < frames; ++i) {
                if (at >= musicFrames) at = 0;
                dest[i * 2] += player->resultMusic_[at * 2] * gain;
                dest[i * 2 + 1] += player->resultMusic_[at * 2 + 1] * gain;
                ++at;
            }
            player->resultMusicCursor_.store(at, std::memory_order_relaxed);
        }
    }
    if (player->resultFailMusicActive_.load(std::memory_order_relaxed)) {
        const uint64_t musicFrames = player->resultFailMusic_.size() / 2;
        if (musicFrames) {
            const float gain = player->resultMusicGain_.load(std::memory_order_relaxed);
            uint64_t at = player->resultFailMusicCursor_.load(std::memory_order_relaxed);
            for (UInt32 i = 0; i < frames; ++i) {
                if (at >= musicFrames) at = 0;
                dest[i * 2] += player->resultFailMusic_[at * 2] * gain;
                dest[i * 2 + 1] += player->resultFailMusic_[at * 2 + 1] * gain;
                ++at;
            }
            player->resultFailMusicCursor_.store(at, std::memory_order_relaxed);
        }
    }
    // Menu preview loops inside its decoded window and is independent of the
    // song transport, so it keeps playing while browsing the song list.
    if (player->previewActive_.load(std::memory_order_relaxed)) {
        const auto& window = player->preview_[player->previewIndex_.load(std::memory_order_acquire)];
        const uint64_t previewFrames = player->previewFrames_.load(std::memory_order_relaxed);
        if (previewFrames && window.size() >= previewFrames * 2) {
            const float gain = player->previewGain_.load(std::memory_order_relaxed);
            uint64_t at = player->previewCursor_.load(std::memory_order_relaxed);
            for (UInt32 i = 0; i < frames; ++i) {
                if (at >= previewFrames) at = 0;
                dest[i * 2] += window[at * 2] * gain;
                dest[i * 2 + 1] += window[at * 2 + 1] * gain;
                ++at;
            }
            player->previewCursor_.store(at, std::memory_order_relaxed);
        }
    }
    // Drain queued engine events on the render thread, then let ButtonAudio mix
    // them: it applies the SfxDB base volume, the 0.035 s anti-repeat factor,
    // the looping chain-slide sub voice and the resolved slide/touch samples.
    if (player->resetSounds_.exchange(false, std::memory_order_relaxed))
        player->game_.StopAll();
    const int hitIndex = player->selectedHitSound_.load(std::memory_order_relaxed);
    const int slide=player->selectedSlide_.load(std::memory_order_relaxed);
    const int chain=player->selectedChain_.load(std::memory_order_relaxed);
    if(hitIndex!=player->appliedHitSound_ || slide!=player->appliedSlide_ || chain!=player->appliedChain_) {
        const auto& bank=player->sfxBank_;
        const auto& game=player->game_;
        player->game_.SetResolvedNames(
            hitIndex>=0 && hitIndex<int(player->hitSoundIDs_.size()) ? bank.buttonNames[player->hitSoundIDs_[hitIndex]] : game.ButtonName(),
            slide>=0 && slide<int(bank.slideNames.size()) && !bank.slideNames[slide].empty() ? bank.slideNames[slide] : game.SlideName(),
            chain>=0 && chain<int(bank.chainSlideNames.size()) && !bank.chainSlideNames[chain][0].empty() ? bank.chainSlideNames[chain] : game.ChainNames(),
            game.TouchNames());
        player->appliedHitSound_=hitIndex;
        player->appliedSlide_=slide;
        player->appliedChain_=chain;
    }
    unsigned read = player->read_.load(std::memory_order_relaxed);
    const unsigned write = player->write_.load(std::memory_order_acquire);
    while (read != write) {
        const auto& q = player->events_[read % player->events_.size()];
        PortableDsc::SoundEvent ev {};
        ev.type = q.type;
        ev.slot = q.slot;
        ev.sliderTouchIndex = q.sliderTouchIndex;
        ev.volume = q.volume;
        ev.time = q.time;
        if (q.oneShotName[0] != '\0') ev.oneShotName = q.oneShotName;
        player->game_.Handle(ev, player->clock_);
        ++read;
    }
    player->read_.store(read, std::memory_order_release);
    player->clock_ += static_cast<double>(frames) / player->sampleRate_;
    if (player->mixBuffer_.size() >= static_cast<size_t>(frames) * 2) {
        player->game_.Mix(player->mixBuffer_.data(), frames,
            static_cast<u32>(player->sampleRate_));
        for (UInt32 i = 0; i < frames * 2; ++i)
            dest[i] += static_cast<float>(player->mixBuffer_[i]) / 32768.0f;
    }
    for (UInt32 i = 0; i < frames * 2; ++i) dest[i] = std::clamp(dest[i], -1.0f, 1.0f);
    return noErr;
}
void AudioUnitPlayer::Play() {
    transport_.store(true, std::memory_order_relaxed);
    if (unit_ && !running_ && AudioOutputUnitStart(unit_) == noErr) running_ = true;
}
void AudioUnitPlayer::Pause() {
    // The output unit deliberately keeps running: menu SFX, the song-select
    // preview and the guide vocal are all mixed by this same callback. Only
    // Suspend() stops the hardware, and that only happens in the background.
    transport_.store(false, std::memory_order_relaxed);
}
void AudioUnitPlayer::Suspend() {
    Pause();
    if (unit_ && running_) { AudioOutputUnitStop(unit_); running_ = false; }
}
void AudioUnitPlayer::ResumeOutput() {
    if (unit_ && !running_ && AudioOutputUnitStart(unit_) == noErr) running_ = true;
}
void AudioUnitPlayer::Seek(double s) {
    Pause();
    cursor_ = std::min<uint64_t>(pcm_.size() / 2, static_cast<uint64_t>(std::max(0.0, s) * sampleRate_));
}
double AudioUnitPlayer::Position() const { return cursor_.load(std::memory_order_acquire) / sampleRate_; }
double AudioUnitPlayer::Duration() const { return (pcm_.size() / 2) / sampleRate_; }
}
