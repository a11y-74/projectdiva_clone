#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <GL/gl.h>

#include "Diva3DRenderer.h"
#include "DivaA3DC.h"
#include "DivaMotion.h"
#include "Dsc.h"
#include "DesktopGlRender2DBackend.h"
#include "PortableRenderer2D.h"
#include "WinMediaPlayer.h"
#include "ButtonAudio.h"
#include "PortablePath.h"
#include "IO/Archive/FArc.h"
#include "IO/File.h"
#include "IO/Stream/MemoryStream.h"
#include "IO/Stream/Manipulator/StreamReader.h"
#include "Graphics/Auth3D/ObjSet.h"
#include "Graphics/Auth2D/Aet/AetSet.h"
#include "Graphics/Auth2D/SprSet.h"
#include "Graphics/TexSet.h"
#include "Render/Core/Renderer2D/Renderer2D.h"
#include "Render/Core/Renderer2D/AetRenderer.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace fs = std::filesystem;
using namespace Comfy;
using namespace Comfy::Diva3D;

namespace
{
	using PFNWGLCREATECONTEXTATTRIBSARBPROC = HGLRC(WINAPI*)(HDC, HGLRC, const int*);
	using PFNWGLSWAPINTERVALEXTPROC = BOOL(WINAPI*)(int);

	constexpr int WGL_CONTEXT_MAJOR_VERSION_ARB = 0x2091;
	constexpr int WGL_CONTEXT_MINOR_VERSION_ARB = 0x2092;
	constexpr int WGL_CONTEXT_PROFILE_MASK_ARB  = 0x9126;
	constexpr int WGL_CONTEXT_CORE_PROFILE_BIT_ARB = 0x00000001;

	double WallSeconds()
	{
		static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
		LARGE_INTEGER now;
		QueryPerformanceCounter(&now);
		return static_cast<double>(now.QuadPart) / static_cast<double>(freq.QuadPart);
	}

	std::string WideToUtf8(const std::wstring& w)
	{
		if (w.empty()) return {};
		const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
		std::string s(static_cast<size_t>(std::max(0, n)), '\0');
		if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
		return s;
	}

	std::wstring Utf8ToWide(const std::string& s)
	{
		if (s.empty()) return {};
		const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
		std::wstring w(static_cast<size_t>(std::max(0, n)), L'\0');
		if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
		return w;
	}

	std::string ToLower(std::string s)
	{
		for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return s;
	}

	bool ReadFileBytes(const fs::path& p, std::vector<u8>& out)
	{
		std::ifstream in(p, std::ios::binary | std::ios::ate);
		if (!in) return false;
		const auto sz = in.tellg();
		if (sz <= 0) return false;
		in.seekg(0, std::ios::beg);
		out.resize(static_cast<size_t>(sz));
		return static_cast<bool>(in.read(reinterpret_cast<char*>(out.data()), sz));
	}

	struct LoadedObjPair
	{
		std::unique_ptr<Graphics::ObjSet> cpu;
		std::shared_ptr<GpuObjSet> gpu;
	};

	bool LoadObjSetFromFArc(const fs::path& farcPath, Diva3DRenderer& renderer, bool isCharacter, LoadedObjPair& out)
	{
		const std::string utf8Path = WideToUtf8(farcPath.wstring());
		auto farc = IO::FArc::Open(utf8Path);
		if (!farc)
		{
			std::fprintf(stderr, "[PV3D] Failed to open FArc: %s\n", utf8Path.c_str());
			return false;
		}
		const IO::FArcEntry* objEntry = nullptr;
		const IO::FArcEntry* texEntry = nullptr;
		for (const auto& e : farc->GetEntries())
		{
			const std::string lo = ToLower(e.Name);
			if ((lo.size() >= 8 && lo.compare(lo.size() - 8, 8, "_obj.bin") == 0) ||
				(lo.size() >= 4 && lo.compare(lo.size() - 4, 4, ".osd") == 0))
				objEntry = &e;
			else if ((lo.size() >= 8 && lo.compare(lo.size() - 8, 8, "_tex.bin") == 0) ||
				(lo.size() >= 4 && lo.compare(lo.size() - 4, 4, ".txd") == 0))
				texEntry = &e;
		}
		if (!objEntry)
		{
			std::fprintf(stderr, "[PV3D] No *_obj.bin in %s (%zu entries:", utf8Path.c_str(), farc->GetEntries().size());
			for (const auto& e : farc->GetEntries())
				std::fprintf(stderr, " '%s'(%zu)", e.Name.c_str(), e.OriginalSize);
			std::fprintf(stderr, ")\n");
			return false;
		}

		auto objSet = std::make_unique<Graphics::ObjSet>();
		objSet->Name = WideToUtf8(farcPath.stem().wstring());

		// Parse ObjSet
		{
			auto buf = objEntry->ReadArray();
			IO::MemoryStream ms;
			ms.FromBuffer(objEntry->OriginalSize, [&](void* dst, size_t sz) { std::memcpy(dst, buf.get(), sz); });
			IO::StreamReader reader(ms);
			if (objSet->Read(reader) != IO::StreamResult::Success)
			{
				std::fprintf(stderr, "[PV3D] Failed to parse ObjSet %s inside %s\n", objEntry->Name.c_str(), utf8Path.c_str());
				return false;
			}
		}

		// Parse TexSet
		if (texEntry)
		{
			auto tbuf = texEntry->ReadArray();
			IO::MemoryStream tms;
			tms.FromBuffer(texEntry->OriginalSize, [&](void* dst, size_t sz) { std::memcpy(dst, tbuf.get(), sz); });
			IO::StreamReader treader(tms);
			objSet->TexSet = std::make_unique<Graphics::TexSet>();
			objSet->TexSet->Read(treader);
		}

		auto gpu = renderer.UploadObjSet(*objSet, isCharacter);
		size_t totalMeshes = 0, totalTris = 0;
		for (const auto& o : objSet->Objects)
		{
			totalMeshes += o.Meshes.size();
			for (const auto& m : o.Meshes)
				for (const auto& s : m.SubMeshes)
					totalTris += s.GetIndexCount() / 3;
		}
		std::printf("[PV3D] Loaded %s: %zu objs, %zu meshes, ~%zu tris, %zu textures\n",
			objSet->Name.c_str(), objSet->Objects.size(), totalMeshes, totalTris,
			objSet->TexSet ? objSet->TexSet->Textures.size() : 0);
		out.cpu = std::move(objSet);
		out.gpu = std::move(gpu);
		return true;
	}

	struct PvFieldDef
	{
		std::string stage;
		std::string aetFront;
		std::string aetBack;
		std::string light;
		std::vector<std::string> auth3dList;
		std::vector<i32> auth3dFrameList;
	};

	struct PvFieldEvent
	{
		double dscSec = 0.0;
		int fieldId = 1;
	};

	struct PvDispEvent
	{
		double dscSec = 0.0;
		bool visible = true;
	};

	struct PvMetadata
	{
		int pvId = 629;
		std::string title;
		std::string stageName;
		std::string songFile;
		std::string motionName;
		std::string chara = "MIK";
		int pvCostume = 1;
		std::unordered_map<int, PvFieldDef> fields;
		std::unordered_map<int, std::string> lyrics;
	};

	struct Pv3DApp
	{
		HWND hwnd = nullptr;
		HDC hdc = nullptr;
		HGLRC glrc = nullptr;
		i32 width = 1280;
		i32 height = 720;
		bool quit = false;

		std::vector<fs::path> romRoots;
		std::vector<int> availablePvIds;
		int currentPvId = 629;
		PvMetadata pvMeta {};

		Diva3DRenderer renderer;
		SceneLighting lighting {};

		// 2D AET/SPR overlay renderer (PV title cards, infographics, HUD effects)
		std::shared_ptr<PortableDsc::DesktopGlRender2DBackend> glBackend2D;
		std::unique_ptr<Render::Renderer2D> renderer2D;
		std::unique_ptr<Render::AetRenderer> aetRenderer;
		std::unique_ptr<Graphics::Aet::AetSet> pvAetSet;
		std::unique_ptr<Graphics::SprSet> pvSprSet;

