#include "ChartImport.h"
#include "PlayPairs.h"
#include "PlaySession.h"
#include "ButtonAudio.h"
#include "PortableComfyPlatform.h"
#include "PortableSfxEngine.h"
#include "PortableRenderer2D.h"
#include "PortableRenderSession.h"
#include "RecordStore.h"
#include "SettingsStore.h"
#include <thread>
#include <chrono>
#include "ModSongPack.h"
#include "NewClassicsDb.h"
#include "PortablePath.h"
#include "Database/Game/GmPvListDB.h"
#include "IO/File.h"
#include "DesktopGlRender2DBackend.h"
#include "Diva3DPvPlayer.h"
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
#include <future>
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
			candidates.push_back(base / L"assets" / L"dev_rom");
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
			dirs.push_back(base / L"assets" / L"chart");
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
		// e.g. "pv_096_extreme_1" -> "pv_096_extreme", "pv_096"
		std::vector<std::string> prefixes = { stem };
		std::string cur = stem;
		while (true)
		{
			const auto pos = cur.rfind('_');
			if (pos == std::string::npos || pos == 0) break;
			cur = cur.substr(0, pos);
			prefixes.push_back(cur);
			if (cur.rfind("pv_", 0) == 0 && cur.find('_', 3) == std::string::npos)
				break;
		}

		auto dirs = SearchDirs(chartPath.parent_path());
		if (chartPath.has_parent_path())
		{
			const fs::path romDir = chartPath.parent_path().parent_path();
			if (!romDir.empty())
			{
				dirs.push_back(romDir / L"movie");
				dirs.push_back(romDir / L"sound" / L"song");
			}
		}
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
		Comfy::Diva3D::Diva3DPvPlayer pv3dPlayer;
		WinGamepad gamepad;
		std::array<bool, 20> padSlotHeld {};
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
		bool enable3d = true;
		int quality3d = 1;
		int textureQuality = 2; // 0=Low(512), 1=Medium(1024), 2=High(2048), 3=Max(4096)
		int videoScaling = 0;
		int renderHeight = -1; // -1 = Auto (follows 3D quality preset)
		int windowHeight = 720;
		inline static constexpr int heights[] = {0, 540, 720, 900, 1080, 1440, 2160};
		inline static constexpr int renderHeights[] = {-1, 0, 540, 720, 900, 1080, 1440, 2160};

		static bool ValidHeight(int h) {
			return std::find(std::begin(heights), std::end(heights), h) != std::end(heights);
		}

		static bool ValidRenderHeight(int h) {
			return std::find(std::begin(renderHeights), std::end(renderHeights), h) != std::end(renderHeights);
		}

		static int StepHeight(int h, int dir) {
			const int count = int(std::size(heights));
			const int index = int(std::find(std::begin(heights), std::end(heights), h) - std::begin(heights));
			return heights[(index + count + (dir < 0 ? -1 : 1)) % count];
		}

		static int StepRenderHeight(int h, int dir) {
			const int count = int(std::size(renderHeights));
			const auto it = std::find(std::begin(renderHeights), std::end(renderHeights), h);
			const int index = (it == std::end(renderHeights)) ? 0 : int(it - std::begin(renderHeights));
			return renderHeights[(index + count + (dir < 0 ? -1 : 1)) % count];
		}

		WINDOWPLACEMENT savedPlacement {sizeof(WINDOWPLACEMENT)};
        bool borderless=false;
        void SetFullscreen(bool enable) {
            if(!hwnd || borderless==enable) return;
            if(enable) {
                MONITORINFO monitor {sizeof(MONITORINFO)};
                if(!GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&monitor) ||
                   !GetWindowPlacement(hwnd,&savedPlacement)) return;
                const auto& r=monitor.rcMonitor;
                SetWindowLongPtrW(hwnd,GWL_STYLE,(GetWindowLongPtrW(hwnd,GWL_STYLE)&~WS_OVERLAPPEDWINDOW)|WS_POPUP);
                SetWindowPos(hwnd,HWND_TOP,r.left,r.top,r.right-r.left,r.bottom-r.top,SWP_FRAMECHANGED|SWP_NOACTIVATE);
            } else {
                SetWindowLongPtrW(hwnd,GWL_STYLE,(GetWindowLongPtrW(hwnd,GWL_STYLE)&~WS_POPUP)|WS_OVERLAPPEDWINDOW);
                SetWindowPlacement(hwnd,&savedPlacement);
                SetWindowPos(hwnd,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
            }
            borderless=enable;
        }

        void ApplyWindowSize(int dir) {
            if(borderless) { globalSettings.fullscreen=false; SetFullscreen(false); }
			MONITORINFO monitor { sizeof(MONITORINFO) };
			if (!GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) return;
			const RECT work = monitor.rcWork;
			// Skip sizes whose frame would extend beyond this monitor's work area.
			while (windowHeight > 0) {
				RECT box {0, 0, windowHeight * 16 / 9, windowHeight};
				AdjustWindowRectEx(&box, WS_OVERLAPPEDWINDOW, FALSE, WS_EX_ACCEPTFILES);
				const int w = box.right - box.left, h = box.bottom - box.top;
				if (w <= work.right - work.left && h <= work.bottom - work.top) {
					if (IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);
					SetWindowPos(hwnd, nullptr, (work.left + work.right - w) / 2,
						(work.top + work.bottom - h) / 2, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
					return;
				}
				windowHeight = dir ? StepHeight(windowHeight, dir) : 0;
			}
			ShowWindow(hwnd, SW_MAXIMIZE);
		}

		void LoadRendererSettings()
		{
			std::ifstream input(ExeDir() / L"video.cfg");
			int enabled = 1, scaling = 0, q = 1;
			if (input >> enabled >> scaling) {
				enable3d = enabled != 0;
				videoScaling = std::clamp(scaling, 0, 2);
				if (input >> q) quality3d = std::clamp(q, 0, 2);
				int h;
				if (input >> h && ValidRenderHeight(h)) renderHeight = h;
				if (input >> h && ValidHeight(h)) windowHeight = h;
			}
			pv3dPlayer.SetQuality(quality3d, renderHeight);
			pv3dPlayer.SetTextureQuality(textureQuality);
		}

		void ApplyRendererSettings()
		{
			pv3dPlayer.SetQuality(quality3d, renderHeight);
			pv3dPlayer.SetTextureQuality(textureQuality);
			std::ofstream output(ExeDir() / L"video.cfg");
			output << int(enable3d) << ' ' << videoScaling << ' ' << quality3d << ' ' << renderHeight << ' ' << windowHeight << '\n';
		}
		bool autoplay = false;
		bool vocalActive = true;
		bool shouldQuit = false;
		int mousePressId = -1;
		int mouseSlideId = -1;
		bool mouseTouchSwipeActive = false;
		float touchDragLastX = 0.0f;
		bool songDragActive = false;
		bool songDragMoved = false;
		float songDragLastY = 0.0f;
		float songDragAccumY = 0.0f;
		vec2 songDragDownWorld {};
		// Direct drag-and-drop Mod Priority state (Options -> Mod Priority)
		i32 modDragIndex = -1;
		i32 modDragTarget = -1;
		f32 modDragCursorY = 0.0f;
		f32 modDragGrabOffsetY = 0.0f;
		i32 modScrollOffset = 0;
		i32 modSelectedIndex = 0;

		static std::string FriendlyModLabel(const std::string& utf8Root)
		{
			fs::path p = PathFromUtf8(utf8Root);
			std::string leaf = PathToUtf8(p.filename());
			std::string low = leaf;
			for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			if (low == "rom" || low.empty())
			{
				const fs::path parent = p.parent_path();
				const std::string pLeaf = PathToUtf8(parent.filename());
				if (!pLeaf.empty()) return pLeaf;
			}
			return leaf.empty() ? utf8Root : leaf;
		}

		void SaveAndApplyModOrder()
		{
			std::error_code ec;
			fs::create_directories(ExeDir() / L"mods", ec);
			{
				std::ofstream mounts(ExeDir() / L"mods" / L"mounts.txt", std::ios::binary | std::ios::trunc);
				for (const auto& root : modRoots) mounts << root << '\n';
			}
		}

		void MoveModRoot(i32 fromIdx, i32 toIdx)
		{
			const i32 count = static_cast<i32>(modRoots.size());
			if (fromIdx < 0 || fromIdx >= count || toIdx < 0 || toIdx >= count || fromIdx == toIdx)
				return;
			std::string moved = std::move(modRoots[static_cast<size_t>(fromIdx)]);
			modRoots.erase(modRoots.begin() + fromIdx);
			modRoots.insert(modRoots.begin() + toIdx, std::move(moved));
			modSelectedIndex = toIdx;
			SaveAndApplyModOrder();
		}

		enum class AppScreen : u8 { Title, MainMenu, SongSelect, Options, Loading, Playing, Customization, ModuleSelect };
		struct CatalogSong
		{
			struct Variant {
				std::string chart, basePvScript, audio, video;
				i32 notes = 0;
				double duration = 0.0;
			};
			std::string chartPath;
			std::string songPath;
			std::string videoPath;
			SongSelectorEntry ui;
			std::array<Variant, 5> variants;
			// Per-difficulty, per-style variants: [diff 0..4][style 0=Arcade, 1=Console, 2=Mixed]
			std::array<std::array<Variant, 3>, 5> styleVariants;
			std::array<std::array<bool, 3>, 5> styleAvailable {};
			std::array<std::array<f32, 3>, 5> styleRatings {{
				{ -1.0f, -1.0f, -1.0f }, { -1.0f, -1.0f, -1.0f }, { -1.0f, -1.0f, -1.0f },
				{ -1.0f, -1.0f, -1.0f }, { -1.0f, -1.0f, -1.0f }
			}};
			std::map<int, std::string> lyrics, lyricsEnglish;
			std::string titleJapanese, titleEnglish;
			std::string defaultVocalName, defaultVocalNameEnglish;
			std::vector<ModSong::AlternateSong> alternateSongs;
			double previewStart = -1.0;
			double previewDuration = 25.0;
			bool isBaseGamePack = false;
			bool allow3dPv = false;
			int performerCount = 1;
			std::array<std::string, 3> performerChara { "MIK", "", "" };
			std::array<int, 3> performerCostume { 1, 1, 1 };
		};
		AppScreen appScreen = AppScreen::Title;
		AppScreen optionsReturnScreen = AppScreen::MainMenu;
		Studio::Editor::GameTheme gameTheme = Studio::Editor::GameTheme::PS4FutureTone;
		UiLanguage uiLanguage = UiLanguage::English;
		PauseSettings globalSettings {};
		i32 titleCursor = 0;
		i32 mainMenuCursor = 0;
		i32 songCursor = 0;
		i32 optionCursor = OptionMenu::Sound;
		i32 customCursor = 0;
        int customPage = 0, soundCategory = 0, soundCursor = 0;
        std::vector<std::string> SoundChoices(int category) const {
            if (category == 1) return devRomSfx.buttonNames;
            if (category == 2) return devRomSfx.slideNames;
            std::vector<std::string> names;
            for (const auto& n : devRomSfx.chainSlideNames) names.push_back(n[0]);
            return names;
        }
        int& SoundIndex(int category) {
            return category == 1 ? globalSettings.hitSoundIndex : category == 2 ? globalSettings.slideSoundIndex : globalSettings.chainSlideSoundIndex;
        }
        // The ROM tables are sparse. Keep saved IDs independent of visible list positions.
        std::vector<int> soundIds;
        std::vector<std::string> soundRows;
        void BuildSoundRows(int category) {
            soundRows.clear();
            soundIds.clear();
            const auto choices = SoundChoices(category);
            soundCursor = 0;
            for (int id=0; id<int(choices.size()); ++id) {
                if (choices[id].empty()) continue;
                if (id==SoundIndex(category)) soundCursor=int(soundRows.size());
                soundIds.push_back(id);
                soundRows.push_back(id==0 ? "Default ("+choices[id]+")" : choices[id]);
            }
        }
        void PreviewSound(std::string name = {}) {
            audioEngine.TriggerSound({SoundEventType::Preview, ChainSoundSlot::Left, 0, 1.f, 0., name},WallSeconds());
        }
        void OpenSoundList(int category) {
            PreviewSound();
            customCursor = category-1;
            soundCategory = category;
            BuildSoundRows(category);
            SelectSound(soundCursor,false);
        }
        void SelectSound(int index, bool commit = true) {
            if (index<0 || index>=int(soundIds.size())) return;
            soundCursor = index;
            const int id=soundIds[index];
            if (commit) {
                SoundIndex(soundCategory)=id;
                ApplyCustomization();
                SaveSettings();
            }
            PreviewSound(SoundChoices(soundCategory)[id]);
        }
        void MoveSound(int delta) {
            if (!soundRows.empty()) SelectSound(std::clamp(soundCursor+delta,0,int(soundRows.size())-1),false);
        }
        void LoadImportedSounds() {
            for (int category=1; category<=3; ++category) {
                const auto folder = ExeDir() / "assets" / "custom_sfx" / std::to_string(category);
                std::error_code ec;
                std::vector<fs::path> paths;
                for (fs::directory_iterator it(folder,ec), end; !ec && it!=end; it.increment(ec))
                    if (it->path().extension()==L".wav" || it->path().extension()==L".WAV") paths.push_back(it->path());
                std::sort(paths.begin(), paths.end());
                for (const auto& path : paths) RegisterImportedSound(category,path);
            }
        }
        bool RegisterImportedSound(int category, const fs::path& path) {
            const std::string name = "Custom " + PathToUtf8(path.stem());
            std::ifstream in(path,std::ios::binary);
            std::vector<u8> bytes((std::istreambuf_iterator<char>(in)), {});
            if (!audioEngine.LoadCustomWav(buttonAudio,name,bytes)) return false;
            auto choices = SoundChoices(category);
            if (std::find(choices.begin(),choices.end(),name)!=choices.end()) return true;
            if (category==1) devRomSfx.buttonNames.push_back(name);
            else if (category==2) devRomSfx.slideNames.push_back(name);
            else devRomSfx.chainSlideNames.push_back({name,name,name,name});
            return true;
        }
        void ImportSound() {
            PreviewSound();
            wchar_t file[MAX_PATH] = {};
            OPENFILENAMEW ofn {};
            ofn.lStructSize=sizeof(ofn); ofn.hwndOwner=hwnd;
            ofn.lpstrFilter=L"WAV audio (*.wav)\0*.wav\0\0";
            ofn.lpstrFile=file; ofn.nMaxFile=MAX_PATH;
            ofn.Flags=OFN_FILEMUSTEXIST|OFN_PATHMUSTEXIST|OFN_NOCHANGEDIR;
            if (!GetOpenFileNameW(&ofn)) return;
            const auto dir = ExeDir()/"assets"/"custom_sfx"/std::to_string(soundCategory);
            std::error_code ec;
            fs::create_directories(dir,ec);
            const auto dest = dir / (std::to_wstring(std::chrono::system_clock::now().time_since_epoch().count()) + L"_" + fs::path(file).stem().wstring() + L".wav");
            if (!fs::copy_file(file,dest,ec) || !RegisterImportedSound(soundCategory,dest)) {
                if (!ec) fs::remove(dest,ec);
                MessageBoxW(hwnd,L"Unable to import WAV audio.",L"Import SFX",MB_OK|MB_ICONWARNING);
                return;
            }
            BuildSoundRows(soundCategory);
            SelectSound(int(soundRows.size())-1);
        }
		double frontendAnimElapsed = 0.0;
		double frontendSelectionElapsed = 0.0;
		double playStyleElapsed = 1.0;
        int motionPage = -1, motionGroup = -1;
        float modulePosition = 0, revealTime = 0;
        std::array<float,14> customFocus {};
        std::array<float,3> fxFocus {};

        void UpdateMenuMotion(double dt)
        {
            // Exponential easing keeps the current position when the target changes mid-scroll.
            const float follow = float(1.0 - std::exp(-22.0 * dt));
            if (appScreen == AppScreen::ModuleSelect) {
                const int group = moduleCharaFilter + 8 * modulePerformerSlot;
                if (group != motionGroup || std::abs(modulePosition-moduleCursor)>6)
                    modulePosition = float(moduleCursor);
                motionGroup = group;
                modulePosition += (moduleCursor-modulePosition)*follow;
            } else motionGroup = -1;
            if (appScreen != AppScreen::Customization) { motionPage=-1; return; }
            const int page = (soundCategory ? soundCursor/7*1000 : 0) + customPage*100 + soundCategory*10 + (customPage==2 && customCursor>=6);
            if (motionPage != page) {
                motionPage = page;
                revealTime = 0;
                customFocus.fill(0);
            }
            revealTime = std::min(1.f,revealTime+float(dt)/.21f);
            const int focus = soundCategory ? soundCursor%7 : customCursor;
            for(int n=0;n<14;n++) customFocus[n] += ((focus==n?1.f:0.f)-customFocus[n])*follow;
            for(int n=0;n<3;n++) fxFocus[n] += ((customPage==1 && customCursor==n?1.f:0.f)-fxFocus[n])*follow;
        }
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
		bool modifiersOpen = false;
		f32 modifiersOpenAnim = 0.0f;
		GameModifiers modifiers {};
		std::vector<CatalogSong> allCatalog;
		std::vector<CatalogSong> catalog;
		std::shared_ptr<SongAudioBuffer> menuBgmBuffer;
		std::shared_ptr<SongAudioBuffer> resultBgmBuffer;
		std::shared_ptr<SongAudioBuffer> resultFailBgmBuffer;
		std::shared_ptr<SongAudioBuffer> currentSongBuffer;
		bool menuBgmActive = false;
		bool resultBgmActive = false;
		std::string activePreviewPath;
		std::string pendingPreviewPath;
		double pendingPreviewStart = -1.0;
		double pendingPreviewDuration = 25.0;
		std::future<std::shared_ptr<SongAudioBuffer>> previewLoadFuture;
		std::string previewLoadingPath;
		std::vector<std::pair<std::string, std::shared_ptr<SongAudioBuffer>>> previewCache;
		std::vector<std::string> modRoots;
		i32 selectedDifficulty = 3;
		i32 sortMode = 0; // Name, selected difficulty level, PV ID.
		i32 alphabetGroup = 0; // 0=ALL, 1..10=A-B..1-9, 11=FAV
		i32 alternateIndex = 0;
		i32 alternatePvId = -1;
		std::string alternateRoot;
		RecordStore recordStore { "records.tsv" };
		FavoriteStore favoriteStore { "favorites.txt" };
		SettingsStore settingsStore { "settings.cfg" };
		SongModuleStore songModuleStore { "song_modules.tsv" };
		std::vector<ModuleUiEntry> moduleCatalog;
		std::vector<i32> filteredModuleIndices;
		i32 moduleCharaFilter = 0;
		i32 modulePerformerSlot = 0;
		i32 moduleCursor = 0;
		i32 modulePerformerCount = 1;
		std::string moduleSongTitle;
		std::array<ModuleUiSlot, 6> selectedModules {};
		std::array<ModuleUiSlot, 6> recommendedModules {};
		std::array<bool, 6> moduleCustomFlags {};
		std::vector<std::string> moduleRomRoots;
		double lastFrameWall = 0.0;
		bool resultRecorded = false;

		void SaveSettings() const
		{
			PersistedSettings ps {};
			ps.language = uiLanguage;
			ps.theme = gameTheme;
			ps.pause = globalSettings;
			ps.pause.language = uiLanguage;
			ps.autoplay = autoplay;
			ps.noFail = modifiers.noFail;
			ps.textureQuality = textureQuality;
			settingsStore.Save(ps);
		}

		void LoadSavedSettings()
		{
			PersistedSettings ps {};
			ps.language = uiLanguage;
			ps.theme = gameTheme;
			ps.pause = globalSettings;
			ps.autoplay = autoplay;
			ps.noFail = modifiers.noFail;
			ps.textureQuality = textureQuality;
			if (!settingsStore.Load(ps))
				return;
			globalSettings = ps.pause;
			modifiers.tapMode = globalSettings.tapMode;
			modifiers.noFail = ps.noFail;
			autoplay = ps.autoplay;
			gameTheme = ps.theme;
			textureQuality = std::clamp(ps.textureQuality, 0, 3);
			pv3dPlayer.SetTextureQuality(textureQuality);
			if (renderHelper)
				renderHelper->SetGameTheme(gameTheme);
			SyncGlobalVolumes();
			ApplyCustomization();
		}

		// Sub-frame Click Between Frames (CBF) timestamp: reads live QPC-interpolated
		// audio clock minus Windows message arrival age so inputs between frames are
		// judged at their true arrival time rather than quantized to 60Hz video frames.
		double LiveInputChartTime(DWORD msgTime = 0) const
		{
			if (!transportPlaying) return chartTime;
			double ageSec = 0.0;
			if (msgTime != 0)
			{
				const DWORD nowMs = GetTickCount();
				const DWORD diffMs = nowMs - msgTime;
				if (diffMs < 50u)
					ageSec = std::clamp(static_cast<double>(diffMs) * 0.001, 0.0, 0.025);
			}
			const double timingSec = EffectiveTimingOffsetSeconds();
			if (hasSongAudio && songStarted)
				return audioEngine.GetSongSeconds() - songOffset + timingSec - ageSec;
			const double dtSinceFrame = (lastFrameWall > 0.0) ? std::clamp(WallSeconds() - lastFrameWall, 0.0, 0.05) : 0.0;
			return chartTime + dtSinceFrame - ageSec;
		}

		std::array<bool, 3> ComputeAvailablePlayStyles(int diff) const
		{
			std::array<bool, 3> avail { false, false, false };
			for (const auto& row : allCatalog)
			{
				for (int st = 0; st < 3; ++st)
				{
					if (diff >= 0 && diff < 5)
					{
						if (row.styleAvailable[diff][st])
							avail[st] = true;
					}
					else
					{
						for (int d = 0; d < 5; ++d)
							if (row.styleAvailable[d][st])
								avail[st] = true;
					}
				}
			}
			return avail;
		}

		void RebuildFilteredCatalog(bool keepCurrentPv = true)
		{
			const int currentId = (!keepCurrentPv || catalog.empty() || songCursor < 0 ||
				songCursor >= static_cast<i32>(catalog.size())) ? -1 : catalog[songCursor].ui.pvId;
			const std::string currentRoot = (currentId >= 0) ? catalog[songCursor].ui.artworkRoot : std::string();
			int activeStyle = std::clamp(static_cast<int>(globalSettings.playStyle), 0, 2);
			// Never stay on a style (e.g. Mixed) that has zero charts for the active difficulty.
			const auto diffAvail = ComputeAvailablePlayStyles(selectedDifficulty);
			if (!allCatalog.empty() && !diffAvail[activeStyle])
			{
				for (int cand : { 0, 1, 2 })
				{
					if (diffAvail[cand])
					{
						activeStyle = cand;
						globalSettings.playStyle = static_cast<PlayStyleMode>(cand);
						break;
					}
				}
			}
			catalog.clear();
			for (const auto& row : allCatalog)
			{
				if (!row.styleAvailable[selectedDifficulty][activeStyle])
					continue;
				const bool isFav = favoriteStore.Contains(row.ui.pvId, row.ui.artworkRoot);
				if (sortMode == 0 && alphabetGroup == 11 && !isFav)
					continue;
				if (sortMode == 0 && alphabetGroup >= 1 && alphabetGroup <= 10 &&
					AlphabetGroupForTitle(row.ui.displayTitle) != alphabetGroup)
					continue;
				CatalogSong copy = row;
				for (int d = 0; d < 5; ++d)
				{
					copy.variants[d] = row.styleVariants[d][activeStyle];
					copy.ui.availableDifficulties[d] = row.styleAvailable[d][activeStyle];
					copy.ui.ratings[d] = row.styleRatings[d][activeStyle];
				}
				copy.ui.isFavorite = isFav;
				if (const auto* rec = recordStore.Find(copy.ui.pvId, selectedDifficulty, copy.ui.artworkRoot))
				{
					copy.ui.hasRecord = true;
					copy.ui.bestScore = rec->bestScore;
					copy.ui.bestPercent = rec->bestPercent;
					copy.ui.clearRank = rec->clearRank;
				}
				catalog.push_back(std::move(copy));
			}
			ApplyCatalogDifficulty();
			SortCatalog();
			if (currentId >= 0)
			{
				auto found = std::find_if(catalog.begin(), catalog.end(),
					[&](const CatalogSong& row) { return row.ui.pvId == currentId && row.ui.artworkRoot == currentRoot; });
				if (found == catalog.end())
					found = std::find_if(catalog.begin(), catalog.end(),
						[&](const CatalogSong& row) { return row.ui.pvId == currentId; });
				songCursor = found == catalog.end() ? 0 : static_cast<i32>(std::distance(catalog.begin(), found));
			}
			else
			{
				songCursor = 0;
			}
			SyncCurrentSongModules();
		}

		void CyclePlayStyle(int dir = 1)
		{
			// Match New Classics pv_sel.h: only cycle across styles that actually have charts
			// for the current difficulty (Mixed is never enabled if there are no Mixed charts!).
			const auto avail = ComputeAvailablePlayStyles(selectedDifficulty);
			const int availCount = (avail[0] ? 1 : 0) + (avail[1] ? 1 : 0) + (avail[2] ? 1 : 0);
			if (availCount <= 1)
				return;
			const int cur = std::clamp(static_cast<int>(globalSettings.playStyle), 0, 2);
			int next = cur;
			for (int step = 1; step <= 3; ++step)
			{
				const int cand = (cur + (dir < 0 ? (3 - step) : step)) % 3;
				if (avail[cand])
				{
					next = cand;
					break;
				}
			}
			if (next == cur)
				return;
			globalSettings.playStyle = static_cast<PlayStyleMode>(next);
			playStyleElapsed = 0.0;
			RebuildFilteredCatalog(true);
			SaveSettings();
			frontendAnimElapsed = 0.0;
			frontendSelectionElapsed = 0.0;
			frontendSelectionDirection = 0;
			TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
		}

		std::vector<std::string> CollectModuleRomRoots(const std::string& songRoot) const
		{
			std::vector<std::string> roots;
			auto addUnique = [&](const std::string& r) {
				if (!r.empty() && std::find(roots.begin(), roots.end(), r) == roots.end())
					roots.push_back(r);
			};
			addUnique(songRoot);
			for (const auto& r : modRoots) addUnique(r);
			return roots;
		}

		void RebuildFilteredModules()
		{
			filteredModuleIndices.clear();
			static constexpr const char* kCharaCodes[8] = { "", "MIK", "RIN", "LEN", "LUK", "KAI", "MEI", "EXTRA" };
			const int flt = std::clamp(moduleCharaFilter, 0, 7);
			for (i32 i = 0; i < static_cast<i32>(moduleCatalog.size()); ++i)
			{
				const auto& ch = moduleCatalog[i].chara;
				bool ok = (flt == 0);
				if (flt >= 1 && flt <= 6) ok = (ch == kCharaCodes[flt]);
				else if (flt == 7) ok = (ch != "MIK" && ch != "RIN" && ch != "LEN" && ch != "LUK" && ch != "KAI" && ch != "MEI");
				if (ok) filteredModuleIndices.push_back(i);
			}
			const int total = 1 + static_cast<int>(filteredModuleIndices.size());
			moduleCursor = std::clamp(moduleCursor, 0, std::max(0, total - 1));
		}

		void EnsureModuleCatalogLoaded()
		{
			if (!moduleCatalog.empty()) return;
			const std::string curRoot = (songCursor >= 0 && songCursor < static_cast<i32>(catalog.size()))
				? catalog[songCursor].ui.artworkRoot : std::string();
			const auto roots = CollectModuleRomRoots(curRoot);
			moduleRomRoots = roots;
			const auto loaded = Comfy::Diva3D::Diva3DPvPlayer::LoadModuleCatalog(roots);
			moduleCatalog.clear();
			moduleCatalog.reserve(loaded.size());
			for (const auto& m : loaded)
				moduleCatalog.push_back({ m.id, m.cosId, m.chara, m.name });
			RebuildFilteredModules();
		}

		ModuleUiSlot ResolveRecommendedSlot(const std::string& rawChara, int cosId) const
		{
			ModuleUiSlot out {};
			out.chara = rawChara.empty() ? "MIK" : rawChara;
			out.cosId = std::max(1, cosId);
			for (const auto& m : moduleCatalog)
				if (m.chara == out.chara && m.cosId == out.cosId)
				{ out.moduleId = m.id; out.name = m.name; return out; }
			for (const auto& m : moduleCatalog)
				if (m.chara == out.chara && m.cosId == 1)
				{ out.moduleId = m.id; out.name = m.name; return out; }
			out.name = out.chara + " Recommended";
			return out;
		}

		void SyncCurrentSongModules()
		{
			EnsureModuleCatalogLoaded();
			selectedModules = {};
			recommendedModules = {};
			moduleCustomFlags = {};
			modulePerformerCount = 1;
			const CatalogSong* song = (songCursor >= 0 && songCursor < static_cast<i32>(catalog.size()))
				? &catalog[songCursor] : nullptr;
			moduleSongTitle = song ? song->ui.displayTitle : std::string();
			if (!song) return;
			modulePerformerCount = std::clamp(song->performerCount, 1, 3);
			const auto* saved = songModuleStore.Find(song->ui.pvId, song->ui.artworkRoot);
			for (int s = 0; s < modulePerformerCount; ++s)
			{
				recommendedModules[s] = ResolveRecommendedSlot(song->performerChara[s], song->performerCostume[s]);
				if (saved && (*saved)[s].cosId > 0 && !(*saved)[s].chara.empty())
				{
					const auto& ov = (*saved)[s];
					selectedModules[s] = { ov.chara, ov.cosId, ov.moduleId, ov.name };
					moduleCustomFlags[s] = true;
				}
				else
				{
					selectedModules[s] = recommendedModules[s];
					moduleCustomFlags[s] = false;
				}
			}
			if (modulePerformerSlot >= modulePerformerCount)
				modulePerformerSlot = 0;
		}

		void SyncModuleCursorToSlot()
		{
			const int slot = std::clamp(modulePerformerSlot, 0, std::max(0, modulePerformerCount - 1));
			if (!moduleCustomFlags[slot]) { moduleCursor = 0; return; }
			const auto& eq = selectedModules[slot];
			for (size_t i = 0; i < filteredModuleIndices.size(); ++i)
			{
				const auto& m = moduleCatalog[filteredModuleIndices[i]];
				if (m.chara == eq.chara && m.cosId == eq.cosId) { moduleCursor = static_cast<i32>(i + 1); return; }
			}
			moduleCursor = 0;
		}

		void EquipHighlightedModule()
		{
			const int slot = std::clamp(modulePerformerSlot, 0, 2);
			const CatalogSong* song = (songCursor >= 0 && songCursor < static_cast<i32>(catalog.size()))
				? &catalog[songCursor] : nullptr;
			if (moduleCursor <= 0 || (moduleCursor - 1) >= static_cast<int>(filteredModuleIndices.size()))
			{
				selectedModules[slot] = recommendedModules[slot];
				moduleCustomFlags[slot] = false;
				if (song) songModuleStore.SetSlot(song->ui.pvId, song->ui.artworkRoot, slot, {});
			}
			else
			{
				const auto& m = moduleCatalog[filteredModuleIndices[moduleCursor - 1]];
				selectedModules[slot] = { m.chara, m.cosId, m.id, m.name };
				moduleCustomFlags[slot] = true;
				if (song) songModuleStore.SetSlot(song->ui.pvId, song->ui.artworkRoot, slot, { m.chara, m.cosId, m.id, m.name });
			}
		}

		void OpenModuleSelect()
		{
			if (catalog.empty()) return;
			SyncCurrentSongModules();
			const std::string& ch = selectedModules[std::clamp(modulePerformerSlot, 0, 2)].chara;
			moduleCharaFilter = (ch == "MIK") ? 1 : (ch == "RIN") ? 2 : (ch == "LEN") ? 3
				: (ch == "LUK") ? 4 : (ch == "KAI") ? 5 : (ch == "MEI") ? 6 : 0;
			RebuildFilteredModules();
			SyncModuleCursorToSlot();
			TriggerUiSfx("se_ft_sys_enter_01");
			EnterScreen(AppScreen::ModuleSelect);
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
				if (item.videoPath.empty()) item.videoPath = FindMatchingMedia(canonical, ".usm", {});
				if (item.videoPath.empty()) item.videoPath = FindMatchingMedia(canonical, ".wmv", {});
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
				int detectedStyle = 0;
				if (LoadFile(canonical, ch, err) && ImportChart(ch, imp, err))
				{
					detectedStyle = std::clamp(static_cast<int>(DetectChartStyle(ch)), 0, 2);
					item.ui.noteCount = static_cast<i32>(imp.playable.size());
					item.ui.durationSeconds = imp.duration > TimeSpan::Zero()
						? imp.duration.TotalSeconds()
						: (imp.playable.empty() ? 0.0 : imp.playable.back().hitSeconds);
				}
				const auto dd = std::clamp(item.ui.difficulty, 0, 4);
				item.styleVariants[dd][detectedStyle] = { item.chartPath, {}, item.songPath, item.videoPath, item.ui.noteCount, item.ui.durationSeconds };
				item.styleAvailable[dd][detectedStyle] = true;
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
				found->variants[d] = { item.chartPath, {}, item.songPath, item.videoPath, item.ui.noteCount, item.ui.durationSeconds };
				found->ui.availableDifficulties[d] = true;
				for (int st = 0; st < 3; ++st)
				{
					if (item.styleAvailable[d][st])
					{
						found->styleVariants[d][st] = item.styleVariants[d][st];
						found->styleAvailable[d][st] = true;
					}
				}
			}
			catalog = std::move(grouped);
			if (modRoots.size()==1 && fs::is_regular_file(PathFromUtf8(modRoots.front()) / "stage_data.bin",ec)) catalog.clear();
			auto sameFileOrPath = [&](const std::string& a, const std::string& b) -> bool {
				if (a.empty() || b.empty()) return false;
				if (a == b) return true;
				std::error_code eqEc;
				const auto pa = PathFromUtf8(a), pb = PathFromUtf8(b);
				if (fs::equivalent(pa, pb, eqEc) && !eqEc) return true;
				return false;
			};
			auto applyMetadataPatch = [&](CatalogSong& row, const ModSong& patch) {
				if (!patch.title.empty()) row.titleJapanese = patch.title;
				if (!patch.titleEnglish.empty()) row.titleEnglish = patch.titleEnglish;
				if (!patch.defaultVocalName.empty()) row.defaultVocalName = patch.defaultVocalName;
				if (!patch.defaultVocalNameEnglish.empty()) row.defaultVocalNameEnglish = patch.defaultVocalNameEnglish;
				if (patch.previewStart >= 0.0) row.previewStart = patch.previewStart;
				if (!patch.lyrics.empty()) row.lyrics = patch.lyrics;
				if (!patch.lyricsEnglish.empty()) row.lyricsEnglish = patch.lyricsEnglish;
				row.ui.displayTitle = uiLanguage == UiLanguage::English && !row.titleEnglish.empty()
					? row.titleEnglish : row.titleJapanese;
			};
			std::vector<ModSong> metadataPatches;
			// Mount song packs without erasing conflicting PV IDs across different packs:
			// official rom_steam songs and third-party mod songs that reuse the same PV ID both remain playable,
			// with isolated artworkRoot, records, favorites, and 3D PV eligibility!
			for (const auto& root : modRoots) {
				std::vector<ModSong> songs;
				std::string error;
				if (!LoadModSongPack(root, songs, error)) {
					std::fprintf(stderr, "Mod pack %s: %s\n", root.c_str(), error.c_str());
					continue;
				}
				for (const auto& song : songs) {
					bool hasAnyChartFile = false;
					for (int d = 0; d < 5; ++d) {
						if (song.charts[d].enabled && fs::is_regular_file(PathFromUtf8(song.charts[d].path), ec)) {
							hasAnyChartFile = true;
							break;
						}
					}
					if (!hasAnyChartFile) {
						metadataPatches.push_back(song);
						continue;
					}
					const std::string packRoot = !song.romRoot.empty() ? song.romRoot : root;
					// If this song points to the exact same chart file as an already-loaded song with the same PV ID
					// (e.g. a full copied pv_db.txt translation patch mod), merge metadata in-place without replacing
					// the base pack's artworkRoot or isBaseGamePack flag!
					bool mergedIntoExisting = false;
					for (auto& row : catalog) {
						if (row.ui.pvId != song.id) continue;
						if (sameFileOrPath(row.ui.artworkRoot, packRoot)) continue;
						for (int d = 0; d < 5; ++d) {
							if (song.charts[d].enabled && row.ui.availableDifficulties[d] &&
								sameFileOrPath(row.variants[d].chart, song.charts[d].path)) {
								applyMetadataPatch(row, song);
								mergedIntoExisting = true;
								break;
							}
						}
					}
					if (mergedIntoExisting)
						continue;
					catalog.erase(std::remove_if(catalog.begin(), catalog.end(),
						[&](const auto& row) {
							if (row.ui.pvId != song.id) return false;
							if (sameFileOrPath(row.ui.artworkRoot, packRoot)) return true;
							// Replace loose default single-file charts only when official base pack supplies the same PV
							if (song.isBaseGamePack && row.ui.artworkRoot.empty()) return true;
							return false;
						}), catalog.end());
					CatalogSong item;
					item.ui.pvId = song.id;
					item.ui.artworkRoot = packRoot;
					item.isBaseGamePack = song.isBaseGamePack;
					// Official rom_steam songs can use shared 3D PV assets across Mega Mix+ layers;
					// third-party mod songs with movie_pv_type=ONLY always play their 2D movie, and
					// mod songs with a 2D movie only use 3D PV if their own pack provides auth_3d/CAMPV<id>.farc!
					const bool hasOwnMovie = !song.movie.empty() && fs::is_regular_file(PathFromUtf8(song.movie), ec);
					item.allow3dPv = !song.movieOnly && pv3dPlayer.Has3DPv(song.id, packRoot, !song.isBaseGamePack && hasOwnMovie, !hasOwnMovie);
					item.titleJapanese = song.title;
					item.titleEnglish = song.titleEnglish;
					item.defaultVocalName = song.defaultVocalName;
					item.defaultVocalNameEnglish = song.defaultVocalNameEnglish;
					for (const auto& alt : song.alternateSongs) {
						if (!alt.audio.empty() && fs::is_regular_file(PathFromUtf8(alt.audio), ec))
							item.alternateSongs.push_back(alt);
					}
					item.previewStart = song.previewStart;
					item.previewDuration = song.previewDuration;
					item.ui.displayTitle = uiLanguage == UiLanguage::English && !song.titleEnglish.empty() ? song.titleEnglish : song.title;
					item.lyrics = song.lyrics;
					item.lyricsEnglish = song.lyricsEnglish;
					item.performerCount = std::clamp(song.performerCount, 1, 3);
					item.performerChara = song.performerChara;
					item.performerCostume = song.performerCostume;
					for (int d = 0; d < 5; ++d) {
						const auto& chart = song.charts[d];
						if (!chart.enabled || !fs::is_regular_file(PathFromUtf8(chart.path), ec)) continue;
						Chart ch;
						ImportedGameChart imported;
						if (!LoadFile(chart.path, ch, error) || !ImportChart(ch, imported, error)) {
							std::fprintf(stderr, "Mod PV %d difficulty %d: %s\n", song.id, d, error.c_str());
							continue;
						}
						const int st = std::clamp(static_cast<int>(DetectChartStyle(ch)), 0, 2);
						auto& variant = item.variants[d];
						variant.chart = chart.path;
						variant.audio = fs::is_regular_file(PathFromUtf8(song.audio), ec) ? song.audio : std::string();
						variant.video = fs::is_regular_file(PathFromUtf8(song.movie), ec) ? song.movie : std::string();
						variant.notes = static_cast<i32>(imported.playable.size());
						variant.duration = imported.duration.TotalSeconds();
						item.ui.ratings[d] = chart.rating;
						item.ui.availableDifficulties[d] = true;
						item.styleVariants[d][st] = variant;
						item.styleAvailable[d][st] = true;
						item.styleRatings[d][st] = chart.rating;
					}
					if (std::any_of(item.ui.availableDifficulties.begin(), item.ui.availableDifficulties.end(), [](bool a) { return a; }))
						catalog.push_back(std::move(item));
				}
			}
			// Apply metadata-only pv_db patch mods (e.g. English title/lyrics patches dropped into mods/)
			// onto all matching songs in catalog, regardless of mod folder order.
			PrioritizeEnglishTitles(metadataPatches);
			for (const auto& patch : metadataPatches) {
				for (auto& row : catalog) {
					if (row.ui.pvId == patch.id)
						applyMetadataPatch(row, patch);
				}
			}
			// Overlay New Classics nc_db.toml charts (ARCADE / CONSOLE / MIXED) from all mounted mod roots
			{
				const auto ncDb = LoadNewClassicsDb(modRoots);
				if (!ncDb.empty())
				{
					for (auto& row : catalog)
					{
						const auto it = ncDb.find(row.ui.pvId);
						if (it == ncDb.end()) continue;
						const auto& nc = it->second;
						std::string fallbackBase, fallbackAudio, fallbackVideo;
						for (int fd : { 3, 2, 4, 1, 0 })
						{
							if (row.ui.availableDifficulties[fd] && !row.variants[fd].chart.empty())
							{
								fallbackBase = row.variants[fd].chart;
								fallbackAudio = row.variants[fd].audio;
								fallbackVideo = row.variants[fd].video;
								break;
							}
						}
						for (int d = 0; d < 5; ++d)
						{
							const std::string baseScript = (row.ui.availableDifficulties[d] && !row.variants[d].chart.empty())
								? row.variants[d].chart : fallbackBase;
							const std::string baseAudio = (row.ui.availableDifficulties[d] && !row.variants[d].audio.empty())
								? row.variants[d].audio : fallbackAudio;
							const std::string baseVideo = (row.ui.availableDifficulties[d] && !row.variants[d].video.empty())
								? row.variants[d].video : fallbackVideo;
							for (int st = 0; st < 3; ++st)
							{
								const auto& entry = nc.charts[d][st];
								if (!entry.enabled) continue;
								if (!entry.scriptPath.empty())
								{
									Chart ch;
									ImportedGameChart imp;
									std::string err;
									if (!LoadFile(entry.scriptPath, ch, err))
									{
										std::fprintf(stderr, "NC PV %d diff %d style %d: %s\n", row.ui.pvId, d, st, err.c_str());
										continue;
									}
									if (!baseScript.empty() && baseScript != entry.scriptPath)
									{
										Chart baseCh;
										std::string baseErr;
										if (LoadFile(baseScript, baseCh, baseErr))
											MergeBaseTimingIntoNcChart(ch, baseCh);
									}
									if (!ImportChart(ch, imp, err))
									{
										std::fprintf(stderr, "NC import PV %d diff %d style %d: %s\n", row.ui.pvId, d, st, err.c_str());
										continue;
									}
									CatalogSong::Variant v {};
									v.chart = entry.scriptPath;
									v.basePvScript = baseScript;
									v.audio = baseAudio;
									v.video = baseVideo;
									v.notes = static_cast<i32>(imp.playable.size());
									v.duration = imp.duration.TotalSeconds();
									row.styleVariants[d][st] = std::move(v);
									row.styleAvailable[d][st] = true;
									row.styleRatings[d][st] = entry.rating >= 0.0f ? entry.rating : row.ui.ratings[d];
								}
								else if (row.ui.availableDifficulties[d] && !row.variants[d].chart.empty())
								{
									row.styleVariants[d][st] = row.variants[d];
									row.styleAvailable[d][st] = true;
									row.styleRatings[d][st] = entry.rating >= 0.0f ? entry.rating : row.ui.ratings[d];
								}
							}
						}
					}
				}
			}
			allCatalog = std::move(catalog);
			const int activeStyle = std::clamp(static_cast<int>(globalSettings.playStyle), 0, 2);
			if (!allCatalog.empty() && std::none_of(allCatalog.begin(), allCatalog.end(),
				[&](const CatalogSong& row) { return row.styleAvailable[selectedDifficulty][activeStyle]; }))
			{
				for (int fallback : { 3, 2, 4, 1, 0 })
				{
					if (std::any_of(allCatalog.begin(), allCatalog.end(),
						[&](const CatalogSong& row) { return row.styleAvailable[fallback][activeStyle]; }))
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
				row.ui.hasMp4 = !v.video.empty() || row.allow3dPv;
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

		const CatalogSong* CurrentSong() const
		{
			if (songCursor < 0 || songCursor >= static_cast<i32>(catalog.size())) return nullptr;
			return &catalog[songCursor];
		}

		void SyncAlternateForCurrentSong()
		{
			const auto* cur = CurrentSong();
			if (!cur) { alternateIndex = 0; alternatePvId = -1; alternateRoot.clear(); return; }
			if (alternatePvId != cur->ui.pvId || alternateRoot != cur->ui.artworkRoot)
			{
				alternatePvId = cur->ui.pvId;
				alternateRoot = cur->ui.artworkRoot;
				alternateIndex = 0;
			}
			const int total = static_cast<int>(cur->alternateSongs.size()) + 1;
			alternateIndex = ((alternateIndex % total) + total) % total;
		}

		void CycleAlternateSong(int dir)
		{
			SyncAlternateForCurrentSong();
			const auto* cur = CurrentSong();
			if (!cur || cur->alternateSongs.empty()) return;
			const int total = static_cast<int>(cur->alternateSongs.size()) + 1;
			alternateIndex = ((alternateIndex + (dir < 0 ? -1 : 1)) % total + total) % total;
			TriggerUiSfx("se_ft_music_selector_select_01");
		}

		std::string ActiveSongAudioPath(const CatalogSong& row) const
		{
			if (alternatePvId == row.ui.pvId && alternateRoot == row.ui.artworkRoot &&
				alternateIndex > 0 && alternateIndex <= static_cast<i32>(row.alternateSongs.size()))
				return row.alternateSongs[alternateIndex - 1].audio;
			return row.songPath;
		}

		std::string ActiveAlternateLabel() const
		{
			const auto* cur = CurrentSong();
			if (!cur || cur->alternateSongs.empty()) return {};
			const int idx = (alternatePvId == cur->ui.pvId && alternateRoot == cur->ui.artworkRoot)
				? std::clamp<int>(alternateIndex, 0, static_cast<int>(cur->alternateSongs.size()))
				: 0;
			const bool useEn = (uiLanguage != UiLanguage::Japanese);
			if (idx == 0)
			{
				const std::string& v = useEn && !cur->defaultVocalNameEnglish.empty()
					? cur->defaultVocalNameEnglish : cur->defaultVocalName;
				return v.empty() ? "Original" : v;
			}
			const auto& alt = cur->alternateSongs[idx - 1];
			const std::string& v = useEn && !alt.vocalNameEnglish.empty() ? alt.vocalNameEnglish : alt.vocalName;
			if (!v.empty()) return v;
			const std::string& n = useEn && !alt.nameEnglish.empty() ? alt.nameEnglish : alt.name;
			return n.empty() ? ("Cover " + std::to_string(idx)) : n;
		}

		RenderFrontendData FrontendData() const
		{
			RenderFrontendData data;
			switch (appScreen) {
			case AppScreen::MainMenu: data.mode = FrontendMode::MainMenu; break;
			case AppScreen::SongSelect: data.mode = FrontendMode::SongSelect; break;
			case AppScreen::Options: data.mode = FrontendMode::Options; break;
			case AppScreen::Customization: data.mode = FrontendMode::Customization; break;
			case AppScreen::ModuleSelect: data.mode = FrontendMode::ModuleSelect; break;
			case AppScreen::Loading: data.mode = FrontendMode::Loading; break;
			default: data.mode = FrontendMode::Title; break;
			}
			data.theme = gameTheme;
			data.language = uiLanguage;
			data.mainMenuCursor = mainMenuCursor;
			data.songCursor = songCursor;
			data.selectedDifficulty = selectedDifficulty;
			data.sortMode = sortMode;
			data.alphabetGroup = alphabetGroup;
			data.showAlphabetTabs = true;
			data.selectedFavorite = (songCursor >= 0 && songCursor < static_cast<i32>(catalog.size())) && catalog[songCursor].ui.isFavorite;
			data.alternateSongLabel = ActiveAlternateLabel();
			data.optionCursor = optionCursor;
			data.customCursor = customCursor;
            data.customPage = customPage;
            data.canImportSound = true;
            data.customReveal = 1.f-(1.f-revealTime)*(1.f-revealTime)*(1.f-revealTime);
            std::copy(customFocus.begin(),customFocus.end(),data.customFocus);
            std::copy(fxFocus.begin(),fxFocus.end(),data.fxFocus);
            if (appScreen==AppScreen::ModuleSelect && motionGroup==moduleCharaFilter+8*modulePerformerSlot)
                data.moduleOffset=moduleCursor-modulePosition;
            data.soundCategory = soundCategory;
            data.soundCursor = soundCursor;
            if (soundCategory) {
                data.soundChoices = soundRows;
            }
			if (!devRomSfx.buttonNames.empty()) {
				const size_t bi = std::clamp<size_t>(static_cast<size_t>(globalSettings.hitSoundIndex), 0, devRomSfx.buttonNames.size() - 1);
				data.hitSoundLabel = devRomSfx.buttonNames[bi];
			}
			if (!devRomSfx.slideNames.empty()) {
				const size_t si = std::clamp<size_t>(static_cast<size_t>(globalSettings.slideSoundIndex), 0, devRomSfx.slideNames.size() - 1);
				data.slideSoundLabel = devRomSfx.slideNames[si];
			}
			if (!devRomSfx.chainSlideNames.empty()) {
				const size_t ci = std::clamp<size_t>(static_cast<size_t>(globalSettings.chainSlideSoundIndex), 0, devRomSfx.chainSlideNames.size() - 1);
				data.chainSlideSoundLabel = devRomSfx.chainSlideNames[ci][0];
			}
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
            data.rendererOptions = true;
            data.enable3d = enable3d;
            data.quality3d = quality3d;
            data.textureQuality = textureQuality;
            data.renderHeight = renderHeight;
            data.windowHeight = windowHeight;
            data.videoScaling = videoScaling;
            for (const auto& root : modRoots) data.mountLabels.push_back(FriendlyModLabel(root));
            data.modDragIndex = modDragIndex;
            data.modDragTarget = modDragTarget;
            data.modDragCursorY = modDragCursorY;
            data.modDragGrabOffsetY = modDragGrabOffsetY;
            data.modScrollOffset = modScrollOffset;
            data.modSelectedIndex = modSelectedIndex;
			data.animElapsed = frontendAnimElapsed;
			data.selectionElapsed = frontendSelectionElapsed;
			data.selectionDirection = frontendSelectionDirection;
			data.exiting = frontendExiting;
			data.exitElapsed = frontendExitElapsed;
			data.showMobileNav = true;
			data.modifiersOpen = modifiersOpen;
			data.modifiersOpenAnim = modifiersOpenAnim;
			data.availablePlayStyles = ComputeAvailablePlayStyles(selectedDifficulty);
			data.playStyleToggleable = ((data.availablePlayStyles[0] ? 1 : 0) +
				(data.availablePlayStyles[1] ? 1 : 0) + (data.availablePlayStyles[2] ? 1 : 0)) > 1;
			data.playStyleElapsed = playStyleElapsed;
			data.gamepadActive = gamepad.Current().connected;
			if (hwnd)
			{
				RECT rc {};
				GetClientRect(hwnd, &rc);
				const auto vp = AdaptiveViewport::FromFramebuffer(std::max<i32>(1, rc.right - rc.left), std::max<i32>(1, rc.bottom - rc.top));
				data.viewportLeft = vp.left;
				data.viewportRight = vp.right;
				data.viewportTop = vp.top;
				data.viewportBottom = vp.bottom;
			}
			for (const auto& row : catalog) data.songs.push_back(row.ui);
			data.moduleCatalog = moduleCatalog;
			data.filteredModuleIndices = filteredModuleIndices;
			data.moduleCharaFilter = moduleCharaFilter;
			data.modulePerformerSlot = modulePerformerSlot;
			data.moduleCursor = moduleCursor;
			data.modulePerformerCount = modulePerformerCount;
			data.moduleSongTitle = moduleSongTitle;
			data.selectedModules = selectedModules;
			data.recommendedModules = recommendedModules;
			data.moduleCustomFlags = moduleCustomFlags;
			data.moduleRomRoots = moduleRomRoots;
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

		static bool ShouldPlayMenuBgm(AppScreen s)
		{
			return s == AppScreen::MainMenu || s == AppScreen::Options || s == AppScreen::Customization;
		}

		void CommitEnterScreen(AppScreen target)
		{
			if (appScreen == AppScreen::Playing && session)
			{
				globalSettings = session->PersistableSettings();
				modifiers = session->Modifiers();
				modifiers.tapMode = globalSettings.tapMode;
				uiLanguage = globalSettings.language;
			}
			const bool keepMenuBgm = (ShouldPlayMenuBgm(appScreen) && ShouldPlayMenuBgm(target) && menuBgmActive) ||
				((appScreen == AppScreen::SongSelect && target == AppScreen::ModuleSelect) ||
				 (appScreen == AppScreen::ModuleSelect && target == AppScreen::SongSelect));
			if (!keepMenuBgm)
			{
				audioEngine.SetSongPlaying(false);
				audioEngine.SetSong(nullptr);
				menuBgmActive = false;
			}
			resultBgmActive = false;
			currentSongBuffer.reset();
			videoDecoder.Close();
			pv3dPlayer.UnloadPV();
			transportPlaying = false;
			mousePressId = -1;
			mouseSlideId = -1;
			mouseTouchSwipeActive = false;
			padSlotHeld.fill(false);
			appScreen = target;
			if (target == AppScreen::SongSelect)
				SyncCurrentSongModules();
			frontendAnimElapsed = 0.0;
			frontendSelectionElapsed = 0.0;
			frontendSelectionDirection = 0;
		}

		void EnterScreen(AppScreen target)
		{
            if (soundCategory && target!=AppScreen::Customization) { PreviewSound(); soundCategory=0; }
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
		void EnterOptions(AppScreen returnTo) { optionsReturnScreen = returnTo; optionCursor = OptionMenu::Sound; EnterScreen(AppScreen::Options); }

		void BeginLoadingScreen(const CatalogSong* catalogEntry, const std::string& chartPath,
			const std::string& songPath, const std::string& videoPath)
		{
			audioEngine.SetSongPlaying(false);
			audioEngine.SetSong(nullptr);
			menuBgmActive = false;
			resultBgmActive = false;
			currentSongBuffer.reset();
			videoDecoder.Close();
			pv3dPlayer.UnloadPV();
			transportPlaying = false;
			if (catalogEntry)
			{
				loadingSong = *catalogEntry;
				if (!songPath.empty()) loadingSong.songPath = songPath;
				if (!videoPath.empty()) loadingSong.videoPath = videoPath;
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
			SyncAlternateForCurrentSong();
			const auto& sel = catalog[songCursor];
			const std::string chosenAudio = ActiveSongAudioPath(sel);
			if (!bypassLoadingScreen)
			{
				BeginLoadingScreen(&sel, sel.chartPath, chosenAudio, sel.videoPath);
				return true;
			}
			if (!LoadChartBundle(sel.chartPath, chosenAudio, sel.videoPath, &sel, true))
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

		bool LoadChartBundle(const std::string& chartPath, const std::string& songOverride = {}, const std::string& videoOverride = {}, const CatalogSong* catalogEntry = nullptr, bool enterPlaying = true)
		{
			Chart chart;
			ImportedGameChart imported;
			std::vector<PlayPair> pairs;
			std::string error;
			const std::string basePvScript = (catalogEntry != nullptr)
				? catalogEntry->variants[std::clamp(catalogEntry->ui.difficulty, 0, 4)].basePvScript
				: std::string();
			if (!LoadFile(chartPath, chart, error))
			{
				MessageBoxW(hwnd, Utf8ToWide("Failed to load DSC:\n" + chartPath + "\n\n" + error).c_str(), L"Project Diva Future Tone", MB_ICONERROR);
				return false;
			}
			if (!basePvScript.empty() && basePvScript != chartPath)
			{
				Chart baseChart;
				std::string baseErr;
				if (LoadFile(basePvScript, baseChart, baseErr))
					MergeBaseTimingIntoNcChart(chart, baseChart);
			}
			const i32 targetDiff = catalogEntry ? catalogEntry->ui.difficulty : static_cast<i32>(DecomposeScriptFileName(chartPath).difficulty);
			if (!ImportChart(chart, imported, error, targetDiff) ||
			    !BuildPlayPairs(imported, pairs, error))
			{
				MessageBoxW(hwnd, Utf8ToWide("Failed to load DSC:\n" + chartPath + "\n\n" + error).c_str(), L"Project Diva Future Tone", MB_ICONERROR);
				return false;
			}

			currentChartPath = chartPath;
			currentSongPath = catalogEntry ? songOverride : FindMatchingMedia(chartPath, ".ogg", songOverride);
			currentVideoPath = catalogEntry ? videoOverride : FindMatchingMedia(chartPath, ".usm", videoOverride);
			if (!catalogEntry && currentVideoPath.empty())
				currentVideoPath = FindMatchingMedia(chartPath, ".mp4", videoOverride);
			if (!catalogEntry && currentVideoPath.empty())
				currentVideoPath = FindMatchingMedia(chartPath, ".wmv", videoOverride);
			if (catalogEntry && currentVideoPath.empty())
			{
				const int diffIdx = std::clamp(catalogEntry->ui.difficulty, 0, 4);
				if (!catalogEntry->variants[diffIdx].video.empty())
					currentVideoPath = catalogEntry->variants[diffIdx].video;
				else if (!catalogEntry->ui.artworkRoot.empty() && catalogEntry->ui.pvId >= 0)
				{
					std::error_code vEc;
					for (const char* ext : { ".usm", ".mp4", ".wmv" })
					{
						char rel[64];
						std::snprintf(rel, sizeof(rel), "movie/pv_%03d%s", catalogEntry->ui.pvId, ext);
						const fs::path cand = PathFromUtf8(catalogEntry->ui.artworkRoot) / PathFromUtf8(rel);
						if (fs::is_regular_file(cand, vEc))
						{
							currentVideoPath = PathToUtf8(cand);
							break;
						}
					}
				}
			}

			audioEngine.SetSongPlaying(false);
			audioEngine.SetSong(nullptr);
			resultBgmActive = false;
			currentSongBuffer.reset();
			menuBgmActive = false;
			activePreviewPath.clear();
			pendingPreviewPath.clear();
			hasSongAudio = false;
			double songAudioDurationSec = 0.0;
			if (!currentSongPath.empty())
			{
				auto songBuf = std::make_shared<SongAudioBuffer>();
				if (songBuf->LoadOggFile(currentSongPath))
				{
					songAudioDurationSec = songBuf->DurationSeconds();
					currentSongBuffer = songBuf;
					audioEngine.SetSong(songBuf);
					hasSongAudio = true;
				}
			}

			videoDecoder.Close();
			pv3dPlayer.UnloadPV();
			videoW = videoH = 0;
			bool loaded3dPv = false;
			if (enable3d && pv3dPlayer.IsInitialized())
			{
				int targetPvId = catalogEntry ? catalogEntry->ui.pvId : -1;
				if (targetPvId < 0)
				{
					const std::string stem = WideToUtf8(fs::path(Utf8ToWide(chartPath)).stem().wstring());
					int parsedId = -1, consumed = 0;
					if ((std::sscanf(stem.c_str(), "pv_%d%n", &parsedId, &consumed) == 1 ||
						std::sscanf(stem.c_str(), "PV_%d%n", &parsedId, &consumed) == 1) && parsedId >= 0)
						targetPvId = parsedId;
				}
				const std::string perSongRoot = catalogEntry ? catalogEntry->ui.artworkRoot : std::string();
				const bool canUse3d = catalogEntry ? catalogEntry->allow3dPv : (targetPvId >= 0 && pv3dPlayer.Has3DPv(targetPvId, {}, false));
				if (canUse3d && targetPvId >= 0)
				{
					std::vector<Comfy::Diva3D::ModuleOverride> overrides;
					overrides.reserve(6);
					const auto* savedMods = songModuleStore.Find(targetPvId, perSongRoot);
					for (int s = 0; s < 6; ++s)
					{
						if (savedMods && s < 3 && (*savedMods)[s].cosId > 0 && !(*savedMods)[s].chara.empty())
							overrides.push_back({ (*savedMods)[s].chara, (*savedMods)[s].cosId, (*savedMods)[s].moduleId, (*savedMods)[s].name });
						else
							overrides.push_back({});
					}
					pv3dPlayer.SetModuleOverrides(overrides);
					loaded3dPv = pv3dPlayer.LoadPV(targetPvId, perSongRoot, !basePvScript.empty() ? basePvScript : chartPath);
				}
			}
			if (!loaded3dPv && !currentVideoPath.empty())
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
			const PlayStyleMode effectiveStyle = (globalSettings.playStyle != PlayStyleMode::Arcade)
				? globalSettings.playStyle : imported.detectedStyle;
			session->ConfigureNewClassics(imported, effectiveStyle);
			if (hasSongAudio && songAudioDurationSec > 0.0)
				session->SetSongAudioDuration(std::max(0.0, songAudioDurationSec - songOffset));
			if (catalogEntry)
				session->SetArtworkInfo(catalogEntry->ui.pvId, catalogEntry->ui.artworkRoot);
			session->SetAutoplay(autoplay);
			globalSettings.language = uiLanguage;
			globalSettings.tapMode = modifiers.tapMode;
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
			resultRecorded = false;
			transportPlaying = enterPlaying;
			songStarted = false;
			vocalActive = true;
			audioEngine.SetVocalTargetGain(1.0f);
			if (videoDecoder.IsOpen())
				videoDecoder.SetTargetTime(movieOffset);
			if (enterPlaying)
			{
				appScreen = AppScreen::Playing;
				ApplyCommands();
			}
			else
			{
				// Still on Loading screen: seek to start position, keep audio strictly paused
				// until Loading finishes (do NOT execute PlaySession's initial SetSongPlaying(true)).
				session->ClearCommands();
				transportPlaying = false;
				const double startPos = chartTime + songOffset - EffectiveTimingOffsetSeconds();
				if (hasSongAudio && startPos >= 0.0)
				{
					audioEngine.SeekSongSeconds(startPos);
					songStarted = true;
				}
				else
				{
					audioEngine.SeekSongSeconds(0.0);
					songStarted = false;
				}
				audioEngine.SetSongPlaying(false);
			}
			SyncAudioVolumes();
			FlushSounds();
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
					pv3dPlayer.ResetPhysics();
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

		void LoadMenuBgm()
		{
			std::error_code ec;
			const fs::path devRomPath = PathFromUtf8(devRomDir);
			auto loadFirst = [&](const std::vector<fs::path>& paths) -> std::shared_ptr<SongAudioBuffer>
			{
				for (const auto& c : paths)
				{
					if (fs::is_regular_file(c, ec))
					{
						auto buf = std::make_shared<SongAudioBuffer>();
						if (buf->LoadMediaFile(PathToUtf8(c)))
							return buf;
					}
				}
				return nullptr;
			};
			if (globalSettings.soundTheme) {
				const bool ft = globalSettings.soundTheme == 2;
				const auto music = ExeDir() / "assets" / "music";
				menuBgmBuffer = loadFirst({ music / (ft ? "deadheat.mp3" : "ironia.mp3") });
				resultBgmBuffer = loadFirst({ music / (ft ? "doitagain.mp3" : "shine.mp3") });
				resultFailBgmBuffer = resultBgmBuffer;
				if (menuBgmBuffer && resultBgmBuffer) return;
			}
			menuBgmBuffer = loadFirst({
				devRomPath.parent_path() / L"menu_vox.mp3",
				devRomPath / L"sound" / L"bgm" / L"menu_vox.mp3",
				ExeDir() / L"menu_vox.mp3",
				ExeDir().parent_path() / L"menu_vox.mp3",
			});
			resultBgmBuffer = loadFirst({
				devRomPath.parent_path() / L"result_bgm.mp3",
				devRomPath / L"sound" / L"bgm" / L"result_bgm.mp3",
				ExeDir() / L"result_bgm.mp3",
				ExeDir().parent_path() / L"result_bgm.mp3",
			});
			resultFailBgmBuffer = loadFirst({
				devRomPath.parent_path() / L"result_fail_bgm.mp3",
				devRomPath / L"sound" / L"bgm" / L"result_fail_bgm.mp3",
				ExeDir() / L"result_fail_bgm.mp3",
				ExeDir().parent_path() / L"result_fail_bgm.mp3",
			});
		}

		void LoadCustomSfxOverrides()
		{
			std::error_code ec;
			const fs::path devRomPath = PathFromUtf8(devRomDir);
			const std::vector<fs::path> chanceCandidates = {
				devRomPath.parent_path() / L"menu_sfx" / L"se_ft_game_chance_success_01.wav",
				devRomPath.parent_path() / L"chance_success.wav",
				devRomPath / L"sound" / L"se_ft_game_chance_success_01.wav",
				ExeDir() / L"chance_success.wav",
			};
			for (const auto& c : chanceCandidates)
			{
				if (!fs::is_regular_file(c, ec)) continue;
				std::ifstream in(c, std::ios::binary);
				if (!in) continue;
				std::vector<u8> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
				if (!bytes.empty() && buttonAudio.LoadWav("se_ft_game_chance_success_01", bytes.data(), bytes.size(), 1.0f))
					break;
			}
		}

		void PlayPreviewBufferNow(const std::string& path, const std::shared_ptr<SongAudioBuffer>& buf)
		{
			if (!buf || buf->totalFrames == 0) return;
			audioEngine.SetSongPlaying(false);
			audioEngine.SetSong(buf);
			audioEngine.SetLoopRange(true, 0.0, buf->DurationSeconds());
			audioEngine.SeekSongSeconds(0.0);
			audioEngine.SetSongPlaying(true);
			activePreviewPath = path;
		}

		void UpdateFrontendAudio(double)
		{
			if (appScreen == AppScreen::Loading || appScreen == AppScreen::Title)
			{
				if (menuBgmActive || !activePreviewPath.empty())
				{
					audioEngine.SetSongPlaying(false);
					menuBgmActive = false;
					activePreviewPath.clear();
				}
				pendingPreviewPath.clear();
				return;
			}

			// MainMenu / Options / Customization -> play Future Tone Menu BGM (VOX by shu-t) seamlessly looping
			if (ShouldPlayMenuBgm(appScreen))
			{
				pendingPreviewPath.clear();
				activePreviewPath.clear();
				if (menuBgmBuffer && (!menuBgmActive || !audioEngine.IsSongPlaying()))
				{
					audioEngine.SetSongPlaying(false);
					audioEngine.SetSong(menuBgmBuffer);
					audioEngine.SetLoopRange(true, 0.0, 0.0);
					audioEngine.SeekSongSeconds(0.0);
					audioEngine.SetSongPlaying(true);
					menuBgmActive = true;
				}
				return;
			}

			// SongSelect / ModuleSelect -> keep current song preview playing seamlessly
			if (appScreen == AppScreen::SongSelect || appScreen == AppScreen::ModuleSelect)
			{
				if (menuBgmActive)
				{
					audioEngine.SetSongPlaying(false);
					menuBgmActive = false;
				}
				std::string wantPath;
				double wantStart = -1.0;
				double wantDur = 25.0;
				if (songCursor >= 0 && songCursor < static_cast<i32>(catalog.size()))
				{
					SyncAlternateForCurrentSong();
					const auto& row = catalog[songCursor];
					wantPath = ActiveSongAudioPath(row);
					wantStart = row.previewStart;
					wantDur = row.previewDuration;
				}
				if (wantPath != pendingPreviewPath)
				{
					// Immediately cut the previous song's preview with zero tail!
					audioEngine.SetSongPlaying(false);
					activePreviewPath.clear();
					pendingPreviewPath = wantPath;
					pendingPreviewStart = wantStart;
					pendingPreviewDuration = wantDur;
					if (!wantPath.empty())
					{
						for (const auto& kv : previewCache)
						{
							if (kv.first == wantPath && kv.second)
							{
								PlayPreviewBufferNow(wantPath, kv.second);
								return;
							}
						}
					}
				}

				if (previewLoadFuture.valid() && previewLoadFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
				{
					auto buf = previewLoadFuture.get();
					const std::string loadedPath = previewLoadingPath;
					previewLoadingPath.clear();
					if (buf)
					{
						previewCache.erase(std::remove_if(previewCache.begin(), previewCache.end(),
							[&](const auto& kv) { return kv.first == loadedPath; }), previewCache.end());
						previewCache.push_back({ loadedPath, buf });
						if (previewCache.size() > 16)
							previewCache.erase(previewCache.begin());
						if (loadedPath == pendingPreviewPath && (appScreen == AppScreen::SongSelect || appScreen == AppScreen::ModuleSelect))
							PlayPreviewBufferNow(loadedPath, buf);
					}
				}

				if (!pendingPreviewPath.empty() && pendingPreviewPath != activePreviewPath && pendingPreviewPath != previewLoadingPath &&
					(!previewLoadFuture.valid() || previewLoadFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready))
				{
					previewLoadingPath = pendingPreviewPath;
					const std::string pathCopy = previewLoadingPath;
					const double startCopy = pendingPreviewStart;
					const double durCopy = std::max(12.0, pendingPreviewDuration);
					previewLoadFuture = std::async(std::launch::async, [pathCopy, startCopy, durCopy]() -> std::shared_ptr<SongAudioBuffer> {
						auto buf = std::make_shared<SongAudioBuffer>();
						if (buf->LoadOggPreview(pathCopy, startCopy, durCopy)) return buf;
						return nullptr;
					});
				}
			}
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
						videoDecoder.WaitForFirstFrame(1000);
					transportPlaying = true;
					appScreen = AppScreen::Playing;
					if (hasSongAudio && songStarted)
						audioEngine.SetSongPlaying(true);
				}
			}
			if (appScreen != AppScreen::Playing)
			{
				UpdateFrontendAudio(dt);
				frontendAnimElapsed += dt;
				frontendSelectionElapsed += dt;
				playStyleElapsed += dt;
                UpdateMenuMotion(dt);
				{
					const f32 targetOpen = (appScreen == AppScreen::SongSelect && modifiersOpen) ? 1.0f : 0.0f;
					const f32 step = static_cast<f32>(std::clamp(dt, 0.0, 0.1)) * 5.5f;
					if (modifiersOpenAnim < targetOpen) modifiersOpenAnim = std::min(targetOpen, modifiersOpenAnim + step);
					else if (modifiersOpenAnim > targetOpen) modifiersOpenAnim = std::max(targetOpen, modifiersOpenAnim - step);
				}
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

				const auto vp = AdaptiveViewport::FromFramebuffer(winW, winH);
				auto fe = FrontendData();
				fe.viewportLeft = vp.left;
				fe.viewportRight = vp.right;
				fe.viewportTop = vp.top;
				fe.viewportBottom = vp.bottom;

				renderer->Begin(camera, *renderTarget);
				if (renderHelper)
					DrawFrontendUI(*renderer, *renderHelper, fe);
				renderer->End();

				SwapBuffers(hdc);
				return;
			}

			if (session)
			{
				lastFrameWall = WallSeconds();
				const double timingSec = EffectiveTimingOffsetSeconds();
				if (transportPlaying)
				{
					if (hasSongAudio && songStarted)
					{
						const double audioSec = audioEngine.GetSongSeconds();
						const double audioTime = audioSec - songOffset + timingSec;
						const double audioDur = currentSongBuffer ? currentSongBuffer->DurationSeconds() : 0.0;
						// Once audio reaches EOF, keep chartTime advancing smoothly on wall dt so Results ALWAYS trigger.
						if (audioDur > 0.0 && audioSec >= audioDur - 0.03)
							chartTime = std::max(audioTime, chartTime + dt);
						else
							chartTime = audioTime;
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

				// Hard-lock video to the audio-master media clock (independent of user hit-timing offset).
				videoDecoder.SetTargetTime(chartTime - timingSec + movieOffset);
				session->Update(chartTime, dt);
				SyncAudioVolumes();
				// Process PlaySession commands FIRST (so song-end/fail SetSongPlaying(false)
				// runs BEFORE we start Result Clear / Result Fail BGM!).
				ApplyCommands();
				{
					const auto& frame = session->Frame();
					if (frame.resultMenu.active)
					{
						const bool lost = (frame.resultMenu.failed || !frame.resultMenu.cleared);
						const auto& targetResultBgm = (lost && resultFailBgmBuffer) ? resultFailBgmBuffer : resultBgmBuffer;
						if (targetResultBgm && (!resultBgmActive || !audioEngine.IsSongPlaying()))
						{
							audioEngine.SetSongPlaying(false);
							audioEngine.SetSong(targetResultBgm);
							audioEngine.SetLoopRange(true, 0.0, 0.0);
							audioEngine.SeekSongSeconds(0.0);
							audioEngine.SetSongPlaying(true);
							resultBgmActive = true;
						}
						if (!resultRecorded && !frame.autoplay)
						{
							resultRecorded = true;
							if (recordStore.Find(-999, 0) == nullptr) {} // ensure loaded
							recordStore.RecordResult(frame.resultMenu.pvId, frame.resultMenu.difficulty,
								frame.resultMenu.score, frame.resultMenu.cleared, frame.resultMenu.artworkRoot);
							RebuildFilteredCatalog(true);
						}
					}
					else
					{
						if (resultBgmActive)
						{
							// Leaving Result via Retry -> restore the song's audio buffer cleanly!
							resultBgmActive = false;
							audioEngine.SetSongPlaying(false);
							audioEngine.SetSong(currentSongBuffer);
							audioEngine.SetLoopRange(false, 0.0, 0.0);
							songStarted = false;
						}
						resultRecorded = false;
					}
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

			const bool inResultScreen = (session && session->Frame().resultMenu.active);
			bool videoDrawn = false;
			bool freshVideoFrame = false;
			bool nv12Bt709 = true, nv12FullRange = false;
			if (!inResultScreen && showVideo && pv3dPlayer.IsLoaded())
			{
				const double pvSongSec = (chartTime - EffectiveTimingOffsetSeconds()) + songOffset;
				static int s_lastPvAa = -1;
				static int s_lastPvMegaMix = -1;
				if (s_lastPvAa != globalSettings.antiAliasing)
				{
					pv3dPlayer.SetAntiAliasing(globalSettings.antiAliasing);
					s_lastPvAa = globalSettings.antiAliasing;
				}
				if (s_lastPvMegaMix != globalSettings.megaMix)
				{
					pv3dPlayer.SetMegaMix(globalSettings.megaMix);
					s_lastPvMegaMix = globalSettings.megaMix;
				}
				pv3dPlayer.RenderAtSongTime(pvSongSec, winW, winH);
				glBackend->SetViewport(winW, winH);
				videoDrawn = true;
			}
			else if (!inResultScreen && showVideo && videoDecoder.IsOpen())
			{
				if (videoDecoder.CopyLatestNv12Frame(videoNv12, videoW, videoH, nv12Bt709, nv12FullRange, &freshVideoFrame))
				{
					if (freshVideoFrame) ++freshVideoFrames;
					glBackend->DrawVideoBackgroundNv12(camera, videoNv12.data(), videoW, videoH, nv12Bt709, nv12FullRange, true, freshVideoFrame, videoScaling);
					videoDrawn = true;
				}
				else if (videoDecoder.CopyLatestFrame(videoBgra, videoW, videoH, &freshVideoFrame))
				{
					if (freshVideoFrame) ++freshVideoFrames;
					glBackend->DrawVideoBackground(camera, videoBgra.data(), videoW, videoH, true, freshVideoFrame, videoScaling);
					videoDrawn = true;
				}
			}

			const bool hasPvBg = pv3dPlayer.IsLoaded() || videoDecoder.IsOpen();
			renderTarget->Param.Resolution = ivec2(winW, winH);
			renderTarget->Param.Clear = !videoDrawn;
			renderTarget->Param.ClearColor = showVideo && hasPvBg
				? vec4(0.0f, 0.0f, 0.0f, 1.0f) : vec4(0.06f, 0.07f, 0.09f, 1.0f);

			renderer->Begin(camera, *renderTarget);
			if (session && renderHelper)
			{
				const auto vp = AdaptiveViewport::FromFramebuffer(winW, winH);
				auto hud = MakeArcadeHudData(*session, vp.bottom - 1080.0f);
				hud.ScreenLeft = vp.left;
				hud.ScreenRight = vp.right;
				hud.TopOffset = vp.top;
				hud.ShowTouchPauseButton = false;
                // Pass 1: Background -> Tap/Classic Touch Controls (STRICTLY UNDERNEATH chart notes!) -> Chart Notes/Trails/Buttons
				RenderPlaySessionFrame(*session, *renderer, *renderHelper, renderHelperEx,
					!videoDrawn && (!showVideo || !hasPvBg),
					[&](Render::Renderer2D& target) {
						if (!session->Frame().resultMenu.active)
							DrawGameplayTouchControls(target, *renderHelper, hud);
					},
					1920.0f, vp.bottom - 1080.0f, /*drawHud=*/false, /*drawPadsForAllControls=*/true);
				// Pass 2: Chance Time black backdrop UNDERNEATH HUD -> Arcade HUD (always visible) -> NC overlays (Star Gauge, Tech Zone, Rush) ON TOP
				if (!session->Frame().resultMenu.active)
				{
					hud.DrawTouchControls = false;
					const bool isMixUi = hud.Modifiers.tapMode || hud.ClassicControls;
					DrawNewClassicsChanceFrame(*renderer, *renderHelper, session->Frame(), &vp);
					DrawArcadeHUD(*renderer, *renderHelper, hud);
					DrawNewClassicsOverlay(*renderer, *renderHelper, session->Frame(), 1.0f, 0.0f, &vp, isMixUi);
				}
				// Pass 3: Pause fade & Pause Menu strictly ON TOP of everything
				RenderPlaySessionPauseOverlay(*session, *renderer, *renderHelper, vp);
			}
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
            if (OptionMenu::Adjust(optionCursor, dir, globalSettings)) {
                if(row==OptionMenu::Fullscreen) SetFullscreen(globalSettings.fullscreen);
                if (row == OptionMenu::SoundTheme) {
                    menuBgmActive = false;
                    LoadMenuBgm();
                }
                frontendSelectionElapsed = 0;
                SaveSettings();
                TriggerUiSfx("se_ft_sys_vp_change_01");
                return;
            }
            if (row >= 7) {
                if (row == 7) enable3d = !enable3d;
                else if (row == 8) quality3d = (quality3d + (dir < 0 ? 2 : 1)) % 3;
                else if (row == 9) renderHeight = StepRenderHeight(renderHeight, dir);
                else if (row == 10) {
                    windowHeight = StepHeight(windowHeight, dir);
                    ApplyWindowSize(dir);
                }
                else if (row == 11) videoScaling = (videoScaling + (dir < 0 ? 2 : 1)) % 3;
                else {
                    const int index = row - 12;
                    const int destination = index + (dir < 0 ? -1 : 1);
                    if (index >= 0 && index < int(modRoots.size()) && destination >= 0 && destination < int(modRoots.size())) {
                        std::swap(modRoots[index], modRoots[destination]);
                        std::ofstream mounts(ExeDir() / L"mods" / L"mounts.txt");
                        for (const auto& root : modRoots) mounts << root << '\n';
                    }
                }
                ApplyRendererSettings();
                return;
            }

			switch (row)
			{
			case 0: // Texture Quality: Low(512) / Medium(1024) / High(2048) / Max(4096)
				textureQuality = (textureQuality + (dir < 0 ? 3 : 1)) % 4;
				pv3dPlayer.SetTextureQuality(textureQuality);
				SaveSettings();
				TriggerUiSfx("se_ft_sys_vp_change_01");
				break;
			case 1: // Control Mode: Standard (PS4 FT) -> Tap Mode -> Classic Pads
			{
				int mode = !globalSettings.tapMode ? 0 : (globalSettings.classicControls ? 2 : 1);
				mode = (mode + (dir < 0 ? 2 : 1)) % 3;
				globalSettings.tapMode = (mode != 0);
				globalSettings.classicControls = (mode == 2);
				modifiers.tapMode = globalSettings.tapMode;
				TriggerUiSfx("se_ft_sys_select_01");
				break;
			}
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
			SaveSettings();
		}

		void ApplyCustomization()
		{
			if (renderHelper)
				SetTargetRenderHelperIconStyle(*renderHelper, globalSettings.noteIconStyle);
			ButtonSfxIDs ids {};
			if (!devRomSfx.buttonNames.empty())
				ids.buttonID = static_cast<u32>(std::clamp<i32>(globalSettings.hitSoundIndex, 0, static_cast<i32>(devRomSfx.buttonNames.size()) - 1));
			if (!devRomSfx.slideNames.empty())
				ids.slideID = static_cast<u32>(std::clamp<i32>(globalSettings.slideSoundIndex, 0, static_cast<i32>(devRomSfx.slideNames.size()) - 1));
			if (!devRomSfx.chainSlideNames.empty())
				ids.chainSlideID = static_cast<u32>(std::clamp<i32>(globalSettings.chainSlideSoundIndex, 0, static_cast<i32>(devRomSfx.chainSlideNames.size()) - 1));
			devRomSfx.ApplyIDs(buttonAudio, ids);
			if (session)
				session->SetSettings(globalSettings);
		}

		void AdjustCustomOption(i32 row, i32 delta)
		{
			switch (row)
			{
			case 0:
			{
				const int next = (static_cast<int>(globalSettings.noteIconStyle) + delta + 4) % 4;
				globalSettings.noteIconStyle = static_cast<NoteIconStyle>(next);
				ApplyCustomization();
				TriggerUiSfx("se_ft_sys_select_01");
				break;
			}
			case 4:
				globalSettings.tapPadOpacity = std::clamp(globalSettings.tapPadOpacity + delta * 10, 0, 100);
				ApplyCustomization();
				TriggerUiSfx("se_ft_sys_select_01");
				break;
			case 5:
				TriggerUiSfx("se_ft_sys_cansel_01");
				EnterMainMenu();
				break;
			case 6:
			case 7:
			case 8:
			case 9:
			{
				TriggerBind* slot = (row == 6) ? &globalSettings.bindL1
					: (row == 7) ? &globalSettings.bindR1
					: (row == 8) ? &globalSettings.bindL2
					: &globalSettings.bindR2;
				const int cnt = static_cast<int>(TriggerBind::Count);
				*slot = static_cast<TriggerBind>((static_cast<int>(*slot) + delta + cnt) % cnt);
				TriggerUiSfx("se_ft_sys_select_01");
				break;
			}
			default:
				break;
			}
			SaveSettings();
		}

		void ActivateMainMenu(i32 idx)
		{
			const i32 target = std::clamp(idx, 0, 5);
			const bool changed = (mainMenuCursor != target);
			mainMenuCursor = target;
			if (changed)
				frontendSelectionElapsed = 0.0;
			if (mainMenuCursor == 0)
			{
				TriggerUiSfx("se_ft_main_enter_01");
				EnterSongSelect();
			}
			else if (mainMenuCursor == 1)
			{
				TriggerUiSfx("se_ft_sys_enter_01");
				customPage = soundCategory = customCursor = 0;
				EnterScreen(AppScreen::Customization);
			}
			else if (mainMenuCursor == 5)
			{
				TriggerUiSfx("se_ft_sys_enter_01");
				EnterOptions(AppScreen::MainMenu);
			}
			else
			{
				// Tabs 2..4 are visible Future Tone stubs (PV / Gallery / Store).
				TriggerUiSfx(changed ? "se_ft_sys_select_01" : "se_ft_sys_cansel_01");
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
				if (!globalSettings.tapMode) globalSettings.classicControls = false;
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
				if (optionCursor == OptionMenu::ModsList)
				{
					using ML = RenderFrontendData::ModListLayout;
					const i32 count = static_cast<i32>(modRoots.size());
					switch (vk)
					{
					case VK_UP: case 'W':
						if (count > 0) {
							modSelectedIndex = (modSelectedIndex + count - 1) % count;
							if (modSelectedIndex < modScrollOffset) modScrollOffset = modSelectedIndex;
							else if (modSelectedIndex >= modScrollOffset + ML::kVisibleRows)
								modScrollOffset = ML::ClampScroll(modSelectedIndex - ML::kVisibleRows + 1, count);
							TriggerUiSfx("se_ft_sys_select_01");
						}
						break;
					case VK_DOWN: case 'S':
						if (count > 0) {
							modSelectedIndex = (modSelectedIndex + 1) % count;
							if (modSelectedIndex < modScrollOffset) modScrollOffset = modSelectedIndex;
							else if (modSelectedIndex >= modScrollOffset + ML::kVisibleRows)
								modScrollOffset = ML::ClampScroll(modSelectedIndex - ML::kVisibleRows + 1, count);
							TriggerUiSfx("se_ft_sys_select_01");
						}
						break;
					case VK_LEFT: case 'A':
						if (count > 1 && modSelectedIndex > 0) {
							MoveModRoot(modSelectedIndex, modSelectedIndex - 1);
							if (modSelectedIndex < modScrollOffset) modScrollOffset = modSelectedIndex;
							TriggerUiSfx("se_ft_sys_vp_change_01");
						}
						break;
					case VK_RIGHT: case 'D':
						if (count > 1 && modSelectedIndex < count - 1) {
							MoveModRoot(modSelectedIndex, modSelectedIndex + 1);
							if (modSelectedIndex >= modScrollOffset + ML::kVisibleRows)
								modScrollOffset = ML::ClampScroll(modSelectedIndex - ML::kVisibleRows + 1, count);
							TriggerUiSfx("se_ft_sys_vp_change_01");
						}
						break;
					case VK_ESCAPE: case 'J':
						modDragIndex = -1;
						modDragTarget = -1;
						TriggerUiSfx("se_ft_sys_cansel_01");
						OptionMenu::Back(optionCursor);
						break;
					}
					return;
				}
				switch (vk)
				{
				case VK_UP: case 'W':
					optionCursor = OptionMenu::Move(optionCursor, -1);
					frontendSelectionElapsed = 0.0;
					TriggerUiSfx("se_ft_sys_select_01");
					break;
				case VK_DOWN: case 'S':
					optionCursor = OptionMenu::Move(optionCursor, 1);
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
					if (!OptionMenu::Back(optionCursor)) EnterScreen(optionsReturnScreen);
					break;
				}
				return;
			}

			if (appScreen == AppScreen::Customization)
            {
                const bool back = vk == VK_ESCAPE || vk == 'J';
                const bool ok = vk == VK_RETURN || vk == VK_SPACE || vk == 'K';
                const int dy = vk == VK_UP || vk == 'W' ? -1 : vk == VK_DOWN || vk == 'S' ? 1 : 0;
                const int dx = vk == VK_LEFT || vk == 'A' ? -1 : vk == VK_RIGHT || vk == 'D' ? 1 : 0;
                if (back) {
                    if (soundCategory) { PreviewSound(); soundCategory=customPage=customCursor=0; }
                    else if (customPage) { customCursor = customPage - 1; customPage = 0; }
                    else EnterMainMenu();
                    TriggerUiSfx("se_ft_sys_cansel_01");
                } else if (soundCategory) {
                    if (dy || dx) MoveSound(dy + dx * 7);
                    else if (vk == 'I') ImportSound();
                    else if (vk == 'T') SelectSound(soundCursor, false);
                    else if (vk=='Q' || vk=='E') OpenSoundList(1+(soundCategory+(vk=='Q'?1:0))%3);
                    else if (ok) SelectSound(soundCursor);
                } else if (dy) {
                    const int count = customPage == 0 ? 2 : 14;
                    customCursor = (customCursor + count + dy) % count;
                    TriggerUiSfx("se_ft_sys_select_01");
                } else if (customPage==2 && (vk=='Q' || vk=='E')) customCursor=customCursor<6?6:0;
                else if (ok || dx) {
                    if (!customPage) { customPage = customCursor + 1; customCursor = 0; if(customPage==1) OpenSoundList(1); }
                    else if (customCursor>=6) {
                        auto& bind=globalSettings.padButtons[customCursor-6];
                        const int count=int(TriggerBind::Count);
                        bind=static_cast<TriggerBind>((int(bind)+count+(dx?dx:1))%count);
                        SaveSettings();
                    } else {
                        constexpr int rows[] = {0,4,6,7,8,9};
                        AdjustCustomOption(rows[customCursor], dx ? dx : 1);
                    }
                }
                return;
            }

			if (appScreen == AppScreen::ModuleSelect)
			{
				const int total = 1 + static_cast<int>(filteredModuleIndices.size());
				switch (vk)
				{
				case VK_LEFT: case 'A':
					if (total > 0)
					{
						moduleCursor = (moduleCursor + total - 1) % total;
						frontendSelectionElapsed = 0.0;
						TriggerUiSfx("se_ft_sys_select_01");
					}
					break;
				case VK_RIGHT: case 'D':
					if (total > 0)
					{
						moduleCursor = (moduleCursor + 1) % total;
						frontendSelectionElapsed = 0.0;
						TriggerUiSfx("se_ft_sys_select_01");
					}
					break;
				case VK_UP: case 'W':
					moduleCharaFilter = (moduleCharaFilter + 7) % 8;
					moduleCursor = 0;
					RebuildFilteredModules();
					SyncModuleCursorToSlot();
					frontendSelectionElapsed = 0.0;
					TriggerUiSfx("se_ft_sys_select_01");
					break;
				case VK_DOWN: case 'S':
					moduleCharaFilter = (moduleCharaFilter + 1) % 8;
					moduleCursor = 0;
					RebuildFilteredModules();
					SyncModuleCursorToSlot();
					frontendSelectionElapsed = 0.0;
					TriggerUiSfx("se_ft_sys_select_01");
					break;
				case 'Q': case 'E':
					if (modulePerformerCount > 1)
					{
						modulePerformerSlot = (modulePerformerSlot + (vk == 'Q' ? modulePerformerCount - 1 : 1)) % modulePerformerCount;
						const std::string& ch = selectedModules[modulePerformerSlot].chara;
						moduleCharaFilter = (ch == "MIK") ? 1 : (ch == "RIN") ? 2 : (ch == "LEN") ? 3
							: (ch == "LUK") ? 4 : (ch == "KAI") ? 5 : (ch == "MEI") ? 6 : 0;
						RebuildFilteredModules();
						SyncModuleCursorToSlot();
						frontendSelectionElapsed = 0.0;
						TriggerUiSfx("se_ft_sys_select_01");
					}
					break;
				case VK_RETURN: case VK_SPACE: case 'K':
					EquipHighlightedModule();
					TriggerUiSfx("se_ft_sys_enter_01");
					EnterSongSelect();
					break;
				case VK_ESCAPE: case 'J':
					TriggerUiSfx("se_ft_sys_cansel_01");
					EnterSongSelect();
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
					SyncCurrentSongModules();
					frontendSelectionElapsed = 0.0;
					frontendSelectionDirection = -1;
					TriggerUiSfx("se_ft_music_selector_select_01");
				}
				break;
			case VK_DOWN: case 'S':
				if (!catalog.empty())
				{
					songCursor = (songCursor + 1) % static_cast<i32>(catalog.size());
					SyncCurrentSongModules();
					frontendSelectionElapsed = 0.0;
					frontendSelectionDirection = 1;
					TriggerUiSfx("se_ft_music_selector_select_01");
				}
				break;
			case 'M':
				OpenModuleSelect();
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
			case 'Q':
				if (sortMode == 0) {
					alphabetGroup = (alphabetGroup + 11) % 12;
					RebuildFilteredCatalog(true);
					frontendAnimElapsed = 0.0;
					frontendSelectionElapsed = 0.0;
					frontendSelectionDirection = 0;
					TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
				}
				break;
			case 'E':
				if (sortMode == 0) {
					alphabetGroup = (alphabetGroup + 1) % 12;
					RebuildFilteredCatalog(true);
					frontendAnimElapsed = 0.0;
					frontendSelectionElapsed = 0.0;
					frontendSelectionDirection = 0;
					TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
				}
				break;
			case 'F':
				if (songCursor >= 0 && songCursor < static_cast<i32>(catalog.size())) {
					const auto& s = catalog[songCursor].ui;
					favoriteStore.Toggle(s.pvId, s.artworkRoot);
					RebuildFilteredCatalog(true);
					TriggerUiSfx("se_ft_music_selector_select_01");
				}
				break;
			case 'C':
				CycleAlternateSong(1);
				break;
			case 'T':
				sortMode = (sortMode + 1) % 3;
				SortCatalog();
				frontendAnimElapsed = 0.0;
				frontendSelectionElapsed = 0.0;
				frontendSelectionDirection = 0;
				TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
				break;
			case 'Y': case VK_F7:
				CyclePlayStyle(1);
				break;
			case 'B':
				autoplay = !autoplay;
				TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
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
				if (modifiersOpen) {
					modifiersOpen = false;
					TriggerUiSfx("se_ft_sys_cansel_01");
					break;
				}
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
			auto data = FrontendData();
            const auto hit = HitTestFrontendUI(*renderHelper, data, vec2(worldX, worldY));
            if (!MenuTouchState::Activate(data, hit)) {
                if (hit.kind == FrontendHitKind::CustomOption && hit.index >= 1000) {
                    if (hit.index - 1000 < int(soundRows.size())) SelectSound(data.soundCursor, false);
                    return;
                }
                mainMenuCursor = data.mainMenuCursor;
                optionCursor = data.optionCursor;
                customCursor = data.customCursor;
                frontendSelectionElapsed=0;
                TriggerUiSfx("se_ft_sys_select_01");
                return;
            }
            switch (hit.kind) {
			case FrontendHitKind::Back:
				HandleFrontendKey(VK_ESCAPE);
				break;
			case FrontendHitKind::Sort:
				HandleFrontendKey('T');
				break;
			case FrontendHitKind::PlayStyle:
				CyclePlayStyle(hit.direction);
				break;
			case FrontendHitKind::Menu:
				ActivateMainMenu(hit.index);
                break;
            case FrontendHitKind::Option:
				optionCursor = hit.index;
				frontendSelectionElapsed = 0;
				AdjustFrontendOption(hit.index, hit.direction < 0 ? -1 : 1);
                break;
			case FrontendHitKind::ModScroll:
				modScrollOffset = RenderFrontendData::ModListLayout::ClampScroll(
					modScrollOffset + hit.direction, static_cast<i32>(modRoots.size()));
				TriggerUiSfx("se_ft_sys_select_01");
				break;
			case FrontendHitKind::ModItem:
				modSelectedIndex = std::clamp(hit.index, 0, std::max<i32>(0, static_cast<i32>(modRoots.size()) - 1));
				TriggerUiSfx("se_ft_sys_select_01");
				break;
			case FrontendHitKind::CustomOption:
                if (hit.index == 19) HandleFrontendKey('E');
                else if (hit.index == 20) ImportSound();
                else if (hit.index == 21) MoveSound(-7);
                else if (hit.index == 22) MoveSound(7);
                else if (hit.index == 23) HandleFrontendKey(VK_RETURN);
                else if (hit.index == 24) SelectSound(soundCursor, false);
                else if (hit.index >= 1000) SelectSound(hit.index - 1000);
                else if (hit.index >= 30) {
                    customCursor = hit.index - 30;
                    OpenSoundList(customCursor + 1);
                } else {
                    customCursor = hit.index;
                    HandleFrontendKey(hit.direction < 0 ? VK_LEFT : VK_RETURN);
                }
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
					SyncCurrentSongModules();
					frontendSelectionElapsed = 0.0;
					TriggerUiSfx("se_ft_music_selector_select_01");
				}
				break;
			case FrontendHitKind::ModuleCard:
				OpenModuleSelect();
				break;
			case FrontendHitKind::ModuleCharaTab:
				moduleCharaFilter = std::clamp(hit.index, 0, 7);
				RebuildFilteredModules();
				SyncModuleCursorToSlot();
				frontendSelectionElapsed = 0.0;
				TriggerUiSfx("se_ft_sys_select_01");
				break;
			case FrontendHitKind::ModuleSlotTab:
			{
				modulePerformerSlot = std::clamp(hit.index, 0, std::max(0, modulePerformerCount - 1));
				const std::string& ch = selectedModules[modulePerformerSlot].chara;
				moduleCharaFilter = (ch == "MIK") ? 1 : (ch == "RIN") ? 2 : (ch == "LEN") ? 3
					: (ch == "LUK") ? 4 : (ch == "KAI") ? 5 : (ch == "MEI") ? 6 : 0;
				RebuildFilteredModules();
				SyncModuleCursorToSlot();
				frontendSelectionElapsed = 0.0;
				TriggerUiSfx("se_ft_sys_select_01");
				break;
			}
			case FrontendHitKind::ModuleRow:
			{
				const int total = 1 + static_cast<int>(filteredModuleIndices.size());
				moduleCursor = std::clamp(hit.index, 0, std::max(0, total - 1));
				EquipHighlightedModule();
				frontendSelectionElapsed = 0.0;
				TriggerUiSfx("se_ft_sys_select_01");
				break;
			}
			case FrontendHitKind::ModuleScroll:
			{
				const int total = 1 + static_cast<int>(filteredModuleIndices.size());
				if (total > 0)
				{
					moduleCursor = std::clamp(moduleCursor + hit.direction, 0, total - 1);
					frontendSelectionElapsed = 0.0;
					TriggerUiSfx("se_ft_sys_select_01");
				}
				break;
			}
			case FrontendHitKind::ModuleConfirm:
				EquipHighlightedModule();
				TriggerUiSfx("se_ft_sys_enter_01");
				EnterSongSelect();
				break;
			case FrontendHitKind::Favorite:
				if (songCursor >= 0 && songCursor < static_cast<i32>(catalog.size()))
				{
					const auto& s = catalog[songCursor].ui;
					favoriteStore.Toggle(s.pvId, s.artworkRoot);
					RebuildFilteredCatalog(true);
					TriggerUiSfx("se_ft_music_selector_select_01");
				}
				break;
			case FrontendHitKind::Category:
				if (hit.index >= 0 && hit.index <= 11 && alphabetGroup != hit.index)
				{
					alphabetGroup = hit.index;
					RebuildFilteredCatalog(true);
					frontendAnimElapsed = 0.0;
					frontendSelectionElapsed = 0.0;
					frontendSelectionDirection = 0;
					TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
				}
				break;
			case FrontendHitKind::ModifiersToggle:
				modifiersOpen = !modifiersOpen;
				TriggerUiSfx(modifiersOpen ? "se_ft_sys_dialog_open" : "se_ft_sys_dialog_close");
				break;
			case FrontendHitKind::ModifierAutoplay:
				autoplay = !autoplay;
				TriggerUiSfx("se_ft_sys_select_01");
				SaveSettings();
				break;
			case FrontendHitKind::ModifierNoFail:
				modifiers.noFail = !modifiers.noFail;
				TriggerUiSfx("se_ft_sys_select_01");
				SaveSettings();
				break;
			case FrontendHitKind::AlternateSong:
				CycleAlternateSong(hit.direction < 0 ? -1 : 1);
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
					if (appScreen == AppScreen::SongSelect)
					{
						sortMode = 0;
						alphabetGroup = (alphabetGroup + 11) % 12;
						RebuildFilteredCatalog(true);
						frontendAnimElapsed = 0.0;
						frontendSelectionElapsed = 0.0;
						frontendSelectionDirection = 0;
						TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
					}
					else HandleFrontendKey(soundCategory ? 'Q' : VK_LEFT);
				}
				if (gamepad.RbPressed())
				{
					if (appScreen == AppScreen::SongSelect)
					{
						sortMode = 0;
						alphabetGroup = (alphabetGroup + 1) % 12;
						RebuildFilteredCatalog(true);
						frontendAnimElapsed = 0.0;
						frontendSelectionElapsed = 0.0;
						frontendSelectionDirection = 0;
						TriggerUiSfx("se_ft_music_selector_sortfilter_change_01");
					}
					else HandleFrontendKey(soundCategory ? 'E' : VK_RIGHT);
				}
				if (gamepad.SouthPressed() || gamepad.StartPressed()) HandleFrontendKey(VK_RETURN);
				if (gamepad.EastPressed()) HandleFrontendKey(VK_ESCAPE);
				if (gamepad.WestPressed() && (appScreen == AppScreen::SongSelect || soundCategory)) HandleFrontendKey('T');
				if (gamepad.NorthPressed() && soundCategory) HandleFrontendKey('I');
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
			struct PadBind { bool down; u8 flag; SlidePosition slide; u16 classicMask; };
			auto makeTriggerBind = [](bool pressed, TriggerBind bind, bool rightSide) -> PadBind {
				ButtonFlags f = 0;
				SlidePosition s = SlidePosition::None;
				u16 cm = 0;
				if (!pressed || !ResolveTriggerBind(bind, f, s, cm, rightSide))
					return { false, 0, SlidePosition::None, 0 };
				return { true, f, s, cm };
			};
			const auto& curSet = session->Settings();
			const std::array<PadBind, 20> binds = {{
				makeTriggerBind(gp.north, curSet.padButtons[0], true),
                makeTriggerBind(gp.west, curSet.padButtons[1], true),
                makeTriggerBind(gp.south, curSet.padButtons[2], true),
                makeTriggerBind(gp.east, curSet.padButtons[3], true),
                makeTriggerBind(gp.dpadUp, curSet.padButtons[4], false),
                makeTriggerBind(gp.dpadLeft, curSet.padButtons[5], false),
                makeTriggerBind(gp.dpadDown, curSet.padButtons[6], false),
                makeTriggerBind(gp.dpadRight, curSet.padButtons[7], false),
                { gp.lx < -0.38f, static_cast<u8>(1 << 4), SlidePosition::Left,  0 },  // 808 LS Left (SlideL + Star)
				{ gp.lx >  0.38f, static_cast<u8>(1 << 5), SlidePosition::Right, 0 },  // 809 LS Right (SlideR + Star)
				{ gp.rx < -0.38f, static_cast<u8>(1 << 4), SlidePosition::Left,  0 },  // 810 RS Left (SlideL + Star)
				{ gp.rx >  0.38f, static_cast<u8>(1 << 5), SlidePosition::Right, 0 },  // 811 RS Right (SlideR + Star)
				makeTriggerBind(gp.lb, curSet.bindL1, false),                          // 812 L1 Trigger
				makeTriggerBind(gp.rb, curSet.bindR1, true),                           // 813 R1 Trigger
				makeTriggerBind(gp.lt, curSet.bindL2, false),                          // 814 L2 Trigger
				makeTriggerBind(gp.rt, curSet.bindR2, true),                           // 815 R2 Trigger
				{ gp.ly >  0.42f, static_cast<u8>(1 << 6), SlidePosition::Left,  0 },  // 816 LS Up (New Classics Star/Scratch)
				{ gp.ly < -0.42f, static_cast<u8>(1 << 6), SlidePosition::Left,  0 },  // 817 LS Down (New Classics Star/Scratch)
				{ gp.ry >  0.42f, static_cast<u8>(1 << 6), SlidePosition::Right, 0 },  // 818 RS Up (New Classics Star/Scratch)
				{ gp.ry < -0.42f, static_cast<u8>(1 << 6), SlidePosition::Right, 0 },  // 819 RS Down (New Classics Star/Scratch)
			}};
			bool pressedAny = false;
			const double cbfTime = LiveInputChartTime();
			for (size_t i = 0; i < binds.size(); ++i)
			{
				const int id = 800 + static_cast<int>(i);
				if (binds[i].down && !padSlotHeld[i])
				{
					padSlotHeld[i] = true;
					session->Press({ id, binds[i].flag, binds[i].slide, binds[i].classicMask }, cbfTime);
					pressedAny = true;
				}
				else if (!binds[i].down && padSlotHeld[i])
				{
					padSlotHeld[i] = false;
					session->Release(id, cbfTime);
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
		case WM_SYSKEYDOWN:
            if(wParam!=VK_RETURN || !(lParam&(1LL<<29))) break;
            [[fallthrough]];
        case WM_KEYDOWN:
            if (!app) break;
            if(wParam==VK_F11 || msg==WM_SYSKEYDOWN) {
                if(!(lParam&(1LL<<30))) {
                    app->SetFullscreen(!app->borderless);
                    app->globalSettings.fullscreen=app->borderless;
                    if(app->session) app->session->SetSettings(app->globalSettings);
                    app->SaveSettings();
                }
                return 0;
            }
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
				default: return 0;
				}
				app->SyncAudioVolumes();
				app->globalSettings = app->session->PersistableSettings();
				app->modifiers.tapMode = app->globalSettings.tapMode;
				app->SaveSettings();
				app->ApplyCommands();
				app->FlushSounds();
				return 0;
			}
			for (const auto& k : kPlayKeys)
			{
				if (wParam == k.vk)
				{
					app->session->Press({ k.id, k.flag, k.slide }, app->LiveInputChartTime(static_cast<DWORD>(GetMessageTime())));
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
			}
			return 0;
		case WM_KEYUP:
			if (app && app->session)
			{
				for (const auto& k : kPlayKeys)
				{
					if (wParam == k.vk)
					{
						app->session->Release(k.id, app->LiveInputChartTime(static_cast<DWORD>(GetMessageTime())));
						return 0;
					}
				}
			}
			return 0;
		case WM_MOUSEWHEEL:
			if (app && app->appScreen != LauncherApp::AppScreen::Playing)
			{
				const short delta = GET_WHEEL_DELTA_WPARAM(wParam);
				if (app->appScreen == LauncherApp::AppScreen::Options && app->optionCursor == OptionMenu::ModsList)
				{
					app->modScrollOffset = RenderFrontendData::ModListLayout::ClampScroll(
						app->modScrollOffset + (delta > 0 ? -1 : 1), static_cast<i32>(app->modRoots.size()));
					app->TriggerUiSfx("se_ft_sys_select_01");
				}
				else if (app->appScreen == LauncherApp::AppScreen::ModuleSelect)
					app->HandleFrontendKey(delta > 0 ? VK_LEFT : VK_RIGHT);
				else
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
					// Direct drag-and-drop reordering in Options -> Mod Priority
					if (app->appScreen == LauncherApp::AppScreen::Options &&
						app->optionCursor == OptionMenu::ModsList &&
						!app->modRoots.empty() && app->renderHelper)
					{
						const auto fdata = app->FrontendData();
						const auto hit = HitTestFrontendUI(*app->renderHelper, fdata, world);
						if (hit.kind == FrontendHitKind::ModItem &&
							hit.index >= 0 && hit.index < static_cast<i32>(app->modRoots.size()))
						{
							using ML = RenderFrontendData::ModListLayout;
							const i32 visRow = hit.index - ML::ClampScroll(app->modScrollOffset, static_cast<i32>(app->modRoots.size()));
							app->modDragIndex = hit.index;
							app->modDragTarget = hit.index;
							app->modSelectedIndex = hit.index;
							app->modDragCursorY = world.y;
							app->modDragGrabOffsetY = world.y - ML::RowCenterY(visRow);
							app->TriggerUiSfx("se_ft_sys_select_01");
							SetCapture(hwnd);
							return 0;
						}
					}
					// SongSelect list supports live finger/mouse drag scrolling (disabled while Modifiers drawer is open)
					if (app->appScreen == LauncherApp::AppScreen::SongSelect && !app->modifiersOpen && !app->catalog.empty() &&
						world.x < 920.0f && world.y >= 110.0f && world.y <= 980.0f &&
						!(world.x <= 130.0f && world.y >= 955.0f))
					{
						app->songDragActive = true;
						app->songDragMoved = false;
						app->songDragLastY = world.y;
						app->songDragAccumY = 0.0f;
						app->songDragDownWorld = world;
						SetCapture(hwnd);
						return 0;
					}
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
					app->globalSettings = app->session->PersistableSettings();
					app->modifiers.tapMode = app->globalSettings.tapMode;
					app->SaveSettings();
					app->ApplyCommands();
					app->FlushSounds();
					return 0;
				}
				RECT rc {};
				GetClientRect(app->hwnd, &rc);
				const auto vp = AdaptiveViewport::FromFramebuffer(std::max<i32>(1, rc.right - rc.left), std::max<i32>(1, rc.bottom - rc.top));
				const double cbfTime = app->LiveInputChartTime(static_cast<DWORD>(GetMessageTime()));
				// Classic Gamepad Mode: dual diamonds (independent left/right!) + 4 diagonal 2-note combo zones + corner QUAD + slide zone
				if (app->session->Settings().classicControls)
				{
					const auto gp = ClassicGamepadLayout::FromViewport(vp);
					app->touchDragLastX = world.x;
					app->mouseTouchSwipeActive = gp.isSlideZone(world.x, world.y);
					const auto hit = gp.hitTest(world.x, world.y, app->session->HasActiveComboNoteOnScreen());
					if (hit.noteFlags != 0)
					{
						app->mousePressId = 900;
						app->session->Press({ app->mousePressId, hit.noteFlags, SlidePosition::None, hit.classicMask }, cbfTime);
						app->FlushSounds();
						return 0;
					}
					return 0;
				}
				// Full-width proportional Tap Mode zones (40%..100% height across vp.left..vp.right + upper/overlap slide zone)
				if (app->session->Modifiers().tapMode)
				{
					const auto tap = TapModeLayout::FromViewport(vp);
					app->touchDragLastX = world.x;
					app->mouseTouchSwipeActive = tap.isSlideZone(world.x, world.y) || world.y < tap.laneTopY;
					const int col = tap.hitTestLane(world.x, world.y);
					if (col >= 0)
					{
						app->mousePressId = 900 + col;
						app->session->Press({ app->mousePressId, static_cast<u8>(1 << col), SlidePosition::None }, cbfTime);
						app->FlushSounds();
						return 0;
					}
					return 0;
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
			if (app && app->appScreen == LauncherApp::AppScreen::Options &&
				app->optionCursor == OptionMenu::ModsList &&
				app->modDragIndex >= 0 && (wParam & MK_LBUTTON))
			{
				using ML = RenderFrontendData::ModListLayout;
				const float mx = static_cast<float>(static_cast<short>(LOWORD(lParam)));
				const float my = static_cast<float>(static_cast<short>(HIWORD(lParam)));
				const vec2 world = app->camera.ScreenToWorldSpace(vec2(mx, my));
				app->modDragCursorY = world.y;
				const i32 total = static_cast<i32>(app->modRoots.size());
				if (total > ML::kVisibleRows)
				{
					if (world.y < ML::kTopY + 26.0f && app->modScrollOffset > 0)
						app->modScrollOffset = ML::ClampScroll(app->modScrollOffset - 1, total);
					else if (world.y > ML::kTopY + ML::kVisibleRows * ML::kStride - 26.0f &&
						app->modScrollOffset < total - ML::kVisibleRows)
						app->modScrollOffset = ML::ClampScroll(app->modScrollOffset + 1, total);
				}
				const i32 newTarget = ML::TargetIndexForY(world.y - app->modDragGrabOffsetY, app->modScrollOffset, total);
				if (newTarget >= 0 && newTarget != app->modDragTarget)
				{
					app->modDragTarget = newTarget;
					app->TriggerUiSfx("se_ft_sys_select_01");
				}
				return 0;
			}
			if (app && app->appScreen == LauncherApp::AppScreen::SongSelect &&
				app->songDragActive && (wParam & MK_LBUTTON) && !app->catalog.empty())
			{
				const float mx = static_cast<float>(static_cast<short>(LOWORD(lParam)));
				const float my = static_cast<float>(static_cast<short>(HIWORD(lParam)));
				const vec2 world = app->camera.ScreenToWorldSpace(vec2(mx, my));
				app->songDragAccumY += (world.y - app->songDragLastY);
				app->songDragLastY = world.y;
				constexpr float kScrollStep = 74.0f;
				while (std::abs(app->songDragAccumY) >= kScrollStep)
				{
					const int step = (app->songDragAccumY < 0.0f) ? 1 : -1;
					const i32 count = static_cast<i32>(app->catalog.size());
					app->songCursor = (app->songCursor + step + count) % count;
					app->SyncCurrentSongModules();
					app->frontendSelectionElapsed = 0.0;
					app->frontendSelectionDirection = step;
					app->TriggerUiSfx("se_ft_music_selector_select_01");
					app->songDragAccumY -= (app->songDragAccumY < 0.0f ? -kScrollStep : kScrollStep);
					app->songDragMoved = true;
				}
				return 0;
			}
			if (app && app->session && app->appScreen == LauncherApp::AppScreen::Playing &&
				(app->session->Modifiers().tapMode || app->session->Settings().classicControls) &&
				(wParam & MK_LBUTTON) && app->mouseTouchSwipeActive)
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
						const double cbfTime = app->LiveInputChartTime(static_cast<DWORD>(GetMessageTime()));
						if (app->mouseSlideId >= 0)
							app->session->Release(app->mouseSlideId, cbfTime);
						app->mouseSlideId = wantedSlideId;
						app->session->Press({ app->mouseSlideId, static_cast<u8>(1 << slideBit), slidePos }, cbfTime);
						app->FlushSounds();
					}
					app->touchDragLastX = world.x;
				}
			}
			return 0;
		case WM_LBUTTONUP:
			if (app)
			{
				if (app->modDragIndex >= 0)
				{
					ReleaseCapture();
					const i32 fromIdx = app->modDragIndex;
					const i32 toIdx = app->modDragTarget;
					app->modDragIndex = -1;
					app->modDragTarget = -1;
					if (fromIdx != toIdx && toIdx >= 0 && toIdx < static_cast<i32>(app->modRoots.size()))
					{
						app->MoveModRoot(fromIdx, toIdx);
						app->TriggerUiSfx("se_ft_sys_enter_01");
					}
					return 0;
				}
				if (app->songDragActive)
				{
					ReleaseCapture();
					const bool dragged = app->songDragMoved;
					const vec2 downPt = app->songDragDownWorld;
					app->songDragActive = false;
					app->songDragMoved = false;
					app->songDragAccumY = 0.0f;
					if (!dragged && app->appScreen == LauncherApp::AppScreen::SongSelect)
						app->HandleFrontendClick(downPt.x, downPt.y);
					return 0;
				}
				app->mouseTouchSwipeActive = false;
				if (app->session)
				{
					const double cbfTime = app->LiveInputChartTime(static_cast<DWORD>(GetMessageTime()));
					if (app->mousePressId >= 0)
					{
						app->session->Release(app->mousePressId, cbfTime);
						app->mousePressId = -1;
					}
					if (app->mouseSlideId >= 0)
					{
						app->session->Release(app->mouseSlideId, cbfTime);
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
	const bool pv3dProbe = (argUtf8(1) == "--pv3d-probe" && wargc >= 5);
	const int pv3dProbeId = pv3dProbe ? std::atoi(argUtf8(2).c_str()) : -1;
	const double pv3dProbeTime = pv3dProbe ? std::atof(argUtf8(3).c_str()) : 20.0;
	const std::string pv3dProbeOut = pv3dProbe ? argUtf8(4) : std::string();
	const std::string probeChara = pv3dProbe ? argUtf8(5) : std::string();
	const int probeCostume = pv3dProbe ? std::atoi(argUtf8(6).c_str()) : 0;
	const bool longSmoke = (argUtf8(1) == "--smoke-long" || argUtf8(1) == "--mod-smoke-long" ||
		menuProbe || menuStabilityProbe || videoSoak);
	const bool smokeGuiOnly = (argUtf8(1) == "--smoke") || modSmokeOnly || longSmoke || pv3dProbe;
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

	// Always ensure local assets/ and mods/ directories exist next to the executable on launch.
	{
		std::error_code dirEc;
		const fs::path exeDir = ExeDir();
		fs::create_directories(exeDir / L"assets", dirEc);
		dirEc.clear();
		fs::create_directories(exeDir / L"mods", dirEc);
	}

	LauncherApp app;
	app.bypassLoadingScreen = smokeGuiOnly;
	app.settingsStore.SetPath(WideToUtf8((ExeDir() / L"settings.cfg").wstring()));
	app.recordStore.SetPath(WideToUtf8((ExeDir() / L"records.tsv").wstring()));
	app.favoriteStore.SetPath(WideToUtf8((ExeDir() / L"favorites.txt").wstring()));
	app.songModuleStore.SetPath(WideToUtf8((ExeDir() / L"song_modules.tsv").wstring()));
	const auto packagedMounts = ExeDir() / L"mods" / L"mounts.txt";
	std::vector<fs::path> mountFiles {ExeDir() / L"mods.txt", ExeDir().parent_path() / L"mods.txt"};
	if (fs::is_regular_file(packagedMounts)) mountFiles = {packagedMounts};
	auto normalizeModRoot = [](const fs::path& p) -> fs::path {
		std::error_code ec;
		// Keep parent mod folder intact when it also contains language/platform overlay folders (e.g. rom_steam_en/)
		if (fs::is_directory(p / L"rom_steam_en", ec) || fs::is_directory(p / L"rom_steam", ec) ||
			fs::is_directory(p / L"rom_switch_en", ec) || fs::is_directory(p / L"rom_switch", ec) ||
			fs::is_directory(p / L"rom_ps4_en", ec) || fs::is_directory(p / L"rom_ps4", ec))
			return p;
		const fs::path nested = p / L"rom";
		if (fs::is_directory(nested, ec))
		{
			if (fs::is_regular_file(nested / L"stage_data.bin", ec) ||
				fs::is_directory(nested / L"sound", ec) ||
                fs::is_directory(nested / L"objset", ec) ||
				fs::is_directory(nested / L"auth_3d", ec) ||
				fs::is_directory(nested / L"2d", ec))
				return nested;
			for (fs::directory_iterator dit(nested, ec), dend; !ec && dit != dend; dit.increment(ec))
				if (dit->is_regular_file(ec) && IsPvDbFileName(PathToUtf8(dit->path().filename())))
					return nested;
		}
		return p;
	};
	auto appendUniqueModRoot = [&](const fs::path& rawPath) {
		if (rawPath.empty()) return;
		std::error_code ec;
		fs::path norm = fs::weakly_canonical(rawPath, ec);
		if (ec || norm.empty()) norm = rawPath.lexically_normal();
		norm.make_preferred();
		for (const auto& existing : app.modRoots) {
			std::error_code eqEc;
			if (fs::equivalent(PathFromUtf8(existing), norm, eqEc) && !eqEc)
				return;
		}
		const std::string utf8Root = PathToUtf8(norm);
		if (std::find(app.modRoots.begin(), app.modRoots.end(), utf8Root) == app.modRoots.end())
			app.modRoots.push_back(utf8Root);
	};
	// Any new mod folders placed directly into <exe>/mods/ (not yet listed in mounts.txt)
	// are mounted at higher priority so newly dropped UI/song mods take effect immediately;
	// reordering in Options -> Mod Priority persists the full ordered list to mounts.txt.
	std::vector<fs::path> mountFileRoots;
	for (const auto& config : mountFiles) {
		std::istringstream lines(IO::File::ReadAllText(WideToUtf8(config.wstring())));
		std::string line;
		while (std::getline(lines, line)) {
			if (line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);
			const auto begin = line.find_first_not_of(" \t\r");
			if (begin == line.npos || line[begin] == '#') continue;
			line = line.substr(begin, line.find_last_not_of(" \t\r") - begin + 1);
			const auto root = PathFromUtf8(line);
			mountFileRoots.push_back(normalizeModRoot(root.is_absolute() ? root : config.parent_path() / root));
		}
	}
	if (modArguments.empty())
	{
		std::error_code ec;
		const fs::path modsDir = ExeDir() / L"mods";
		if (fs::is_directory(modsDir, ec))
		{
			std::vector<fs::path> subdirs;
			for (const auto& entry : fs::directory_iterator(modsDir, ec))
				if (entry.is_directory(ec)) subdirs.push_back(normalizeModRoot(entry.path()));
			std::sort(subdirs.begin(), subdirs.end());
			for (const auto& dir : subdirs)
			{
				bool listedInMounts = false;
				for (const auto& mr : mountFileRoots)
				{
					std::error_code eqEc;
					if (fs::equivalent(dir, mr, eqEc) && !eqEc) { listedInMounts = true; break; }
				}
				if (!listedInMounts)
					appendUniqueModRoot(dir);
			}
		}
	}
	for (const auto& resolved : mountFileRoots)
		appendUniqueModRoot(resolved);
	for (const auto& argMod : modArguments)
		appendUniqueModRoot(normalizeModRoot(PathFromUtf8(argMod)));
	for (const auto* name : { L"rom", L"MEGA" }) {
		const auto folder = ExeDir() / L"assets" / name;
		std::error_code ec;
		if (fs::is_directory(folder, ec)) appendUniqueModRoot(normalizeModRoot(folder));
	}
	SetGlobalModRoots(app.modRoots);
	app.devRomDir = FindDevRomDir(argDevRom);
	if (app.devRomDir.empty())
	{
		if (!selfTestOnly)
			MessageBoxW(nullptr, L"Could not locate dev_rom folder (2d/, sound/, fontmap.farc).", L"Project Diva Future Tone", MB_ICONERROR);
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
			MessageBoxW(nullptr, L"Failed to load dev_rom/sound HEVAG SFX archives.", L"Project Diva Future Tone", MB_ICONERROR);
		else
			std::fprintf(stderr, "DevRomSfx load failed\n");
		return 1;
	}
	app.LoadCustomSfxOverrides();
	app.LoadImportedSounds();
    if(selfTestOnly && std::getenv("MOD_CHECK")) {
        const auto modules=Comfy::Diva3D::Diva3DPvPlayer::LoadModuleCatalog(app.modRoots);
        for(const auto& m:modules) if(m.id>=1000)
            std::printf("[module] %d %s %d %s\n",m.id,m.chara.c_str(),m.cosId,m.name.c_str());
        for(const auto& name:app.devRomSfx.buttonNames) if(name.find(" / ")!=std::string::npos) {
            const auto it=app.buttonAudio.Sources().find(name);
            if(it!=app.buttonAudio.Sources().end()) {
                const auto& pcm=*it->second;
                std::printf("[mod clip] %s %u Hz %u channels %.3fs\n",name.c_str(),pcm.rate,pcm.channels,pcm.Duration());
            }
        }
    }

	const std::string initialChart = FindDefaultChart(argChart);
	if (initialChart.empty() && app.modRoots.empty())
	{
		if (!selfTestOnly)
			MessageBoxW(nullptr, L"No .dsc chart found in chart/ or AndroidPort/app/src/main/assets/.", L"Project Diva Future Tone", MB_ICONERROR);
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
		std::string mp4Path = FindMatchingMedia(initialChart, ".mp4", {});
		if (mp4Path.empty()) mp4Path = FindMatchingMedia(initialChart, ".usm", {});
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
		L"Project Diva Future Tone",
		WS_OVERLAPPEDWINDOW | WS_VISIBLE,
		CW_USEDEFAULT, CW_USEDEFAULT,
		rect.right - rect.left, rect.bottom - rect.top,
		nullptr, nullptr, hInst, &app);
	if (!app.hwnd) return 1;
	app.gamepad.SetWindow(app.hwnd);
	app.LoadRendererSettings();
	if (!smokeGuiOnly) app.ApplyWindowSize(0);
    if(smokeGuiOnly && std::getenv("WINDOW_CHECK")) {
        RECT before{},after{},full{};
        GetWindowRect(app.hwnd,&before);
        app.SetFullscreen(true);
        GetWindowRect(app.hwnd,&full);
        app.SetFullscreen(false);
        GetWindowRect(app.hwnd,&after);
        std::printf("[window] fullscreen %ldx%ld restored=%d\n",full.right-full.left,full.bottom-full.top,int(EqualRect(&before,&after)));
    }

	app.hdc = GetDC(app.hwnd);
	PIXELFORMATDESCRIPTOR pfd {};
	pfd.nSize = sizeof(pfd);
	pfd.nVersion = 1;
	pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
	pfd.iPixelType = PFD_TYPE_RGBA;
	pfd.cColorBits = 32;
	pfd.cAlphaBits = 8;
	pfd.cDepthBits = 24;
	pfd.cStencilBits = 8;
	const int pf = ChoosePixelFormat(app.hdc, &pfd);
	SetPixelFormat(app.hdc, pf, &pfd);
	HGLRC legacyGl = wglCreateContext(app.hdc);
	wglMakeCurrent(app.hdc, legacyGl);
	app.glrc = legacyGl;
	{
		using PFNWGLCREATECONTEXTATTRIBSARBPROC = HGLRC(WINAPI*)(HDC, HGLRC, const int*);
		constexpr int WGL_CONTEXT_MAJOR_VERSION_ARB = 0x2091;
		constexpr int WGL_CONTEXT_MINOR_VERSION_ARB = 0x2092;
		constexpr int WGL_CONTEXT_PROFILE_MASK_ARB = 0x9126;
		constexpr int WGL_CONTEXT_CORE_PROFILE_BIT_ARB = 0x00000001;
		if (auto createAttribs = reinterpret_cast<PFNWGLCREATECONTEXTATTRIBSARBPROC>(wglGetProcAddress("wglCreateContextAttribsARB")))
		{
			for (int major : { 4, 3 })
			{
				const int attribs[] = {
					WGL_CONTEXT_MAJOR_VERSION_ARB, major,
					WGL_CONTEXT_MINOR_VERSION_ARB, 3,
					WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
					0
				};
				if (HGLRC core = createAttribs(app.hdc, nullptr, attribs))
				{
					wglMakeCurrent(app.hdc, core);
					wglDeleteContext(legacyGl);
					app.glrc = core;
					break;
				}
			}
		}
	}

	using PFNWGLSWAPINTERVALEXTPROC = BOOL(WINAPI*)(int);
	if (auto wglSwapInterval = reinterpret_cast<PFNWGLSWAPINTERVALEXTPROC>(wglGetProcAddress("wglSwapIntervalEXT")))
		wglSwapInterval(0);

	app.glBackend = std::make_shared<DesktopGlRender2DBackend>();
	if (!app.glBackend->InitGL())
	{
		MessageBoxW(app.hwnd, L"OpenGL 3.3 initialization failed.", L"Project Diva Future Tone", MB_ICONERROR);
		return 1;
	}
	app.renderer = std::make_unique<Render::Renderer2D>();
	SetRenderer2DBackend(*app.renderer, app.glBackend);
	app.renderTarget = Render::Renderer2D::CreateRenderTarget();
	app.renderHelper = std::make_unique<Studio::Editor::TargetRenderHelper>();
	app.pv3dPlayer.SetShaderCacheDirectory(PathToUtf8(ExeDir() / L".shader_cache"));
	RECT initialClient {};
	GetClientRect(app.hwnd, &initialClient);
	if (app.pv3dPlayer.InitGL(initialClient.right, initialClient.bottom, app.glBackend, app.renderer.get()))
	{
		// Pass only official/base Mega Mix+ ROM roots to baseRomRoots so third-party mods
		// (like custom song packs reusing official PV IDs) never pollute official 3D PVs.
		std::vector<std::string> base3dRoots;
		std::error_code ec;
		for (const auto& r : app.modRoots)
		{
			const fs::path p = PathFromUtf8(r);
			const bool isOfficial = fs::is_regular_file(p / "stage_data.bin", ec) || fs::is_regular_file(p / "pv_db_switch.txt", ec) ||
				fs::is_regular_file(p / "rom" / "pv_db_switch.txt", ec) ||
				fs::is_directory(p / "rom_steam", ec) ||
				fs::is_directory(p / "rom_ps4", ec);
			if (isOfficial || fs::is_regular_file(p/"mod_chritm_prop.farc",ec))
                base3dRoots.push_back(r);
		}
		app.pv3dPlayer.SetRomRoots(base3dRoots);
	}

	if (!WaitTargetRenderHelperLoaded(*app.renderHelper, *app.renderer))
	{
		if (!smokeGuiOnly)
			MessageBoxW(app.hwnd, L"Failed to load TargetRenderHelper dev_rom assets.", L"Project Diva Future Tone", MB_ICONERROR);
		else
			std::fprintf(stderr, "Failed to load TargetRenderHelper dev_rom assets.\n");
		return 1;
	}

	app.audioEngine.Start(app.buttonAudio);
	if (!smokeGuiOnly)
	{
		app.LoadSavedSettings();
        app.SetFullscreen(app.globalSettings.fullscreen);
		app.LoadMenuBgm();
		if (app.gamepad.Poll(0.0))
		{
			app.globalSettings.tapMode = false;
			app.globalSettings.classicControls = false;
			app.modifiers.tapMode = false;
		}
	}
	app.renderHelper->SetGameTheme(app.gameTheme);
	app.ScanCatalog(initialChart);
	std::printf("Catalog: %zu songs; mounted mod roots=%zu\n", app.catalog.size(), app.modRoots.size());
	if (pv3dProbe)
	{
		const auto it = std::find_if(app.catalog.begin(), app.catalog.end(), [&](const auto& row) {
			return row.ui.pvId == pv3dProbeId && row.isBaseGamePack;
		});
		const std::string perRoot = (it != app.catalog.end()) ? it->ui.artworkRoot : std::string();
		const std::string chartP = (it != app.catalog.end()) ? it->variants[it->ui.difficulty].chart : std::string();
		if (!probeChara.empty() && probeCostume > 0)
			app.pv3dPlayer.SetModuleOverrides({{probeChara, probeCostume}});
		std::printf("[PV_AVAILABLE] %d\n", app.pv3dPlayer.Has3DPv(pv3dProbeId, perRoot, false));
		if (!app.pv3dPlayer.LoadPV(pv3dProbeId, perRoot, chartP))
		{
			std::fprintf(stderr, "pv3d-probe failed to load PV %03d\n", pv3dProbeId);
			return 1;
		}
		RECT bounds {};
		GetClientRect(app.hwnd, &bounds);
		const int w = std::max(1, static_cast<int>(bounds.right - bounds.left));
		const int h = std::max(1, static_cast<int>(bounds.bottom - bounds.top));
		// Step 20 frames around target time so physics & auto-exposure settle authentically
		const bool sweep = std::getenv("PV_PROBE_FROM_START")!=nullptr;
        const int steps = sweep ? std::clamp(int(pv3dProbeTime*60.0),0,36000) : 19;
        for (int k = steps; k >= 0; --k)
        {
            if(auto aa=std::getenv("PV_AA")) app.pv3dPlayer.SetAntiAliasing(std::atoi(aa));
            app.pv3dPlayer.SetMegaMix(app.globalSettings.megaMix || std::getenv("PV_MEGA_MIX"));
            app.pv3dPlayer.RenderAtSongTime(std::max(0.0, pv3dProbeTime - k / 60.0), w, h);
            if (!sweep || k==0) SwapBuffers(app.hdc);
		}
		std::vector<u8> pixels(static_cast<size_t>(w) * h * 3);
		glReadBuffer(GL_FRONT);
		glPixelStorei(GL_PACK_ALIGNMENT, 1);
		glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());
		std::ofstream out(PathFromUtf8(pv3dProbeOut), std::ios::binary);
		out << "P6\n" << w << " " << h << "\n255\n";
		for (int y = h - 1; y >= 0; --y)
			out.write(reinterpret_cast<const char*>(pixels.data() + static_cast<size_t>(y) * w * 3), static_cast<std::streamsize>(w) * 3);
		std::printf("pv3d-probe OK: PV %03d @ %.2fs -> %s (%dx%d)\n", pv3dProbeId, pv3dProbeTime, pv3dProbeOut.c_str(), w, h);
		app.pv3dPlayer.DestroyGL();
		app.audioEngine.Stop();
		app.glBackend->DestroyGL();
		return 0;
	}
	if (modSmokeOnly) {
		if (const char* styleEnv = std::getenv("MOD_SMOKE_STYLE"))
		{
			const int st = std::clamp(std::atoi(styleEnv), 0, 2);
			app.globalSettings.playStyle = static_cast<PlayStyleMode>(st);
			app.RebuildFilteredCatalog(false);
		}
		int wantPv = -1;
		if (const char* pvEnv = std::getenv("MOD_SMOKE_PV"))
			wantPv = std::atoi(pvEnv);
		const auto it = std::find_if(app.catalog.begin(), app.catalog.end(), [&](const auto& row) {
			if (wantPv >= 0) return row.ui.pvId == wantPv;
			return !row.ui.artworkRoot.empty();
		});
		if (it == app.catalog.end()) { std::fprintf(stderr, "No playable mod songs (wantPv=%d)\n", wantPv); return 1; }
		app.songCursor = static_cast<i32>(std::distance(app.catalog.begin(), it));
		if (!app.StartSelectedCatalogSong(true)) return 1;
		i32 vfw = 0, vfh = 0;
		std::size_t nonZeroPixels = 0;
		if (app.videoDecoder.IsOpen())
		{
			std::vector<u8> vf;
			app.videoDecoder.SetTargetTime(1.0);
			for (int r = 0; r < 150; ++r)
			{
				if (app.videoDecoder.CopyLatestFrame(vf, vfw, vfh) && vfw > 0 && vfh > 0)
				{
					for (std::size_t k = 0; k + 3 < vf.size(); k += 64)
						if (vf[k] != 0 || vf[k + 1] != 0 || vf[k + 2] != 0) ++nonZeroPixels;
					break;
				}
				Sleep(10);
			}
		}
		std::printf("Mod bundle: %s (pv=%d) difficulty=%d ogg=%d video=%d (%dx%d nonZero=%zu) pv3d=%d ncStyle=%d\n",
			it->ui.displayTitle.c_str(), it->ui.pvId, it->ui.difficulty,
			app.hasSongAudio, app.videoDecoder.IsOpen(), vfw, vfh, nonZeroPixels,
			app.pv3dPlayer.IsLoaded(), static_cast<int>(app.globalSettings.playStyle));
		if (!app.hasSongAudio || (!app.videoDecoder.IsOpen() && !app.pv3dPlayer.IsLoaded())) return 1;
		if (app.videoDecoder.IsOpen() && (vfw <= 0 || vfh <= 0)) return 1;
	}
	else if (menuProbe)
	{
		app.appScreen = LauncherApp::AppScreen::SongSelect;
		app.frontendAnimElapsed = 1.0;
	}
	else if (menuStabilityProbe)
	{
		app.appScreen = LauncherApp::AppScreen::MainMenu;
		app.frontendAnimElapsed = app.frontendSelectionElapsed = 1.0;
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

		if (!smokeGuiOnly && app.globalSettings.fpsLimit > 0) {
			static HANDLE s_hiResTimer = CreateWaitableTimerExW(nullptr, nullptr, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */, TIMER_ALL_ACCESS);
			const double targetTime = prevTime + 1.0 / app.globalSettings.fpsLimit;
			double remaining = targetTime - WallSeconds();
			if (remaining > 0.0015) {
				if (s_hiResTimer) {
					LARGE_INTEGER due {};
					due.QuadPart = -static_cast<LONGLONG>((remaining - 0.0010) * 1e7);
					if (SetWaitableTimer(s_hiResTimer, &due, 0, nullptr, nullptr, FALSE))
						WaitForSingleObject(s_hiResTimer, INFINITE);
				} else {
					std::this_thread::sleep_for(std::chrono::duration<double>(remaining - 0.0015));
				}
			}
			while (WallSeconds() < targetTime)
				YieldProcessor();
		}
		const double now = WallSeconds();
		const double dt = std::clamp(now - prevTime, 0.0, 0.05);
		prevTime = now;
		if (!smokeGuiOnly)
			app.HandleGamepadFrame(dt);
		if (menuProbe && std::getenv("MODULE_MOTION_PROBE")) {
            if (!smokeFrames) {
                app.SyncCurrentSongModules();
                app.RebuildFilteredModules();
                app.appScreen=LauncherApp::AppScreen::ModuleSelect;
                app.frontendAnimElapsed=0;
            }
            if(smokeFrames && smokeFrames%48==0) app.HandleFrontendKey(VK_RIGHT);
        } else if (menuProbe && std::getenv("SOUND_LIST_PROBE")) {
            app.appScreen = LauncherApp::AppScreen::Customization;
            app.customPage = smokeFrames < 30 ? 0 : smokeFrames < 60 ? 2 : 1;
            app.customCursor = smokeFrames>=210 ? 6 : 0;
            if(smokeFrames>=210) app.customPage=2;
            app.soundCategory = smokeFrames < 60 || smokeFrames>=210 ? 0 : 1 + (smokeFrames - 60) / 50;
            if(app.soundCategory) app.BuildSoundRows(app.soundCategory);
            app.frontendAnimElapsed = app.frontendSelectionElapsed = 1.0;
        } else if (menuProbe && std::getenv("OPTIONS_PROBE")) {
            const int page = smokeFrames / 30;
            constexpr int cursors[] = {100,103,20,21,7,1,100,100};
            app.appScreen = page < 6 ? LauncherApp::AppScreen::Options : LauncherApp::AppScreen::MainMenu;
            app.optionCursor = cursors[page];
            app.globalSettings.soundTheme = page % 3;
            app.globalSettings.megaMix = page == 1;
            if (smokeFrames % 30 == 0) {
                app.LoadMenuBgm();
                fprintf(stderr, "BGM theme %d menu %d result %d\n", page % 3,
                    !!app.menuBgmBuffer, !!app.resultBgmBuffer);
            }
            app.frontendAnimElapsed = app.frontendSelectionElapsed = 1.0;
        }
        else if (menuProbe && smokeFrames > 0) {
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

	app.pv3dPlayer.DestroyGL();
	app.videoDecoder.Close();
	app.audioEngine.Stop();
	app.glBackend->DestroyGL();
	wglMakeCurrent(nullptr, nullptr);
	wglDeleteContext(app.glrc);
	ReleaseDC(app.hwnd, app.hdc);
	return 0;
}
