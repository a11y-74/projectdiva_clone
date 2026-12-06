#include "AudioUnitPlayer.h"
#include "VorbisDecode.h"
#include "PortableSfxEngine.h"
#import <AVFoundation/AVFoundation.h>
#include <algorithm>
#include <cmath>
#include <cstring>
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
}
AudioUnitPlayer::~AudioUnitPlayer() {
    Pause();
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
    return AudioUnitSetProperty(unit_, kAudioUnitProperty_StreamFormat, kAudioUnitScope_Input,
               0, &fmt, sizeof(fmt)) == noErr &&
           AudioUnitSetProperty(unit_, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input,
               0, &cb, sizeof(cb)) == noErr && AudioUnitInitialize(unit_) == noErr;
}
bool AudioUnitPlayer::Load(const char* path) {
    Pause();
    if (!path) return false;
    cursor_ = 0;
    vocals_.clear();
    vocalGain_ = 1.0f;
    vocalTarget_.store(true, std::memory_order_relaxed);
    return DecodeFile(path, static_cast<int>(sampleRate_), pcm_, &vocals_);
}
void AudioUnitPlayer::SetVocals(bool enabled) {
    vocalTarget_.store(enabled, std::memory_order_relaxed);
}
bool AudioUnitPlayer::LoadEffects(const char* directory) {
    Pause();
    if (!directory) return false;
    NSString* base = [NSString stringWithUTF8String:directory];
    NSArray<NSString*>* files = [NSFileManager.defaultManager contentsOfDirectoryAtPath:base error:nil];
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
        EffectSample sample;
        NSString* path = [base stringByAppendingPathComponent:file];
        if (!DecodeFile(path.UTF8String, static_cast<int>(sampleRate_), sample.pcm)) continue;
        const auto found = names_.find(name);
        if (found != names_.end()) effects_[found->second] = std::move(sample);
        else {
            names_.emplace(name, static_cast<int>(effects_.size()));
            effects_.push_back(std::move(sample));
        }
    }
    return !effects_.empty();
}
bool AudioUnitPlayer::LoadDevRomBank() {
    Pause();
    PortableDsc::ButtonAudio bankAudio;
    PortableDsc::DevRomSfxBank bank;
    if (!bank.LoadFromDevRom(bankAudio)) return false;
    size_t loaded = 0;
    for (const auto& entry : bankAudio.Sources()) {
        const auto& pcm = *entry.second;
        if (pcm.channels < 1 || pcm.rate < 1 || pcm.samples.empty()) continue;
        const size_t frames = pcm.samples.size() / pcm.channels;
        const size_t count = static_cast<size_t>(
            std::ceil(static_cast<double>(frames) * sampleRate_ / pcm.rate));
        EffectSample sample;
        sample.pcm.resize(count * 2);
        for (size_t i = 0; i < count; ++i) {
            const double at = static_cast<double>(i) * pcm.rate / sampleRate_;
            const size_t first = std::min(static_cast<size_t>(at), frames - 1);
            const size_t next = std::min(first + 1, frames - 1);
            const float frac = static_cast<float>(at - first);
            for (int c = 0; c < 2; ++c) {
                const int src = std::min(c, static_cast<int>(pcm.channels) - 1);
                const float a = pcm.samples[first * pcm.channels + src] / 32768.0f;
                const float b = pcm.samples[next * pcm.channels + src] / 32768.0f;
                sample.pcm[2 * i + c] = (a + (b - a) * frac) * pcm.baseVolume;
            }
        }
        const auto found = names_.find(entry.first);
        if (found != names_.end()) effects_[found->second] = std::move(sample);
        else {
            names_.emplace(entry.first, static_cast<int>(effects_.size()));
            effects_.push_back(std::move(sample));
        }
        ++loaded;
    }
    return loaded > 0;
}
void AudioUnitPlayer::Effect(const std::string& name, float gain) {
    const auto found = names_.find(name);
    if (found == names_.end()) return;
    const unsigned write = write_.load(std::memory_order_relaxed);
    if (write - read_.load(std::memory_order_acquire) >= events_.size()) return;
    events_[write % events_.size()] = {found->second, gain};
    write_.store(write + 1, std::memory_order_release);
}
OSStatus AudioUnitPlayer::Render(void* opaque, AudioUnitRenderActionFlags*, const AudioTimeStamp*,
                                 UInt32, UInt32 frames, AudioBufferList* output) {
    auto* player = static_cast<AudioUnitPlayer*>(opaque);
    // AudioUnit output configured as interleaved Float32 stereo.
    for (UInt32 b = 0; b < output->mNumberBuffers; ++b)
        std::memset(output->mBuffers[b].mData, 0, output->mBuffers[b].mDataByteSize);
    if (output->mNumberBuffers != 1) return noErr;
    float* dest = static_cast<float*>(output->mBuffers[0].mData);
    const uint64_t available = player->pcm_.size() / 2;
    const uint64_t cursor = player->cursor_.load(std::memory_order_relaxed);
    const uint64_t count = std::min<uint64_t>(frames, available > cursor ? available - cursor : 0);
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
    unsigned read = player->read_.load(std::memory_order_relaxed);
    const unsigned write = player->write_.load(std::memory_order_acquire);
    while (read != write) {
        const auto e = player->events_[read++ % player->events_.size()];
        for (auto& voice : player->voices_) {
            if (voice.sample < 0 || voice.frame >= player->effects_[voice.sample].pcm.size() / 2) {
                voice = {e.sample, 0, e.gain}; break;
            }
        }
    }
    player->read_.store(read, std::memory_order_release);
    for (auto& voice : player->voices_) {
        if (voice.sample < 0) continue;
        const auto& pcm = player->effects_[voice.sample].pcm;
        for (UInt32 i = 0; i < frames && voice.frame < pcm.size() / 2; ++i, ++voice.frame) {
            dest[i * 2] += pcm[voice.frame * 2] * voice.gain;
            dest[i * 2 + 1] += pcm[voice.frame * 2 + 1] * voice.gain;
        }
        if (voice.frame >= pcm.size() / 2) voice.sample = -1;
    }
    for (UInt32 i = 0; i < frames * 2; ++i) dest[i] = std::clamp(dest[i], -1.0f, 1.0f);
    return noErr;
}
void AudioUnitPlayer::Play() {
    if (unit_ && !running_ && AudioOutputUnitStart(unit_) == noErr) running_ = true;
}
void AudioUnitPlayer::Pause() {
    if (unit_ && running_) { AudioOutputUnitStop(unit_); running_ = false; }
}
void AudioUnitPlayer::Seek(double s) {
    Pause();
    cursor_ = std::min<uint64_t>(pcm_.size() / 2, static_cast<uint64_t>(std::max(0.0, s) * sampleRate_));
}
double AudioUnitPlayer::Position() const { return cursor_.load(std::memory_order_acquire) / sampleRate_; }
}