		// Stage + Stage HRC + Character module parts
		std::vector<LoadedObjPair> stageSets;
		std::vector<LoadedObjPair> charaSets;
		std::vector<A3DCFile> stageAnims;
		std::unordered_map<std::string, size_t> stageAnimByName;
		A3DCFile cameraAnim;
		MotDatabase motDb;
		MotClip charaMotion;
		bool hasCharaMotion = false;
		DivaHumanoidRig charaRig;

		// DSC PV Timeline (CHANGE_FIELD, MUSIC_PLAY, DATA_CAMERA, SET_MOTION, MIKU_DISP)
		double dscMusicStartSec = 0.0;
		double dscCameraStartSec = 0.0;
		double dscMotionStartSec = 0.0;
		std::vector<PvFieldEvent> dscFieldEvents;
		std::vector<PvDispEvent> dscMikuDispEvents;

		// Synchronized OGG song audio
		PortableDsc::ButtonAudio dummyBtnAudio;
		PortableDsc::WinAudioEngine audioEngine;
		std::shared_ptr<PortableDsc::SongAudioBuffer> songBuffer;
		bool audioEnabled = true;

		// Playback & Camera controls
		bool playing = true;
		double playbackTime = 0.0;
		double durationSec = 180.0;
		bool freeCam = false;
		f32 freeYaw = 0.0f;
		f32 freePitch = 0.14f;
		f32 freeDist = 3.1f;
		vec3 freeTarget = vec3(0.0f, 1.05f, 0.0f);
		bool draggingL = false;
		bool draggingR = false;
		POINT lastMouse {};

		static bool IsPlainFArcFile(const fs::path& p)
		{
			std::ifstream in(p, std::ios::binary);
			if (!in) return false;
			char magic[4] = {};
			in.read(magic, 4);
			if (in.gcount() < 4) return false;
			return (std::memcmp(magic, "FARC", 4) == 0 ||
			        std::memcmp(magic, "FArC", 4) == 0 ||
			        std::memcmp(magic, "FArc", 4) == 0);
		}

		static bool IsPlainOggFile(const fs::path& p)
		{
			std::ifstream in(p, std::ios::binary);
			if (!in) return false;
			char magic[4] = {};
			in.read(magic, 4);
			return in.gcount() == 4 && std::memcmp(magic, "OggS", 4) == 0;
		}

		fs::path FindAsset(const std::string& relPath, bool* outFoundEncrypted = nullptr) const
		{
			std::error_code ec;
			const std::string lower = ToLower(relPath);
			const bool isFarc = lower.size() > 5 && lower.compare(lower.size() - 5, 5, ".farc") == 0;
			const bool isOgg = lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".ogg") == 0;
			for (const auto& root : romRoots)
			{
				const fs::path p = root / Utf8ToWide(relPath);
				if (!fs::is_regular_file(p, ec)) continue;
				if (isFarc && !IsPlainFArcFile(p))
				{
					if (outFoundEncrypted) *outFoundEncrypted = true;
					continue;
				}
				if (isOgg && !IsPlainOggFile(p))
				{
					if (outFoundEncrypted) *outFoundEncrypted = true;
					continue;
				}
				return p;
			}
			return {};
		}

		void DiscoverRomRoots(const std::vector<std::string>& cliRoms)
		{
			std::error_code ec;
			auto tryAdd = [&](const fs::path& p) {
				if (fs::is_directory(p, ec))
				{
					// Verify not already added
					for (const auto& existing : romRoots)
						if (fs::equivalent(existing, p, ec)) return;
					romRoots.push_back(p);
					std::printf("[PV3D] Mounted ROM layer: %s\n", WideToUtf8(p.wstring()).c_str());
				}
			};
			auto addGameLayout = [&](const fs::path& base) {
				tryAdd(base);
				tryAdd(base / L"rom");
				tryAdd(base / L"rom_ps4_patch" / L"rom");
				tryAdd(base / L"rom_ps4" / L"rom");
				tryAdd(base / L"rom_steam" / L"rom");
				tryAdd(base / L"rom_switch" / L"rom");
			};
			for (const auto& r : cliRoms)
				addGameLayout(Utf8ToWide(r));

			// Auto-mount unpacked ROM folder ("Новая папка") and diva_main if present
			const fs::path mmRoot = L"e:\\SteamLibrary\\steamapps\\common\\Hatsune Miku Project DIVA Mega Mix Plus";
			addGameLayout(mmRoot / L"Новая папка");
			addGameLayout(mmRoot / L"diva_main");

			// Default Mega Mix+ mods with unencrypted 3D stages, cameras, motions, and modules
			const fs::path mmMods = mmRoot / L"mods";
			tryAdd(mmMods / L"X Song Pack" / L"rom");
			tryAdd(mmMods / L"EdenProject_Core" / L"rom");
		}

		void ScanAvailablePVs()
		{
			availablePvIds.clear();
			std::error_code ec;
			for (const auto& root : romRoots)
			{
				const fs::path authDir = root / L"auth_3d";
				if (!fs::is_directory(authDir, ec)) continue;
				for (const auto& ent : fs::directory_iterator(authDir, ec))
				{
					if (!ent.is_regular_file()) continue;
					const std::string fn = ToLower(WideToUtf8(ent.path().filename().wstring()));
					if (fn.rfind("campv", 0) == 0 && fn.size() > 10 && fn.compare(fn.size() - 5, 5, ".farc") == 0)
					{
						if (!IsPlainFArcFile(ent.path())) continue;
						const int id = std::atoi(fn.c_str() + 5);
						if (id > 0 && std::find(availablePvIds.begin(), availablePvIds.end(), id) == availablePvIds.end())
							availablePvIds.push_back(id);
					}
				}
			}
			std::sort(availablePvIds.begin(), availablePvIds.end());
		}

		void LoadPvMetadata(int pvId)
		{
			pvMeta = {};
			pvMeta.pvId = pvId;
			char prefix[32];
			std::snprintf(prefix, sizeof(prefix), "pv_%03d.", pvId);
			const std::string pref(prefix);

			auto scanTxt = [&](const fs::path& p) {
				std::ifstream in(p);
				if (!in) return;
				std::string line;
				while (std::getline(in, line))
				{
					if (!line.empty() && line.back() == '\r') line.pop_back();
					if (line.rfind(pref, 0) != 0) continue;
					const auto eq = line.find('=');
					if (eq == std::string::npos) continue;
					const std::string key = line.substr(pref.size(), eq - pref.size());
					const std::string val = line.substr(eq + 1);
					if (key == "song_name_en" && !val.empty()) pvMeta.title = val;
					else if (key == "song_name" && pvMeta.title.empty()) pvMeta.title = val;
					else if (key == "song_file_name" && pvMeta.songFile.empty()) pvMeta.songFile = val;
					else if (key == "motion.01" && pvMeta.motionName.empty()) pvMeta.motionName = val;
					else if (key == "performer.0.chara") pvMeta.chara = val;
					else if (key == "performer.0.pv_costume") pvMeta.pvCostume = std::atoi(val.c_str());
					else if (key.rfind("lyric.", 0) == 0)
					{
						const int lid = std::atoi(key.c_str() + 6);
						if (lid > 0 && pvMeta.lyrics[lid].empty()) pvMeta.lyrics[lid] = val;
					}
					else if (key.rfind("field.", 0) == 0 && key != "field.length")
					{
						const auto dot = key.find('.', 6);
						if (dot != std::string::npos)
						{
							const int fid = std::atoi(key.substr(6, dot - 6).c_str());
							const std::string sub = key.substr(dot + 1);
							if (fid > 0)
							{
								auto& fld = pvMeta.fields[fid];
								if (sub == "stage")
								{
									fld.stage = val;
									if (fid == 1 && pvMeta.stageName.empty()) pvMeta.stageName = val;
								}
								else if (sub == "aet_front") fld.aetFront = val;
								else if (sub == "aet_back") fld.aetBack = val;
								else if (sub == "light") fld.light = val;
								else if (sub.rfind("auth_3d_list.", 0) == 0 && sub != "auth_3d_list.length")
								{
									const size_t idx = static_cast<size_t>(std::atoi(sub.c_str() + 13));
									if (idx < 64)
									{
										if (fld.auth3dList.size() <= idx) fld.auth3dList.resize(idx + 1);
										fld.auth3dList[idx] = val;
									}
								}
								else if (sub.rfind("auth_3d_frame_list.", 0) == 0 && sub != "auth_3d_frame_list.length")
								{
									const size_t idx = static_cast<size_t>(std::atoi(sub.c_str() + 19));
									if (idx < 64)
									{
										if (fld.auth3dFrameList.size() <= idx) fld.auth3dFrameList.resize(idx + 1, -1);
										fld.auth3dFrameList[idx] = std::atoi(val.c_str());
									}
								}
							}
						}
					}
				}
			};
			for (const auto& root : romRoots)
			{
				scanTxt(root / L"mod_pv_db.txt");
				scanTxt(root / L"pv_db.txt");
				scanTxt(root / L"mod_pv_field.txt");
				scanTxt(root / L"pv_field.txt");
			}
			if (pvMeta.title.empty()) pvMeta.title = "PV " + std::to_string(pvId);
			if (pvMeta.stageName.empty())
			{
				char sb[32];
				std::snprintf(sb, sizeof(sb), "STGPV%03d", pvId);
				pvMeta.stageName = sb;
			}
		}

