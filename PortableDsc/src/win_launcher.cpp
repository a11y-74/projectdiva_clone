#include "ChartImport.h"
#include "PlayPairs.h"
#include "PlaySession.h"
#include "ButtonAudio.h"
#include "PortableComfyPlatform.h"
#include "PortableSfxEngine.h"
#include "PortableRenderer2D.h"
#include "PortableRenderSession.h"
#include "ModSongPack.h"
#include "PortablePath.h"
#include "Database/Game/GmPvListDB.h"
#include "IO/File.h"
#include "DesktopGlRender2DBackend.h"
#include "WinMediaPlayer.h"
#include "WinGamepad.h"
#include "Editor/Chart/RenderWindow/TargetRenderHelper.h"
#include "Editor/Chart/RenderWindow/TargetRenderHelperEx.h"
#include "Misc/UTF8.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <commdlg.h>
#include <shellapi.h>
#include <GL/gl.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <unordered_set>
#include <vector>

namespace
{
	namespace fs = std::filesystem;
	using namespace Comfy;
	using namespace Comfy::PortableDsc;

	std::string WideToUtf8(const std::wstring& w)
	{
		if (w.empty()) return {};
		const int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
		if (len <= 0) return {};
		std::string out(static_cast<std::size_t>(len), '\0');
		WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
		return out;
	}

