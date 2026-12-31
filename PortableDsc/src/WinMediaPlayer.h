#pragma once
#include "ButtonAudio.h"
#include "Types.h"
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace Comfy::PortableDsc
{
	struct SongAudioBuffer
	{
		u32 sampleRate = 48000;
		u32 sourceChannels = 2;
		u64 totalFrames = 0;
		std::vector<i16> stereo48k;
		std::vector<i16> vocal48k;

		bool LoadOggFile(const std::string& path);
		bool LoadOggPreview(const std::string& path, double startSec, double durationSec);
		bool LoadMediaFile(const std::string& path);
		void Clear();
		double DurationSeconds() const;
		bool HasVocalTrack() const { return !vocal48k.empty(); }
	};

	class WinAudioEngine
	{
	public:
		WinAudioEngine();
		~WinAudioEngine();

		WinAudioEngine(const WinAudioEngine&) = delete;
		WinAudioEngine& operator=(const WinAudioEngine&) = delete;

		bool Start(ButtonAudio& sfxMixer);
		void Stop();

		void SetSong(std::shared_ptr<const SongAudioBuffer> songBuffer);
		void SetSongPlaying(bool playing);
		void SetLoopRange(bool enabled, double startSec = 0.0, double endSec = 0.0);
		void SeekSongSeconds(double songSeconds);
		void SetVocalTargetGain(float gain);
		void SetVolumes(float bgmGain, float buttonGain, float seGain);
		void TriggerSound(const SoundEvent& ev, double playbackTime);
		bool LoadCustomWav(ButtonAudio& audio, const std::string& name, const std::vector<u8>& bytes)
		{
			return audio.LoadWav(name, bytes.data(), bytes.size(), 1.0f);
		}

		double GetSongSeconds() const;
		bool IsSongPlaying() const;

	private:
		void AudioThreadMain();
		void FillBuffer(i16* outStereo, u32 frames);

		struct Impl;
		std::unique_ptr<Impl> impl;
	};

	class MfVideoDecoder
	{
	public:
		MfVideoDecoder();
		~MfVideoDecoder();

		MfVideoDecoder(const MfVideoDecoder&) = delete;
		MfVideoDecoder& operator=(const MfVideoDecoder&) = delete;

		bool Open(const std::string& path);
		void Close();
		bool IsOpen() const;

		void SetTargetTime(double movieSeconds);
		bool WaitForFirstFrame(int timeoutMs = 400);
		bool CopyLatestNv12Frame(std::vector<u8>& outNv12, i32& outWidth, i32& outHeight, bool& outBt709, bool& outFullRange, bool* fresh = nullptr);
		bool CopyLatestFrame(std::vector<u8>& outBgra, i32& outWidth, i32& outHeight, bool* fresh = nullptr);

	private:
		void DecodeThreadMain();

		struct Impl;
		std::unique_ptr<Impl> impl;
	};
}