		std::vector<std::string> ResolveRecommendedModuleObjSets(const std::string& charaCode, int pvCostume)
		{
			std::vector<std::string> out;
			const std::string ch = ToLower(charaCode.empty() ? "MIK" : charaCode);
			// Always include base face/head (<chara>itm000.farc) when present!
			if (!FindAsset("objset/" + ch + "itm000.farc").empty())
				out.push_back("objset/" + ch + "itm000.farc");

			// Look up costume items from chritm_prop.farc (<chara>itm_tbl.txt)
			// Prefer rom_switch/rom/chritm_prop.farc (most complete) -> rom_ps4_patch/rom/chritm_prop.farc
			std::vector<fs::path> propCandidates;
			std::error_code ec;
			for (const auto& root : romRoots)
			{
				const fs::path p = root / L"chritm_prop.farc";
				if (fs::is_regular_file(p, ec) && IsPlainFArcFile(p))
					propCandidates.push_back(p);
			}
			// Prefer switch table (later in romRoots) first because it has all MM+/FT costumes
			std::reverse(propCandidates.begin(), propCandidates.end());

			const int targetCosId = (pvCostume > 0) ? (pvCostume - 1) : 0;
			const std::string tblName = ch + "itm_tbl.txt";
			for (const auto& propPath : propCandidates)
			{
				auto farc = IO::FArc::Open(WideToUtf8(propPath.wstring()));
				if (!farc) continue;
				const auto* ent = farc->FindFile(tblName);
				if (!ent) continue;
				auto raw = ent->ReadArray();
				std::string txt(reinterpret_cast<const char*>(raw.get()), ent->OriginalSize);

				// Parse cos.N.id, cos.N.item.K, item.M.no, item.M.objset.J
				std::unordered_map<int, std::vector<int>> cosItems;
				std::unordered_map<std::string, int> cosIdxToId;
				std::unordered_map<std::string, std::vector<int>> cosIdxItems;
				std::unordered_map<std::string, int> itemIdxToNo;
				std::unordered_map<std::string, std::vector<std::string>> itemIdxObjsets;

				size_t pos = 0;
				while (pos < txt.size())
				{
					size_t nl = txt.find('\n', pos);
					if (nl == std::string::npos) nl = txt.size();
					std::string line = txt.substr(pos, nl - pos);
					if (!line.empty() && line.back() == '\r') line.pop_back();
					pos = nl + 1;

					const auto eq = line.find('=');
					if (eq == std::string::npos) continue;
					const std::string k = line.substr(0, eq);
					const std::string v = line.substr(eq + 1);

					if (k.rfind("cos.", 0) == 0)
					{
						const auto d1 = k.find('.', 4);
						if (d1 == std::string::npos) continue;
						const std::string cIdx = k.substr(4, d1 - 4);
						const std::string rest = k.substr(d1 + 1);
						if (rest == "id") cosIdxToId[cIdx] = std::atoi(v.c_str());
						else if (rest.rfind("item.", 0) == 0 && rest != "item.length")
							cosIdxItems[cIdx].push_back(std::atoi(v.c_str()));
					}
					else if (k.rfind("item.", 0) == 0)
					{
						const auto d1 = k.find('.', 5);
						if (d1 == std::string::npos) continue;
						const std::string iIdx = k.substr(5, d1 - 5);
						const std::string rest = k.substr(d1 + 1);
						if (rest == "no") itemIdxToNo[iIdx] = std::atoi(v.c_str());
						else if (rest.rfind("objset.", 0) == 0 && rest != "objset.length")
							itemIdxObjsets[iIdx].push_back(ToLower(v));
					}
				}
				for (const auto& [cIdx, cid] : cosIdxToId)
					cosItems[cid] = cosIdxItems[cIdx];

				std::unordered_map<int, std::vector<std::string>> itemNoObjsets;
				for (const auto& [iIdx, ino] : itemIdxToNo)
					itemNoObjsets[ino] = itemIdxObjsets[iIdx];

				auto itCos = cosItems.find(targetCosId);
				if (itCos == cosItems.end() && targetCosId != 0) itCos = cosItems.find(0);
				if (itCos != cosItems.end() && !itCos->second.empty())
				{
					for (int ino : itCos->second)
					{
						auto itO = itemNoObjsets.find(ino);
						if (itO == itemNoObjsets.end()) continue;
						for (const auto& os : itO->second)
						{
							const std::string rel = "objset/" + os + ".farc";
							if (std::find(out.begin(), out.end(), rel) == out.end())
								out.push_back(rel);
						}
					}
					if (out.size() > 1)
					{
						std::printf("[PV3D] Resolved costume #%d (pv_costume=%d) -> %zu objsets from %s\n",
							itCos->first, pvCostume, out.size(), WideToUtf8(propPath.wstring()).c_str());
						return out;
					}
				}
			}

			// Fallback: default Miku (body+hair+hands) or XHD Miku from X Song Pack
			if (!FindAsset("objset/mikitm001.farc").empty())
			{
				for (const char* def : { "objset/mikitm001.farc", "objset/mikitm500.farc", "objset/mikitm301.farc" })
					if (std::find(out.begin(), out.end(), def) == out.end()) out.push_back(def);
			}
			else
			{
				out = { "objset/mikitm3182.farc", "objset/mikitm3482.farc", "objset/mikitm3682.farc" };
			}
			return out;
		}

