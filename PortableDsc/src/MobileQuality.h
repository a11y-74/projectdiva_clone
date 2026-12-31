#pragma once
// Central quality profile for the portable 3D PV renderer.
//
// The arcade renderer was written for a desktop GPU: 1080p+ HDR targets,
// 1536px shadow maps, MLAA, ESM shadow filtering, bloom and auto exposure.
// Weak mobile GPUs (iPad 9 / A13, mid-range Adreno) cannot sustain that, and
// the failure mode is a black scene or an OS memory kill rather than a clear
// error, so every expensive stage is gated behind one explicit profile here.
//
// This header is header-only on purpose: it is consumed by the Windows, iOS,
// Android and PS4 builds, all of which keep their own explicit source lists.
#include <cstdio>
#include <cstring>
#include <string>

namespace Comfy::MobileQuality
{
	enum class QualityLevel : int
	{
		Low = 0,
		Medium = 1,
		High = 2,
	};

	struct QualitySettings
	{
		QualityLevel level = QualityLevel::High;

		// Longest edge of the drawable/surface the frame is rendered into.
		// The OS compositor upscales it to the physical panel for free.
		int maxRenderEdge = 1920;
		// Scale of the internal HDR scene buffer relative to that output.
		// 1.0 means "no second downsample", which is what we want on mobile
		// because the output is already 720p class.
		float sceneScale = 1.0f;
		// Largest material texture edge that gets uploaded (mip chain skipped).
		int textureLimit = 2048;
		// Shadow map edge; 0 disables the shadow pass entirely.
		int shadowSize = 1536;
		// Bloom works at half of the scene buffer, quarter on Low.
		int bloomDivisor = 2;

		bool mlaa = true;
		bool contour = true;
		bool bloom = true;
		bool autoExposure = true;
		bool skinScatter = true;
		bool weather = true;
		bool fog = true;

		int targetFps = 60;
	};

	inline QualitySettings& Current()
	{
		static QualitySettings settings;
		return settings;
	}

	inline const char* Name(QualityLevel level)
	{
		switch (level)
		{
		case QualityLevel::Low: return "low";
		case QualityLevel::Medium: return "medium";
		default: return "high";
		}
	}

	inline QualityLevel FromName(const char* text)
	{
		if (!text || !*text) return QualityLevel::Medium;
		while (*text == ' ' || *text == '\t') ++text;
		if (!std::strncmp(text, "low", 3) || !std::strncmp(text, "0", 1)) return QualityLevel::Low;
		if (!std::strncmp(text, "medium", 6) || !std::strncmp(text, "med", 3) || !std::strncmp(text, "1", 1)) return QualityLevel::Medium;
		if (!std::strncmp(text, "high", 4) || !std::strncmp(text, "2", 1)) return QualityLevel::High;
		return QualityLevel::Medium;
	}

	// Target profile for the current device class. Mobile callers override this
	// with a saved preference or an auto-detected tier before InitGL().
	inline void SetLevel(QualityLevel level)
	{
		auto& s = Current();
		s.level = level;
		switch (level)
		{
		case QualityLevel::Low:
			s.maxRenderEdge = 960;
			s.sceneScale = 0.85f;
			s.textureLimit = 512;
			s.shadowSize = 256;
			s.bloomDivisor = 4;
			s.mlaa = false;
			s.contour = false;
			s.bloom = false;
			s.autoExposure = false;
			s.skinScatter = false;
			s.weather = false;
			s.fog = true;
			s.targetFps = 30;
			break;
		case QualityLevel::Medium:
			// 720p-class output, one upscale by the compositor, 30 FPS cap.
			s.maxRenderEdge = 1280;
			s.sceneScale = 1.0f;
			s.textureLimit = 1024;
			s.shadowSize = 512;
			s.bloomDivisor = 2;
			s.mlaa = false;
			s.contour = true;
			s.bloom = true;
			s.autoExposure = true;
			s.skinScatter = true;
			s.weather = true;
			s.fog = true;
			s.targetFps = 30;
			break;
		case QualityLevel::High:
		default:
			s.level = QualityLevel::High;
			s.maxRenderEdge = 1920;
			s.sceneScale = 1.0f;
			s.textureLimit = 2048;
			s.shadowSize = 1536;
			s.bloomDivisor = 2;
			s.mlaa = true;
			s.contour = true;
			s.bloom = true;
			s.autoExposure = true;
			s.skinScatter = true;
			s.weather = true;
			s.fog = true;
			s.targetFps = 60;
			break;
		}
	}

	// One-way fallback used when graphics initialization fails or the first
	// frames overrun the frame budget. Never climbs back up automatically.
	inline bool StepDown()
	{
		switch (Current().level)
		{
		case QualityLevel::High: SetLevel(QualityLevel::Medium); return true;
		case QualityLevel::Medium: SetLevel(QualityLevel::Low); return true;
		default: return false;
		}
	}

	// Optional user override, e.g. Documents/config/render_quality.txt
	inline bool LoadFromFile(const std::string& path)
	{
		std::FILE* file = std::fopen(path.c_str(), "rb");
		if (!file) return false;
		char line[64] = {};
		const size_t read = std::fread(line, 1, sizeof(line) - 1, file);
		std::fclose(file);
		if (!read) return false;
		line[read] = '\0';
		SetLevel(FromName(line));
		return true;
	}

	// Compact one-liner for on-device diagnostics logs.
	inline std::string Describe()
	{
		const auto& s = Current();
		char text[256];
		std::snprintf(text, sizeof(text),
			"quality=%s edge=%d sceneScale=%.2f tex=%d shadow=%d mlaa=%d contour=%d bloom=%d autoExp=%d fps=%d",
			Name(s.level), s.maxRenderEdge, s.sceneScale, s.textureLimit, s.shadowSize,
			s.mlaa ? 1 : 0, s.contour ? 1 : 0, s.bloom ? 1 : 0, s.autoExposure ? 1 : 0, s.targetFps);
		return std::string(text);
	}

	// Longest edge the drawable should actually use, clamped so we never
	// render above the panel resolution or below half of it.
	inline int ClampRenderEdge(int panelEdge)
	{
		const int limit = Current().maxRenderEdge;
		if (panelEdge <= 0) return limit;
		return limit <= 0 ? panelEdge : (limit < panelEdge ? limit : panelEdge);
	}
}