	std::wstring Utf8ToWide(const std::string& s)
	{
		if (s.empty()) return {};
		const int len = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), nullptr, 0);
		if (len <= 0) return {};
		std::wstring out(static_cast<std::size_t>(len), L'\0');
		MultiByteToWideChar(CP_UTF8, 0, s.c_str(), static_cast<int>(s.size()), out.data(), len);
		return out;
	}

	std::string ToLowerAscii(std::string s)
	{
		for (char& c : s)
			c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return s;
	}

	fs::path ExeDir()
	{
		wchar_t buf[MAX_PATH] = {};
		const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
		return n ? fs::path(buf).parent_path() : fs::current_path();
	}

	std::string FindDevRomDir(const std::string& overridePath)
	{
		std::vector<fs::path> candidates;
		if (!overridePath.empty())
			candidates.emplace_back(Utf8ToWide(overridePath));

		const fs::path exe = ExeDir();
		const fs::path cwd = fs::current_path();
		for (const fs::path& base : { cwd, exe, exe.parent_path(), exe.parent_path().parent_path(), cwd.parent_path() })
		{
			candidates.push_back(base / L"dev_rom");
			candidates.push_back(base / L"AndroidPort" / L"app" / L"src" / L"main" / L"assets" / L"dev_rom");
		}
		candidates.push_back(fs::path(L"C:\\Users\\Данияр\\Pictures\\dev_rom"));

		std::error_code ec;
		for (const auto& p : candidates)
		{
			if (fs::exists(p / L"fontmap.farc", ec) && fs::exists(p / L"2d" / L"aet_gam_cmn.bin", ec))
				return WideToUtf8(fs::weakly_canonical(p, ec).wstring());
		}
		return {};
	}

	std::vector<fs::path> SearchDirs(const fs::path& nearChart)
	{
		std::vector<fs::path> dirs;
		const fs::path exe = ExeDir();
		const fs::path cwd = fs::current_path();
		const std::vector<fs::path> bases = { cwd, exe, exe.parent_path(), exe.parent_path().parent_path(), cwd.parent_path() };
		for (const fs::path& base : bases)
		{
			dirs.push_back(base / L"chart");
			dirs.push_back(base / L"PortableDsc" / L"chart");
		}
		if (!nearChart.empty())
			dirs.push_back(nearChart);
		for (const fs::path& base : bases)
			dirs.push_back(base / L"AndroidPort" / L"app" / L"src" / L"main" / L"assets");
		return dirs;
	}

	std::string FindDefaultChart(const std::string& overridePath)
	{
		std::error_code ec;
		if (!overridePath.empty())
		{
			const fs::path p = Utf8ToWide(overridePath);
			if (fs::is_regular_file(p, ec))
				return WideToUtf8(fs::weakly_canonical(p, ec).wstring());
		}

		// First prefer any .dsc placed inside a chart/ directory, then assets fallback
		for (const auto& dir : SearchDirs({}))
		{
			if (!fs::is_directory(dir, ec)) continue;
			for (const auto& entry : fs::directory_iterator(dir, ec))
			{
				if (entry.is_regular_file(ec) && ToLowerAscii(WideToUtf8(entry.path().extension().wstring())) == ".dsc")
					return WideToUtf8(fs::weakly_canonical(entry.path(), ec).wstring());
			}
		}
		return {};
	}

	std::string FindMatchingMedia(const std::string& chartPathUtf8, const char* extLower, const std::string& overridePath)
	{
		std::error_code ec;
		if (!overridePath.empty())
		{
			const fs::path p = Utf8ToWide(overridePath);
			if (fs::is_regular_file(p, ec))
				return WideToUtf8(fs::weakly_canonical(p, ec).wstring());
		}

		const fs::path chartPath = Utf8ToWide(chartPathUtf8);
		const std::string stem = ToLowerAscii(WideToUtf8(chartPath.stem().wstring()));
		// e.g. "pv_096_extreme" -> "pv_096"
		std::vector<std::string> prefixes = { stem };
		if (const auto pos = stem.rfind('_'); pos != std::string::npos && pos > 0)
			prefixes.push_back(stem.substr(0, pos));

		const auto dirs = SearchDirs(chartPath.parent_path());
		// Pass 1: exact name/prefix match
		for (const auto& prefix : prefixes)
		{
			for (const auto& dir : dirs)
			{
				if (!fs::is_directory(dir, ec)) continue;
				const fs::path candidate = dir / Utf8ToWide(prefix + extLower);
				if (fs::is_regular_file(candidate, ec))
					return WideToUtf8(fs::weakly_canonical(candidate, ec).wstring());
			}
		}
		// Pass 2: single media file inside chart/ folder
		for (const auto& dir : dirs)
		{
			if (!fs::is_directory(dir, ec)) continue;
			const std::string dirName = ToLowerAscii(WideToUtf8(dir.filename().wstring()));
			if (dirName != "chart") continue;
			for (const auto& entry : fs::directory_iterator(dir, ec))
			{
				if (entry.is_regular_file(ec) && ToLowerAscii(WideToUtf8(entry.path().extension().wstring())) == extLower)
					return WideToUtf8(fs::weakly_canonical(entry.path(), ec).wstring());
			}
		}
		return {};
	}

	double WallSeconds()
	{
		using clock = std::chrono::steady_clock;
		static const auto start = clock::now();
		return std::chrono::duration<double>(clock::now() - start).count();
	}

	struct KeyMapping
	{
		WPARAM vk;
		u8 flag;
		SlidePosition slide;
		int id;
	};

	constexpr KeyMapping kPlayKeys[] = {
		{ 'W',        1 << 0, SlidePosition::None,  100 },
		{ VK_UP,      1 << 0, SlidePosition::None,  101 },
		{ 'I',        1 << 0, SlidePosition::None,  102 },
		{ 'A',        1 << 1, SlidePosition::None,  103 },
		{ VK_LEFT,    1 << 1, SlidePosition::None,  104 },
		{ 'J',        1 << 1, SlidePosition::None,  105 },
		{ 'S',        1 << 2, SlidePosition::None,  106 },
		{ VK_DOWN,    1 << 2, SlidePosition::None,  107 },
		{ 'K',        1 << 2, SlidePosition::None,  108 },
		{ 'D',        1 << 3, SlidePosition::None,  109 },
		{ VK_RIGHT,   1 << 3, SlidePosition::None,  110 },
		{ 'L',        1 << 3, SlidePosition::None,  111 },
		{ 'Q',        1 << 4, SlidePosition::Left,  112 },
		{ 'U',        1 << 4, SlidePosition::Left,  113 },
		{ 'E',        1 << 5, SlidePosition::Right, 114 },
		{ 'O',        1 << 5, SlidePosition::Right, 115 },
	};

	struct LauncherApp
	{
		HWND hwnd = nullptr;
		HDC hdc = nullptr;
		HGLRC glrc = nullptr;

		std::string devRomDir;
		std::string currentChartPath;
		std::string currentSongPath;
		std::string currentVideoPath;

		ButtonAudio buttonAudio;
		DevRomSfxBank devRomSfx;
		WinAudioEngine audioEngine;
		MfVideoDecoder videoDecoder;
		WinGamepad gamepad;
		std::array<bool, 12> padSlotHeld {};
		int padActiveSlideDir = 0; // -1 left, 0 none, +1 right

		std::shared_ptr<DesktopGlRender2DBackend> glBackend;
		std::unique_ptr<Render::Renderer2D> renderer;
		std::unique_ptr<Studio::Editor::TargetRenderHelper> renderHelper;
		Studio::Editor::TargetRenderHelperEx renderHelperEx;
		std::shared_ptr<Render::RenderTarget2D> renderTarget;
		Render::Camera2D camera;

		std::unique_ptr<PlaySession> session;
		double songOffset = 0.0;
		double movieOffset = 0.0;
		double chartTime = 0.0;
		bool transportPlaying = true;
		bool songStarted = false;
		bool hasSongAudio = false;
		bool showVideo = true;
		bool autoplay = false;
		bool vocalActive = true;
		bool shouldQuit = false;
		int mousePressId = -1;
		int mouseSlideId = -1;
		bool mouseTouchSwipeActive = false;
		float touchDragLastX = 0.0f;

		enum class AppScreen : u8 { Title, MainMenu, SongSelect, Options, Loading, Playing };
		struct CatalogSong
		{
			struct Variant {
				std::string chart, audio, video;
				i32 notes = 0;
				double duration = 0.0;
			};
			std::string chartPath;
			std::string songPath;
			std::string videoPath;
			SongSelectorEntry ui;
			std::array<Variant, 5> variants;
			std::map<int, std::string> lyrics, lyricsEnglish;
			std::string titleJapanese, titleEnglish;
		};
		AppScreen appScreen = AppScreen::Title;
		AppScreen optionsReturnScreen = AppScreen::MainMenu;
		Studio::Editor::GameTheme gameTheme = Studio::Editor::GameTheme::PS4FutureTone;
		UiLanguage uiLanguage = UiLanguage::English;
		PauseSettings globalSettings {};
		i32 titleCursor = 0;
		i32 mainMenuCursor = 0;
		i32 songCursor = 0;
		i32 optionCursor = 0;
		double frontendAnimElapsed = 0.0;
		double frontendSelectionElapsed = 0.0;
		i32 frontendSelectionDirection = 0;
		bool frontendExiting = false;
		double frontendExitElapsed = 0.0, frontendExitDuration = 0.0;
		AppScreen pendingScreen = AppScreen::Title;
		bool frontendDebugOverlay = false;
		bool bypassLoadingScreen = false;
		double loadingElapsed = 0.0;
		double loadingLoadedElapsed = 0.0;
		double loadingDuration = 2.2;
		bool loadingChartLoaded = false;
		bool loadingHasCatalogEntry = false;
		CatalogSong loadingSong {};
		GameModifiers modifiers {};
		std::vector<CatalogSong> allCatalog;
		std::vector<CatalogSong> catalog;
		std::vector<std::string> modRoots;
		i32 selectedDifficulty = 3;
		i32 sortMode = 0; // Name, selected difficulty level, PV ID.

		void RebuildFilteredCatalog(bool keepCurrentPv = true)
		{
			const int currentId = (!keepCurrentPv || catalog.empty() || songCursor < 0 ||
				songCursor >= static_cast<i32>(catalog.size())) ? -1 : catalog[songCursor].ui.pvId;
			catalog.clear();
			for (const auto& row : allCatalog)
			{
				if (row.ui.availableDifficulties[selectedDifficulty])
					catalog.push_back(row);
			}
			ApplyCatalogDifficulty();
			SortCatalog();
			if (currentId >= 0)
			{
				const auto found = std::find_if(catalog.begin(), catalog.end(),
					[&](const CatalogSong& row) { return row.ui.pvId == currentId; });
				songCursor = found == catalog.end() ? 0 : static_cast<i32>(std::distance(catalog.begin(), found));
			}
			else
			{
				songCursor = 0;
			}
		}

		void SortCatalog()
		{
			const int currentId = catalog.empty() || songCursor < 0 ||
				songCursor >= static_cast<i32>(catalog.size()) ? -1 : catalog[songCursor].ui.pvId;
			std::stable_sort(catalog.begin(), catalog.end(), [&](const CatalogSong& a, const CatalogSong& b) {
				if (sortMode == 1) {
					const float left = a.ui.ratings[selectedDifficulty] < 0 ? 100.0f : a.ui.ratings[selectedDifficulty];
					const float right = b.ui.ratings[selectedDifficulty] < 0 ? 100.0f : b.ui.ratings[selectedDifficulty];
					if (left != right) return left < right;
				} else if (sortMode == 2 && a.ui.pvId != b.ui.pvId) {
					return a.ui.pvId < b.ui.pvId;
				}
				if (a.ui.displayTitle != b.ui.displayTitle) return a.ui.displayTitle < b.ui.displayTitle;
				return a.ui.pvId < b.ui.pvId;
			});
			const auto found = std::find_if(catalog.begin(), catalog.end(),
				[&](const CatalogSong& row) { return row.ui.pvId == currentId; });
			songCursor = found == catalog.end() ? 0 : static_cast<i32>(std::distance(catalog.begin(), found));
		}

		std::vector<u8> videoBgra;
		std::vector<u8> videoNv12;
		i32 videoW = 0;
		i32 videoH = 0;
		i32 freshVideoFrames = 0;

		void TriggerUiSfx(const char* name)
		{
			audioEngine.TriggerSound({ SoundEventType::OneShot, ChainSoundSlot::Left, 0, 1.0f, 0.0, name }, WallSeconds());
		}

		void SyncGlobalVolumes()
		{
			audioEngine.SetVolumes(
				static_cast<float>(globalSettings.bgmVolume) * 0.01f,
				static_cast<float>(globalSettings.buttonVolume) * 0.01f,
				static_cast<float>(globalSettings.seVolume) * 0.01f);
		}

		void SetUiLanguage(UiLanguage lang)
		{
			if (uiLanguage == lang)
				return;
			uiLanguage = lang;
			auto applyLang = [&](std::vector<CatalogSong>& rows) {
				for (auto& row : rows)
					if (!row.titleJapanese.empty())
						row.ui.displayTitle = lang == UiLanguage::English && !row.titleEnglish.empty() ? row.titleEnglish : row.titleJapanese;
			};
			applyLang(allCatalog);
			applyLang(catalog);
			SortCatalog();
			globalSettings.language = lang;
			SetAssetLanguage(lang == UiLanguage::Japanese ? AssetLanguage::Japanese : AssetLanguage::English);
			if (renderer && renderHelper)
				ReloadTargetRenderHelperAssets(*renderHelper, *renderer);
			if (session)
			{
				auto s = session->Settings();
				s.language = lang;
				session->SetSettings(s);
			}
			UpdateWindowTitle();
		}

		void CycleTheme(int dir = 1)
		{
			if (appScreen != AppScreen::Options) return;
			constexpr std::array<Studio::Editor::GameTheme, 3> themes = {
				Studio::Editor::GameTheme::PS4FutureTone,
				Studio::Editor::GameTheme::PS4FutureSound,
				Studio::Editor::GameTheme::PS4ColorfulTone
			};
			size_t idx = 0;
			for (size_t i = 0; i < themes.size(); ++i)
				if (themes[i] == gameTheme) { idx = i; break; }
			idx = (idx + (dir >= 0 ? 1 : themes.size() - 1)) % themes.size();
			gameTheme = themes[idx];
			if (renderHelper)
				renderHelper->SetGameTheme(gameTheme);
			TriggerUiSfx("se_ft_sys_vp_change_01");
			UpdateWindowTitle();
		}

		void ScanCatalog(const std::string& extraChartPath = {})
		{
			std::error_code ec;
			std::unordered_set<std::string> seen;
			catalog.clear();
			// Use the original game's table through ComfyLib, not filenames as titles.
			auto pvList = IO::File::Load<Database::GmPvListDB>("dev_rom/gm_pv_list_tbl.farc<gm_pv_list.bin>");

			auto tryAddChart = [&](const fs::path& p)
			{
				if (!fs::is_regular_file(p, ec)) return;
				if (ToLowerAscii(WideToUtf8(p.extension().wstring())) != ".dsc") return;
				const std::string canonical = WideToUtf8(fs::weakly_canonical(p, ec).wstring());
				const std::string key = ToLowerAscii(canonical);
				if (!seen.insert(key).second) return;

				CatalogSong item {};
				item.chartPath = canonical;
				item.songPath = FindMatchingMedia(canonical, ".ogg", {});
				item.videoPath = FindMatchingMedia(canonical, ".mp4", {});
				const auto nameInfo = DecomposeScriptFileName(canonical);
				item.ui.displayTitle = nameInfo.displayTitle.empty() ? nameInfo.title : nameInfo.displayTitle;
				item.ui.difficulty = static_cast<i32>(nameInfo.difficulty);
				const std::string stem = WideToUtf8(p.stem().wstring());
				int pvId = -1, consumed = 0;
				if ((std::sscanf(stem.c_str(), "pv_%d%n", &pvId, &consumed) == 1 ||
					std::sscanf(stem.c_str(), "PV_%d%n", &pvId, &consumed) == 1) &&
					pvId >= 0 && (consumed == static_cast<int>(stem.size()) || stem[consumed] == '_'))
					item.ui.pvId = pvId;
				if (pvList && item.ui.pvId >= 0)
					for (const auto& entry : pvList->Entries)
						if (entry.ID == item.ui.pvId && !entry.Name.empty()) {
							item.ui.displayTitle = entry.Name;
							break;
						}
				item.ui.hasOgg = !item.songPath.empty();
				item.ui.hasVocal = item.ui.hasOgg;
				item.ui.hasMp4 = !item.videoPath.empty();

				Chart ch;
				ImportedGameChart imp;
				std::string err;
				if (LoadFile(canonical, ch, err) && ImportChart(ch, imp, err))
				{
					item.ui.noteCount = static_cast<i32>(imp.playable.size());
					item.ui.durationSeconds = imp.duration > TimeSpan::Zero()
						? imp.duration.TotalSeconds()
						: (imp.playable.empty() ? 0.0 : imp.playable.back().hitSeconds);
				}
				catalog.push_back(std::move(item));
			};

			if (!extraChartPath.empty())
				tryAddChart(Utf8ToWide(extraChartPath));

			fs::path nearChart;
			if (!extraChartPath.empty())
				nearChart = fs::path(Utf8ToWide(extraChartPath)).parent_path();
			for (const auto& dir : SearchDirs(nearChart))
			{
				if (!fs::is_directory(dir, ec)) continue;
				for (const auto& entry : fs::directory_iterator(dir, ec))
					tryAddChart(entry.path());
			}
			// Collapse charts of one PV into one song with explicit variants.
			std::vector<CatalogSong> grouped;
			for (auto& item : catalog) {
				auto found = std::find_if(grouped.begin(), grouped.end(), [&](const auto& other) {
					return item.ui.pvId >= 0 ? item.ui.pvId == other.ui.pvId
						: item.ui.displayTitle == other.ui.displayTitle;
				});
				if (found == grouped.end()) {
					grouped.push_back(CatalogSong{});
					found = std::prev(grouped.end());
					found->ui = item.ui;
				}
				const auto d = std::clamp(item.ui.difficulty, 0, 4);
				found->variants[d] = { item.chartPath, item.songPath, item.videoPath, item.ui.noteCount, item.ui.durationSeconds };
				found->ui.availableDifficulties[d] = true;
			}
			catalog = std::move(grouped);
			// A later mounted pack replaces the entire PV, including disabled
			// base-game difficulties. Never fall back to another song's media.
			for (const auto& root : modRoots) {
				std::vector<ModSong> songs;
				std::string error;
				if (!LoadModSongPack(root, songs, error)) {
					std::fprintf(stderr, "Mod pack %s: %s\n", root.c_str(), error.c_str());
					continue;
				}
				for (const auto& song : songs) {
					catalog.erase(std::remove_if(catalog.begin(), catalog.end(),
						[&](const auto& row) { return row.ui.pvId == song.id; }), catalog.end());
					CatalogSong item;
					item.ui.pvId = song.id;
					item.ui.artworkRoot = root;
					item.titleJapanese = song.title;
					item.titleEnglish = song.titleEnglish;
					item.ui.displayTitle = uiLanguage == UiLanguage::English && !song.titleEnglish.empty() ? song.titleEnglish : song.title;
					item.lyrics = song.lyrics;
					item.lyricsEnglish = song.lyricsEnglish;
					for (int d = 0; d < 5; ++d) {
						const auto& chart = song.charts[d];
						if (!chart.enabled || !fs::is_regular_file(PathFromUtf8(chart.path), ec)) continue;
						Chart ch;
						ImportedGameChart imported;
						if (!LoadFile(chart.path, ch, error) || !ImportChart(ch, imported, error)) {
							std::fprintf(stderr, "Mod PV %d difficulty %d: %s\n", song.id, d, error.c_str());
							continue;
						}
						auto& variant = item.variants[d];
						variant.chart = chart.path;
						variant.audio = fs::is_regular_file(PathFromUtf8(song.audio), ec) ? song.audio : std::string();
						variant.video = fs::is_regular_file(PathFromUtf8(song.movie), ec) ? song.movie : std::string();
						variant.notes = static_cast<i32>(imported.playable.size());
						variant.duration = imported.duration.TotalSeconds();
						item.ui.ratings[d] = chart.rating;
						item.ui.availableDifficulties[d] = true;
					}
					if (std::any_of(item.ui.availableDifficulties.begin(), item.ui.availableDifficulties.end(), [](bool a) { return a; }))
						catalog.push_back(std::move(item));
				}
			}
			allCatalog = std::move(catalog);
			if (!allCatalog.empty() && std::none_of(allCatalog.begin(), allCatalog.end(),
				[&](const CatalogSong& row) { return row.ui.availableDifficulties[selectedDifficulty]; }))
			{
				for (int fallback : { 3, 2, 4, 1, 0 })
				{
					if (std::any_of(allCatalog.begin(), allCatalog.end(),
						[&](const CatalogSong& row) { return row.ui.availableDifficulties[fallback]; }))
					{
						selectedDifficulty = fallback;
						break;
					}
				}
			}
			RebuildFilteredCatalog(false);
		}

		void ApplyCatalogDifficulty()
		{
			for (auto& row : catalog) {
				const int d = row.ui.availableDifficulties[selectedDifficulty] ? selectedDifficulty
					: NextAvailableDifficulty(row.ui.availableDifficulties, selectedDifficulty, 1);
				const auto& v = row.variants[d];
				row.ui.difficulty = d;
				row.chartPath = v.chart;
				row.songPath = v.audio;
				row.videoPath = v.video;
				row.ui.noteCount = v.notes;
				row.ui.durationSeconds = v.duration;
				row.ui.hasOgg = !v.audio.empty();
				row.ui.hasMp4 = !v.video.empty();
			}
		}

		void ChangeDifficulty(int dir)
		{
			if (allCatalog.empty()) return;
			selectedDifficulty = (selectedDifficulty + (dir < 0 ? 4 : 1)) % 5;
			RebuildFilteredCatalog(true);
			frontendAnimElapsed = 0.0;
			frontendSelectionElapsed = 0.0;
			frontendSelectionDirection = 0;
			TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
		}

		RenderFrontendData FrontendData() const
		{
			RenderFrontendData data;
			switch (appScreen) {
			case AppScreen::MainMenu: data.mode = FrontendMode::MainMenu; break;
			case AppScreen::SongSelect: data.mode = FrontendMode::SongSelect; break;
			case AppScreen::Options: data.mode = FrontendMode::Options; break;
			case AppScreen::Loading: data.mode = FrontendMode::Loading; break;
			default: data.mode = FrontendMode::Title; break;
			}
			data.theme = gameTheme;
			data.language = uiLanguage;
			data.mainMenuCursor = mainMenuCursor;
			data.songCursor = songCursor;
			data.selectedDifficulty = selectedDifficulty;
			data.sortMode = sortMode;
			data.optionCursor = optionCursor;
			data.loadingPvId = loadingSong.ui.pvId;
			data.loadingArtworkRoot = loadingSong.ui.artworkRoot;
			data.loadingSongTitle = loadingSong.ui.displayTitle;
			data.loadingDifficulty = loadingSong.ui.difficulty;
			data.loadingProgress = loadingDuration > 0.0
				? static_cast<float>(std::clamp(loadingElapsed / loadingDuration, 0.0, 1.0))
				: 1.0f;
			data.autoplay = autoplay;
			data.showDebugOverlay = frontendDebugOverlay;
			data.modifiers = modifiers;
			data.settings = globalSettings;
			data.animElapsed = frontendAnimElapsed;
			data.selectionElapsed = frontendSelectionElapsed;
			data.selectionDirection = frontendSelectionDirection;
			data.exiting = frontendExiting;
			data.exitElapsed = frontendExitElapsed;
			for (const auto& row : catalog) data.songs.push_back(row.ui);
			return data;
		}

		static std::vector<std::pair<double, std::string>> LoadSidecarLyrics(
			const std::string& chartPathUtf8, const std::vector<LyricCue>& cues)
		{
			std::vector<std::pair<double, std::string>> result;
			if (cues.empty())
				return result;

			const fs::path chartPath = Utf8ToWide(chartPathUtf8);
			const std::string stem = WideToUtf8(chartPath.stem().wstring());
			std::vector<fs::path> candidates = {
				chartPath.parent_path() / Utf8ToWide(stem + "_lyrics.txt"),
				chartPath.parent_path() / Utf8ToWide(stem + ".lrc"),
			};
			if (const auto pos = stem.rfind('_'); pos != std::string::npos && pos > 0)
				candidates.push_back(chartPath.parent_path() / Utf8ToWide(stem.substr(0, pos) + "_lyrics.txt"));

			std::vector<std::string> lines;
			for (const auto& p : candidates)
			{
				std::error_code ec;
				if (!fs::is_regular_file(p, ec)) continue;
				std::ifstream in(p, std::ios::binary);
				if (!in) continue;
				std::string line;
				while (std::getline(in, line))
				{
					if (!line.empty() && line.back() == '\r') line.pop_back();
					lines.push_back(line);
				}
				break;
			}
			if (lines.empty())
				return result;

			for (const auto& cue : cues)
			{
				if (cue.index >= 0 && cue.index < static_cast<i32>(lines.size()))
					result.emplace_back(cue.time, lines[cue.index]);
			}
			return result;
		}

		void CommitEnterScreen(AppScreen target)
		{
			if (appScreen == AppScreen::Playing && session)
			{
				globalSettings = session->Settings();
				modifiers = session->Modifiers();
				uiLanguage = globalSettings.language;
			}
			audioEngine.SetSongPlaying(false);
			audioEngine.SetSong(nullptr);
			videoDecoder.Close();
			transportPlaying = false;
			mousePressId = -1;
			mouseSlideId = -1;
			mouseTouchSwipeActive = false;
			padSlotHeld.fill(false);
			appScreen = target;
			frontendAnimElapsed = 0.0;
			frontendSelectionElapsed = 0.0;
			frontendSelectionDirection = 0;
			UpdateWindowTitle();
		}

		void EnterScreen(AppScreen target)
		{
			if (frontendExiting) return;
			if (renderHelper && appScreen != AppScreen::Playing && target != appScreen) {
				frontendExitDuration = GetFrontendExitDuration(*renderHelper, FrontendData());
				if (frontendExitDuration > 0) {
					frontendExiting = true;
					frontendExitElapsed = 0.0;
					pendingScreen = target;
					return;
				}
			}
			CommitEnterScreen(target);
		}

		void EnterSongSelect() { EnterScreen(AppScreen::SongSelect); }
		void EnterMainMenu() { EnterScreen(AppScreen::MainMenu); }
		void EnterOptions(AppScreen returnTo) { optionsReturnScreen = returnTo; EnterScreen(AppScreen::Options); }

		void BeginLoadingScreen(const CatalogSong* catalogEntry, const std::string& chartPath,
			const std::string& songPath, const std::string& videoPath)
		{
			audioEngine.SetSongPlaying(false);
			audioEngine.SetSong(nullptr);
			videoDecoder.Close();
			transportPlaying = false;
			if (catalogEntry)
			{
				loadingSong = *catalogEntry;
				loadingHasCatalogEntry = true;
			}
			else
			{
				const auto info = DecomposeScriptFileName(chartPath);
				loadingSong = {};
				loadingSong.chartPath = chartPath;
				loadingSong.songPath = songPath;
				loadingSong.videoPath = videoPath;
				loadingSong.ui.pvId = -1;
				loadingSong.ui.difficulty = static_cast<i32>(info.difficulty);
				loadingSong.ui.displayTitle = info.displayTitle.empty() ? info.title : info.displayTitle;
				loadingHasCatalogEntry = false;
			}
			loadingElapsed = 0.0;
			loadingLoadedElapsed = 0.0;
			loadingChartLoaded = false;
			appScreen = AppScreen::Loading;
			frontendAnimElapsed = 0.0;
			frontendSelectionElapsed = 0.0;
			frontendSelectionDirection = 0;
			UpdateWindowTitle();
		}

		bool StartSelectedCatalogSong(bool afterExit = false)
		{
			if (catalog.empty()) return false;
			if (!afterExit && appScreen != AppScreen::Playing && appScreen != AppScreen::Loading && renderHelper) {
				frontendExitDuration = GetFrontendExitDuration(*renderHelper, FrontendData());
				if (frontendExitDuration > 0) {
					pendingScreen = bypassLoadingScreen ? AppScreen::Playing : AppScreen::Loading;
					frontendExiting = true;
					frontendExitElapsed = 0.0;
					return true;
				}
			}
			songCursor = std::clamp(songCursor, 0, static_cast<i32>(catalog.size()) - 1);
			const auto& sel = catalog[songCursor];
			if (!bypassLoadingScreen)
			{
				BeginLoadingScreen(&sel, sel.chartPath, sel.songPath, sel.videoPath);
				return true;
			}
			if (!LoadChartBundle(sel.chartPath, sel.songPath, sel.videoPath, &sel, true))
				return false;
			appScreen = AppScreen::Playing;
			return true;
		}

		bool AdvanceToNextCatalogSong()
		{
			if (catalog.empty())
			{
				EnterSongSelect();
				return false;
			}
			songCursor = (songCursor + 1) % static_cast<i32>(catalog.size());
			return StartSelectedCatalogSong();
		}

		void UpdateWindowTitle()
		{
			std::string titleName = "No Chart";
			if (!currentChartPath.empty())
				titleName = WideToUtf8(fs::path(Utf8ToWide(currentChartPath)).filename().wstring());
			char titleBuf[512];
			std::snprintf(titleBuf, sizeof(titleBuf),
				"ComfyDiva PC Launcher — %s%s%s | WASD/Arrows/IJKL Q/E:Play  Space/Esc:Pause  R:Reset  Backspace:0:00  B:Auto(%s)  V:Video(%s)  Ctrl+O:Open",
				titleName.c_str(),
				hasSongAudio ? "" : " [No OGG]",
				videoDecoder.IsOpen() ? "" : " [No MP4]",
				autoplay ? "ON" : "OFF",
				(showVideo && videoDecoder.IsOpen()) ? "ON" : "OFF");
			SetWindowTextW(hwnd, Utf8ToWide(titleBuf).c_str());
		}

		bool LoadChartBundle(const std::string& chartPath, const std::string& songOverride = {}, const std::string& videoOverride = {}, const CatalogSong* catalogEntry = nullptr, bool enterPlaying = true)
		{
			Chart chart;
			ImportedGameChart imported;
			std::vector<PlayPair> pairs;
			std::string error;
			if (!LoadFile(chartPath, chart, error) ||
			    !ImportChart(chart, imported, error) ||
			    !BuildPlayPairs(imported, pairs, error))
			{
				MessageBoxW(hwnd, Utf8ToWide("Failed to load DSC:\n" + chartPath + "\n\n" + error).c_str(), L"ComfyDiva Launcher", MB_ICONERROR);
				return false;
			}

			currentChartPath = chartPath;
			currentSongPath = catalogEntry ? songOverride : FindMatchingMedia(chartPath, ".ogg", songOverride);
			currentVideoPath = catalogEntry ? videoOverride : FindMatchingMedia(chartPath, ".mp4", videoOverride);

			audioEngine.SetSongPlaying(false);
			audioEngine.SetSong(nullptr);
			hasSongAudio = false;
			if (!currentSongPath.empty())
			{
				auto songBuf = std::make_shared<SongAudioBuffer>();
				if (songBuf->LoadOggFile(currentSongPath))
				{
					audioEngine.SetSong(songBuf);
					hasSongAudio = true;
				}
			}

			videoDecoder.Close();
			videoW = videoH = 0;
			if (!currentVideoPath.empty())
				videoDecoder.Open(currentVideoPath);

			const auto nameInfo = DecomposeScriptFileName(chartPath);
			const std::string displayTitle = catalogEntry ? catalogEntry->ui.displayTitle : (nameInfo.displayTitle.empty() ? nameInfo.title : nameInfo.displayTitle);
			const double duration = imported.duration > TimeSpan::Zero()
				? imported.duration.TotalSeconds()
				: (pairs.empty() ? 0.0 : pairs.back().buttonTime);

			songOffset = imported.songOffset.TotalSeconds();
			movieOffset = imported.movieOffset.TotalSeconds();

			session = std::make_unique<PlaySession>(
				std::move(pairs), displayTitle, catalogEntry ? catalogEntry->ui.difficulty : static_cast<i32>(nameInfo.difficulty), duration);
			if (catalogEntry)
				session->SetArtworkInfo(catalogEntry->ui.pvId, catalogEntry->ui.artworkRoot);
			session->SetAutoplay(autoplay);
			globalSettings.tapMode = modifiers.tapMode;
			globalSettings.language = uiLanguage;
			session->SetSettings(globalSettings);
			session->SetModifiers(modifiers);
			session->SetLyrics(LoadSidecarLyrics(chartPath, imported.lyrics));
			if (catalogEntry && !catalogEntry->ui.artworkRoot.empty()) {
				const auto& texts = uiLanguage == UiLanguage::English && !catalogEntry->lyricsEnglish.empty()
					? catalogEntry->lyricsEnglish : catalogEntry->lyrics;
				std::vector<std::pair<double, std::string>> cues;
				for (const auto& cue : imported.lyrics)
					if (auto it = texts.find(cue.index); it != texts.end()) cues.emplace_back(cue.time, it->second);
				session->SetLyrics(std::move(cues));
			}
			renderHelperEx = Studio::Editor::TargetRenderHelperEx{};
			chartTime = 0.0;
			transportPlaying = enterPlaying;
			songStarted = false;
			vocalActive = true;
			audioEngine.SetVocalTargetGain(1.0f);
			if (videoDecoder.IsOpen())
				videoDecoder.SetTargetTime(movieOffset);
			if (enterPlaying)
				appScreen = AppScreen::Playing;

			for (size_t i = 0; i < catalog.size(); ++i)
			{
				if (ToLowerAscii(catalog[i].chartPath) == ToLowerAscii(chartPath))
				{
					songCursor = static_cast<i32>(i);
					break;
				}
			}

			ApplyCommands();
			SyncAudioVolumes();
			FlushSounds();
			UpdateWindowTitle();
			return true;
		}

		double EffectiveTimingOffsetSeconds() const
		{
			if (!session) return 0.0;
			const auto& s = session->Settings();
			return (s.timingCommonMs + s.timingSongMs) * 0.001;
		}

		void SyncAudioVolumes()
		{
			if (!session) return;
			const auto& s = session->Settings();
			audioEngine.SetVolumes(
				static_cast<float>(s.bgmVolume) * 0.01f,
				static_cast<float>(s.buttonVolume) * 0.01f,
				static_cast<float>(s.seVolume) * 0.01f);
		}

		void ApplyCommands()
		{
			if (!session) return;
			for (const auto& cmd : session->Commands())
			{
				switch (cmd.type)
				{
				case SessionCommandType::SetSongPlaying:
				case SessionCommandType::ToggleSong:
					transportPlaying = cmd.flag;
					audioEngine.SetSongPlaying(transportPlaying && songStarted);
					break;
				case SessionCommandType::SeekSong:
				{
					chartTime = cmd.time;
					vocalActive = true;
					audioEngine.SetVocalTargetGain(1.0f);
					const double songPos = chartTime + songOffset - EffectiveTimingOffsetSeconds();
					if (hasSongAudio && songPos >= 0.0)
					{
						audioEngine.SeekSongSeconds(songPos);
						songStarted = true;
					}
					else
					{
						audioEngine.SeekSongSeconds(0.0);
						songStarted = false;
					}
					audioEngine.SetSongPlaying(transportPlaying && songStarted);
					break;
				}
				case SessionCommandType::SeekMovie:
					videoDecoder.SetTargetTime(cmd.time + movieOffset);
					break;
				case SessionCommandType::SetMoviePlaying:
					break;
				}
			}
			session->ClearCommands();
		}

		void FlushSounds()
		{
			if (!session) return;
			const double now = WallSeconds();
			for (const auto& ev : session->TakeSoundEvents())
				audioEngine.TriggerSound(ev, now);
		}

		void StepAndRender(double dt)
		{
			if (frontendExiting) {
				frontendExitElapsed += dt;
				if (frontendExitElapsed >= frontendExitDuration) {
					frontendExiting = false;
					if (pendingScreen == AppScreen::Playing || pendingScreen == AppScreen::Loading)
						StartSelectedCatalogSong(true);
					else
						CommitEnterScreen(pendingScreen);
				}
			}
			if (appScreen == AppScreen::Loading)
			{
				loadingElapsed += dt;
				if (loadingElapsed >= 0.08 && !loadingChartLoaded)
				{
					loadingChartLoaded = true;
					const CatalogSong* entry = loadingHasCatalogEntry ? &loadingSong : nullptr;
					if (!LoadChartBundle(loadingSong.chartPath, loadingSong.songPath, loadingSong.videoPath, entry, false))
					{
						appScreen = AppScreen::SongSelect;
						return;
					}
					loadingLoadedElapsed = loadingElapsed;
				}
				const double postLoadElapsed = loadingElapsed - loadingLoadedElapsed;
				if (loadingChartLoaded && loadingElapsed >= loadingDuration && postLoadElapsed >= 2.0)
				{
					if (videoDecoder.IsOpen())
						videoDecoder.WaitForFirstFrame(150);
					transportPlaying = true;
					appScreen = AppScreen::Playing;
					UpdateWindowTitle();
				}
			}
			if (appScreen != AppScreen::Playing)
			{
				frontendAnimElapsed += dt;
				frontendSelectionElapsed += dt;
				RECT rc {};
				GetClientRect(hwnd, &rc);
				const i32 winW = std::max<i32>(1, rc.right - rc.left);
				const i32 winH = std::max<i32>(1, rc.bottom - rc.top);
				glBackend->SetViewport(winW, winH);
				camera.ProjectionSize = vec2(static_cast<f32>(winW), static_cast<f32>(winH));
				camera.CenterAndZoomToFit(vec2(1920.0f, 1080.0f));
				camera.UpdateMatrices();

				renderTarget->Param.Resolution = ivec2(winW, winH);
				renderTarget->Param.Clear = true;
				renderTarget->Param.ClearColor = vec4(0.04f, 0.06f, 0.10f, 1.0f);

				const auto fe = FrontendData();

				renderer->Begin(camera, *renderTarget);
				if (renderHelper)
					DrawFrontendUI(*renderer, *renderHelper, fe);
				renderer->End();

				SwapBuffers(hdc);
				return;
			}

			if (session)
			{
				const double timingSec = EffectiveTimingOffsetSeconds();
				if (transportPlaying)
				{
					if (hasSongAudio && songStarted)
					{
						chartTime = audioEngine.GetSongSeconds() - songOffset + timingSec;
					}
					else
					{
						chartTime += dt;
						if (hasSongAudio && (chartTime + songOffset - timingSec) >= 0.0)
						{
							audioEngine.SeekSongSeconds(chartTime + songOffset - timingSec);
							audioEngine.SetSongPlaying(true);
							songStarted = true;
						}
					}
				}

				videoDecoder.SetTargetTime(chartTime + movieOffset);
				session->Update(chartTime, dt);
				SyncAudioVolumes();
				{
					const auto& frame = session->Frame();
					if (frame.autoplay)
					{
						vocalActive = true;
					}
					else if (frame.hasComboText)
					{
						using Eval = Studio::Editor::HitEvaluation;
						const Eval ev = frame.comboText.evaluation;
						if (ev == Eval::Cool || ev == Eval::Fine || ev == Eval::Safe)
							vocalActive = true;
						else if (ev != Eval::None)
							vocalActive = false;
					}
					audioEngine.SetVocalTargetGain(vocalActive ? 1.0f : 0.0f);
				}
				ApplyCommands();
				FlushSounds();
				const auto exitReq = session->TakeExitRequest();
				if (exitReq == PlayExitRequest::ReturnPrePlayTest)
					AdvanceToNextCatalogSong();
				else if (exitReq != PlayExitRequest::None)
					EnterSongSelect();
			}

			RECT rc {};
			GetClientRect(hwnd, &rc);
			const i32 winW = std::max<i32>(1, rc.right - rc.left);
			const i32 winH = std::max<i32>(1, rc.bottom - rc.top);
			glBackend->SetViewport(winW, winH);
			camera.ProjectionSize = vec2(static_cast<f32>(winW), static_cast<f32>(winH));
			camera.CenterAndZoomToFit(vec2(1920.0f, 1080.0f));
			camera.UpdateMatrices();

			bool videoDrawn = false;
			bool freshVideoFrame = false;
			bool nv12Bt709 = true, nv12FullRange = false;
			if (showVideo && videoDecoder.IsOpen())
			{
				if (videoDecoder.CopyLatestNv12Frame(videoNv12, videoW, videoH, nv12Bt709, nv12FullRange, &freshVideoFrame))
				{
					if (freshVideoFrame) ++freshVideoFrames;
					glBackend->DrawVideoBackgroundNv12(camera, videoNv12.data(), videoW, videoH, nv12Bt709, nv12FullRange, true, freshVideoFrame);
					videoDrawn = true;
				}
				else if (videoDecoder.CopyLatestFrame(videoBgra, videoW, videoH, &freshVideoFrame))
				{
					if (freshVideoFrame) ++freshVideoFrames;
					glBackend->DrawVideoBackground(camera, videoBgra.data(), videoW, videoH, true, freshVideoFrame);
					videoDrawn = true;
				}
			}

			renderTarget->Param.Resolution = ivec2(winW, winH);
			renderTarget->Param.Clear = !videoDrawn;
			renderTarget->Param.ClearColor = showVideo && videoDecoder.IsOpen()
				? vec4(0.0f, 0.0f, 0.0f, 1.0f) : vec4(0.06f, 0.07f, 0.09f, 1.0f);

			renderer->Begin(camera, *renderTarget);
			if (session && renderHelper)
				RenderPlaySessionFrame(*session, *renderer, *renderHelper, renderHelperEx,
					!videoDrawn && (!showVideo || !videoDecoder.IsOpen()));
			renderer->End();

			SwapBuffers(hdc);
		}

		void OpenChartDialog()
		{
			wchar_t fileBuf[MAX_PATH] = {};
			OPENFILENAMEW ofn {};
			ofn.lStructSize = sizeof(ofn);
			ofn.hwndOwner = hwnd;
			ofn.lpstrFilter = L"Project DIVA Scripts (*.dsc)\0*.dsc\0All Files (*.*)\0*.*\0";
			ofn.lpstrFile = fileBuf;
			ofn.nMaxFile = MAX_PATH;
			ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
			if (GetOpenFileNameW(&ofn))
			{
				const std::string chosen = WideToUtf8(fileBuf);
				ScanCatalog(chosen);
				if (bypassLoadingScreen)
					LoadChartBundle(chosen);
				else
					BeginLoadingScreen(nullptr, chosen, {}, {});
			}
		}

		void AdjustFrontendOption(i32 row, i32 dir)
		{
			switch (row)
			{
			case 0: // Language EN <-> JP
				SetUiLanguage(uiLanguage == UiLanguage::English ? UiLanguage::Japanese : UiLanguage::English);
				TriggerUiSfx("se_ft_sys_vp_change_01");
				break;
			case 1: // Control Mode Standard <-> Tap Mode
				globalSettings.tapMode = !globalSettings.tapMode;
				modifiers.tapMode = globalSettings.tapMode;
				TriggerUiSfx("se_ft_sys_select_01");
				break;
			case 2: // Visual Theme
				CycleTheme(dir);
				break;
			case 3: // BGM Volume
				globalSettings.bgmVolume = std::clamp(globalSettings.bgmVolume + dir * 10, 0, 100);
				SyncGlobalVolumes();
				TriggerUiSfx("se_ft_sys_select_01");
				break;
			case 4: // Button Volume
				globalSettings.buttonVolume = std::clamp(globalSettings.buttonVolume + dir * 10, 0, 100);
				SyncGlobalVolumes();
				TriggerUiSfx("se_ft_sys_select_01");
				break;
			case 5: // SE Volume
				globalSettings.seVolume = std::clamp(globalSettings.seVolume + dir * 10, 0, 100);
				SyncGlobalVolumes();
				TriggerUiSfx("se_ft_sys_select_01");
				break;
			case 6: // Global Timing
				globalSettings.timingCommonMs = std::clamp(globalSettings.timingCommonMs + dir, -50, 50);
				TriggerUiSfx("se_ft_sys_select_01");
				break;
			default:
				break;
			}
		}

		void ActivateMainMenu(i32 idx)
		{
			mainMenuCursor = std::clamp(idx, 0, 5);
			switch (mainMenuCursor)
			{
			case 0: // Rhythm Game
			case 2: // Custom Playlists
				TriggerUiSfx("se_ft_main_enter_01");
				EnterSongSelect();
				break;
			case 1: // Customization
				TriggerUiSfx("se_ft_sys_enter_01");
				EnterOptions(AppScreen::MainMenu);
				break;
			case 3: // Gallery / Quick Play
				TriggerUiSfx("se_ft_main_enter_01");
				if (!StartSelectedCatalogSong())
					EnterSongSelect();
				break;
			case 4: // PlayStation Store / Open .dsc
				TriggerUiSfx("se_ft_sys_enter_01");
				OpenChartDialog();
				break;
			case 5: // Options
				TriggerUiSfx("se_ft_sys_enter_01");
				EnterOptions(AppScreen::MainMenu);
				break;
			}
		}

		void HandleFrontendKey(WPARAM vk)
		{
			if (frontendExiting || appScreen == AppScreen::Loading) return;
			if (vk == VK_F3) {
				frontendDebugOverlay = !frontendDebugOverlay;
				return;
			}
			if (vk == 'L')
			{
				SetUiLanguage(uiLanguage == UiLanguage::English ? UiLanguage::Japanese : UiLanguage::English);
				TriggerUiSfx("se_ft_sys_vp_change_01");
				return;
			}
			if (vk == VK_TAB)
			{
				globalSettings.tapMode = !globalSettings.tapMode;
				modifiers.tapMode = globalSettings.tapMode;
				TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
				return;
			}

			if (appScreen == AppScreen::Title)
			{
				if (vk == VK_RETURN || vk == VK_SPACE || vk == 'K')
				{
					TriggerUiSfx("se_ft_main_enter_01");
					EnterMainMenu();
				}
				else if (vk == VK_ESCAPE || vk == 'J')
				{
					shouldQuit = true;
					DestroyWindow(hwnd);
				}
				return;
			}

			if (appScreen == AppScreen::MainMenu)
			{
				switch (vk)
				{
				case VK_UP: case 'W':
					mainMenuCursor = (mainMenuCursor + 5) % 6;
					frontendSelectionElapsed = 0.0;
					TriggerUiSfx("se_ft_sys_select_01");
					break;
				case VK_DOWN: case 'S':
					mainMenuCursor = (mainMenuCursor + 1) % 6;
					frontendSelectionElapsed = 0.0;
					TriggerUiSfx("se_ft_sys_select_01");
					break;
				case VK_RETURN: case VK_SPACE: case 'K':
					ActivateMainMenu(mainMenuCursor);
					break;
				case VK_ESCAPE: case 'J':
					TriggerUiSfx("se_ft_sys_cansel_01");
					EnterScreen(AppScreen::Title);
					break;
				}
				return;
			}

			if (appScreen == AppScreen::Options)
			{
				switch (vk)
				{
				case VK_UP: case 'W':
					optionCursor = (optionCursor + 6) % 7;
					frontendSelectionElapsed = 0.0;
					TriggerUiSfx("se_ft_sys_select_01");
					break;
				case VK_DOWN: case 'S':
					optionCursor = (optionCursor + 1) % 7;
					frontendSelectionElapsed = 0.0;
					TriggerUiSfx("se_ft_sys_select_01");
					break;
				case VK_LEFT: case 'A':
					AdjustFrontendOption(optionCursor, -1);
					break;
				case VK_RIGHT: case 'D':
					AdjustFrontendOption(optionCursor, 1);
					break;
				case VK_RETURN: case VK_SPACE: case 'K':
					AdjustFrontendOption(optionCursor, 1);
					break;
				case VK_ESCAPE: case 'J':
					TriggerUiSfx("se_ft_sys_cansel_01");
					EnterScreen(optionsReturnScreen);
					break;
				}
				return;
			}

			// SongSelect
			switch (vk)
			{
			case VK_UP: case 'W':
				if (!catalog.empty())
				{
					songCursor = (songCursor - 1 + static_cast<i32>(catalog.size())) % static_cast<i32>(catalog.size());
					frontendSelectionElapsed = 0.0;
					frontendSelectionDirection = -1;
					TriggerUiSfx("se_ft_music_selector_select_01");
				}
				break;
			case VK_DOWN: case 'S':
				if (!catalog.empty())
				{
					songCursor = (songCursor + 1) % static_cast<i32>(catalog.size());
					frontendSelectionElapsed = 0.0;
					frontendSelectionDirection = 1;
					TriggerUiSfx("se_ft_music_selector_select_01");
				}
				break;
			case VK_LEFT: case 'A':
				ChangeDifficulty(-1);
				break;
			case VK_RIGHT: case 'D':
				ChangeDifficulty(1);
				break;
			case 'O':
				TriggerUiSfx("se_ft_sys_enter_01");
				EnterOptions(AppScreen::SongSelect);
				break;
			case 'T':
				sortMode = (sortMode + 1) % 3;
				SortCatalog();
				frontendSelectionElapsed = 0.0;
				frontendSelectionDirection = 0;
				TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
				break;
			case 'B':
				autoplay = !autoplay;
				TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
				UpdateWindowTitle();
				break;
			case 'H':
				modifiers.hiSpeed = !modifiers.hiSpeed;
				TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
				break;
			case 'N':
				modifiers.hidden = !modifiers.hidden;
				TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
				break;
			case 'U':
				modifiers.sudden = !modifiers.sudden;
				TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
				break;
			case VK_RETURN: case VK_SPACE: case 'K':
				if (!catalog.empty())
				{
					TriggerUiSfx("se_ft_music_selector_enter_01");
					StartSelectedCatalogSong();
				}
				else
				{
					OpenChartDialog();
				}
				break;
			case VK_ESCAPE: case 'J':
				TriggerUiSfx("se_ft_sys_cansel_01");
				EnterMainMenu();
				break;
			}
		}

		void HandleFrontendClick(f32 worldX, f32 worldY)
		{
			if (frontendExiting || appScreen == AppScreen::Loading || !renderHelper) return;
			if (appScreen == AppScreen::Title)
			{
				HandleFrontendKey(VK_RETURN);
				return;
			}
			const auto hit = HitTestFrontendUI(*renderHelper, FrontendData(), vec2(worldX, worldY));
			switch (hit.kind) {
			case FrontendHitKind::Sort:
				HandleFrontendKey('T');
				break;
			case FrontendHitKind::Menu:
				ActivateMainMenu(hit.index);
				break;
			case FrontendHitKind::Option:
				optionCursor = hit.index;
				frontendSelectionElapsed = 0.0;
				AdjustFrontendOption(optionCursor, 1);
				break;
			case FrontendHitKind::Difficulty:
				if (!allCatalog.empty()) {
					selectedDifficulty = std::clamp(hit.index, 0, 4);
					RebuildFilteredCatalog(true);
					frontendAnimElapsed = 0.0;
					frontendSelectionElapsed = 0.0;
					frontendSelectionDirection = 0;
					TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
				}
				break;
			case FrontendHitKind::Song:
				if (hit.index != songCursor) {
					const int count = static_cast<int>(catalog.size());
					frontendSelectionDirection = (hit.index - songCursor + count) % count <= count / 2 ? 1 : -1;
					songCursor = hit.index;
					frontendSelectionElapsed = 0.0;
					TriggerUiSfx("se_ft_music_selector_select_01");
				}
				break;
			case FrontendHitKind::Start:
				HandleFrontendKey(VK_RETURN);
				break;
			default: break;
			}
		}

		void HandleGamepadFrame(double dt)
		{
			const bool connected = gamepad.Poll(dt);
			if (!connected)
			{
				if (session)
				{
					for (size_t i = 0; i < padSlotHeld.size(); ++i)
					{
						if (padSlotHeld[i])
						{
							session->Release(800 + static_cast<int>(i), chartTime);
							padSlotHeld[i] = false;
						}
					}
				}
				else
				{
					padSlotHeld.fill(false);
				}
				return;
			}

			if (appScreen != AppScreen::Playing)
			{
				if (appScreen == AppScreen::Loading) return;
				if (gamepad.NavUp()) HandleFrontendKey(VK_UP);
				if (gamepad.NavDown()) HandleFrontendKey(VK_DOWN);
				if (gamepad.NavLeft()) HandleFrontendKey(VK_LEFT);
				if (gamepad.NavRight()) HandleFrontendKey(VK_RIGHT);
				if (gamepad.LbPressed())
				{
					if (appScreen == AppScreen::SongSelect) ChangeDifficulty(-1);
					else HandleFrontendKey(VK_LEFT);
				}
				if (gamepad.RbPressed())
				{
					if (appScreen == AppScreen::SongSelect) ChangeDifficulty(1);
					else HandleFrontendKey(VK_RIGHT);
				}
				if (gamepad.SouthPressed() || gamepad.StartPressed()) HandleFrontendKey(VK_RETURN);
				if (gamepad.EastPressed()) HandleFrontendKey(VK_ESCAPE);
				if (gamepad.WestPressed() && appScreen == AppScreen::SongSelect) HandleFrontendKey('T');
				if (gamepad.NorthPressed() && appScreen == AppScreen::SongSelect) HandleFrontendKey('O');
				if (gamepad.BackPressed()) HandleFrontendKey(VK_TAB);
				return;
			}

			if (!session) return;
			if (session->Frame().resultMenu.active)
			{
				bool acted = false;
				if (gamepad.NavUp()) { session->ResultMenuUp(); acted = true; }
				if (gamepad.NavDown()) { session->ResultMenuDown(); acted = true; }
				if (gamepad.SouthPressed() || gamepad.StartPressed()) { session->ResultMenuConfirm(); acted = true; }
				if (gamepad.EastPressed()) { session->ResultMenuCancel(); acted = true; }
				if (acted) { ApplyCommands(); FlushSounds(); }
				return;
			}
			if (session->Frame().pauseMenu.active)
			{
				bool acted = false;
				if (gamepad.NavUp()) { session->PauseMenuUp(); acted = true; }
				if (gamepad.NavDown()) { session->PauseMenuDown(); acted = true; }
				if (gamepad.NavLeft() || gamepad.LbPressed()) { session->PauseMenuLeft(); acted = true; }
				if (gamepad.NavRight() || gamepad.RbPressed()) { session->PauseMenuRight(); acted = true; }
				if (gamepad.SouthPressed()) { session->PauseMenuConfirm(); acted = true; }
				if (gamepad.EastPressed()) { session->PauseMenuCancel(); acted = true; }
				if (gamepad.StartPressed()) { session->TogglePause(); acted = true; }
				if (acted) { SyncAudioVolumes(); ApplyCommands(); FlushSounds(); }
				return;
			}

			if (gamepad.StartPressed())
			{
				session->TogglePause();
				ApplyCommands();
				FlushSounds();
				return;
			}

			const auto& gp = gamepad.Current();
			struct PadBind { bool down; u8 flag; SlidePosition slide; };
			const std::array<PadBind, 12> binds = {{
				{ gp.north,     static_cast<u8>(1 << 0), SlidePosition::None },  // 800 Triangle/Y
				{ gp.west,      static_cast<u8>(1 << 1), SlidePosition::None },  // 801 Square/X
				{ gp.south,     static_cast<u8>(1 << 2), SlidePosition::None },  // 802 Cross/A
				{ gp.east,      static_cast<u8>(1 << 3), SlidePosition::None },  // 803 Circle/B
				{ gp.dpadUp,    static_cast<u8>(1 << 0), SlidePosition::None },  // 804 D-Pad Up
				{ gp.dpadLeft,  static_cast<u8>(1 << 1), SlidePosition::None },  // 805 D-Pad Left
				{ gp.dpadDown,  static_cast<u8>(1 << 2), SlidePosition::None },  // 806 D-Pad Down
				{ gp.dpadRight, static_cast<u8>(1 << 3), SlidePosition::None },  // 807 D-Pad Right
				{ gp.lb || gp.lt || gp.lx < -0.38f, static_cast<u8>(1 << 4), SlidePosition::Left },  // 808 L Slide
				{ gp.rb || gp.rt || gp.lx >  0.38f, static_cast<u8>(1 << 5), SlidePosition::Right }, // 809 R Slide
				{ gp.rx < -0.38f,                   static_cast<u8>(1 << 4), SlidePosition::Left },  // 810 RS Left
				{ gp.rx >  0.38f,                   static_cast<u8>(1 << 5), SlidePosition::Right }, // 811 RS Right
			}};
			bool pressedAny = false;
			for (size_t i = 0; i < binds.size(); ++i)
			{
				const int id = 800 + static_cast<int>(i);
				if (binds[i].down && !padSlotHeld[i])
				{
					padSlotHeld[i] = true;
					session->Press({ id, binds[i].flag, binds[i].slide }, chartTime);
					pressedAny = true;
				}
				else if (!binds[i].down && padSlotHeld[i])
				{
					padSlotHeld[i] = false;
					session->Release(id, chartTime);
				}
			}
			if (pressedAny)
				FlushSounds();
		}
	};

	LRESULT CALLBACK LauncherWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		auto* app = reinterpret_cast<LauncherApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		switch (msg)
		{
		case WM_CREATE:
		{
			auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
			SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
			return 0;
		}
		case WM_ERASEBKGND:
			return 1;
		case WM_CLOSE:
			if (app) app->shouldQuit = true;
			DestroyWindow(hwnd);
			return 0;
		case WM_DESTROY:
			PostQuitMessage(0);
			return 0;
		case WM_DROPFILES:
			if (app)
			{
				HDROP hDrop = reinterpret_cast<HDROP>(wParam);
				wchar_t path[MAX_PATH] = {};
				if (DragQueryFileW(hDrop, 0, path, MAX_PATH))
				{
					const std::string chosen = WideToUtf8(path);
					if (app->bypassLoadingScreen)
						app->LoadChartBundle(chosen);
					else
						app->BeginLoadingScreen(nullptr, chosen, {}, {});
				}
				DragFinish(hDrop);
			}
			return 0;
		case WM_KEYDOWN:
			if (!app) break;
			if ((lParam & (1LL << 30)) != 0) return 0; // ignore key auto-repeat
			if ((GetKeyState(VK_CONTROL) & 0x8000) && wParam == 'O')
			{
				app->OpenChartDialog();
				return 0;
			}
			if (app->appScreen != LauncherApp::AppScreen::Playing)
			{
				app->HandleFrontendKey(wParam);
				return 0;
			}
			if (!app->session) break;
			if (app->session->Frame().resultMenu.active)
			{
				switch (wParam)
				{
				case VK_UP: case 'W': app->session->ResultMenuUp(); break;
				case VK_DOWN: case 'S': app->session->ResultMenuDown(); break;
				case VK_RETURN: case VK_SPACE: case 'K': app->session->ResultMenuConfirm(); break;
				case VK_ESCAPE: case 'J': app->session->ResultMenuCancel(); break;
				case 'R': app->session->RestartFromResetPoint(); break;
				case VK_BACK: app->session->Restart(0.0); break;
				default: return 0;
				}
				app->ApplyCommands();
				app->FlushSounds();
				return 0;
			}
			if (app->session->Frame().pauseMenu.active)
			{
				switch (wParam)
				{
				case VK_UP: case 'W': app->session->PauseMenuUp(); break;
				case VK_DOWN: case 'S': app->session->PauseMenuDown(); break;
				case VK_LEFT: case 'A': app->session->PauseMenuLeft(); break;
				case VK_RIGHT: case 'D': app->session->PauseMenuRight(); break;
				case VK_RETURN: case 'K': app->session->PauseMenuConfirm(); break;
				case VK_ESCAPE: case 'J': app->session->PauseMenuCancel(); break;
				case VK_SPACE: app->session->TogglePause(); break;
				case 'R': app->session->RestartFromResetPoint(); break;
				case VK_BACK: app->session->Restart(0.0); break;
				default: return 0;
				}
				app->SyncAudioVolumes();
				app->ApplyCommands();
				app->FlushSounds();
				return 0;
			}
			for (const auto& k : kPlayKeys)
			{
				if (wParam == k.vk)
				{
					app->session->Press({ k.id, k.flag, k.slide }, app->chartTime);
					app->FlushSounds();
					return 0;
				}
			}
			switch (wParam)
			{
			case VK_SPACE:
			case VK_ESCAPE:
				app->session->TogglePause();
				app->ApplyCommands();
				app->FlushSounds();
				return 0;
			case 'R':
				app->session->RestartFromResetPoint();
				app->ApplyCommands();
				app->FlushSounds();
				return 0;
			case VK_BACK:
				app->session->Restart(0.0);
				app->ApplyCommands();
				app->FlushSounds();
				return 0;
			case VK_OEM_4: // '['
				app->session->MoveResetPointBackward();
				app->FlushSounds();
				return 0;
			case VK_OEM_6: // ']'
				app->session->MoveResetPointToPlaybackTime();
				app->FlushSounds();
				return 0;
			case 'B':
				app->autoplay = !app->autoplay;
				app->session->SetAutoplay(app->autoplay);
				app->UpdateWindowTitle();
				return 0;
			case 'V':
				app->showVideo = !app->showVideo;
				app->UpdateWindowTitle();
				return 0;
			}
			return 0;
		case WM_KEYUP:
			if (app && app->session)
			{
				for (const auto& k : kPlayKeys)
				{
					if (wParam == k.vk)
					{
						app->session->Release(k.id, app->chartTime);
						return 0;
					}
				}
			}
			return 0;
		case WM_MOUSEWHEEL:
			if (app && app->appScreen != LauncherApp::AppScreen::Playing)
			{
				const short delta = GET_WHEEL_DELTA_WPARAM(wParam);
				app->HandleFrontendKey(delta > 0 ? VK_UP : VK_DOWN);
				return 0;
			}
			break;
		case WM_LBUTTONDOWN:
			if (app)
			{
				const float mx = static_cast<float>(static_cast<short>(LOWORD(lParam)));
				const float my = static_cast<float>(static_cast<short>(HIWORD(lParam)));
				const vec2 world = app->camera.ScreenToWorldSpace(vec2(mx, my));
				if (app->appScreen != LauncherApp::AppScreen::Playing)
				{
					app->HandleFrontendClick(world.x, world.y);
					return 0;
				}
				if (!app->session) return 0;
				if (app->session->Frame().resultMenu.active && app->session->ClickResultMenu(world.x, world.y))
				{
					app->ApplyCommands();
					app->FlushSounds();
					return 0;
				}
				if (app->session->Frame().pauseMenu.active && app->session->ClickPauseMenu(world.x, world.y))
				{
					app->SyncAudioVolumes();
					app->ApplyCommands();
					app->FlushSounds();
					return 0;
				}
				if (world.y < 110.0f && world.x > 1620.0f)
				{
					app->session->Restart(0.0);
					app->ApplyCommands();
					app->FlushSounds();
					return 0;
				}
				// Tap Mode bottom touch pads (Triangle / Square / Cross / Circle + swipe anywhere to slide)
				if (app->session->Modifiers().tapMode)
				{
					app->touchDragLastX = world.x;
					app->mouseTouchSwipeActive = true;
					if (world.y >= 800.0f)
					{
						const int col = std::clamp(static_cast<int>(world.x / 480.0f), 0, 3);
						app->mousePressId = 900 + col;
						app->session->Press({ app->mousePressId, static_cast<u8>(1 << col), SlidePosition::None }, app->chartTime);
						app->FlushSounds();
						return 0;
					}
				}
				float bestDistSq = 95.0f * 95.0f;
				int bestType = -1;
				for (const auto& item : app->session->Frame().targets)
				{
					const float dx = world.x - item.target.x;
					const float dy = world.y - item.target.y;
					const float d2 = dx * dx + dy * dy;
					if (d2 < bestDistSq)
					{
						bestDistSq = d2;
						bestType = static_cast<int>(item.target.type);
					}
				}
				if (bestType >= 0 && bestType <= 5)
				{
					app->mousePressId = 900;
					const SlidePosition slide = (bestType >= 4) ? static_cast<SlidePosition>(bestType - 3) : SlidePosition::None;
					app->session->Press({ app->mousePressId, static_cast<u8>(1 << bestType), slide }, app->chartTime);
					app->FlushSounds();
				}
			}
			return 0;
		case WM_MOUSEMOVE:
			if (app && app->session && app->appScreen == LauncherApp::AppScreen::Playing &&
				app->session->Modifiers().tapMode && (wParam & MK_LBUTTON) && app->mouseTouchSwipeActive)
			{
				const float mx = static_cast<float>(static_cast<short>(LOWORD(lParam)));
				const float my = static_cast<float>(static_cast<short>(HIWORD(lParam)));
				const vec2 world = app->camera.ScreenToWorldSpace(vec2(mx, my));
				const float dx = world.x - app->touchDragLastX;
				if (std::abs(dx) >= 18.0f)
				{
					const int slideBit = (dx < 0.0f) ? 4 : 5;
					const int wantedSlideId = 910 + slideBit;
					const SlidePosition slidePos = (dx < 0.0f) ? SlidePosition::Left : SlidePosition::Right;
					if (app->mouseSlideId != wantedSlideId)
					{
						if (app->mouseSlideId >= 0)
							app->session->Release(app->mouseSlideId, app->chartTime);
						app->mouseSlideId = wantedSlideId;
						app->session->Press({ app->mouseSlideId, static_cast<u8>(1 << slideBit), slidePos }, app->chartTime);
						app->FlushSounds();
					}
					app->touchDragLastX = world.x;
				}
			}
			return 0;
		case WM_LBUTTONUP:
			if (app)
			{
				app->mouseTouchSwipeActive = false;
				if (app->session)
				{
					if (app->mousePressId >= 0)
					{
						app->session->Release(app->mousePressId, app->chartTime);
						app->mousePressId = -1;
					}
					if (app->mouseSlideId >= 0)
					{
						app->session->Release(app->mouseSlideId, app->chartTime);
						app->mouseSlideId = -1;
					}
				}
			}
			return 0;
		}
		return DefWindowProcW(hwnd, msg, wParam, lParam);
	}
}