		void LoadLightingParam(int pvId)
		{
			lighting = {};
			fs::path p;
			for (const char* suffix : { "", "s01", "s02" })
			{
				char fn[64];
				std::snprintf(fn, sizeof(fn), "light_param/light_pv%03d%s.txt", pvId, suffix);
				p = FindAsset(fn);
				if (!p.empty()) break;
			}
			if (p.empty()) return;
			std::ifstream in(p);
			if (!in) return;
			std::string line;
			int curId = -1;
			while (std::getline(in, line))
			{
				if (!line.empty() && line.back() == '\r') line.pop_back();
				f32 a = 0, b = 0, c = 0, d = 0;
				int idVal = -1;
				if (std::sscanf(line.c_str(), "id_start %d", &idVal) == 1) { curId = idVal; continue; }
				if (line.rfind("id_end", 0) == 0) { curId = -1; continue; }
				if (curId == 0)
				{
					if (line.rfind("diffuse ", 0) == 0 && std::sscanf(line.c_str(), "diffuse %f %f %f", &a, &b, &c) == 3)
						lighting.charaDiffuse = glm::clamp(vec3(a, b, c) * 1.05f, vec3(0.55f), vec3(1.35f));
					else if (line.rfind("ambient ", 0) == 0 && std::sscanf(line.c_str(), "ambient %f %f %f", &a, &b, &c) == 3 && glm::length(vec3(a, b, c)) > 0.05f)
						lighting.charaAmbient = glm::clamp(vec3(a, b, c), vec3(0.35f), vec3(0.85f));
					else if (line.rfind("position ", 0) == 0 && std::sscanf(line.c_str(), "position %f %f %f", &a, &b, &c) == 3 && glm::length(vec3(a, b, c)) > 0.05f)
						lighting.charaLightDir = glm::normalize(vec3(a, b, c));
				}
				else if (curId == 1)
				{
					if (line.rfind("diffuse ", 0) == 0 && std::sscanf(line.c_str(), "diffuse %f %f %f", &a, &b, &c) == 3)
						lighting.stageDiffuse = glm::clamp(vec3(a, b, c), vec3(0.5f), vec3(1.35f));
					else if (line.rfind("ambient ", 0) == 0 && std::sscanf(line.c_str(), "ambient %f %f %f", &a, &b, &c) == 3 && glm::length(vec3(a, b, c)) > 0.05f)
						lighting.stageAmbient = glm::clamp(vec3(a, b, c) * 0.7f, vec3(0.35f), vec3(0.85f));
					else if (line.rfind("position ", 0) == 0 && std::sscanf(line.c_str(), "position %f %f %f", &a, &b, &c) == 3 && glm::length(vec3(a, b, c)) > 0.05f)
						lighting.stageLightDir = glm::normalize(vec3(a, b, c));
				}
				else
				{
					if (line.find("chara.diffuse") != std::string::npos && std::sscanf(line.c_str(), "%*s %f %f %f %f", &a, &b, &c, &d) >= 3)
						lighting.charaDiffuse = glm::clamp(vec3(a, b, c) * 1.15f, vec3(0.45f), vec3(1.5f));
					else if (line.find("chara.ambient") != std::string::npos && std::sscanf(line.c_str(), "%*s %f %f %f %f", &a, &b, &c, &d) >= 3)
						lighting.charaAmbient = glm::clamp(vec3(a, b, c) * 1.15f, vec3(0.25f), vec3(0.9f));
					else if (line.find("stage.diffuse") != std::string::npos && std::sscanf(line.c_str(), "%*s %f %f %f %f", &a, &b, &c, &d) >= 3)
						lighting.stageDiffuse = glm::clamp(vec3(a, b, c) * 1.15f, vec3(0.45f), vec3(1.5f));
					else if (line.find("stage.ambient") != std::string::npos && std::sscanf(line.c_str(), "%*s %f %f %f %f", &a, &b, &c, &d) >= 3)
						lighting.stageAmbient = glm::clamp(vec3(a, b, c) * 1.15f, vec3(0.25f), vec3(0.9f));
				}
			}
		}

		void ClearCurrentPV()
		{
			audioEngine.SetSongPlaying(false);
			audioEngine.SetSong(nullptr);
			songBuffer.reset();
			for (auto& s : stageSets) if (s.gpu) renderer.FreeObjSet(*s.gpu);
			for (auto& c : charaSets) if (c.gpu) renderer.FreeObjSet(*c.gpu);
			stageSets.clear();
			charaSets.clear();
			stageAnims.clear();
			stageAnimByName.clear();
			cameraAnim = {};
			charaMotion = {};
			hasCharaMotion = false;
			charaRig = {};
			if (pvSprSet && glBackend2D)
			{
				for (const auto& t : pvSprSet->TexSet.Textures)
					if (t) glBackend2D->FreeTexture(t.get());
			}
			pvAetSet.reset();
			pvSprSet.reset();
			dscMusicStartSec = 0.0;
			dscCameraStartSec = 0.0;
			dscMotionStartSec = 0.0;
			dscFieldEvents.clear();
			dscMikuDispEvents.clear();
		}

