#include "PortableComfyPlatform.h"
#include "Core/Logger.h"
#include "IO/Archive/FArc.h"
#include "IO/Crypto/Crypto.h"
#include "IO/File.h"
#include "IO/Path.h"
#include "IO/Stream/FileStream.h"
#include "IO/Stream/MemoryStream.h"
#include "Misc/StringUtil.h"
#include "Misc/UTF8.h"
#include "Time/TimeSpan.h"

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <sys/stat.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace Comfy::PortableDsc
{
	namespace
	{
		std::mutex g_platformMutex;
		std::string g_devRomRoot = "dev_rom";
		std::string g_external2DJpRoot;
		std::string g_external2DEnRoot;
		AssetLanguage g_assetLanguage = AssetLanguage::English;
		AssetReadCallback g_assetReader;

		void TrimTrailingSeparators(std::string& dir)
		{
			while (!dir.empty() && (dir.back() == '/' || dir.back() == '\\'))
				dir.pop_back();
		}

		bool AssetFileExistsOnDisk(const std::string& path)
		{
			if (path.empty())
				return false;
#ifdef _WIN32
			const int wlen = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
			if (wlen > 0)
			{
				std::wstring wpath(static_cast<size_t>(wlen), L'\0');
				MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wpath.data(), wlen);
				struct _stat64 st {};
				if (_wstat64(wpath.c_str(), &st) == 0 && (st.st_mode & _S_IFREG) != 0)
					return true;
			}
#endif
			struct stat st {};
			return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
		}
	}

	void SetDevRomRoot(std::string rootDirectory)
	{
		std::lock_guard<std::mutex> lock(g_platformMutex);
		TrimTrailingSeparators(rootDirectory);
		g_devRomRoot = std::move(rootDirectory);
	}

	const std::string& GetDevRomRoot()
	{
		return g_devRomRoot;
	}

	void SetAssetLanguage(AssetLanguage language)
	{
		std::lock_guard<std::mutex> lock(g_platformMutex);
		g_assetLanguage = language;
	}

	AssetLanguage GetAssetLanguage()
	{
		std::lock_guard<std::mutex> lock(g_platformMutex);
		return g_assetLanguage;
	}

	void SetExternal2DRoots(std::string jpDirectory, std::string enDirectory)
	{
		std::lock_guard<std::mutex> lock(g_platformMutex);
		TrimTrailingSeparators(jpDirectory);
		TrimTrailingSeparators(enDirectory);
		g_external2DJpRoot = std::move(jpDirectory);
		g_external2DEnRoot = std::move(enDirectory);
	}

	void SetAssetReader(AssetReadCallback callback)
	{
		std::lock_guard<std::mutex> lock(g_platformMutex);
		g_assetReader = std::move(callback);
	}

	std::string ResolveAssetPath(std::string_view filePath)
	{
		std::lock_guard<std::mutex> lock(g_platformMutex);
		std::string normalized(filePath);
		std::replace(normalized.begin(), normalized.end(), '\\', '/');

		constexpr std::string_view prefix = "dev_rom/";
		constexpr std::string_view prefix2d = "dev_rom/2d/";
		if (normalized.rfind(prefix2d, 0) == 0)
		{
			const std::string relName = normalized.substr(prefix2d.size());
			// These two files form one PS4 Future Tone HUD. The English Steam
			// overlay is Mega Mix+ and must never replace either half.
			const bool futureToneHud = relName == "aet_gam_cmn.bin" || relName == "spr_gam_cmn.farc";
			const bool isEn = (g_assetLanguage == AssetLanguage::English) && !futureToneHud;
			const std::string& primaryExt = isEn ? g_external2DEnRoot : g_external2DJpRoot;
			const std::string& secondaryExt = isEn ? g_external2DJpRoot : g_external2DEnRoot;
			const std::string primarySubdir = isEn ? "2d_en" : "2d";

			auto tryCandidate = [&](const std::string& candidate) -> std::string {
				return (!candidate.empty() && AssetFileExistsOnDisk(candidate)) ? candidate : std::string();
			};

			// Project-local packs take precedence over old external test exports.
			if (!g_devRomRoot.empty())
			{
				if (auto found = tryCandidate(g_devRomRoot + "/" + primarySubdir + "/" + relName); !found.empty())
					return found;
				if (primarySubdir != "2d")
				{
					if (auto found = tryCandidate(g_devRomRoot + "/2d/" + relName); !found.empty())
						return found;
				}
			}
			if (!primaryExt.empty())
			{
				if (auto found = tryCandidate(primaryExt + "/" + relName); !found.empty())
					return found;
			}
			if (!secondaryExt.empty())
			{
				if (auto found = tryCandidate(secondaryExt + "/" + relName); !found.empty())
					return found;
			}
			if (!g_devRomRoot.empty())
				return g_devRomRoot + "/2d/" + relName;
		}
		else if (!g_devRomRoot.empty() && normalized.rfind(prefix, 0) == 0)
		{
			return g_devRomRoot + "/" + normalized.substr(prefix.size());
		}
		return normalized;
	}
}

