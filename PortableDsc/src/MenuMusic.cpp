#include "MenuMusic.h"

#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"

#include <algorithm>
#include <cmath>

namespace Comfy::PortableDsc
{
	namespace
	{
		// Linear resampling is enough for a looping menu bed and keeps the
		// shared core free of an extra dependency.
		std::vector<float> ResampleTo48k(const float* input, std::size_t inputFrames,
			std::uint32_t inputRate, std::uint32_t channels)
		{
			std::vector<float> out;
			if (inputFrames == 0 || channels == 0)
				return out;

			const double ratio = static_cast<double>(inputRate) / MenuMusic::OutputSampleRate;
			const std::size_t outFrames = static_cast<std::size_t>(inputFrames / ratio);
			out.resize(outFrames * 2);

			for (std::size_t i = 0; i < outFrames; ++i)
			{
				const double src = static_cast<double>(i) * ratio;
				const std::size_t i0 = std::min(static_cast<std::size_t>(src), inputFrames - 1);
				const std::size_t i1 = std::min(i0 + 1, inputFrames - 1);
				const float t = static_cast<float>(src - static_cast<double>(i0));

				for (std::uint32_t ch = 0; ch < 2; ++ch)
				{
					const std::uint32_t sourceChannel = channels == 1 ? 0 : std::min(ch, channels - 1);
					const float a = input[i0 * channels + sourceChannel];
					const float b = input[i1 * channels + sourceChannel];
					out[i * 2 + ch] = a + (b - a) * t;
				}
			}
			return out;
		}
	}

	bool MenuMusic::Load(const std::string& path)
	{
		Unload();

		drmp3 decoder {};
		if (!drmp3_init_file(&decoder, path.c_str(), nullptr))
			return false;

		const std::uint32_t channels = decoder.channels;
		const std::uint32_t rate = decoder.sampleRate;
		const drmp3_uint64 totalFrames = drmp3_get_pcm_frame_count(&decoder);

		std::vector<float> decoded;
		if (totalFrames > 0 && channels > 0)
		{
			decoded.resize(static_cast<std::size_t>(totalFrames) * channels);
			const drmp3_uint64 read = drmp3_read_pcm_frames_f32(&decoder, totalFrames, decoded.data());
			decoded.resize(static_cast<std::size_t>(read) * channels);
		}
		drmp3_uninit(&decoder);

		if (decoded.empty())
			return false;

		samples_ = ResampleTo48k(decoded.data(), decoded.size() / channels, rate, channels);
		cursor_ = 0;
		playing_ = false;
		return !samples_.empty();
	}

	void MenuMusic::Unload()
	{
		samples_.clear();
		cursor_ = 0;
		playing_ = false;
	}

	double MenuMusic::DurationSeconds() const
	{
		return static_cast<double>(FrameCount()) / OutputSampleRate;
	}

	void MenuMusic::Play()
	{
		if (!Loaded())
			return;
		// Restart from the top only when the track had finished looping out.
		if (cursor_ >= FrameCount())
			cursor_ = 0;
		playing_ = true;
	}

	void MenuMusic::Stop()
	{
		playing_ = false;
	}

	void MenuMusic::Mix(float* interleavedStereo, std::size_t frames)
	{
		if (!playing_ || samples_.empty() || interleavedStereo == nullptr)
			return;

		const std::size_t total = FrameCount();
		for (std::size_t i = 0; i < frames; ++i)
		{
			if (cursor_ >= total)
				cursor_ = 0;
			const float l = samples_[cursor_ * 2 + 0] * gain_;
			const float r = samples_[cursor_ * 2 + 1] * gain_;
			interleavedStereo[i * 2 + 0] += l;
			interleavedStereo[i * 2 + 1] += r;
			++cursor_;
		}
	}
}