		bool LoadPV(int pvId)
		{
			ClearCurrentPV();
			currentPvId = pvId;
			LoadPvMetadata(pvId);
			LoadLightingParam(pvId);

			std::printf("\n=============================================\n");
			std::printf("[PV3D] Loading PV %03d: %s (stage=%s, chara=%s)\n",
				pvId, pvMeta.title.c_str(), pvMeta.stageName.c_str(), pvMeta.chara.c_str());

			// 1. Load Stage, base stage (stgpv<id>), sub-scenes (s01/s02), & Stage HRC ObjSets
			bool sawEncrypted = false;
			const std::string stgLower = ToLower(pvMeta.stageName);
			char baseStg[32];
			std::snprintf(baseStg, sizeof(baseStg), "stgpv%03d", pvId);
			std::vector<std::string> stgCandidates = {
				"objset/" + stgLower + ".farc",
				"objset/" + stgLower + "s01.farc",
				"objset/" + stgLower + "s02.farc",
				"objset/" + stgLower + "hrc.farc"
			};
			if (stgLower != baseStg)
			{
				stgCandidates.insert(stgCandidates.begin(), std::string("objset/") + baseStg + ".farc");
				stgCandidates.push_back(std::string("objset/") + baseStg + "hrc.farc");
			}
			for (const std::string& stgFile : stgCandidates)
			{
				const fs::path p = FindAsset(stgFile, &sawEncrypted);
				if (!p.empty())
				{
					LoadedObjPair pair;
					if (LoadObjSetFromFArc(p, renderer, false, pair))
						stageSets.push_back(std::move(pair));
				}
			}

			// 2. Load Stage Auth3D animations (EFFSTGPV<id>.farc)
			char effName[64];
			std::snprintf(effName, sizeof(effName), "auth_3d/EFFSTGPV%03d.farc", pvId);
			if (const fs::path effPath = FindAsset(effName, &sawEncrypted); !effPath.empty())
			{
				if (auto farc = IO::FArc::Open(WideToUtf8(effPath.wstring())))
				{
					for (const auto& e : farc->GetEntries())
					{
						const std::string el = ToLower(e.Name);
						if (el.find(".a3da") == std::string::npos) continue;
						auto raw = e.ReadArray();
						A3DCFile af;
						if (af.Parse(raw.get(), e.OriginalSize) && !af.objects.empty())
						{
							if (af.fileName.empty()) af.fileName = e.Name;
							std::string stem = ToLower(e.Name);
							if (auto dot = stem.rfind('.'); dot != std::string::npos) stem.resize(dot);
							stageAnimByName[stem] = stageAnims.size();
							stageAnims.push_back(std::move(af));
						}
					}
					std::printf("[PV3D] Loaded %zu stage A3D animations from %s\n", stageAnims.size(), effName);
				}
			}

			// 3. Load PV Camera (CAMPV<id>.farc) — prefer *_BASE.a3da, else longest camera track!
			char camName[64];
			std::snprintf(camName, sizeof(camName), "auth_3d/CAMPV%03d.farc", pvId);
			if (const fs::path camPath = FindAsset(camName, &sawEncrypted); !camPath.empty())
			{
				if (auto farc = IO::FArc::Open(WideToUtf8(camPath.wstring())))
				{
					A3DCFile bestCam;
					std::string bestName;
					bool bestIsBase = false;
					for (const auto& e : farc->GetEntries())
					{
						const std::string el = ToLower(e.Name);
						if (el.find(".a3da") == std::string::npos) continue;
						auto raw = e.ReadArray();
						A3DCFile cand;
						if (cand.Parse(raw.get(), e.OriginalSize) && !cand.cameras.empty())
						{
							const bool isBase = (el.find("_base.") != std::string::npos);
							if (bestCam.cameras.empty() || (isBase && !bestIsBase) || (isBase == bestIsBase && cand.durationFrames > bestCam.durationFrames))
							{
								bestCam = std::move(cand);
								bestName = e.Name;
								bestIsBase = isBase;
							}
						}
					}
					if (!bestCam.cameras.empty())
					{
						cameraAnim = std::move(bestCam);
						std::printf("[PV3D] Loaded PV camera %s (%.1f frames @ %.0f fps)\n",
							bestName.c_str(), cameraAnim.durationFrames, cameraAnim.fps);
					}
				}
			}
			if (stageSets.empty() && cameraAnim.cameras.empty() && sawEncrypted)
			{
				std::fprintf(stderr,
					"[PV3D] ERROR: PV %03d assets exist in diva_main, but the files are still CPK-encrypted!\n"
					"[PV3D]        Pass a decrypted ROM directory via: --rom <path> --pv %03d\n",
					pvId, pvId);
			}

			// 4. Load Character Module (exact recommended module resolved from chritm_prop.farc + base face <chara>itm000)
			const std::vector<std::string> moduleFiles = ResolveRecommendedModuleObjSets(pvMeta.chara, pvMeta.pvCostume);
			for (const auto& mf : moduleFiles)
			{
				const fs::path p = FindAsset(mf);
				if (p.empty()) continue;
				LoadedObjPair pair;
				if (LoadObjSetFromFArc(p, renderer, true, pair))
				{
					charaRig.RegisterObjSet(*pair.cpu);
					charaSets.push_back(std::move(pair));
				}
			}
			charaRig.FinalizeRig();

			// 5. Load Motion Database + Character Dance Motion (mot_PV<id>.farc)
			if (motDb.boneNames.empty())
			{
				for (const char* dbName : { "rob/mod_mot_db.farc", "rob/mot_db.farc" })
				{
					const fs::path p = FindAsset(dbName);
					if (p.empty()) continue;
					if (auto farc = IO::FArc::Open(WideToUtf8(p.wstring())))
					{
						for (const auto& e : farc->GetEntries())
						{
							auto raw = e.ReadArray();
							if (motDb.ParseMotDb(raw.get(), e.OriginalSize))
							{
								std::printf("[PV3D] Loaded mot_db (%zu bone names)\n", motDb.boneNames.size());
								break;
							}
						}
					}
					if (!motDb.boneNames.empty()) break;
				}
			}
			char motName[64];
			std::snprintf(motName, sizeof(motName), "rob/mot_PV%03d.farc", pvId);
			if (const fs::path motPath = FindAsset(motName); !motPath.empty())
			{
				if (auto farc = IO::FArc::Open(WideToUtf8(motPath.wstring())))
				{
					for (const auto& e : farc->GetEntries())
					{
						auto raw = e.ReadArray();
						if (motDb.ParseFirstMotion(raw.get(), e.OriginalSize, charaMotion))
						{
							hasCharaMotion = true;
							std::printf("[PV3D] Loaded dance motion %s (%u frames, %zu tracks, %zu bones)\n",
								e.Name.c_str(), charaMotion.frameCount, charaMotion.keySets.size(), charaMotion.boneIds.size());
							break;
						}
					}
				}
			}

			durationSec = (cameraAnim.durationFrames > 60.0f)
				? (cameraAnim.durationFrames / cameraAnim.fps)
				: (hasCharaMotion ? (charaMotion.frameCount / 60.0) : 180.0);

			// 6. Load DSC PV Timeline (CHANGE_FIELD, MUSIC_PLAY, DATA_CAMERA, SET_MOTION, MIKU_DISP)
			for (const char* diff : { "extreme", "hard", "normal", "easy" })
			{
				char dscRel[64];
				std::snprintf(dscRel, sizeof(dscRel), "script/pv_%03d_%s.dsc", pvId, diff);
				const fs::path dscPath = FindAsset(dscRel);
				if (dscPath.empty()) continue;
				PortableDsc::Chart chart;
				std::string err;
				if (!PortableDsc::LoadFile(WideToUtf8(dscPath.wstring()), chart, err)) continue;
				double curT = 0.0;
				bool gotMusic = false, gotCam = false, gotMot = false;
				for (const auto& cmd : chart.commands)
				{
					if (cmd.Type == PVCommandType::Time)
					{
						curT = static_cast<i32>(cmd.Param[0]) / 100000.0;
					}
					else if (cmd.Type == PVCommandType::MusicPlay && !gotMusic)
					{
						dscMusicStartSec = curT;
						gotMusic = true;
					}
					else if ((cmd.Type == PVCommandType::DataCamera || cmd.Type == PVCommandType::DataCameraStart) && !gotCam)
					{
						dscCameraStartSec = curT;
						gotCam = true;
					}
					else if (cmd.Type == PVCommandType::SetMotion && cmd.Param[0] == 0 && !gotMot)
					{
						dscMotionStartSec = curT;
						gotMot = true;
					}
					else if (cmd.Type == PVCommandType::ChangeField)
					{
						const int fid = static_cast<int>(cmd.Param[0]);
						if (fid > 0) dscFieldEvents.push_back({ curT, fid });
					}
					else if (cmd.Type == PVCommandType::MikuDisp && cmd.Param[0] == 0)
					{
						dscMikuDispEvents.push_back({ curT, cmd.Param[1] != 0 });
					}
				}
				std::printf("[PV3D] Loaded DSC timeline %s (%zu field cuts, musicStart=%.2fs, camStart=%.2fs, motStart=%.2fs)\n",
					dscRel, dscFieldEvents.size(), dscMusicStartSec, dscCameraStartSec, dscMotionStartSec);
				break;
			}

			// 7. Load 2D PV Infographic / Title / HUD Overlays (aet_gam_pv<id>.bin + spr_gam_pv<id>.farc)
			{
				char aetRel[64], sprRel[64];
				std::snprintf(aetRel, sizeof(aetRel), "2d/aet_gam_pv%03d.bin", pvId);
				std::snprintf(sprRel, sizeof(sprRel), "2d/spr_gam_pv%03d.farc", pvId);
				const fs::path aetPath = FindAsset(aetRel);
				const fs::path sprPath = FindAsset(sprRel);
				if (!aetPath.empty() && !sprPath.empty())
				{
					std::vector<u8> aetBytes;
					if (ReadFileBytes(aetPath, aetBytes))
					{
						IO::MemoryStream ms;
						ms.FromBuffer(aetBytes.size(), [&](void* dst, size_t sz) { std::memcpy(dst, aetBytes.data(), sz); });
						IO::StreamReader r(ms);
						auto aet = std::make_unique<Graphics::Aet::AetSet>();
						if (aet->Read(r) == IO::StreamResult::Success)
							pvAetSet = std::move(aet);
					}
					if (auto farc = IO::FArc::Open(WideToUtf8(sprPath.wstring())))
					{
						for (const auto& e : farc->GetEntries())
						{
							if (ToLower(e.Name).find(".bin") == std::string::npos) continue;
							auto buf = e.ReadArray();
							IO::MemoryStream ms;
							ms.FromBuffer(e.OriginalSize, [&](void* dst, size_t sz) { std::memcpy(dst, buf.get(), sz); });
							IO::StreamReader r(ms);
							auto spr = std::make_unique<Graphics::SprSet>();
							if (spr->Read(r) == IO::StreamResult::Success)
							{
								pvSprSet = std::move(spr);
								break;
							}
						}
					}
					if (pvAetSet && pvSprSet)
					{
						std::printf("[PV3D] Loaded 2D PV overlays: %zu AET scenes, %zu sprites, %zu textures\n",
							pvAetSet->GetScenes().size(), pvSprSet->Sprites.size(), pvSprSet->TexSet.Textures.size());
					}
				}
			}

			// 8. Load Synchronized OGG Audio
			if (audioEnabled)
			{
				std::string relSong = pvMeta.songFile;
				if (relSong.rfind("rom/", 0) == 0) relSong.erase(0, 4);
				if (relSong.empty())
				{
					char sb[64];
					std::snprintf(sb, sizeof(sb), "sound/song/pv_%03d.ogg", pvId);
					relSong = sb;
				}
				const fs::path songPath = FindAsset(relSong);
				if (!songPath.empty())
				{
					auto buf = std::make_shared<PortableDsc::SongAudioBuffer>();
					if (buf->LoadOggFile(WideToUtf8(songPath.wstring())))
					{
						songBuffer = buf;
						if (buf->DurationSeconds() > 10.0) durationSec = buf->DurationSeconds();
						audioEngine.SetSong(songBuffer);
						audioEngine.SeekSongSeconds(0.0);
						audioEngine.SetSongPlaying(playing);
						std::printf("[PV3D] Loaded audio %s (%.1fs)\n", relSong.c_str(), buf->DurationSeconds());
					}
				}
			}

			playbackTime = 0.0;
			UpdateTitle();
			return !stageSets.empty() || !charaSets.empty();
		}