int main(int argc, char**)
{
	int wargc = 0;
	LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
	auto argUtf8 = [&](int idx) -> std::string {
		return (wargv && idx < wargc && wargv[idx]) ? WideToUtf8(wargv[idx]) : std::string{};
	};

	const bool selfTestOnly = (argUtf8(1) == "--test");
	const bool videoSoak = (argUtf8(1) == "--video-soak" || argUtf8(1) == "--mod-video-soak");
	const bool modSmokeOnly = (argUtf8(1) == "--mod-smoke" || argUtf8(1) == "--mod-smoke-long" ||
		argUtf8(1) == "--mod-video-soak");
	const bool menuProbe = (argUtf8(1) == "--menu-nav-probe");
	const bool menuStabilityProbe = (argUtf8(1) == "--menu-stability-probe");
	const bool longSmoke = (argUtf8(1) == "--smoke-long" || argUtf8(1) == "--mod-smoke-long" ||
		menuProbe || menuStabilityProbe || videoSoak);
	const bool smokeGuiOnly = (argUtf8(1) == "--smoke") || modSmokeOnly || longSmoke;
	const bool headlessDiag = selfTestOnly || smokeGuiOnly;
	std::vector<std::string> positional, modArguments;
	for (int i = 1; i < wargc; ++i) {
		if (argUtf8(i) == "--mod" && i + 1 < wargc) modArguments.push_back(argUtf8(++i));
		else if (!headlessDiag) positional.push_back(argUtf8(i));
	}
	const std::string argChart = positional.size() > 0 ? positional[0] : std::string();
	const std::string argDevRom = positional.size() > 1 ? positional[1] : std::string();
	const std::string argSong = positional.size() > 2 ? positional[2] : std::string();
	const std::string argVideo = positional.size() > 3 ? positional[3] : std::string();
	if (wargv) LocalFree(wargv);

	LauncherApp app;
	app.bypassLoadingScreen = smokeGuiOnly;
	for (const auto& config : { ExeDir() / L"mods.txt", ExeDir().parent_path() / L"mods.txt" }) {
		std::istringstream lines(IO::File::ReadAllText(WideToUtf8(config.wstring())));
		std::string line;
		while (std::getline(lines, line)) {
			if (line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);
			const auto begin = line.find_first_not_of(" \t\r");
			if (begin == line.npos || line[begin] == '#') continue;
			line = line.substr(begin, line.find_last_not_of(" \t\r") - begin + 1);
			const auto root = PathFromUtf8(line);
			app.modRoots.push_back(PathToUtf8(root.is_absolute() ? root : config.parent_path() / root));
		}
	}
	app.modRoots.insert(app.modRoots.end(), modArguments.begin(), modArguments.end());
	app.devRomDir = FindDevRomDir(argDevRom);
	if (app.devRomDir.empty())
	{
		if (!selfTestOnly)
			MessageBoxW(nullptr, L"Could not locate dev_rom folder (2d/, sound/, fontmap.farc).", L"ComfyDiva Launcher", MB_ICONERROR);
		else
			std::fprintf(stderr, "dev_rom not found\n");
		return 1;
	}
	SetDevRomRoot(app.devRomDir);
	{
		std::error_code ec;
		const fs::path exe = ExeDir();
		const fs::path cwd = fs::current_path();
		std::string foundJp, foundEn;
		const std::vector<fs::path> search2DBases = {
			cwd, exe, exe.parent_path(), fs::path(app.devRomDir), fs::path(app.devRomDir).parent_path(),
			fs::path(L"C:\\Users\\Данияр\\Videos")
		};
		for (const auto& base : search2DBases)
		{
			if (foundJp.empty() && fs::exists(base / L"2d" / L"aet_ps4_menu.bin", ec))
				foundJp = WideToUtf8((base / L"2d").wstring());
			if (foundEn.empty() && fs::exists(base / L"2d_en" / L"aet_ps4_menu.bin", ec))
				foundEn = WideToUtf8((base / L"2d_en").wstring());
		}
		if (!foundJp.empty() || !foundEn.empty())
			SetExternal2DRoots(foundJp, foundEn);
		SetAssetLanguage(app.uiLanguage == UiLanguage::Japanese ? AssetLanguage::Japanese : AssetLanguage::English);
	}

	if (!app.devRomSfx.LoadFromDevRom(app.buttonAudio))
	{
		if (!selfTestOnly)
			MessageBoxW(nullptr, L"Failed to load dev_rom/sound HEVAG SFX archives.", L"ComfyDiva Launcher", MB_ICONERROR);
		else
			std::fprintf(stderr, "DevRomSfx load failed\n");
		return 1;
	}

	const std::string initialChart = FindDefaultChart(argChart);
	if (initialChart.empty())
	{
		if (!selfTestOnly)
			MessageBoxW(nullptr, L"No .dsc chart found in chart/ or AndroidPort/app/src/main/assets/.", L"ComfyDiva Launcher", MB_ICONERROR);
		else
			std::fprintf(stderr, "No default chart found\n");
		return 1;
	}

	if (selfTestOnly)
	{
		Chart testChart;
		ImportedGameChart testImported;
		std::vector<PlayPair> testPairs;
		std::string chartError;
		const bool chartOk = LoadFile(initialChart, testChart, chartError) &&
			ImportChart(testChart, testImported, chartError) &&
			BuildPlayPairs(testImported, testPairs, chartError);
		const std::string oggPath = FindMatchingMedia(initialChart, ".ogg", {});
		const std::string mp4Path = FindMatchingMedia(initialChart, ".mp4", {});
		SongAudioBuffer oggTest;
		const bool oggOk = !oggPath.empty() && oggTest.LoadOggFile(oggPath);
		MfVideoDecoder mp4Test;
		bool mp4Ok = !mp4Path.empty() && mp4Test.Open(mp4Path);
		std::vector<u8> frameBgra;
		i32 fw = 0, fh = 0;
		if (mp4Ok)
		{
			mp4Test.SetTargetTime(1.0);
			for (int retry = 0; retry < 50; ++retry)
			{
				if (mp4Test.CopyLatestFrame(frameBgra, fw, fh)) break;
				Sleep(10);
			}
			mp4Ok = (fw > 0 && fh > 0 && !frameBgra.empty());
		}
		std::printf("Launcher self-test:\n  dev_rom: %s (sfx=%zu)\n  chart:   %s (ok=%d pairs=%zu %s)\n  ogg:     %s (ok=%d ch=%u vocal=%d frames=%llu)\n  mp4:     %s (ok=%d %dx%d)\n",
			app.devRomDir.c_str(), app.devRomSfx.decodedSfxCount,
			initialChart.c_str(), chartOk ? 1 : 0, testPairs.size(), chartError.c_str(),
			oggPath.c_str(), oggOk ? 1 : 0, oggTest.sourceChannels, oggTest.HasVocalTrack() ? 1 : 0,
			static_cast<unsigned long long>(oggTest.totalFrames),
			mp4Path.c_str(), mp4Ok ? 1 : 0, fw, fh);
		LauncherApp controls;
		controls.appScreen = LauncherApp::AppScreen::SongSelect;
		LauncherApp::CatalogSong row;
		row.ui.difficulty = 3;
		row.ui.availableDifficulties = { false, false, true, true, true };
		controls.allCatalog.push_back(row);
		controls.RebuildFilteredCatalog(false);
		const auto originalTheme = controls.gameTheme;
		controls.HandleFrontendKey('D');
		const bool rightOk = controls.catalog[0].ui.difficulty == 4 && controls.gameTheme == originalTheme;
		controls.HandleFrontendKey('A');
		const bool leftOk = controls.catalog[0].ui.difficulty == 3 && controls.gameTheme == originalTheme;
		controls.HandleFrontendKey('T');
		controls.CycleTheme(1);
		const bool themeLocked = controls.gameTheme == originalTheme;
		controls.appScreen = LauncherApp::AppScreen::Options;
		controls.optionCursor = 2;
		controls.HandleFrontendKey(VK_RIGHT);
		const bool optionsThemeOk = controls.gameTheme != originalTheme;
		LauncherApp listTest;
		listTest.appScreen = LauncherApp::AppScreen::SongSelect;
		struct SortSample { int id; const char* title; float rating; };
		for (const auto& [id, title, rating] : {
			SortSample{ 30, "Zulu", 8.0f },
			SortSample{ 10, "Alpha", 6.0f }, SortSample{ 20, "Beta", 5.0f } }) {
			LauncherApp::CatalogSong song;
			song.ui.pvId = id;
			song.ui.displayTitle = title;
			song.ui.ratings[2] = rating;
			song.ui.ratings[3] = rating;
			song.ui.availableDifficulties[id == 10 ? 2 : 3] = true;
			listTest.allCatalog.push_back(std::move(song));
		}
		listTest.RebuildFilteredCatalog(false);
		const bool extremeFiltered = listTest.catalog.size() == 2 && listTest.catalog[0].ui.pvId == 20;
		listTest.songCursor = 0;
		listTest.HandleFrontendKey(VK_UP);
		const bool wraps = listTest.songCursor == 1;
		listTest.HandleFrontendKey('T');
		const bool byLevel = listTest.catalog[0].ui.pvId == 20 &&
			listTest.catalog[1].ui.pvId == 30 && listTest.catalog.size() == 2;
		listTest.HandleFrontendKey('T');
		const bool byId = listTest.catalog[0].ui.pvId == 20 && listTest.catalog[1].ui.pvId == 30;
		listTest.HandleFrontendKey('A');
		const bool hardFiltered = listTest.catalog.size() == 1 && listTest.catalog[0].ui.pvId == 10;
		std::printf("Frontend bindings: A/D difficulty=%d theme locked outside settings=%d settings theme=%d\n",
			rightOk && leftOk, themeLocked, optionsThemeOk);
		std::printf("Catalog: extreme=%d level=%d PV=%d wrap=%d hard=%d\n",
			extremeFiltered, byLevel, byId, wraps, hardFiltered);
		return (chartOk && oggOk && oggTest.HasVocalTrack() && mp4Ok && rightOk && leftOk &&
			themeLocked && optionsThemeOk && extremeFiltered && byLevel && byId && wraps && hardFiltered) ? 0 : 1;
	}

	const HINSTANCE hInst = GetModuleHandleW(nullptr);
	WNDCLASSEXW wc {};
	wc.cbSize = sizeof(wc);
	wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
	wc.lpfnWndProc = LauncherWndProc;
	wc.hInstance = hInst;
	wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
	wc.lpszClassName = L"ComfyDivaLauncherWnd";
	RegisterClassExW(&wc);

	RECT rect { 0, 0, 1280, 720 };
	AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
	app.hwnd = CreateWindowExW(
		WS_EX_ACCEPTFILES,
		wc.lpszClassName,
		L"ComfyDiva PC Launcher",
		WS_OVERLAPPEDWINDOW | WS_VISIBLE,
		CW_USEDEFAULT, CW_USEDEFAULT,
		rect.right - rect.left, rect.bottom - rect.top,
		nullptr, nullptr, hInst, &app);
	if (!app.hwnd) return 1;

	app.hdc = GetDC(app.hwnd);
	PIXELFORMATDESCRIPTOR pfd {};
	pfd.nSize = sizeof(pfd);
	pfd.nVersion = 1;
	pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
	pfd.iPixelType = PFD_TYPE_RGBA;
	pfd.cColorBits = 32;
	pfd.cAlphaBits = 8;
	const int pf = ChoosePixelFormat(app.hdc, &pfd);
	SetPixelFormat(app.hdc, pf, &pfd);
	app.glrc = wglCreateContext(app.hdc);
	wglMakeCurrent(app.hdc, app.glrc);

	using PFNWGLSWAPINTERVALEXTPROC = BOOL(WINAPI*)(int);
	if (auto wglSwapInterval = reinterpret_cast<PFNWGLSWAPINTERVALEXTPROC>(wglGetProcAddress("wglSwapIntervalEXT")))
		wglSwapInterval(1);

	app.glBackend = std::make_shared<DesktopGlRender2DBackend>();
	if (!app.glBackend->InitGL())
	{
		MessageBoxW(app.hwnd, L"OpenGL 3.3 initialization failed.", L"ComfyDiva Launcher", MB_ICONERROR);
		return 1;
	}
	app.renderer = std::make_unique<Render::Renderer2D>();
	SetRenderer2DBackend(*app.renderer, app.glBackend);
	app.renderTarget = Render::Renderer2D::CreateRenderTarget();
	app.renderHelper = std::make_unique<Studio::Editor::TargetRenderHelper>();

	if (!WaitTargetRenderHelperLoaded(*app.renderHelper, *app.renderer))
	{
		if (!smokeGuiOnly)
			MessageBoxW(app.hwnd, L"Failed to load TargetRenderHelper dev_rom assets.", L"ComfyDiva Launcher", MB_ICONERROR);
		else
			std::fprintf(stderr, "Failed to load TargetRenderHelper dev_rom assets.\n");
		return 1;
	}

	app.audioEngine.Start(app.buttonAudio);
	app.renderHelper->SetGameTheme(app.gameTheme);
	app.ScanCatalog(initialChart);
	std::printf("Catalog: %zu songs; mounted mod roots=%zu\n", app.catalog.size(), app.modRoots.size());
	if (modSmokeOnly) {
		const auto it = std::find_if(app.catalog.begin(), app.catalog.end(), [](const auto& row) { return !row.ui.artworkRoot.empty(); });
		if (it == app.catalog.end()) { std::fprintf(stderr, "No playable mod songs\n"); return 1; }
		app.songCursor = static_cast<i32>(std::distance(app.catalog.begin(), it));
		if (!app.StartSelectedCatalogSong(true)) return 1;
		std::printf("Mod bundle: %s difficulty=%d ogg=%d video=%d\n", it->ui.displayTitle.c_str(), it->ui.difficulty,
			app.hasSongAudio, app.videoDecoder.IsOpen());
		if (!app.hasSongAudio || !app.videoDecoder.IsOpen()) return 1;
	}
	else if (menuProbe)
	{
		app.appScreen = LauncherApp::AppScreen::SongSelect;
		app.frontendAnimElapsed = 1.0;
		app.UpdateWindowTitle();
	}
	else if (menuStabilityProbe)
	{
		app.appScreen = LauncherApp::AppScreen::MainMenu;
		app.frontendAnimElapsed = app.frontendSelectionElapsed = 1.0;
		app.UpdateWindowTitle();
	}
	else if (smokeGuiOnly)
	{
		const bool chartLoaded = app.LoadChartBundle(initialChart, argSong, argVideo);
		if (!chartLoaded)
			return 1;
	}
	else if (!argChart.empty())
	{
		app.BeginLoadingScreen(nullptr, initialChart, argSong, argVideo);
	}
	else
	{
		app.appScreen = LauncherApp::AppScreen::Title;
		app.UpdateWindowTitle();
	}

	std::printf("ComfyDiva PC Launcher started:\n  dev_rom: %s\n  chart:   %s\n  ogg:     %s\n  mp4:     %s\n",
		app.devRomDir.c_str(),
		app.currentChartPath.c_str(),
		app.currentSongPath.empty() ? "(none)" : app.currentSongPath.c_str(),
		app.currentVideoPath.empty() ? "(none)" : app.currentVideoPath.c_str());
	std::fflush(stdout);

	double prevTime = WallSeconds();
	const double smokeStart = prevTime;
	MSG msg {};
	int smokeFrames = 0;
	double worstRenderMs = 0.0;
	auto captureFrame = [&](const std::string& label) {
		RECT bounds {};
		GetClientRect(app.hwnd, &bounds);
		const int width = bounds.right - bounds.left, height = bounds.bottom - bounds.top;
		if (width <= 0 || height <= 0) return;
		std::vector<u8> pixels(static_cast<size_t>(width) * height * 3);
		glReadBuffer(GL_FRONT);
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
		std::ofstream out(ExeDir() / (label + ".ppm"), std::ios::binary);
		out << "P6\n" << width << " " << height << "\n255\n";
		for (int y = height - 1; y >= 0; --y)
			out.write(reinterpret_cast<const char*>(pixels.data() + static_cast<size_t>(y) * width * 3),
				static_cast<std::streamsize>(width) * 3);
	};
	while (!app.shouldQuit)
	{
		while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
		{
			if (msg.message == WM_QUIT)
			{
				app.shouldQuit = true;
				break;
			}
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
		if (app.shouldQuit) break;

		const double now = WallSeconds();
		const double dt = std::clamp(now - prevTime, 0.0, 0.05);
		prevTime = now;
		if (!smokeGuiOnly)
			app.HandleGamepadFrame(dt);
		if (menuProbe && smokeFrames > 0) {
			if (smokeFrames % 36 == 0) app.HandleFrontendKey(VK_DOWN);
			if (smokeFrames == 144) app.HandleFrontendKey('T');
			if (smokeFrames == 180) app.HandleFrontendKey('D');
		}
		app.StepAndRender(dt);
		if (menuProbe && smokeFrames > 30)
			worstRenderMs = std::max(worstRenderMs, (WallSeconds() - now) * 1000.0);
		if (smokeGuiOnly) {
			++smokeFrames;
			if (longSmoke && smokeFrames % (videoSoak ? 150 : 30) == 0)
				captureFrame(std::string(menuStabilityProbe ? "menu-stability-probe-" : menuProbe ? "menu-nav-probe-" :
					modSmokeOnly ? "mod-video-probe-" : "video-probe-") + std::to_string(smokeFrames));
			if (smokeFrames >= (videoSoak ? 900 : menuProbe || menuStabilityProbe ? 240 : longSmoke ? 180 : 10)) break;
		}
	}
	if (smokeGuiOnly)
	{
		if (longSmoke) captureFrame(menuStabilityProbe ? "menu-stability-probe" :
			menuProbe ? "menu-nav-probe" : modSmokeOnly ? "mod-video-probe" : "video-probe");
		wchar_t wndTitle[256] = {};
		GetWindowTextW(app.hwnd, wndTitle, 256);
		std::printf("Launcher GUI smoke OK: frames=%d videoFrames=%d wall=%.3f maxRender=%.1fms songs=%zu chartTime=%.3f title=%s\n",
			smokeFrames, app.freshVideoFrames, WallSeconds() - smokeStart,
			worstRenderMs, app.catalog.size(), app.chartTime, WideToUtf8(wndTitle).c_str());
		std::fflush(stdout);
	}

	app.videoDecoder.Close();
	app.audioEngine.Stop();
	app.glBackend->DestroyGL();
	wglMakeCurrent(nullptr, nullptr);
	wglDeleteContext(app.glrc);
	ReleaseDC(app.hwnd, app.hdc);
	return 0;
}
