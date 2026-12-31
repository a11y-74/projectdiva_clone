#include "WinMediaPlayer.h"
#include "UsmDemux.h"
#include "Misc/UTF8.h"

#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <objbase.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <propvarutil.h>

#ifdef STB_VORBIS_HEADER_ONLY
#undef STB_VORBIS_HEADER_ONLY
#endif
#include <stb_vorbis.h>
#ifdef L
#undef L
#endif
#ifdef R
#undef R
#endif
#ifdef C
#undef C
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace Comfy::PortableDsc
{
	namespace
	{
		std::FILE* OpenBinaryFile(const std::string& path)
		{
			if (std::FILE* f = _wfopen(UTF8::WideArg(path).c_str(), L"rb"))
				return f;
			return std::fopen(path.c_str(), "rb");
		}

		std::wstring ToWideBestEffort(const std::string& path)
		{
			std::wstring wide = UTF8::WideArg(path).c_str();
			// Verify UTF-8 didn't produce replacement chars when an ACP Cyrillic path is given
			if (wide.find(L'\xFFFD') != std::wstring::npos || GetFileAttributesW(wide.c_str()) == INVALID_FILE_ATTRIBUTES)
			{
				const int len = MultiByteToWideChar(CP_ACP, 0, path.c_str(), -1, nullptr, 0);
				if (len > 0)
				{
					std::wstring acp(static_cast<std::size_t>(len), L'\0');
					MultiByteToWideChar(CP_ACP, 0, path.c_str(), -1, acp.data(), len);
					if (!acp.empty() && acp.back() == L'\0') acp.pop_back();
					if (GetFileAttributesW(acp.c_str()) != INVALID_FILE_ATTRIBUTES)
						return acp;
				}
			}
			return wide;
		}

		i64 QpcNow()
		{
			LARGE_INTEGER li {};
			QueryPerformanceCounter(&li);
			return li.QuadPart;
		}

		double QpcFreq()
		{
			static const double freq = [] {
				LARGE_INTEGER li {};
				QueryPerformanceFrequency(&li);
				return li.QuadPart > 0 ? static_cast<double>(li.QuadPart) : 1.0;
			}();
			return freq;
		}
	}

	bool SongAudioBuffer::LoadOggFile(const std::string& path)
	{
		Clear();
		std::FILE* f = OpenBinaryFile(path);
		if (!f) return false;
		std::fseek(f, 0, SEEK_END);
		const long sz = std::ftell(f);
		std::fseek(f, 0, SEEK_SET);
		if (sz <= 0) { std::fclose(f); return false; }

		std::vector<u8> encoded(static_cast<std::size_t>(sz));
		const std::size_t readBytes = std::fread(encoded.data(), 1, encoded.size(), f);
		std::fclose(f);
		if (readBytes != encoded.size()) return false;

		int channels = 0;
		int srcRate = 0;
		short* pcm = nullptr;
		const int decodedFrames = stb_vorbis_decode_memory(encoded.data(), static_cast<int>(encoded.size()), &channels, &srcRate, &pcm);
		if (decodedFrames <= 0 || channels <= 0 || srcRate <= 0 || !pcm)
		{
			if (pcm) std::free(pcm);
			return false;
		}

		constexpr u32 outRate = 48000;
		const bool hasVocal = (channels >= 4);
		if (srcRate == static_cast<int>(outRate))
		{
			stereo48k.resize(static_cast<std::size_t>(decodedFrames) * 2);
			if (hasVocal)
				vocal48k.resize(static_cast<std::size_t>(decodedFrames) * 2);
			for (int i = 0; i < decodedFrames; ++i)
			{
				const i16 l = pcm[i * channels + 0];
				const i16 r = (channels >= 2) ? pcm[i * channels + 1] : l;
				stereo48k[static_cast<std::size_t>(i) * 2 + 0] = l;
				stereo48k[static_cast<std::size_t>(i) * 2 + 1] = r;
				if (hasVocal)
				{
					vocal48k[static_cast<std::size_t>(i) * 2 + 0] = pcm[i * channels + 2];
					vocal48k[static_cast<std::size_t>(i) * 2 + 1] = pcm[i * channels + 3];
				}
			}
			totalFrames = static_cast<u64>(decodedFrames);
		}
		else
		{
			const double ratio = static_cast<double>(srcRate) / static_cast<double>(outRate);
			const u64 outFrames = static_cast<u64>(static_cast<double>(decodedFrames) * static_cast<double>(outRate) / static_cast<double>(srcRate));
			stereo48k.resize(static_cast<std::size_t>(outFrames) * 2);
			if (hasVocal)
				vocal48k.resize(static_cast<std::size_t>(outFrames) * 2);
			for (u64 i = 0; i < outFrames; ++i)
			{
				const double srcPos = static_cast<double>(i) * ratio;
				const int i0 = std::min(decodedFrames - 1, static_cast<int>(srcPos));
				const int i1 = std::min(decodedFrames - 1, i0 + 1);
				const float frac = static_cast<float>(srcPos - static_cast<double>(i0));

				const float l0 = pcm[i0 * channels + 0];
				const float l1 = pcm[i1 * channels + 0];
				const float r0 = (channels >= 2) ? pcm[i0 * channels + 1] : l0;
				const float r1 = (channels >= 2) ? pcm[i1 * channels + 1] : l1;

				stereo48k[static_cast<std::size_t>(i) * 2 + 0] = static_cast<i16>(l0 + (l1 - l0) * frac);
				stereo48k[static_cast<std::size_t>(i) * 2 + 1] = static_cast<i16>(r0 + (r1 - r0) * frac);

				if (hasVocal)
				{
					const float vl0 = pcm[i0 * channels + 2];
					const float vl1 = pcm[i1 * channels + 2];
					const float vr0 = pcm[i0 * channels + 3];
					const float vr1 = pcm[i1 * channels + 3];
					vocal48k[static_cast<std::size_t>(i) * 2 + 0] = static_cast<i16>(vl0 + (vl1 - vl0) * frac);
					vocal48k[static_cast<std::size_t>(i) * 2 + 1] = static_cast<i16>(vr0 + (vr1 - vr0) * frac);
				}
			}
			totalFrames = outFrames;
		}
		std::free(pcm);
		sampleRate = outRate;
		sourceChannels = static_cast<u32>(channels);
		return totalFrames > 0;
	}

	bool SongAudioBuffer::LoadOggPreview(const std::string& path, double startSec, double durationSec)
	{
		Clear();
		if (durationSec <= 0.0) durationSec = 20.0;
		std::FILE* f = OpenBinaryFile(path);
		if (!f) return false;
		std::fseek(f, 0, SEEK_END);
		const long sz = std::ftell(f);
		std::fseek(f, 0, SEEK_SET);
		if (sz <= 0) { std::fclose(f); return false; }

		std::vector<u8> encoded(static_cast<std::size_t>(sz));
		const std::size_t readBytes = std::fread(encoded.data(), 1, encoded.size(), f);
		std::fclose(f);
		if (readBytes != encoded.size()) return false;

		int err = 0;
		stb_vorbis* v = stb_vorbis_open_memory(encoded.data(), static_cast<int>(encoded.size()), &err, nullptr);
		if (!v) return false;
		const stb_vorbis_info info = stb_vorbis_get_info(v);
		const unsigned totalSrc = stb_vorbis_stream_length_in_samples(v);
		if (info.channels <= 0 || info.sample_rate == 0 || totalSrc == 0)
		{
			stb_vorbis_close(v);
			return false;
		}
		const double totalDur = static_cast<double>(totalSrc) / static_cast<double>(info.sample_rate);
		double effStart = (startSec >= 0.0 && startSec < totalDur - 4.0)
			? startSec
			: (totalDur > 20.0 ? totalDur * 0.30 : 0.0);
		unsigned wantSrc = static_cast<unsigned>(std::ceil(durationSec * static_cast<double>(info.sample_rate)));
		if (wantSrc > totalSrc) wantSrc = totalSrc;
		unsigned startSample = static_cast<unsigned>(std::min(std::max(0.0, effStart) * info.sample_rate, static_cast<double>(totalSrc)));
		if (startSample + wantSrc > totalSrc)
			startSample = (totalSrc > wantSrc) ? (totalSrc - wantSrc) : 0;

		if (stb_vorbis_seek(v, startSample) != 1)
			stb_vorbis_seek_start(v);

		const int ch = info.channels;
		std::vector<i16> interleaved(static_cast<std::size_t>(wantSrc) * static_cast<std::size_t>(ch));
		const int decodedFrames = stb_vorbis_get_samples_short_interleaved(
			v, ch, interleaved.data(), static_cast<int>(interleaved.size()));
		stb_vorbis_close(v);
		if (decodedFrames <= 0) return false;

		constexpr u32 outRate = 48000;
		const double ratio = static_cast<double>(info.sample_rate) / static_cast<double>(outRate);
		const u64 outFrames = static_cast<u64>(static_cast<double>(decodedFrames) * static_cast<double>(outRate) / static_cast<double>(info.sample_rate));
		if (outFrames == 0) return false;
		stereo48k.resize(static_cast<std::size_t>(outFrames) * 2);
		const bool hasVocal = (ch >= 4);
		auto sampleAt = [&](int idx, int c) -> float {
			const float base = static_cast<float>(interleaved[static_cast<std::size_t>(idx) * ch + (c < ch ? c : 0)]);
			if (hasVocal)
				return std::clamp(base + static_cast<float>(interleaved[static_cast<std::size_t>(idx) * ch + (2 + c)]), -32768.0f, 32767.0f);
			return base;
		};
		for (u64 i = 0; i < outFrames; ++i)
		{
			const double srcPos = static_cast<double>(i) * ratio;
			const int i0 = std::min(decodedFrames - 1, static_cast<int>(srcPos));
			const int i1 = std::min(decodedFrames - 1, i0 + 1);
			const float frac = static_cast<float>(srcPos - static_cast<double>(i0));
			const float l = sampleAt(i0, 0) + (sampleAt(i1, 0) - sampleAt(i0, 0)) * frac;
			const float r = sampleAt(i0, 1) + (sampleAt(i1, 1) - sampleAt(i0, 1)) * frac;
			// Gentle 12ms fade-in at the very start so instant switches never click
			float env = 1.0f;
			if (i < 576) env = static_cast<float>(i) / 576.0f;
			else if (i + 576 > outFrames) env = static_cast<float>(outFrames - i) / 576.0f;
			stereo48k[static_cast<std::size_t>(i) * 2 + 0] = static_cast<i16>(std::clamp(l * env, -32768.0f, 32767.0f));
			stereo48k[static_cast<std::size_t>(i) * 2 + 1] = static_cast<i16>(std::clamp(r * env, -32768.0f, 32767.0f));
		}
		sampleRate = outRate;
		sourceChannels = 2;
		totalFrames = outFrames;
		return totalFrames > 0;
	}

	bool SongAudioBuffer::LoadMediaFile(const std::string& path)
	{
		Clear();
		const std::wstring widePath = ToWideBestEffort(path);
		if (widePath.empty()) return false;

		const HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		const bool coInit = SUCCEEDED(coHr);
		const HRESULT mfHr = MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET);
		if (FAILED(mfHr))
		{
			if (coInit) CoUninitialize();
			return false;
		}

		IMFSourceReader* reader = nullptr;
		HRESULT hr = MFCreateSourceReaderFromURL(widePath.c_str(), nullptr, &reader);
		if (SUCCEEDED(hr) && reader)
		{
			reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
			reader->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);

			IMFMediaType* outType = nullptr;
			if (SUCCEEDED(MFCreateMediaType(&outType)))
			{
				outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
				outType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
				outType->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, 2);
				outType->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, 48000);
				outType->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
				outType->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, 4);
				outType->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 48000 * 4);
				hr = reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, outType);
				outType->Release();
			}

			if (SUCCEEDED(hr))
			{
				for (;;)
				{
					DWORD streamIdx = 0, flags = 0;
					LONGLONG ts = 0;
					IMFSample* sample = nullptr;
					hr = reader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, &streamIdx, &flags, &ts, &sample);
					if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM))
					{
						if (sample) sample->Release();
						break;
					}
					if (sample)
					{
						IMFMediaBuffer* buf = nullptr;
						if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf)) && buf)
						{
							BYTE* data = nullptr;
							DWORD len = 0;
							if (SUCCEEDED(buf->Lock(&data, nullptr, &len)) && data && len >= 4)
							{
								const size_t samplesCount = (len / 4) * 2;
								const size_t oldSz = stereo48k.size();
								stereo48k.resize(oldSz + samplesCount);
								std::memcpy(stereo48k.data() + oldSz, data, samplesCount * sizeof(i16));
								buf->Unlock();
							}
							buf->Release();
						}
						sample->Release();
					}
				}
			}
			reader->Release();
		}

		MFShutdown();
		if (coInit) CoUninitialize();

		sampleRate = 48000;
		sourceChannels = 2;
		totalFrames = stereo48k.size() / 2;
		return totalFrames > 0;
	}

	void SongAudioBuffer::Clear()
	{
		totalFrames = 0;
		sourceChannels = 2;
		stereo48k.clear();
		stereo48k.shrink_to_fit();
		vocal48k.clear();
		vocal48k.shrink_to_fit();
	}

	double SongAudioBuffer::DurationSeconds() const
	{
		return static_cast<double>(totalFrames) / static_cast<double>(sampleRate ? sampleRate : 48000);
	}

	// =========================================================================
	// WinAudioEngine (waveOut 48kHz stereo low-latency mixer)
	// =========================================================================

	struct WinAudioEngine::Impl
	{
		static constexpr u32 SampleRate = 48000;
		static constexpr u32 BufferFrames = 512;
		static constexpr int BufferCount = 4;

		ButtonAudio* sfxMixer = nullptr;
		std::shared_ptr<const SongAudioBuffer> song;

		std::mutex mutex;
		bool running = false;
		bool songPlaying = false;
		bool loopEnabled = false;
		u64 loopStartFrame = 0;
		u64 loopEndFrame = 0;
		u64 songFrameCursor = 0;
		i64 lastMixQpc = 0;
		u64 lastReportedSongFrame = 0;
		mutable double maxReportedSeconds = 0.0;
		double songStartSeconds = 0.0;
		float vocalCurrentGain = 1.0f;
		float vocalTargetGain = 1.0f;
		float bgmGain = 1.0f;

		HWAVEOUT waveOut = nullptr;
		HANDLE wakeEvent = nullptr;
		WAVEHDR headers[BufferCount] {};
		std::vector<i16> buffers[BufferCount];
		std::vector<i16> sfxScratch;
		std::thread thread;
	};

	WinAudioEngine::WinAudioEngine() = default;

	WinAudioEngine::~WinAudioEngine()
	{
		Stop();
	}

	bool WinAudioEngine::Start(ButtonAudio& sfxMixer)
	{
		Stop();
		impl = std::make_unique<Impl>();
		impl->sfxMixer = &sfxMixer;
		impl->sfxScratch.resize(Impl::BufferFrames * 2);

		WAVEFORMATEX wfx {};
		wfx.wFormatTag = WAVE_FORMAT_PCM;
		wfx.nChannels = 2;
		wfx.nSamplesPerSec = Impl::SampleRate;
		wfx.wBitsPerSample = 16;
		wfx.nBlockAlign = 4;
		wfx.nAvgBytesPerSec = Impl::SampleRate * 4;

		impl->wakeEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		if (!impl->wakeEvent) return false;

		if (waveOutOpen(&impl->waveOut, WAVE_MAPPER, &wfx, reinterpret_cast<DWORD_PTR>(impl->wakeEvent), 0, CALLBACK_EVENT) != MMSYSERR_NOERROR)
		{
			CloseHandle(impl->wakeEvent);
			impl->wakeEvent = nullptr;
			return false;
		}

		for (int i = 0; i < Impl::BufferCount; ++i)
		{
			impl->buffers[i].assign(Impl::BufferFrames * 2, 0);
			impl->headers[i].lpData = reinterpret_cast<LPSTR>(impl->buffers[i].data());
			impl->headers[i].dwBufferLength = static_cast<DWORD>(impl->buffers[i].size() * sizeof(i16));
			waveOutPrepareHeader(impl->waveOut, &impl->headers[i], sizeof(WAVEHDR));
		}

		impl->running = true;
		impl->lastMixQpc = QpcNow();
		impl->thread = std::thread([this] { AudioThreadMain(); });
		return true;
	}

	void WinAudioEngine::Stop()
	{
		if (!impl) return;
		{
			std::lock_guard<std::mutex> lock(impl->mutex);
			impl->running = false;
		}
		if (impl->wakeEvent)
			SetEvent(impl->wakeEvent);
		if (impl->thread.joinable())
			impl->thread.join();
		if (impl->waveOut)
		{
			waveOutReset(impl->waveOut);
			for (int i = 0; i < Impl::BufferCount; ++i)
			{
				if (impl->headers[i].dwFlags & WHDR_PREPARED)
					waveOutUnprepareHeader(impl->waveOut, &impl->headers[i], sizeof(WAVEHDR));
			}
			waveOutClose(impl->waveOut);
			impl->waveOut = nullptr;
		}
		if (impl->wakeEvent)
		{
			CloseHandle(impl->wakeEvent);
			impl->wakeEvent = nullptr;
		}
		impl.reset();
	}

	void WinAudioEngine::SetSong(std::shared_ptr<const SongAudioBuffer> songBuffer)
	{
		if (!impl) return;
		std::lock_guard<std::mutex> lock(impl->mutex);
		impl->song = std::move(songBuffer);
		impl->songFrameCursor = 0;
		impl->lastReportedSongFrame = 0;
		impl->maxReportedSeconds = 0.0;
		impl->loopEnabled = false;
		impl->loopStartFrame = 0;
		impl->loopEndFrame = impl->song ? impl->song->totalFrames : 0;
		impl->lastMixQpc = QpcNow();
		impl->vocalCurrentGain = 1.0f;
		impl->vocalTargetGain = 1.0f;
	}

	void WinAudioEngine::SetLoopRange(bool enabled, double startSec, double endSec)
	{
		if (!impl) return;
		std::lock_guard<std::mutex> lock(impl->mutex);
		impl->loopEnabled = enabled;
		const u64 total = impl->song ? impl->song->totalFrames : 0;
		const u64 startF = (startSec > 0.0) ? static_cast<u64>(startSec * Impl::SampleRate) : 0;
		const u64 endF = (endSec > startSec && endSec > 0.0) ? static_cast<u64>(endSec * Impl::SampleRate) : total;
		impl->loopStartFrame = std::min(startF, total);
		impl->loopEndFrame = (endF > impl->loopStartFrame && endF <= total) ? endF : total;
	}

	void WinAudioEngine::SetSongPlaying(bool playing)
	{
		if (!impl) return;
		std::lock_guard<std::mutex> lock(impl->mutex);
		if (impl->songPlaying != playing)
		{
			impl->songPlaying = playing;
			impl->lastReportedSongFrame = impl->songFrameCursor;
			impl->lastMixQpc = QpcNow();
		}
	}

	void WinAudioEngine::SeekSongSeconds(double songSeconds)
	{
		if (!impl) return;
		std::lock_guard<std::mutex> lock(impl->mutex);
		const double clamped = std::max(0.0, songSeconds);
		impl->songFrameCursor = static_cast<u64>(clamped * static_cast<double>(Impl::SampleRate));
		impl->lastReportedSongFrame = impl->songFrameCursor;
		impl->maxReportedSeconds = clamped;
		impl->lastMixQpc = QpcNow();
	}

	void WinAudioEngine::SetVocalTargetGain(float gain)
	{
		if (!impl) return;
		std::lock_guard<std::mutex> lock(impl->mutex);
		impl->vocalTargetGain = std::clamp(gain, 0.0f, 1.0f);
	}

	void WinAudioEngine::SetVolumes(float bgmGain, float buttonGain, float seGain)
	{
		if (!impl) return;
		std::lock_guard<std::mutex> lock(impl->mutex);
		impl->bgmGain = std::clamp(bgmGain, 0.0f, 1.5f);
		if (impl->sfxMixer)
			impl->sfxMixer->SetVolumes(std::clamp(buttonGain, 0.0f, 1.5f), std::clamp(seGain, 0.0f, 1.5f));
	}

	void WinAudioEngine::TriggerSound(const SoundEvent& ev, double playbackTime)
	{
		if (!impl || !impl->sfxMixer) return;
		std::lock_guard<std::mutex> lock(impl->mutex);
		impl->sfxMixer->Handle(ev, playbackTime);
	}

	double WinAudioEngine::GetSongSeconds() const
	{
		if (!impl) return 0.0;
		std::lock_guard<std::mutex> lock(impl->mutex);
		const double base = static_cast<double>(impl->lastReportedSongFrame) / static_cast<double>(Impl::SampleRate);
		if (!impl->songPlaying)
			return std::max(base, impl->maxReportedSeconds);
		const double dt = static_cast<double>(QpcNow() - impl->lastMixQpc) / QpcFreq();
		const double nowSec = std::max(base + std::clamp(dt, 0.0, 0.025), impl->maxReportedSeconds);
		impl->maxReportedSeconds = nowSec;
		return nowSec;
	}

	bool WinAudioEngine::IsSongPlaying() const
	{
		if (!impl) return false;
		std::lock_guard<std::mutex> lock(impl->mutex);
		return impl->songPlaying;
	}

	void WinAudioEngine::FillBuffer(i16* outStereo, u32 frames)
	{
		std::lock_guard<std::mutex> lock(impl->mutex);
		impl->sfxMixer->Mix(impl->sfxScratch.data(), frames, Impl::SampleRate);

		const bool playSong = impl->songPlaying && impl->song && impl->song->totalFrames > 0 &&
			(impl->loopEnabled || impl->songFrameCursor < impl->song->totalFrames);
		const i16* songData = playSong ? impl->song->stereo48k.data() : nullptr;
		const i16* vocalData = (playSong && impl->song->HasVocalTrack()) ? impl->song->vocal48k.data() : nullptr;
		const u64 songTotal = impl->song ? impl->song->totalFrames : 0;
		const u64 loopStart = impl->loopEnabled ? std::min(impl->loopStartFrame, songTotal) : 0;
		const u64 loopEnd = (impl->loopEnabled && impl->loopEndFrame > loopStart && impl->loopEndFrame <= songTotal)
			? impl->loopEndFrame : songTotal;
		const bool isSnippetLoop = impl->loopEnabled && (loopStart > 0 || loopEnd < songTotal);
		constexpr u64 previewFadeFrames = Impl::SampleRate / 2; // 0.5s smooth preview fade
		u64 cursor = impl->songFrameCursor;
		const float baseScale = (vocalData ? 0.65f : 0.80f) * impl->bgmGain;
		constexpr float fadeStep = 1.0f / (0.12f * static_cast<float>(Impl::SampleRate));

		for (u32 i = 0; i < frames; ++i)
		{
			if (impl->vocalCurrentGain < impl->vocalTargetGain)
				impl->vocalCurrentGain = std::min(impl->vocalTargetGain, impl->vocalCurrentGain + fadeStep);
			else if (impl->vocalCurrentGain > impl->vocalTargetGain)
				impl->vocalCurrentGain = std::max(impl->vocalTargetGain, impl->vocalCurrentGain - fadeStep);

			if (playSong && impl->loopEnabled && cursor >= loopEnd && loopEnd > loopStart)
				cursor = loopStart;

			i32 sl = 0, sr = 0;
			if (playSong && cursor < songTotal)
			{
				float env = 1.0f;
				if (isSnippetLoop && loopEnd > loopStart + previewFadeFrames * 2)
				{
					if (cursor - loopStart < previewFadeFrames)
						env = static_cast<float>(cursor - loopStart) / static_cast<float>(previewFadeFrames);
					else if (loopEnd - cursor < previewFadeFrames)
						env = static_cast<float>(loopEnd - cursor) / static_cast<float>(previewFadeFrames);
				}
				const float bgL = static_cast<float>(songData[cursor * 2 + 0]) * baseScale * env;
				const float bgR = static_cast<float>(songData[cursor * 2 + 1]) * baseScale * env;
				const float vocL = vocalData ? (static_cast<float>(vocalData[cursor * 2 + 0]) * baseScale * env * impl->vocalCurrentGain) : 0.0f;
				const float vocR = vocalData ? (static_cast<float>(vocalData[cursor * 2 + 1]) * baseScale * env * impl->vocalCurrentGain) : 0.0f;
				sl = static_cast<i32>(bgL + vocL);
				sr = static_cast<i32>(bgR + vocR);
				++cursor;
			}
			const i32 ml = sl + static_cast<i32>(impl->sfxScratch[i * 2 + 0]);
			const i32 mr = sr + static_cast<i32>(impl->sfxScratch[i * 2 + 1]);
			outStereo[i * 2 + 0] = static_cast<i16>(std::clamp(ml, -32768, 32767));
			outStereo[i * 2 + 1] = static_cast<i16>(std::clamp(mr, -32768, 32767));
		}

		if (impl->songPlaying)
		{
			impl->lastReportedSongFrame = impl->songFrameCursor;
			impl->songFrameCursor = cursor;
			impl->lastMixQpc = QpcNow();
		}
	}

	void WinAudioEngine::AudioThreadMain()
	{
		SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);

		for (int i = 0; i < Impl::BufferCount; ++i)
		{
			FillBuffer(impl->buffers[i].data(), Impl::BufferFrames);
			waveOutWrite(impl->waveOut, &impl->headers[i], sizeof(WAVEHDR));
		}

		while (true)
		{
			WaitForSingleObject(impl->wakeEvent, 50);
			{
				std::lock_guard<std::mutex> lock(impl->mutex);
				if (!impl->running) break;
			}
			for (int i = 0; i < Impl::BufferCount; ++i)
			{
				if (impl->headers[i].dwFlags & WHDR_DONE)
				{
					FillBuffer(impl->buffers[i].data(), Impl::BufferFrames);
					waveOutWrite(impl->waveOut, &impl->headers[i], sizeof(WAVEHDR));
				}
			}
		}
	}

	// =========================================================================
	// MfVideoDecoder (Windows Media Foundation MP4 -> BGRA frames)
	// =========================================================================

	struct MfVideoDecoder::Impl
	{
		bool comInitialized = false;
		bool mfStarted = false;
		IMFSourceReader* reader = nullptr;
		bool isNv12 = false;
		bool useBt709 = true;
		bool useFullRange = false;
		u32 codedWidth = 0;
		u32 codedHeight = 0;
		u32 cropX = 0;
		u32 cropY = 0;
		u32 width = 0;
		u32 height = 0;
		LONG defaultStride = 0;

		std::mutex mutex;
		std::condition_variable cv;
		std::string sourcePath;
		bool openDone = false;
		bool openOk = false;
		bool running = false;
		bool hasPendingSeek = false;
		LONGLONG pendingSeekHns = 0;
		bool seeking = false;
		LONGLONG seekTargetHns = 0;
		LONGLONG targetHns = 0;
		LONGLONG decodedHns = -100000000LL;
		bool atEof = false;
		LONGLONG eofHns = -100000000LL;
		std::vector<u8> latestFrame;
		bool latestIsNv12 = false;
		bool latestBt709 = true;
		bool latestFullRange = false;
		bool frameDirty = false;
		bool hasDecodedFrame = false;
		std::thread thread;

		bool RefreshMediaTypeLocked()
		{
			if (!reader) return false;
			IMFMediaType* actualType = nullptr;
			if (FAILED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &actualType)) || !actualType)
				return false;

			u32 cW = 0, cH = 0;
			MFGetAttributeSize(actualType, MF_MT_FRAME_SIZE, &cW, &cH);
			GUID subtype = GUID_NULL;
			actualType->GetGUID(MF_MT_SUBTYPE, &subtype);
			isNv12 = (subtype == MFVideoFormat_NV12);

			UINT32 strideU = 0;
			LONG stride = 0;
			if (SUCCEEDED(actualType->GetUINT32(MF_MT_DEFAULT_STRIDE, &strideU)))
				stride = static_cast<LONG>(strideU);
			else
				stride = static_cast<LONG>(isNv12 ? cW : (cW * 4));

			u32 cx = 0, cy = 0, dispW = cW, dispH = cH;
			MFVideoArea area {};
			UINT32 blobSize = 0;
			if (SUCCEEDED(actualType->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&area), sizeof(area), &blobSize)) &&
				blobSize == sizeof(area) && area.Area.cx > 0 && area.Area.cy > 0)
			{
				const u32 ax = area.OffsetX.value > 0 ? static_cast<u32>(area.OffsetX.value) : 0;
				const u32 ay = area.OffsetY.value > 0 ? static_cast<u32>(area.OffsetY.value) : 0;
				const u32 aw = static_cast<u32>(area.Area.cx);
				const u32 ah = static_cast<u32>(area.Area.cy);
				if (ax + aw <= cW && ay + ah <= cH)
				{
					cx = ax;
					cy = ay;
					dispW = aw;
					dispH = ah;
				}
			}

			UINT32 yuvMatrix = 0;
			if (SUCCEEDED(actualType->GetUINT32(MF_MT_YUV_MATRIX, &yuvMatrix)))
				useBt709 = (yuvMatrix == MFVideoTransferMatrix_BT709);
			else
				useBt709 = (dispW >= 1280 || dispH >= 720);
			UINT32 nominalRange = 0;
			if (SUCCEEDED(actualType->GetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, &nominalRange)))
				useFullRange = (nominalRange == MFNominalRange_0_255);
			else
				useFullRange = false;
			actualType->Release();

			if (dispW == 0 || dispH == 0)
				return false;

			codedWidth = cW;
			codedHeight = cH;
			cropX = cx;
			cropY = cy;
			width = dispW;
			height = dispH;
			defaultStride = stride;
			return true;
		}
	};

	MfVideoDecoder::MfVideoDecoder() = default;

	MfVideoDecoder::~MfVideoDecoder()
	{
		Close();
	}

	bool MfVideoDecoder::Open(const std::string& path)
	{
		Close();
		impl = std::make_unique<Impl>();
		impl->sourcePath = path;
		impl->latestFrame.clear();
		impl->running = true;
		impl->openDone = false;
		impl->openOk = false;
		impl->targetHns = 0;
		impl->decodedHns = -100000000LL;
		// Create, read, seek, and destroy IMFSourceReader strictly on the dedicated MTA worker thread
		// so STA GUI-thread COM state (e.g. DirectInput / GetOpenFileNameW) never breaks WMV/VP9/H.264 MFTs.
		impl->thread = std::thread([this] { DecodeThreadMain(); });
		{
			std::unique_lock<std::mutex> lock(impl->mutex);
			impl->cv.wait(lock, [&] { return impl->openDone || !impl->running; });
		}
		if (!impl->openOk)
		{
			Close();
			return false;
		}
		return true;
	}

	bool MfVideoDecoder::WaitForFirstFrame(int timeoutMs)
	{
		if (!impl) return false;
		std::unique_lock<std::mutex> lock(impl->mutex);
		impl->cv.wait_for(lock, std::chrono::milliseconds(std::max(1, timeoutMs)), [&] {
			return !impl->running || impl->hasDecodedFrame || impl->atEof;
		});
		return impl->hasDecodedFrame;
	}

	void MfVideoDecoder::Close()
	{
		if (!impl) return;
		{
			std::lock_guard<std::mutex> lock(impl->mutex);
			impl->running = false;
		}
		impl->cv.notify_all();
		if (impl->thread.joinable())
			impl->thread.join();
		impl.reset();
	}

	bool MfVideoDecoder::IsOpen() const
	{
		if (!impl) return false;
		std::lock_guard<std::mutex> lock(impl->mutex);
		return impl->openOk && impl->reader != nullptr;
	}

	void MfVideoDecoder::SetTargetTime(double movieSeconds)
	{
		if (!impl) return;
		const LONGLONG newTarget = static_cast<LONGLONG>(std::max(0.0, movieSeconds) * 10000000.0);
		{
			std::lock_guard<std::mutex> lock(impl->mutex);
			constexpr LONGLONG BackwardToleranceHns = 600000LL;   // 0.06s hard sync
			constexpr LONGLONG ForwardSeekThresholdHns = 5000000LL; // 0.50s hard sync catchup

			const LONGLONG activeRef = impl->atEof
				? std::max(impl->decodedHns, impl->eofHns)
				: (impl->hasPendingSeek ? impl->pendingSeekHns : (impl->seeking ? impl->seekTargetHns : impl->decodedHns));

			const bool needBackwardSeek = (activeRef >= 0) && (newTarget + BackwardToleranceHns < activeRef);
			const bool needForwardSeek = !impl->seeking && !impl->atEof && !impl->hasPendingSeek &&
				((impl->decodedHns >= 0 && newTarget > impl->decodedHns + ForwardSeekThresholdHns) ||
				 (!impl->hasDecodedFrame && newTarget > ForwardSeekThresholdHns));

			if (needBackwardSeek || needForwardSeek)
			{
				impl->hasPendingSeek = true;
				impl->pendingSeekHns = newTarget;
				impl->atEof = false;
			}
			impl->targetHns = newTarget;
		}
		impl->cv.notify_all();
	}

	static void ConvertTightNv12ToBgra(
		const u8* nv12, u32 dispW, u32 dispH, bool bt709, bool fullRange, std::vector<u8>& outBgra)
	{
		const std::size_t outBytes = static_cast<std::size_t>(dispW) * dispH * 4;
		if (outBgra.size() != outBytes)
			outBgra.resize(outBytes);
		const u32 uvRowBytes = ((dispW + 1u) / 2u) * 2u;
		const u8* yPlane = nv12;
		const u8* uvPlane = nv12 + static_cast<std::size_t>(dispW) * dispH;

		const int ySub = fullRange ? 0 : 16;
		const int yMul = fullRange ? 256 : 298;
		const int cRE = bt709 ? (fullRange ? 403 : 459) : (fullRange ? 359 : 409);
		const int cGD = bt709 ? (fullRange ? 48 : 55) : (fullRange ? 88 : 100);
		const int cGE = bt709 ? (fullRange ? 120 : 136) : (fullRange ? 183 : 208);
		const int cBD = bt709 ? (fullRange ? 475 : 541) : (fullRange ? 454 : 516);
		auto clampByte = [](int v) -> u32 { return static_cast<u32>(v < 0 ? 0 : (v > 255 ? 255 : v)); };

		u32* dst = reinterpret_cast<u32*>(outBgra.data());
		for (u32 y = 0; y < dispH; ++y)
		{
			const u8* yRow = yPlane + static_cast<std::size_t>(y) * dispW;
			const u8* uvRow = uvPlane + static_cast<std::size_t>(y >> 1) * uvRowBytes;
			u32* dstRow = dst + static_cast<std::size_t>(y) * dispW;
			for (u32 x = 0; x < dispW; ++x)
			{
				const u32 uvIdx = x & ~1u;
				const int C = yMul * std::max(0, static_cast<int>(yRow[x]) - ySub);
				const int D = static_cast<int>(uvRow[uvIdx + 0]) - 128;
				const int E = static_cast<int>(uvRow[uvIdx + 1]) - 128;
				dstRow[x] = 0xFF000000u |
					(clampByte((C + cRE * E + 128) >> 8) << 16) |
					(clampByte((C - cGD * D - cGE * E + 128) >> 8) << 8) |
					clampByte((C + cBD * D + 128) >> 8);
			}
		}
	}

	bool MfVideoDecoder::CopyLatestNv12Frame(
		std::vector<u8>& outNv12, i32& outWidth, i32& outHeight, bool& outBt709, bool& outFullRange, bool* fresh)
	{
		if (!impl) return false;
		std::lock_guard<std::mutex> lock(impl->mutex);
		if (impl->width == 0 || impl->height == 0 || !impl->hasDecodedFrame || !impl->latestIsNv12)
			return false;
		const bool needCopy = impl->frameDirty || outNv12.size() != impl->latestFrame.size();
		if (fresh) *fresh = needCopy;
		if (needCopy)
		{
			outNv12 = impl->latestFrame;
			impl->frameDirty = false;
		}
		outWidth = static_cast<i32>(impl->width);
		outHeight = static_cast<i32>(impl->height);
		outBt709 = impl->latestBt709;
		outFullRange = impl->latestFullRange;
		return true;
	}

	bool MfVideoDecoder::CopyLatestFrame(std::vector<u8>& outBgra, i32& outWidth, i32& outHeight, bool* fresh)
	{
		if (!impl) return false;
		std::lock_guard<std::mutex> lock(impl->mutex);
		if (impl->width == 0 || impl->height == 0 || !impl->hasDecodedFrame)
			return false;
		const std::size_t expectedBgra = static_cast<std::size_t>(impl->width) * impl->height * 4;
		const bool needCopy = impl->frameDirty || outBgra.size() != expectedBgra;
		if (fresh) *fresh = needCopy;
		if (needCopy)
		{
			if (impl->latestIsNv12)
				ConvertTightNv12ToBgra(impl->latestFrame.data(), impl->width, impl->height, impl->latestBt709, impl->latestFullRange, outBgra);
			else
				outBgra = impl->latestFrame;
			impl->frameDirty = false;
		}
		outWidth = static_cast<i32>(impl->width);
		outHeight = static_cast<i32>(impl->height);
		return true;
	}

	void MfVideoDecoder::DecodeThreadMain()
	{
		auto logDiag = [](const char* msg) {
			std::fprintf(stderr, "%s\n", msg);
			std::FILE* logFile = nullptr;
			wchar_t tmpBuf[MAX_PATH] = {};
			const DWORD n = GetTempPathW(MAX_PATH, tmpBuf);
			if (n > 0 && n < MAX_PATH)
			{
				std::wstring dir = std::wstring(tmpBuf, n) + L"ProjectDivaFT_usm";
				CreateDirectoryW(dir.c_str(), nullptr);
				std::wstring logPath = dir + L"\\video_diag.log";
				logFile = _wfopen(logPath.c_str(), L"ab");
			}
			if (!logFile)
			{
				wchar_t exeBuf[MAX_PATH] = {};
				const DWORD m = GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
				if (m > 0 && m < MAX_PATH)
				{
					std::wstring exeDir(exeBuf, m);
					const auto slash = exeDir.find_last_of(L"\\/");
					if (slash != std::wstring::npos)
					{
						std::wstring dir = exeDir.substr(0, slash) + L"\\.usm_cache";
						CreateDirectoryW(dir.c_str(), nullptr);
						logFile = _wfopen((dir + L"\\video_diag.log").c_str(), L"ab");
					}
				}
			}
			if (logFile)
			{
				std::fprintf(logFile, "%s\n", msg);
				std::fclose(logFile);
			}
		};

		const HRESULT hrCom = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		bool mfStartedLocal = false;
		auto cleanupThreadComMf = [&]() {
			if (impl->reader)
			{
				impl->reader->Release();
				impl->reader = nullptr;
			}
			if (mfStartedLocal)
			{
				MFShutdown();
				mfStartedLocal = false;
			}
			if (SUCCEEDED(hrCom))
				CoUninitialize();
		};

		const std::string path = impl->sourcePath;
		HRESULT hrMf = MFStartup(MF_VERSION, MFSTARTUP_NOSOCKET);
		if (FAILED(hrMf))
			hrMf = MFStartup(MF_VERSION, MFSTARTUP_FULL);
		if (FAILED(hrMf))
		{
			char buf[256];
			std::snprintf(buf, sizeof(buf), "[MFVideo] MFStartup failed hr=0x%08lx for '%s'", static_cast<unsigned long>(hrMf), path.c_str());
			logDiag(buf);
			{
				std::lock_guard<std::mutex> lock(impl->mutex);
				impl->openOk = false;
				impl->openDone = true;
				impl->running = false;
			}
			impl->cv.notify_all();
			cleanupThreadComMf();
			return;
		}
		mfStartedLocal = true;

		const bool isUsm = IsUsmVideoPath(path);
		HRESULT lastHrOpen = S_OK, lastHrSet = S_OK;
		auto openMediaFile = [&](const std::string& mediaPath) -> bool
		{
			const std::wstring widePath = ToWideBestEffort(mediaPath);
			auto tryCreateReader = [&](const GUID& subtype, bool enableVideoProc, bool useByteStream) -> bool
			{
				if (impl->reader)
				{
					impl->reader->Release();
					impl->reader = nullptr;
				}
				IMFAttributes* attrs = nullptr;
				if (enableVideoProc && SUCCEEDED(MFCreateAttributes(&attrs, 1)) && attrs)
					attrs->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);

				HRESULT hrOpen = E_FAIL;
				if (!useByteStream)
				{
					hrOpen = MFCreateSourceReaderFromURL(widePath.c_str(), attrs, &impl->reader);
				}
				else
				{
					IMFByteStream* bs = nullptr;
					hrOpen = MFCreateFile(MF_ACCESSMODE_READ, MF_OPENMODE_FAIL_IF_NOT_EXIST, MF_FILEFLAGS_NONE, widePath.c_str(), &bs);
					if (SUCCEEDED(hrOpen) && bs)
					{
						IMFAttributes* bsAttrs = nullptr;
						if (SUCCEEDED(bs->QueryInterface(IID_PPV_ARGS(&bsAttrs))) && bsAttrs)
						{
							bsAttrs->SetString(MF_BYTESTREAM_ORIGIN_NAME, widePath.c_str());
							bsAttrs->Release();
						}
						hrOpen = MFCreateSourceReaderFromByteStream(bs, attrs, &impl->reader);
						bs->Release();
					}
				}
				if (attrs) attrs->Release();
				lastHrOpen = hrOpen;
				if (FAILED(hrOpen) || !impl->reader)
					return false;

				impl->reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
				impl->reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);

				IMFMediaType* outType = nullptr;
				if (FAILED(MFCreateMediaType(&outType)) || !outType)
					return false;
				outType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
				outType->SetGUID(MF_MT_SUBTYPE, subtype);
				const HRESULT hrSet = impl->reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, outType);
				outType->Release();
				lastHrSet = hrSet;
				if (FAILED(hrSet))
					return false;

				return impl->RefreshMediaTypeLocked();
			};

			// Prefer native NV12 CPU decode, then VideoProcessor NV12 (for 10-bit/I420 VP9), then RGB32 fallback;
			// retry via IMFByteStream if URL parsing fails (e.g. paths containing '#', '%', '?', or non-ASCII chars).
			return tryCreateReader(MFVideoFormat_NV12, false, false) ||
				tryCreateReader(MFVideoFormat_NV12, true, false) ||
				tryCreateReader(MFVideoFormat_RGB32, true, false) ||
				tryCreateReader(MFVideoFormat_RGB32, false, false) ||
				tryCreateReader(MFVideoFormat_NV12, false, true) ||
				tryCreateReader(MFVideoFormat_NV12, true, true) ||
				tryCreateReader(MFVideoFormat_RGB32, true, true);
		};

		std::string openPath = path;
		bool opened = false;
		for (int attempt = 0; attempt < (isUsm ? 2 : 1); ++attempt)
		{
			if (isUsm)
			{
				std::string prepared, usmErr;
				if (!PrepareUsmVideoFile(path, "", prepared, usmErr))
				{
					char buf[512];
					std::snprintf(buf, sizeof(buf), "[USM] Failed to prepare '%s': %s", path.c_str(), usmErr.c_str());
					logDiag(buf);
					break;
				}
				openPath = std::move(prepared);
			}
			if (openMediaFile(openPath))
			{
				opened = true;
				break;
			}
			if (isUsm && attempt == 0 && !openPath.empty())
				DeleteFileW(ToWideBestEffort(openPath).c_str());
		}

		{
			std::lock_guard<std::mutex> lock(impl->mutex);
			impl->openOk = opened;
			impl->openDone = true;
			if (!opened) impl->running = false;
		}
		impl->cv.notify_all();
		if (!opened)
		{
			char buf[512];
			std::snprintf(buf, sizeof(buf), "[MFVideo] Failed to open '%s' (openPath='%s', hrOpen=0x%08lx, hrSet=0x%08lx)",
				path.c_str(), openPath.c_str(), static_cast<unsigned long>(lastHrOpen), static_cast<unsigned long>(lastHrSet));
			logDiag(buf);
			cleanupThreadComMf();
			return;
		}

		std::vector<u8> scratch;
		bool loggedCopyFail = false;
		bool loggedReadFail = false;
		IMFSample* catchupSample = nullptr;
		LONGLONG catchupTimestamp = -100000000LL;
		bool catchupIsNv12 = false;
		bool catchupBt709 = true;
		bool catchupFullRange = false;
		u32 catchupDispW = 0, catchupDispH = 0, catchupCodedH = 0, catchupCropX = 0, catchupCropY = 0;
		LONG catchupStride = 0;

		auto copyTightNv12 = [&](const u8* yPlane, ptrdiff_t yPitch, const u8* uvPlane, ptrdiff_t uvPitch,
			u32 dispW, u32 dispH, u32 cropX, u32 cropY) -> bool
		{
			const u32 uvW = (dispW + 1u) / 2u;
			const u32 uvH = (dispH + 1u) / 2u;
			const u32 uvRowBytes = uvW * 2u;
			const std::size_t yBytes = static_cast<std::size_t>(dispW) * dispH;
			const std::size_t totalBytes = yBytes + static_cast<std::size_t>(uvRowBytes) * uvH;
			if (scratch.size() != totalBytes)
				scratch.resize(totalBytes);

			u8* dstY = scratch.data();
			for (u32 y = 0; y < dispH; ++y)
			{
				const u8* srcRow = yPlane + static_cast<ptrdiff_t>(cropY + y) * yPitch + cropX;
				std::memcpy(dstY + static_cast<std::size_t>(y) * dispW, srcRow, dispW);
			}
			u8* dstUv = scratch.data() + yBytes;
			const u32 cropUvX = cropX & ~1u;
			const u32 cropUvY = cropY >> 1;
			for (u32 y = 0; y < uvH; ++y)
			{
				const u8* srcRow = uvPlane + static_cast<ptrdiff_t>(cropUvY + y) * uvPitch + cropUvX;
				std::memcpy(dstUv + static_cast<std::size_t>(y) * uvRowBytes, srcRow, uvRowBytes);
			}
			return true;
		};

		auto copySampleToScratch = [&](IMFSample* smp, bool isNv12, u32 dispW, u32 dispH, u32 codedH, u32 cropX, u32 cropY, LONG defStride) -> bool
		{
			bool copied = false;
			IMFMediaBuffer* mediaBuf = nullptr;
			DWORD bufCount = 0;
			const HRESULT hrBuf = (SUCCEEDED(smp->GetBufferCount(&bufCount)) && bufCount == 1)
				? smp->GetBufferByIndex(0, &mediaBuf)
				: smp->ConvertToContiguousBuffer(&mediaBuf);
			if (SUCCEEDED(hrBuf) && mediaBuf)
			{
				if (isNv12)
				{
					const u32 uvW = (dispW + 1u) / 2u;
					const u32 uvH = (dispH + 1u) / 2u;
					const u32 uvRowBytes = uvW * 2u;
					IMF2DBuffer* buf2d = nullptr;
					if (SUCCEEDED(mediaBuf->QueryInterface(IID_PPV_ARGS(&buf2d))) && buf2d)
					{
						BYTE* scan0 = nullptr;
						LONG pitch = 0;
						if (SUCCEEDED(buf2d->Lock2D(&scan0, &pitch)) && scan0 && pitch > 0)
						{
							const u32 absStride = static_cast<u32>(pitch);
							if (absStride >= cropX + dispW && absStride >= (cropX & ~1u) + uvRowBytes)
							{
								const u8* uvPlane = scan0 + static_cast<ptrdiff_t>(codedH) * pitch;
								copied = copyTightNv12(scan0, pitch, uvPlane, pitch, dispW, dispH, cropX, cropY);
							}
							buf2d->Unlock2D();
						}
						buf2d->Release();
					}
					if (!copied)
					{
						BYTE* data = nullptr;
						DWORD maxLen = 0, curLen = 0;
						if (SUCCEEDED(mediaBuf->Lock(&data, &maxLen, &curLen)) && data)
						{
							const u32 absStride = static_cast<u32>(defStride > 0 ? defStride : static_cast<LONG>(dispW));
							u32 planeH = codedH;
							std::size_t uvOffset = static_cast<std::size_t>(planeH) * absStride;
							std::size_t needed = uvOffset + static_cast<std::size_t>((cropY >> 1) + uvH) * absStride;
							// Tightly-packed 1080p NV12 buffers may have curLen == stride * dispH * 3/2 even when codedH == 1088.
							if (static_cast<std::size_t>(curLen) < needed && dispH > 0 && dispH < planeH)
							{
								planeH = dispH;
								uvOffset = static_cast<std::size_t>(planeH) * absStride;
								needed = uvOffset + static_cast<std::size_t>((cropY >> 1) + uvH) * absStride;
							}
							if (absStride >= cropX + dispW && absStride >= (cropX & ~1u) + uvRowBytes && static_cast<std::size_t>(curLen) >= needed)
								copied = copyTightNv12(data, absStride, data + uvOffset, absStride, dispW, dispH, cropX, cropY);
							mediaBuf->Unlock();
						}
					}
				}
				else
				{
					const std::size_t expectedBytes = static_cast<std::size_t>(dispW) * dispH * 4;
					if (scratch.size() != expectedBytes)
						scratch.resize(expectedBytes, 0);
					const u32 rowBytes = dispW * 4;
					const ptrdiff_t cropByteOffset = static_cast<ptrdiff_t>(cropX) * 4;
					IMF2DBuffer* buf2d = nullptr;
					if (SUCCEEDED(mediaBuf->QueryInterface(IID_PPV_ARGS(&buf2d))) && buf2d)
					{
						BYTE* scan0 = nullptr;
						LONG pitch = 0;
						if (SUCCEEDED(buf2d->Lock2D(&scan0, &pitch)) && scan0)
						{
							for (u32 y = 0; y < dispH; ++y)
							{
								const BYTE* srcRow = scan0 + static_cast<ptrdiff_t>(cropY + y) * pitch + cropByteOffset;
								std::memcpy(&scratch[static_cast<std::size_t>(y) * rowBytes], srcRow, rowBytes);
							}
							buf2d->Unlock2D();
							copied = true;
						}
						buf2d->Release();
					}
					else
					{
						BYTE* data = nullptr;
						DWORD maxLen = 0, curLen = 0;
						if (SUCCEEDED(mediaBuf->Lock(&data, &maxLen, &curLen)) && data)
						{
							const LONG stride = defStride ? defStride : static_cast<LONG>(rowBytes);
							const bool bottomUp = stride < 0;
							const u32 absStride = static_cast<u32>(bottomUp ? -stride : stride);
							for (u32 y = 0; y < dispH; ++y)
							{
								const u32 codedRow = cropY + y;
								const u32 srcY = bottomUp ? (codedH - 1 - codedRow) : codedRow;
								const std::size_t offset = static_cast<std::size_t>(srcY) * absStride + static_cast<std::size_t>(cropByteOffset);
								if (offset + rowBytes <= curLen)
									std::memcpy(&scratch[static_cast<std::size_t>(y) * rowBytes], data + offset, rowBytes);
							}
							mediaBuf->Unlock();
							copied = true;
						}
					}
				}
				mediaBuf->Release();
			}
			return copied;
		};

		auto publishScratch = [&](LONGLONG ts, bool isNv12, bool bt709, bool fullRange)
		{
			std::lock_guard<std::mutex> lock(impl->mutex);
			impl->latestFrame.swap(scratch);
			impl->latestIsNv12 = isNv12;
			impl->latestBt709 = bt709;
			impl->latestFullRange = fullRange;
			impl->decodedHns = ts;
			impl->seeking = false;
			impl->frameDirty = true;
			impl->hasDecodedFrame = true;
			impl->cv.notify_all();
		};

		while (true)
		{
			bool doSeek = false;
			LONGLONG seekPos = 0;
			bool curIsNv12 = false;
			bool curBt709 = true;
			bool curFullRange = false;
			u32 curDispW = 0, curDispH = 0, curCodedH = 0, curCropX = 0, curCropY = 0;
			LONG curStride = 0;
			{
				std::unique_lock<std::mutex> lock(impl->mutex);
				impl->cv.wait_for(lock, std::chrono::milliseconds(4), [&] {
					return !impl->running || impl->hasPendingSeek ||
						(!impl->atEof && (impl->seeking || impl->decodedHns < impl->targetHns));
				});
				if (!impl->running) break;
				if (impl->hasPendingSeek)
				{
					doSeek = true;
					seekPos = impl->pendingSeekHns;
					impl->hasPendingSeek = false;
					impl->seeking = true;
					impl->seekTargetHns = seekPos;
					impl->atEof = false;
					if (catchupSample)
					{
						catchupSample->Release();
						catchupSample = nullptr;
					}
				}
				if (!doSeek && (impl->atEof || (!impl->seeking && impl->decodedHns >= impl->targetHns)))
					continue;
				curIsNv12 = impl->isNv12;
				curBt709 = impl->useBt709;
				curFullRange = impl->useFullRange;
				curDispW = impl->width;
				curDispH = impl->height;
				curCodedH = impl->codedHeight ? impl->codedHeight : impl->height;
				curCropX = impl->cropX;
				curCropY = impl->cropY;
				curStride = impl->defaultStride;
			}

			if (doSeek)
			{
				PROPVARIANT var {};
				var.vt = VT_I8;
				var.hVal.QuadPart = seekPos;
				const HRESULT hrSeek = impl->reader->SetCurrentPosition(GUID_NULL, var);
				if (FAILED(hrSeek))
				{
					std::lock_guard<std::mutex> lock(impl->mutex);
					impl->seeking = false;
				}
			}

			DWORD streamIndex = 0, flags = 0;
			LONGLONG timestamp = 0;
			IMFSample* sample = nullptr;
			const HRESULT hr = impl->reader->ReadSample(
				MF_SOURCE_READER_FIRST_VIDEO_STREAM,
				0, &streamIndex, &flags, &timestamp, &sample);

			if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
			{
				std::lock_guard<std::mutex> lock(impl->mutex);
				if (impl->RefreshMediaTypeLocked())
				{
					curIsNv12 = impl->isNv12;
					curBt709 = impl->useBt709;
					curFullRange = impl->useFullRange;
					curDispW = impl->width;
					curDispH = impl->height;
					curCodedH = impl->codedHeight ? impl->codedHeight : impl->height;
					curCropX = impl->cropX;
					curCropY = impl->cropY;
					curStride = impl->defaultStride;
				}
			}

			if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM))
			{
				if (FAILED(hr) && !loggedReadFail)
				{
					loggedReadFail = true;
					char buf[512];
					std::snprintf(buf, sizeof(buf), "[MFVideo] ReadSample failed hr=0x%08lx flags=0x%08lx for '%s'",
						static_cast<unsigned long>(hr), static_cast<unsigned long>(flags), path.c_str());
					logDiag(buf);
				}
				if (sample) sample->Release();
				if (catchupSample)
				{
					if (copySampleToScratch(catchupSample, catchupIsNv12, catchupDispW, catchupDispH, catchupCodedH, catchupCropX, catchupCropY, catchupStride))
						publishScratch(catchupTimestamp, catchupIsNv12, catchupBt709, catchupFullRange);
					catchupSample->Release();
					catchupSample = nullptr;
				}
				// If an initial forward seek before the first decoded frame immediately hit EOF/error
				// (common on WebM/TS streams when movieOffset > 0.5s), fall back to decoding from 0.
				bool retryFromStart = false;
				{
					std::lock_guard<std::mutex> lock(impl->mutex);
					if (doSeek && seekPos > 0 && !impl->hasDecodedFrame)
					{
						retryFromStart = true;
						impl->seeking = false;
						impl->atEof = false;
					}
					else
					{
						impl->atEof = true;
						impl->seeking = false;
						impl->eofHns = std::max(impl->decodedHns, impl->seekTargetHns);
						impl->cv.notify_all();
					}
				}
				if (retryFromStart)
				{
					PROPVARIANT var0 {};
					var0.vt = VT_I8;
					var0.hVal.QuadPart = 0;
					impl->reader->SetCurrentPosition(GUID_NULL, var0);
					continue;
				}
				std::this_thread::sleep_for(std::chrono::milliseconds(8));
				continue;
			}
			if (!sample || (flags & MF_SOURCE_READERF_STREAMTICK))
			{
				if (sample) sample->Release();
				continue;
			}

			bool stillCatchingUp = false;
			bool dropOutOfOrder = false;
			{
				std::lock_guard<std::mutex> lock(impl->mutex);
				constexpr LONGLONG CatchupMarginHns = 400000LL; // 40ms (~1 frame tolerance)
				stillCatchingUp = impl->seeking && (timestamp + CatchupMarginHns < impl->seekTargetHns);
				dropOutOfOrder = !doSeek && !impl->seeking && impl->hasDecodedFrame &&
					(timestamp + 10000LL < impl->decodedHns);
			}
			if (dropOutOfOrder)
			{
				sample->Release();
				continue;
			}
			if (stillCatchingUp)
			{
				if (catchupSample) catchupSample->Release();
				catchupSample = sample;
				catchupTimestamp = timestamp;
				catchupIsNv12 = curIsNv12;
				catchupBt709 = curBt709;
				catchupFullRange = curFullRange;
				catchupDispW = curDispW;
				catchupDispH = curDispH;
				catchupCodedH = curCodedH;
				catchupCropX = curCropX;
				catchupCropY = curCropY;
				catchupStride = curStride;
				continue;
			}

			if (catchupSample)
			{
				catchupSample->Release();
				catchupSample = nullptr;
			}
			const bool copied = copySampleToScratch(sample, curIsNv12, curDispW, curDispH, curCodedH, curCropX, curCropY, curStride);
			sample->Release();
			if (copied)
				publishScratch(timestamp, curIsNv12, curBt709, curFullRange);
			else if (!loggedCopyFail)
			{
				loggedCopyFail = true;
				char buf[512];
				std::snprintf(buf, sizeof(buf), "[MFVideo] CopySample failed for '%s' (nv12=%d %ux%u codedH=%u stride=%ld)",
					path.c_str(), curIsNv12 ? 1 : 0, curDispW, curDispH, curCodedH, curStride);
				logDiag(buf);
			}
		}

		if (catchupSample)
			catchupSample->Release();

		cleanupThreadComMf();
	}
}

#endif