		void SeekTo(double sec)
		{
			playbackTime = std::clamp(sec, 0.0, std::max(1.0, durationSec));
			if (songBuffer) audioEngine.SeekSongSeconds(playbackTime);
		}

		void UpdateTitle()
		{
			if (!hwnd) return;
			const int curM = static_cast<int>(playbackTime) / 60;
			const double curS = playbackTime - curM * 60;
			const int totM = static_cast<int>(durationSec) / 60;
			const int totS = static_cast<int>(durationSec) % 60;
			char buf[512];
			std::snprintf(buf, sizeof(buf),
				"Project DIVA 3D PV — [PV%03d] %s | %02d:%04.1f / %02d:%02d | Cam:%s (C) | Space:%s | Arrows:Seek | [/]:PV | F12:Shot",
				currentPvId, pvMeta.title.c_str(),
				curM, curS, totM, totS,
				freeCam ? "FREE" : "PV",
				playing ? "Playing" : "Paused");
			SetWindowTextW(hwnd, Utf8ToWide(buf).c_str());
		}

		void DrawPvAetLayer(const std::string& layerName, f32 elapsedFrames)
		{
			if (layerName.empty() || !pvAetSet || !pvSprSet || !renderer2D || !aetRenderer || !glBackend2D)
				return;
			const std::string target = ToLower(layerName);
			const Graphics::Aet::Scene* foundScene = nullptr;
			const Graphics::Aet::Layer* foundLayer = nullptr;
			for (const auto& scene : pvAetSet->GetScenes())
			{
				if (!scene || !scene->RootComposition) continue;
				for (const auto& layer : scene->RootComposition->GetLayers())
				{
					if (layer && ToLower(layer->GetName()) == target)
					{
						foundScene = scene.get();
						foundLayer = layer.get();
						break;
					}
				}
				if (foundLayer) break;
			}
			if (!foundLayer || !foundScene) return;
			// Support looping AET layers (st_lp..ed_lp) as well as one-shot intro/outro effects
			f32 localFrame = foundLayer->StartFrame + elapsedFrames;
			if (localFrame > foundLayer->EndFrame)
			{
				const auto lpStart = foundLayer->FindMarkerFrame("st_lp");
				const auto lpEnd = foundLayer->FindMarkerFrame("ed_lp");
				if (lpStart && lpEnd && *lpEnd > *lpStart + 0.5f)
					localFrame = *lpStart + std::fmod(localFrame - *lpStart, *lpEnd - *lpStart);
				else
					return;
			}
			if (localFrame < foundLayer->StartFrame) return;

			aetRenderer->SetSprGetter([this](const Graphics::Aet::VideoSource& src) {
				return Render::SprSetNameStringSprGetter(src, pvSprSet.get());
			});

			Render::Camera2D cam2D {};
			cam2D.ProjectionSize = vec2(
				foundScene->Resolution.x > 0 ? static_cast<f32>(foundScene->Resolution.x) : 1280.0f,
				foundScene->Resolution.y > 0 ? static_cast<f32>(foundScene->Resolution.y) : 720.0f);
			auto rt2D = Render::Renderer2D::CreateRenderTarget();
			rt2D->Param.Clear = false;
			glBackend2D->SetViewport(width, height);
			renderer2D->Begin(cam2D, *rt2D);
			aetRenderer->DrawLayer(*foundLayer, localFrame);
			renderer2D->End();
		}

		void RenderAtTime(double tSec, f32 dt)
		{
			const double dscSec = dscMusicStartSec + tSec;
			const f32 camFrame = static_cast<f32>(std::max(0.0, dscSec - dscCameraStartSec) * 60.0);
			const f32 motFrame = static_cast<f32>(std::max(0.0, dscSec - dscMotionStartSec) * 60.0);
			const f32 aspect = static_cast<f32>(width) / static_cast<f32>(std::max(1, height));

			CameraState cam {};
			if (!freeCam)
			{
				A3DCFile::SampledCamera sc;
				if (cameraAnim.SampleCamera(camFrame, aspect, sc))
				{
					cam.eye = sc.eye;
					cam.target = sc.target;
					cam.up = sc.up;
					cam.verticalFovRad = sc.verticalFovRad;
				}
			}
			else
			{
				const f32 cp = std::cos(freePitch);
				cam.target = freeTarget;
				cam.eye = freeTarget + vec3(std::sin(freeYaw) * cp, std::sin(freePitch), std::cos(freeYaw) * cp) * freeDist;
				cam.up = vec3(0.0f, 1.0f, 0.0f);
				cam.verticalFovRad = glm::radians(40.0f);
			}

			// Resolve active PV field from DSC CHANGE_FIELD timeline + track per-animation start times
			int activeFieldId = 1;
			double activeFieldStartDsc = 0.0;
			std::unordered_map<std::string, double> animStartSec;
			std::unordered_map<std::string, f32> animStartFrame;
			if (!dscFieldEvents.empty())
			{
				for (const auto& ev : dscFieldEvents)
				{
					if (ev.dscSec > dscSec + 1e-4) break;
					activeFieldId = ev.fieldId;
					activeFieldStartDsc = ev.dscSec;
					auto itF = pvMeta.fields.find(ev.fieldId);
					if (itF != pvMeta.fields.end())
					{
						for (size_t i = 0; i < itF->second.auth3dList.size(); ++i)
						{
							const std::string an = ToLower(itF->second.auth3dList[i]);
							if (an.empty()) continue;
							const i32 sf = (i < itF->second.auth3dFrameList.size()) ? itF->second.auth3dFrameList[i] : 0;
							if (sf >= 0 || animStartSec.find(an) == animStartSec.end())
							{
								animStartSec[an] = ev.dscSec;
								animStartFrame[an] = static_cast<f32>(std::max(0, sf));
							}
						}
					}
				}
			}
			const PvFieldDef* curField = nullptr;
			if (auto itF = pvMeta.fields.find(activeFieldId); itF != pvMeta.fields.end())
				curField = &itF->second;

			// Resolve MIKU_DISP visibility from DSC
			bool mikuVisible = true;
			for (const auto& dv : dscMikuDispEvents)
			{
				if (dv.dscSec > dscSec + 1e-4) break;
				mikuVisible = dv.visible;
			}

			// Evaluate Miku skeletal dance motion + stabilized OSAGE hair/cloth physics
			charaRig.Evaluate(hasCharaMotion ? &charaMotion : nullptr, motFrame, dt);

			renderer.BeginFrame(cam, lighting);

			// 1. Render Stage: static base objects + ALL visible instanced Auth3D objects!
			std::unordered_map<std::string, const GpuObj*> stageObjByName;
			for (const auto& stg : stageSets)
				if (stg.gpu)
					for (const auto& obj : stg.gpu->objects)
						stageObjByName[ToLower(obj.name)] = &obj;

			std::unordered_set<std::string> animatedStageObjNames;
			struct AnimStageDraw { const GpuObj* obj; mat4 world; };
			std::vector<AnimStageDraw> animStageDraws;

			auto collectAnimDraws = [&](const A3DCFile& anim, f32 af) {
				if (anim.durationFrames > 1.0f) af = std::fmod(std::max(0.0f, af), anim.durationFrames);
				for (size_t oi = 0; oi < anim.objects.size(); ++oi)
				{
					const auto& ao = anim.objects[oi];
					if (!ao.transform.valid) continue;
					std::string key = ToLower(!ao.uidName.empty() ? ao.uidName : ao.name);
					if (key.rfind("obj_", 0) == 0 && key.size() > 4) key = key.substr(4);
					animatedStageObjNames.insert(key);
					if (!ao.transform.SampleVisible(af)) continue;
					auto itObj = stageObjByName.find(key);
					if (itObj == stageObjByName.end() && !ao.name.empty())
					{
						std::string k2 = ToLower(ao.name);
						if (k2.rfind("obj_", 0) == 0 && k2.size() > 4) k2 = k2.substr(4);
						itObj = stageObjByName.find(k2);
					}
					if (itObj != stageObjByName.end())
						animStageDraws.push_back({ itObj->second, anim.SampleObjectWorldMatrix(oi, af) });
				}
			};
			if (curField && !curField->auth3dList.empty())
			{
				for (const std::string& rawAn : curField->auth3dList)
				{
					const std::string an = ToLower(rawAn);
					auto itIdx = stageAnimByName.find(an);
					if (itIdx == stageAnimByName.end()) continue;
					const double st = animStartSec.count(an) ? animStartSec[an] : activeFieldStartDsc;
					const f32 sf = animStartFrame.count(an) ? animStartFrame[an] : 0.0f;
					collectAnimDraws(stageAnims[itIdx->second], sf + static_cast<f32>(std::max(0.0, dscSec - st) * 60.0));
				}
			}
			else
			{
				for (const auto& anim : stageAnims)
					collectAnimDraws(anim, camFrame);
			}

			size_t staticStageDrawn = 0;
			for (const auto& stg : stageSets)
			{
				if (!stg.gpu) continue;
				for (const auto& obj : stg.gpu->objects)
				{
					const std::string ln = ToLower(obj.name);
					if (ln.find("_eff_") != std::string::npos) continue;
					if (animatedStageObjNames.count(ln)) continue;
					renderer.DrawSingleObj(obj, mat4(1.0f), false);
					++staticStageDrawn;
				}
			}
			for (const auto& ad : animStageDraws)
				renderer.DrawSingleObj(*ad.obj, ad.world, false);

			static bool loggedStageOnce = false;
			if (!loggedStageOnce)
			{
				loggedStageOnce = true;
				std::printf("[PV3D] t=%.1fs field=%d aetFront='%s' mikuVis=%d staticStage=%zu animStageDraws=%zu\n",
					tSec, activeFieldId, curField ? curField->aetFront.c_str() : "", mikuVisible ? 1 : 0,
					staticStageDrawn, animStageDraws.size());
			}

			// 2. Render Character Module with animated GPU skinning (hide 22 comic FX overlays inside <chara>itm000!)
			if (mikuVisible)
			{
				for (const auto& ch : charaSets)
				{
					std::vector<std::vector<mat4>> palettes(ch.cpu->Objects.size());
					for (size_t oi = 0; oi < ch.cpu->Objects.size(); ++oi)
						charaRig.ComputeSkinPalette(ch.cpu->Objects[oi], palettes[oi]);

					std::unordered_map<std::string, bool> faceVis;
					const std::string lowName = ToLower(ch.cpu->Name);
					const bool isHeadFacePack = (lowName.size() >= 6 && lowName.compare(lowName.size() - 6, 6, "itm000") == 0 && ch.cpu->Objects.size() > 1);
					if (isHeadFacePack)
					{
						for (size_t oi = 0; oi < ch.cpu->Objects.size(); ++oi)
							faceVis[ToLower(ch.cpu->Objects[oi].Name)] = (oi == 0);
					}
					renderer.DrawObjSet(*ch.gpu, mat4(1.0f), true, nullptr, isHeadFacePack ? &faceVis : nullptr, &palettes);
				}
			}

			renderer.EndFrame();

			// 3. Render 2D PV Infographic / Title / HUD AET overlay on top of the 3D scene!
			if (curField && !curField->aetFront.empty())
			{
				const f32 fieldElapsedFrames = static_cast<f32>(std::max(0.0, dscSec - activeFieldStartDsc) * 60.0);
				DrawPvAetLayer(curField->aetFront, fieldElapsedFrames);
			}
		}