namespace Comfy::UTF8
{
	namespace
	{
		void AppendUtf8(std::string& out, uint32_t cp)
		{
			if (cp < 0x80)
			{
				out.push_back(static_cast<char>(cp));
			}
			else if (cp < 0x800)
			{
				out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
				out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
			}
			else if (cp < 0x10000)
			{
				out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
				out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
				out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
			}
			else
			{
				out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
				out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
				out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
				out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
			}
		}
	}

	std::string Narrow(std::wstring_view inputString)
	{
		std::string out;
		out.reserve(inputString.size());
		for (size_t i = 0; i < inputString.size(); ++i)
		{
			uint32_t cp = static_cast<uint16_t>(inputString[i]);
			if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < inputString.size())
			{
				uint32_t lo = static_cast<uint16_t>(inputString[i + 1]);
				if (lo >= 0xDC00 && lo <= 0xDFFF)
				{
					cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
					++i;
				}
			}
			AppendUtf8(out, cp);
		}
		return out;
	}

	std::wstring Widen(std::string_view inputString)
	{
		std::wstring out;
		const unsigned char* s = reinterpret_cast<const unsigned char*>(inputString.data());
		size_t i = 0, n = inputString.size();
		while (i < n)
		{
			uint32_t cp = 0xFFFD;
			unsigned char b = s[i];
			if (b < 0x80) { cp = b; ++i; }
			else if ((b & 0xE0) == 0xC0 && i + 1 < n) { cp = ((b & 0x1F) << 6) | (s[i + 1] & 0x3F); i += 2; }
			else if ((b & 0xF0) == 0xE0 && i + 2 < n) { cp = ((b & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F); i += 3; }
			else if ((b & 0xF8) == 0xF0 && i + 3 < n) { cp = ((b & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) | ((s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F); i += 4; }
			else { ++i; }

			if (cp <= 0xFFFF)
			{
				out.push_back(static_cast<wchar_t>(cp));
			}
			else
			{
				cp -= 0x10000;
				out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
				out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
			}
		}
		return out;
	}

	WideArg::WideArg(std::string_view inputString)
	{
		const std::wstring wide = Widen(inputString);
		convertedLength = static_cast<int>(wide.size());
		if (convertedLength < static_cast<int>(stackBuffer.size()))
		{
			std::copy(wide.begin(), wide.end(), stackBuffer.begin());
			stackBuffer[convertedLength] = L'\0';
		}
		else
		{
			heapBuffer = std::make_unique<wchar_t[]>(static_cast<size_t>(convertedLength) + 1);
			std::copy(wide.begin(), wide.end(), heapBuffer.get());
			heapBuffer[convertedLength] = L'\0';
		}
	}

	const wchar_t* WideArg::c_str() const
	{
		return (convertedLength < static_cast<int>(stackBuffer.size())) ? stackBuffer.data() : heapBuffer.get();
	}
}

namespace Comfy
{
	void Logger::NewLine() { std::putc('\n', GetStream()); }

	void Logger::Log(char const* const format, ...)
	{
		va_list args;
		va_start(args, format);
		std::vfprintf(GetStream(), format, args);
		va_end(args);
	}

	void Logger::LogLine(char const* const format, ...)
	{
		va_list args;
		va_start(args, format);
		std::vfprintf(GetStream(), format, args);
		va_end(args);
		std::putchar('\n');
	}

	void Logger::LogError(char const* const format, ...)
	{
		va_list args;
		va_start(args, format);
		std::vfprintf(GetErrorStream(), format, args);
		va_end(args);
	}

	void Logger::LogErrorLine(char const* const format, ...)
	{
		va_list args;
		va_start(args, format);
		std::vfprintf(GetErrorStream(), format, args);
		va_end(args);
		std::putchar('\n');
	}

	FILE* Logger::GetStream() { return stdout; }
	FILE* Logger::GetErrorStream() { return stderr; }

	namespace
	{
		struct TimingState
		{
			bool initialized = false;
			std::chrono::steady_clock::time_point start;
		} g_timing;
	}

	void TimeSpan::FormatTimeBuffer(char* buffer, size_t bufferSize) const
	{
		const f64 msRoundSeconds = RoundToMilliseconds(Absolute()).timeInSeconds;
		assert(bufferSize >= RequiredFormatBufferSize);
		if (glm::isnan(msRoundSeconds) || glm::isinf(msRoundSeconds))
		{
			strcpy_s(buffer, bufferSize, "--:--.---");
			return;
		}
		constexpr auto maxDisplayableTime = TimeSpan::FromSeconds(3599.999999);
		const f64 msRoundSecondsAbs = Min(msRoundSeconds, maxDisplayableTime.TotalSeconds());
		const f64 min = glm::floor(glm::mod(msRoundSecondsAbs, 3600.0) / 60.0);
		const f64 sec = glm::mod(msRoundSecondsAbs, 60.0);
		const f64 ms = (sec - glm::floor(sec)) * 1000.0;
		const char* sign = (timeInSeconds < 0.0) ? "-" : "";
		sprintf_s(buffer, bufferSize, "%s%02d:%02d.%03d",
			sign, static_cast<i32>(min), static_cast<i32>(sec), static_cast<i32>(ms));
	}

	std::array<char, TimeSpan::RequiredFormatBufferSize> TimeSpan::FormatTime() const
	{
		std::array<char, RequiredFormatBufferSize> formatted {};
		FormatTimeBuffer(formatted.data(), formatted.size());
		return formatted;
	}

	TimeSpan TimeSpan::ParseFormattedTime(const char* buffer)
	{
		if (!buffer || buffer[0] == '\0')
			return TimeSpan::Zero();
		bool isNegative = false;
		if (buffer[0] == '+' || buffer[0] == '-')
		{
			isNegative = (buffer[0] == '-');
			++buffer;
		}
		i32 min = 0, sec = 0, ms = 0;
		sscanf_s(buffer, "%02d:%02d.%03d", &min, &sec, &ms);
		min = Clamp(min, 0, 59);
		sec = Clamp(sec, 0, 59);
		ms = Clamp(ms, 0, 999);
		const f64 resultSeconds = (static_cast<f64>(min) * 60.0) + static_cast<f64>(sec) + (static_cast<f64>(ms) * 0.001);
		return TimeSpan(isNegative ? -resultSeconds : resultSeconds);
	}

	void TimeSpan::InitializeClock()
	{
		g_timing.start = std::chrono::steady_clock::now();
		g_timing.initialized = true;
	}

	TimeSpan TimeSpan::GetTimeNow()
	{
		if (!g_timing.initialized)
			InitializeClock();
		const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_timing.start).count();
		return TimeSpan::FromSeconds(elapsed);
	}

	TimeSpan TimeSpan::GetTimeNowAbsolute()
	{
		const auto now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
		return TimeSpan::FromSeconds(now);
	}
}

namespace Comfy::IO::Crypto
{
	namespace
	{
		constexpr u8 SBox[256] = {
			0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
			0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
			0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
			0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
			0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
			0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
			0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
			0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
			0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
			0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
			0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
			0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
			0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
			0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
			0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
			0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
		};

		constexpr u8 InvSBox[256] = {
			0x52,0x09,0x6a,0xd5,0x30,0x36,0xa5,0x38,0xbf,0x40,0xa3,0x9e,0x81,0xf3,0xd7,0xfb,
			0x7c,0xe3,0x39,0x82,0x9b,0x2f,0xff,0x87,0x34,0x8e,0x43,0x44,0xc4,0xde,0xe9,0xcb,
			0x54,0x7b,0x94,0x32,0xa6,0xc2,0x23,0x3d,0xee,0x4c,0x95,0x0b,0x42,0xfa,0xc3,0x4e,
			0x08,0x2e,0xa1,0x66,0x28,0xd9,0x24,0xb2,0x76,0x5b,0xa2,0x49,0x6d,0x8b,0xd1,0x25,
			0x72,0xf8,0xf6,0x64,0x86,0x68,0x98,0x16,0xd4,0xa4,0x5c,0xcc,0x5d,0x65,0xb6,0x92,
			0x6c,0x70,0x48,0x50,0xfd,0xed,0xb9,0xda,0x5e,0x15,0x46,0x57,0xa7,0x8d,0x9d,0x84,
			0x90,0xd8,0xab,0x00,0x8c,0xbc,0xd3,0x0a,0xf7,0xe4,0x58,0x05,0xb8,0xb3,0x45,0x06,
			0xd0,0x2c,0x1e,0x8f,0xca,0x3f,0x0f,0x02,0xc1,0xaf,0xbd,0x03,0x01,0x13,0x8a,0x6b,
			0x3a,0x91,0x11,0x41,0x4f,0x67,0xdc,0xea,0x97,0xf2,0xcf,0xce,0xf0,0xb4,0xe6,0x73,
			0x96,0xac,0x74,0x22,0xe7,0xad,0x35,0x85,0xe2,0xf9,0x37,0xe8,0x1c,0x75,0xdf,0x6e,
			0x47,0xf1,0x1a,0x71,0x1d,0x29,0xc5,0x89,0x6f,0xb7,0x62,0x0e,0xaa,0x18,0xbe,0x1b,
			0xfc,0x56,0x3e,0x4b,0xc6,0xd2,0x79,0x20,0x9a,0xdb,0xc0,0xfe,0x78,0xcd,0x5a,0xf4,
			0x1f,0xdd,0xa8,0x33,0x88,0x07,0xc7,0x31,0xb1,0x12,0x10,0x59,0x27,0x80,0xec,0x5f,
			0x60,0x51,0x7f,0xa9,0x19,0xb5,0x4a,0x0d,0x2d,0xe5,0x7a,0x9f,0x93,0xc9,0x9c,0xef,
			0xa0,0xe0,0x3b,0x4d,0xae,0x2a,0xf5,0xb0,0xc8,0xeb,0xbb,0x3c,0x83,0x53,0x99,0x61,
			0x17,0x2b,0x04,0x7e,0xba,0x77,0xd6,0x26,0xe1,0x69,0x14,0x63,0x55,0x21,0x0c,0x7d
		};

		constexpr u8 Rcon[11] = { 0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1B, 0x36 };

		inline u8 XTime(u8 x) { return static_cast<u8>((x << 1) ^ (((x >> 7) & 1) * 0x1B)); }
		inline u8 Mul(u8 x, u8 y)
		{
			return (((y & 1) * x) ^
				((y >> 1 & 1) * XTime(x)) ^
				((y >> 2 & 1) * XTime(XTime(x))) ^
				((y >> 3 & 1) * XTime(XTime(XTime(x)))));
		}

		void KeyExpansion128(const u8 key[16], u8 roundKeys[176])
		{
			std::memcpy(roundKeys, key, 16);
			for (int i = 4; i < 44; ++i)
			{
				u8 temp[4];
				std::memcpy(temp, &roundKeys[(i - 1) * 4], 4);
				if (i % 4 == 0)
				{
					u8 t = temp[0];
					temp[0] = SBox[temp[1]] ^ Rcon[i / 4];
					temp[1] = SBox[temp[2]];
					temp[2] = SBox[temp[3]];
					temp[3] = SBox[t];
				}
				for (int j = 0; j < 4; ++j)
					roundKeys[i * 4 + j] = roundKeys[(i - 4) * 4 + j] ^ temp[j];
			}
		}

		void AddRoundKey(u8 state[16], const u8* roundKey)
		{
			for (int i = 0; i < 16; ++i) state[i] ^= roundKey[i];
		}

		void InvSubBytes(u8 state[16])
		{
			for (int i = 0; i < 16; ++i) state[i] = InvSBox[state[i]];
		}

		void InvShiftRows(u8 state[16])
		{
			u8 t;
			// Row 1: right shift 1
			t = state[13]; state[13] = state[9]; state[9] = state[5]; state[5] = state[1]; state[1] = t;
			// Row 2: right shift 2
			std::swap(state[2], state[10]); std::swap(state[6], state[14]);
			// Row 3: right shift 3 (= left shift 1)
			t = state[3]; state[3] = state[7]; state[7] = state[11]; state[11] = state[15]; state[15] = t;
		}

		void InvMixColumns(u8 state[16])
		{
			for (int c = 0; c < 4; ++c)
			{
				u8* col = state + c * 4;
				u8 a = col[0], b = col[1], c2 = col[2], d = col[3];
				col[0] = Mul(a, 0x0e) ^ Mul(b, 0x0b) ^ Mul(c2, 0x0d) ^ Mul(d, 0x09);
				col[1] = Mul(a, 0x09) ^ Mul(b, 0x0e) ^ Mul(c2, 0x0b) ^ Mul(d, 0x0d);
				col[2] = Mul(a, 0x0d) ^ Mul(b, 0x09) ^ Mul(c2, 0x0e) ^ Mul(d, 0x0b);
				col[3] = Mul(a, 0x0b) ^ Mul(b, 0x0d) ^ Mul(c2, 0x09) ^ Mul(d, 0x0e);
			}
		}

		void DecryptBlock(const u8 in[16], u8 out[16], const u8 roundKeys[176])
		{
			std::memcpy(out, in, 16);
			AddRoundKey(out, roundKeys + 10 * 16);
			for (int round = 9; round >= 1; --round)
			{
				InvShiftRows(out);
				InvSubBytes(out);
				AddRoundKey(out, roundKeys + round * 16);
				InvMixColumns(out);
			}
			InvShiftRows(out);
			InvSubBytes(out);
			AddRoundKey(out, roundKeys);
		}
	}

	bool DecryptAesEcb(const u8* encryptedData, u8* decryptedData, size_t dataSize, const std::array<u8, KeySize>& key)
	{
		if (!encryptedData || !decryptedData || (dataSize % 16) != 0)
			return false;
		u8 roundKeys[176];
		KeyExpansion128(key.data(), roundKeys);
		for (size_t offset = 0; offset < dataSize; offset += 16)
			DecryptBlock(encryptedData + offset, decryptedData + offset, roundKeys);
		return true;
	}

	bool DecryptAesCbc(const u8* encryptedData, u8* decryptedData, size_t dataSize, const std::array<u8, KeySize>& key, const std::array<u8, IVSize>& iv)
	{
		if (!encryptedData || !decryptedData || (dataSize % 16) != 0)
			return false;
		u8 roundKeys[176];
		KeyExpansion128(key.data(), roundKeys);
		u8 prev[16];
		std::memcpy(prev, iv.data(), 16);
		for (size_t offset = 0; offset < dataSize; offset += 16)
		{
			u8 cipherCopy[16];
			std::memcpy(cipherCopy, encryptedData + offset, 16);
			DecryptBlock(cipherCopy, decryptedData + offset, roundKeys);
			for (int i = 0; i < 16; ++i)
				decryptedData[offset + i] ^= prev[i];
			std::memcpy(prev, cipherCopy, 16);
		}
		return true;
	}
}

namespace Comfy::IO
{
	namespace
	{
		struct StreamBacking
		{
			std::FILE* fp = nullptr;
			std::vector<u8> memory;
		};

		StreamBacking* AsBacking(void* handle) { return static_cast<StreamBacking*>(handle); }

		std::FILE* OpenStdFile(const std::string& resolvedPath, const char* mode)
		{
#ifdef _WIN32
			if (std::FILE* file = _wfopen(UTF8::WideArg(resolvedPath).c_str(), UTF8::WideArg(mode).c_str()))
				return file;
			return std::fopen(resolvedPath.c_str(), mode);
#else
			return std::fopen(resolvedPath.c_str(), mode);
#endif
		}
	}

	FileStream::FileStream(FileStream&& other) : FileStream()
	{
		canRead = other.canRead;
		canWrite = other.canWrite;
		position = other.position;
		fileSize = other.fileSize;
		fileHandle = other.fileHandle;

		other.canRead = false;
		other.canWrite = false;
		other.position = {};
		other.fileSize = {};
		other.fileHandle = nullptr;
	}

	FileStream::~FileStream()
	{
		Close();
	}

	void FileStream::Seek(FileAddr pos)
	{
		auto* b = AsBacking(fileHandle);
		if (!b) return;
		if (b->fp)
		{
#ifdef _WIN32
			_fseeki64(b->fp, static_cast<long long>(pos), SEEK_SET);
#else
			fseeko(b->fp, static_cast<off_t>(pos), SEEK_SET);
#endif
			position = pos;
		}
		else
		{
			position = Min(pos, fileSize);
		}
	}

	FileAddr FileStream::GetPosition() const { return position; }
	FileAddr FileStream::GetLength() const { return fileSize; }
	bool FileStream::IsOpen() const { return fileHandle != nullptr; }
	bool FileStream::CanRead() const { return canRead; }
	bool FileStream::CanWrite() const { return canWrite; }

	size_t FileStream::ReadBuffer(void* buffer, size_t size)
	{
		assert(canRead);
		auto* b = AsBacking(fileHandle);
		if (!b || !buffer || size == 0) return 0;
		if (b->fp)
		{
			const size_t n = std::fread(buffer, 1, size, b->fp);
			position += static_cast<FileAddr>(n);
			return n;
		}
		const size_t avail = static_cast<size_t>(Max<i64>(0, static_cast<i64>(fileSize) - static_cast<i64>(position)));
		const size_t n = Min(size, avail);
		if (n > 0)
			std::memcpy(buffer, b->memory.data() + static_cast<size_t>(position), n);
		position += static_cast<FileAddr>(n);
		return n;
	}

	size_t FileStream::WriteBuffer(const void* buffer, size_t size)
	{
		assert(canWrite);
		auto* b = AsBacking(fileHandle);
		if (!b || !b->fp || !buffer || size == 0) return 0;
		const size_t n = std::fwrite(buffer, 1, size, b->fp);
		if (position > (GetLength() - static_cast<FileAddr>(n)))
			fileSize += static_cast<FileAddr>(n);
		position += static_cast<FileAddr>(n);
		return n;
	}

	void FileStream::OpenRead(std::string_view filePath)
	{
		assert(fileHandle == nullptr);
		std::vector<u8> assetBytes;
		{
			PortableDsc::AssetReadCallback readerCopy;
			PortableDsc::AssetLanguage langCopy = PortableDsc::AssetLanguage::English;
			{
				std::lock_guard<std::mutex> lock(PortableDsc::g_platformMutex);
				readerCopy = PortableDsc::g_assetReader;
				langCopy = PortableDsc::g_assetLanguage;
			}
			if (readerCopy)
			{
				bool loaded = false;
				constexpr std::string_view prefix2d = "dev_rom/2d/";
				const auto relName = filePath.rfind(prefix2d, 0) == 0 ? filePath.substr(prefix2d.size()) : std::string_view{};
				const bool futureToneHud = relName == "aet_gam_cmn.bin" || relName == "spr_gam_cmn.farc";
				if (langCopy == PortableDsc::AssetLanguage::English && !futureToneHud && filePath.rfind(prefix2d, 0) == 0)
				{
					const std::string enPath = std::string("dev_rom/2d_en/") + std::string(filePath.substr(prefix2d.size()));
					loaded = readerCopy(enPath, assetBytes);
				}
				if (!loaded)
					loaded = readerCopy(filePath, assetBytes);
				if (loaded)
				{
					auto* b = new StreamBacking();
					b->memory = std::move(assetBytes);
					fileHandle = b;
					canRead = true;
					fileSize = static_cast<FileAddr>(b->memory.size());
					return;
				}
			}
		}

		const std::string resolved = PortableDsc::ResolveAssetPath(filePath);
		std::FILE* fp = OpenStdFile(resolved, "rb");
		if (fp)
		{
			auto* b = new StreamBacking();
			b->fp = fp;
			fileHandle = b;
			canRead = true;
			UpdateFileSize();
		}
	}

	void FileStream::OpenWrite(std::string_view filePath)
	{
		assert(fileHandle == nullptr);
		std::FILE* fp = OpenStdFile(PortableDsc::ResolveAssetPath(filePath), "r+b");
		if (fp)
		{
			auto* b = new StreamBacking();
			b->fp = fp;
			fileHandle = b;
			canWrite = true;
			UpdateFileSize();
		}
	}

	void FileStream::OpenReadWrite(std::string_view filePath)
	{
		assert(fileHandle == nullptr);
		std::FILE* fp = OpenStdFile(PortableDsc::ResolveAssetPath(filePath), "r+b");
		if (fp)
		{
			auto* b = new StreamBacking();
			b->fp = fp;
			fileHandle = b;
			canRead = true;
			canWrite = true;
			UpdateFileSize();
		}
	}

	void FileStream::CreateWrite(std::string_view filePath)
	{
		assert(fileHandle == nullptr);
		std::FILE* fp = OpenStdFile(PortableDsc::ResolveAssetPath(filePath), "wb");
		if (fp)
		{
			auto* b = new StreamBacking();
			b->fp = fp;
			fileHandle = b;
			canWrite = true;
			UpdateFileSize();
		}
	}

	void FileStream::CreateReadWrite(std::string_view filePath)
	{
		assert(fileHandle == nullptr);
		std::FILE* fp = OpenStdFile(PortableDsc::ResolveAssetPath(filePath), "w+b");
		if (fp)
		{
			auto* b = new StreamBacking();
			b->fp = fp;
			fileHandle = b;
			canRead = true;
			canWrite = true;
			UpdateFileSize();
		}
	}

	void FileStream::Close()
	{
		auto* b = AsBacking(fileHandle);
		if (b)
		{
			if (b->fp) std::fclose(b->fp);
			delete b;
		}
		fileHandle = nullptr;
		canRead = false;
		canWrite = false;
		position = {};
		fileSize = {};
	}

	void FileStream::UpdateFileSize()
	{
		auto* b = AsBacking(fileHandle);
		if (!b)
		{
			fileSize = {};
			canRead = false;
			canWrite = false;
			return;
		}
		if (b->fp)
		{
#ifdef _WIN32
			_fseeki64(b->fp, 0, SEEK_END);
			const auto len = _ftelli64(b->fp);
			_fseeki64(b->fp, 0, SEEK_SET);
#else
			fseeko(b->fp, 0, SEEK_END);
			const auto len = ftello(b->fp);
			fseeko(b->fp, 0, SEEK_SET);
#endif
			fileSize = static_cast<FileAddr>(len > 0 ? len : 0);
		}
		else
		{
			fileSize = static_cast<FileAddr>(b->memory.size());
		}
	}

	namespace Path
	{
		bool IsRelative(std::string_view filePath)
		{
			if (filePath.empty()) return true;
			if (filePath.front() == '/' || filePath.front() == '\\') return false;
			if (filePath.size() >= 2 && filePath[1] == ':') return false;
			return true;
		}

		bool IsDirectory(std::string_view filePath)
		{
#ifdef _WIN32
			const DWORD attr = ::GetFileAttributesW(UTF8::WideArg(filePath).c_str());
			return (attr != INVALID_FILE_ATTRIBUTES) && (attr & FILE_ATTRIBUTE_DIRECTORY);
#else
			struct stat st {};
			return (stat(std::string(filePath).c_str(), &st) == 0) && S_ISDIR(st.st_mode);
#endif
		}

		std::string ChangeExtension(std::string_view filePath, std::string_view newExtension)
		{
			if (const auto archivePath = Archive::ParsePath(filePath); !archivePath.FileName.empty())
				return IO::Archive::CombinePath(archivePath.BasePath, ChangeExtension(archivePath.FileName, newExtension));
			const auto oldExtension = GetExtension(filePath);
			std::string newPath;
			newPath.reserve(filePath.size() - oldExtension.size() + newExtension.size());
			newPath += filePath.substr(0, filePath.size() - oldExtension.size());
			newPath += newExtension;
			return newPath;
		}

		std::string Combine(std::string_view basePath, std::string_view fileOrDirectory)
		{
			const auto trimmedBase = TrimTrailingPathSeparators(basePath);
			std::string combined;
			combined.reserve(trimmedBase.size() + fileOrDirectory.size() + 1);
			combined += trimmedBase;
			combined += DirectorySeparator;
			combined += fileOrDirectory;
			return combined;
		}

		std::string Normalize(std::string_view filePath)
		{
			std::string normalized(filePath);
			std::replace(normalized.begin(), normalized.end(), DirectorySeparatorAlt, DirectorySeparator);
			return normalized;
		}

		std::string NormalizeWin32(std::string_view filePath)
		{
			std::string normalized(filePath);
			std::replace(normalized.begin(), normalized.end(), DirectorySeparator, DirectorySeparatorAlt);
			return normalized;
		}
	}

	namespace File
	{
		bool Exists(std::string_view filePath)
		{
			const auto archivePath = Archive::ParsePath(filePath);
			auto s = OpenRead(archivePath.BasePath);
			return s.IsOpen();
		}

		FileStream OpenRead(std::string_view filePath)
		{
			FileStream result;
			result.OpenRead(filePath);
			return result;
		}

		MemoryStream OpenReadMemory(std::string_view filePath)
		{
			if (const auto archivePath = Archive::ParsePath(filePath); !archivePath.FileName.empty())
				return Archive::Detail::ToMemoryStream(archivePath.BasePath, archivePath.FileName);

			FileStream fileStream = OpenRead(filePath);
			if (!fileStream.IsOpen() || !fileStream.CanRead())
				return MemoryStream();

			MemoryStream result;
			result.FromStream(fileStream);
			return result;
		}

		FileStream CreateWrite(std::string_view filePath)
		{
			FileStream result;
			result.CreateWrite(filePath);
			return result;
		}

		std::pair<std::unique_ptr<u8[]>, size_t> ReadAllBytes(std::string_view filePath)
		{
			if (const auto archivePath = Archive::ParsePath(filePath); !archivePath.FileName.empty())
				return Archive::Detail::ReadAllBytes(archivePath.BasePath, archivePath.FileName);

			auto fileStream = OpenRead(filePath);
			if (!fileStream.IsOpen() || !fileStream.CanRead())
				return { nullptr, 0 };

			const size_t fileSize = static_cast<size_t>(fileStream.GetLength());
			auto fileContent = std::make_unique<u8[]>(fileSize);
			fileStream.ReadBuffer(fileContent.get(), fileSize);
			return { std::move(fileContent), fileSize };
		}

		bool ReadAllBytes(std::string_view filePath, std::vector<u8>& outFileContent)
		{
			if (const auto archivePath = Archive::ParsePath(filePath); !archivePath.FileName.empty())
				return Archive::Detail::ReadAllBytes(archivePath.BasePath, archivePath.FileName, outFileContent);

			auto fileStream = OpenRead(filePath);
			if (!fileStream.IsOpen() || !fileStream.CanRead())
				return false;

			outFileContent.resize(static_cast<size_t>(fileStream.GetLength()));
			fileStream.ReadBuffer(outFileContent.data(), outFileContent.size());
			return true;
		}

		std::string ReadAllText(std::string_view filePath)
		{
			std::string result;
			auto fileStream = OpenRead(filePath);
			if (!fileStream.IsOpen() || !fileStream.CanRead())
				return result;
			result.resize(static_cast<size_t>(fileStream.GetLength()));
			fileStream.ReadBuffer(result.data(), result.size());
			return result;
		}

		bool WriteAllBytes(std::string_view filePath, const void* dataToWrite, size_t dataSize)
		{
			auto fileStream = CreateWrite(filePath);
			if (!fileStream.IsOpen() || !fileStream.CanWrite())
				return false;
			fileStream.WriteBuffer(dataToWrite, dataSize);
			return true;
		}

		bool WriteAllText(std::string_view filePath, std::string_view text)
		{
			return WriteAllBytes(filePath, text.data(), text.size());
		}
	}

	namespace Archive
	{
		namespace Detail
		{
			namespace
			{
				bool IsFArcPath(std::string_view basePath) { return Path::GetExtension(basePath) == ".farc"; }
			}

			MemoryStream ToMemoryStream(std::string_view basePath, std::string_view fileName)
			{
				MemoryStream result;
				if (!IsFArcPath(basePath)) return result;
				auto farc = FArc::Open(basePath);
				if (!farc) return result;
				const auto* file = farc->FindFile(fileName);
				if (!file) return result;
				result.FromBuffer(file->OriginalSize, [&](void* outContent, size_t) { file->ReadIntoBuffer(outContent); });
				return result;
			}

			std::pair<std::unique_ptr<u8[]>, size_t> ReadAllBytes(std::string_view basePath, std::string_view fileName)
			{
				if (!IsFArcPath(basePath)) return { nullptr, 0 };
				auto farc = FArc::Open(basePath);
				if (!farc) return { nullptr, 0 };
				const auto* file = farc->FindFile(fileName);
				if (!file) return { nullptr, 0 };
				auto buf = std::make_unique<u8[]>(file->OriginalSize);
				file->ReadIntoBuffer(buf.get());
				return { std::move(buf), file->OriginalSize };
			}

			bool ReadAllBytes(std::string_view basePath, std::string_view fileName, std::vector<u8>& outFileContent)
			{
				if (!IsFArcPath(basePath)) return false;
				auto farc = FArc::Open(basePath);
				if (!farc) return false;
				const auto* file = farc->FindFile(fileName);
				if (!file) return false;
				outFileContent.resize(file->OriginalSize);
				file->ReadIntoBuffer(outFileContent.data());
				return true;
			}

			std::vector<FileEntry> GetFileEntries(std::string_view basePath)
			{
				std::vector<FileEntry> out;
				if (!IsFArcPath(basePath)) return out;
				auto farc = FArc::Open(basePath);
				if (!farc) return out;
				for (const auto& file : farc->GetEntries())
					out.push_back({ CombinePath(basePath, file.Name), file.OriginalSize });
				return out;
			}
		}

		std::string CombinePath(std::string_view basePath, std::string_view fileName)
		{
			std::string result(basePath);
			if (fileName.empty()) return result;
			result.reserve(basePath.size() + fileName.size() + 2);
			result += FileStartMarker;
			result += fileName;
			result += FileEndMarker;
			return result;
		}

		bool IsValidPath(std::string_view basePath)
		{
			return Path::GetExtension(basePath) == ".farc";
		}
	}
}
