#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace Comfy::PortableDsc
{
	// Menu BGM taken from the iOS port: `menu_vox_ipad.mp3` loops on the main
	// menu only, mixed at 0.42 gain. Decoding lives in the shared core so every
	// host (including PS4, which has no MP3 codec in its audio stack) gets the
	// exact same track without platform codecs.
	class MenuMusic
	{
	public:
		static constexpr std::uint32_t OutputSampleRate = 48000;
		static constexpr float DefaultGain = 0.42f;

		// Decodes the whole file to interleaved stereo float at OutputSampleRate.
		// Returns false and leaves the object empty when the file cannot be read.
		bool Load(const std::string& path);
		void Unload();

		bool Loaded() const { return !samples_.empty(); }
		std::size_t FrameCount() const { return samples_.size() / 2; }
		double DurationSeconds() const;

		void Play();
		void Stop();
		bool Playing() const { return playing_; }

		void SetGain(float gain) { gain_ = gain; }
		float Gain() const { return gain_; }

		// Adds the next frames into an interleaved stereo buffer. The music
		// loops seamlessly; when stopped this is a no-op.
		void Mix(float* interleavedStereo, std::size_t frames);

	private:
		std::vector<float> samples_; // interleaved stereo, OutputSampleRate
		std::size_t cursor_ = 0;
		bool playing_ = false;
		float gain_ = DefaultGain;
	};
}