		bool SaveScreenshot(const std::string& path)
		{
			std::vector<u8> rgba;
			i32 w = 0, h = 0;
			if (!renderer.CaptureRGBA(rgba, w, h)) return false;
			const int ok = stbi_write_png(path.c_str(), w, h, 4, rgba.data(), w * 4);
			std::printf("[PV3D] Screenshot %s (%dx%d): %s\n", path.c_str(), w, h, ok ? "OK" : "FAILED");
			return ok != 0;
		}

		void SwitchPvDelta(int delta)
		{
			if (availablePvIds.empty()) return;
			auto it = std::find(availablePvIds.begin(), availablePvIds.end(), currentPvId);
			size_t idx = (it == availablePvIds.end()) ? 0 : static_cast<size_t>(it - availablePvIds.begin());
			idx = (idx + availablePvIds.size() + delta) % availablePvIds.size();
			LoadPV(availablePvIds[idx]);
		}
	};

	LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		auto* app = reinterpret_cast<Pv3DApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
		switch (msg)
		{
		case WM_CREATE:
			SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams));
			return 0;
		case WM_CLOSE:
			if (app) app->quit = true;
			DestroyWindow(hwnd);
			return 0;
		case WM_DESTROY:
			PostQuitMessage(0);
			return 0;
		case WM_SIZE:
			if (app)
			{
				app->width = std::max(1, static_cast<i32>(LOWORD(lParam)));
				app->height = std::max(1, static_cast<i32>(HIWORD(lParam)));
				app->renderer.Resize(app->width, app->height);
				if (app->glBackend2D) app->glBackend2D->SetViewport(app->width, app->height);
			}
			return 0;
		case WM_KEYDOWN:
			if (!app) break;
			switch (wParam)
			{
			case VK_ESCAPE:
				app->quit = true;
				PostMessageW(hwnd, WM_CLOSE, 0, 0);
				return 0;
			case VK_SPACE:
				app->playing = !app->playing;
				if (app->songBuffer) app->audioEngine.SetSongPlaying(app->playing);
				app->UpdateTitle();
				return 0;
			case 'C':
				app->freeCam = !app->freeCam;
				app->UpdateTitle();
				return 0;
			case VK_LEFT:
				app->SeekTo(app->playbackTime - 5.0);
				return 0;
			case VK_RIGHT:
				app->SeekTo(app->playbackTime + 5.0);
				return 0;
			case VK_OEM_4: // '['
				app->SwitchPvDelta(-1);
				return 0;
			case VK_OEM_6: // ']'
				app->SwitchPvDelta(1);
				return 0;
			case VK_F12:
				app->SaveScreenshot("diva_3d_pv_shot.png");
				return 0;
			default: break;
			}
			break;
		case WM_LBUTTONDOWN:
			if (app) { app->draggingL = true; app->lastMouse = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) }; SetCapture(hwnd); }
			return 0;
		case WM_LBUTTONUP:
			if (app) { app->draggingL = false; ReleaseCapture(); }
			return 0;
		case WM_RBUTTONDOWN:
			if (app) { app->draggingR = true; app->lastMouse = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) }; SetCapture(hwnd); }
			return 0;
		case WM_RBUTTONUP:
			if (app) { app->draggingR = false; ReleaseCapture(); }
			return 0;
		case WM_MOUSEMOVE:
			if (app && (app->draggingL || app->draggingR))
			{
				const POINT cur { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
				const f32 dx = static_cast<f32>(cur.x - app->lastMouse.x);
				const f32 dy = static_cast<f32>(cur.y - app->lastMouse.y);
				app->lastMouse = cur;
				app->freeCam = true;
				if (app->draggingL)
				{
					app->freeYaw -= dx * 0.006f;
					app->freePitch = std::clamp(app->freePitch + dy * 0.006f, -1.35f, 1.35f);
				}
				else if (app->draggingR)
				{
					app->freeTarget.y += dy * 0.004f * app->freeDist;
				}
			}
			return 0;
		case WM_MOUSEWHEEL:
			if (app)
			{
				const f32 delta = static_cast<f32>(GET_WHEEL_DELTA_WPARAM(wParam)) / 120.0f;
				app->freeCam = true;
				app->freeDist = std::clamp(app->freeDist * std::pow(0.88f, delta), 0.5f, 35.0f);
			}
			return 0;
		}
		return DefWindowProcW(hwnd, msg, wParam, lParam);
	}

	HGLRC CreateModernGLContext(HDC hdc)
	{
		PIXELFORMATDESCRIPTOR pfd {};
		pfd.nSize = sizeof(pfd);
		pfd.nVersion = 1;
		pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
		pfd.iPixelType = PFD_TYPE_RGBA;
		pfd.cColorBits = 32;
		pfd.cAlphaBits = 8;
		pfd.cDepthBits = 24;
		pfd.cStencilBits = 8;
		const int pf = ChoosePixelFormat(hdc, &pfd);
		SetPixelFormat(hdc, pf, &pfd);

		HGLRC legacy = wglCreateContext(hdc);
		if (!legacy) return nullptr;
		wglMakeCurrent(hdc, legacy);

		auto createAttribs = reinterpret_cast<PFNWGLCREATECONTEXTATTRIBSARBPROC>(wglGetProcAddress("wglCreateContextAttribsARB"));
		if (createAttribs)
		{
			const int attribs[] = {
				WGL_CONTEXT_MAJOR_VERSION_ARB, 3,
				WGL_CONTEXT_MINOR_VERSION_ARB, 3,
				WGL_CONTEXT_PROFILE_MASK_ARB, WGL_CONTEXT_CORE_PROFILE_BIT_ARB,
				0
			};
			if (HGLRC core = createAttribs(hdc, nullptr, attribs))
			{
				wglMakeCurrent(hdc, core);
				wglDeleteContext(legacy);
				return core;
			}
		}
		return legacy;
	}
}

int main()
{
	int wargc = 0;
	LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
	auto argStr = [&](int i) -> std::string {
		return (wargv && i < wargc && wargv[i]) ? WideToUtf8(wargv[i]) : std::string();
	};

	int startPv = -1;
	std::vector<std::string> cliRoms;
	std::string screenshotPath;
	double screenshotTime = 4.0;
	bool noAudio = false;
	bool startFreeCam = false;

	for (int i = 1; i < wargc; ++i)
	{
		const std::string a = argStr(i);
		if (a == "--pv" && i + 1 < wargc) startPv = std::atoi(argStr(++i).c_str());
		else if (a == "--rom" && i + 1 < wargc) cliRoms.push_back(argStr(++i));
		else if (a == "--screenshot" && i + 1 < wargc) screenshotPath = argStr(++i);
		else if (a == "--time" && i + 1 < wargc) screenshotTime = std::atof(argStr(++i).c_str());
		else if (a == "--no-audio") noAudio = true;
		else if (a == "--free-cam") startFreeCam = true;
	}
	if (wargv) LocalFree(wargv);

	Pv3DApp app;
	app.audioEnabled = !noAudio && screenshotPath.empty();
	app.freeCam = startFreeCam;
	app.DiscoverRomRoots(cliRoms);
	app.ScanAvailablePVs();
	if (startPv < 0)
	{
		// Prefer PV 629 if decrypted assets are present, otherwise pick the first available decrypted PV (e.g. PV 800)
		if (std::find(app.availablePvIds.begin(), app.availablePvIds.end(), 629) != app.availablePvIds.end())
			startPv = 629;
		else if (std::find(app.availablePvIds.begin(), app.availablePvIds.end(), 800) != app.availablePvIds.end())
			startPv = 800;
		else if (!app.availablePvIds.empty())
			startPv = app.availablePvIds.front();
		else
			startPv = 629;
	}

	const HINSTANCE hInst = GetModuleHandleW(nullptr);
	WNDCLASSEXW wc {};
	wc.cbSize = sizeof(wc);
	wc.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
	wc.lpfnWndProc = WndProc;
	wc.hInstance = hInst;
	wc.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
	wc.lpszClassName = L"Diva3DPvViewerWnd";
	RegisterClassExW(&wc);

	RECT rc { 0, 0, app.width, app.height };
	AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);
	app.hwnd = CreateWindowExW(
		0, wc.lpszClassName, L"Project DIVA 3D PV Viewer",
		WS_OVERLAPPEDWINDOW | (screenshotPath.empty() ? WS_VISIBLE : 0),
		CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left, rc.bottom - rc.top,
		nullptr, nullptr, hInst, &app);
	if (!app.hwnd) return 1;

	app.hdc = GetDC(app.hwnd);
	app.glrc = CreateModernGLContext(app.hdc);
	if (!app.glrc)
	{
		std::fprintf(stderr, "[PV3D] Failed to create OpenGL 3.3 Core context.\n");
		return 1;
	}
	if (auto swapInt = reinterpret_cast<PFNWGLSWAPINTERVALEXTPROC>(wglGetProcAddress("wglSwapIntervalEXT")))
		swapInt(1);

	if (!app.renderer.InitGL(app.width, app.height))
		return 1;
	app.glBackend2D = std::make_shared<PortableDsc::DesktopGlRender2DBackend>();
	if (app.glBackend2D->InitGL())
	{
		app.glBackend2D->SetViewport(app.width, app.height);
		app.renderer2D = std::make_unique<Render::Renderer2D>();
		PortableDsc::SetRenderer2DBackend(*app.renderer2D, app.glBackend2D);
		app.aetRenderer = std::make_unique<Render::AetRenderer>(*app.renderer2D);
	}
	std::printf("[PV3D] OpenGL %s (%s)\n", app.renderer.GlVersion().c_str(), app.renderer.GlRenderer().c_str());

	if (app.audioEnabled)
		app.audioEngine.Start(app.dummyBtnAudio);

	if (!app.LoadPV(startPv))
	{
		std::fprintf(stderr, "[PV3D] Failed to load PV %d.\n", startPv);
		return 1;
	}

	// Headless / automated screenshot mode
	if (!screenshotPath.empty())
	{
		// Step a few frames so spring physics settle cleanly
		for (int k = 0; k < 20; ++k)
			app.RenderAtTime(std::max(0.0, screenshotTime - (19 - k) * (1.0 / 60.0)), 1.0f / 60.0f);
		glFinish();
		const bool saved = app.SaveScreenshot(screenshotPath);
		app.ClearCurrentPV();
		if (app.glBackend2D) app.glBackend2D->DestroyGL();
		app.renderer.DestroyGL();
		wglMakeCurrent(nullptr, nullptr);
		wglDeleteContext(app.glrc);
		ReleaseDC(app.hwnd, app.hdc);
		return saved ? 0 : 1;
	}

	double prevWall = WallSeconds();
	double titleAccum = 0.0;
	MSG msg {};
	while (!app.quit)
	{
		while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
		{
			if (msg.message == WM_QUIT) app.quit = true;
			TranslateMessage(&msg);
			DispatchMessageW(&msg);
		}
		if (app.quit) break;

		const double now = WallSeconds();
		const double dt = std::clamp(now - prevWall, 0.0, 0.1);
		prevWall = now;

		// Free-camera WASD/QE movement
		if (app.freeCam)
		{
			const f32 spd = static_cast<f32>(dt) * 2.4f;
			const vec3 fwd(-std::sin(app.freeYaw), 0.0f, -std::cos(app.freeYaw));
			const vec3 right(std::cos(app.freeYaw), 0.0f, -std::sin(app.freeYaw));
			if (GetAsyncKeyState('W') & 0x8000) app.freeTarget += fwd * spd;
			if (GetAsyncKeyState('S') & 0x8000) app.freeTarget -= fwd * spd;
			if (GetAsyncKeyState('D') & 0x8000) app.freeTarget += right * spd;
			if (GetAsyncKeyState('A') & 0x8000) app.freeTarget -= right * spd;
			if (GetAsyncKeyState('E') & 0x8000) app.freeTarget.y += spd;
			if (GetAsyncKeyState('Q') & 0x8000) app.freeTarget.y -= spd;
		}

		if (app.playing)
		{
			if (app.songBuffer)
			{
				app.playbackTime = app.audioEngine.GetSongSeconds();
				if (app.playbackTime >= app.durationSec - 0.05)
					app.SeekTo(0.0);
			}
			else
			{
				app.playbackTime += dt;
				if (app.playbackTime >= app.durationSec) app.playbackTime = 0.0;
			}
		}

		app.RenderAtTime(app.playbackTime, static_cast<f32>(dt));
		SwapBuffers(app.hdc);

		titleAccum += dt;
		if (titleAccum >= 0.25)
		{
			titleAccum = 0.0;
			app.UpdateTitle();
		}
	}

	app.ClearCurrentPV();
	if (app.audioEnabled) app.audioEngine.Stop();
	app.renderer.DestroyGL();
	wglMakeCurrent(nullptr, nullptr);
	wglDeleteContext(app.glrc);
	ReleaseDC(app.hwnd, app.hdc);
	return 0;
}
