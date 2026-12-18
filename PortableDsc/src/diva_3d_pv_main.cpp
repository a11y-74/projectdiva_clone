#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <windowsx.h>
#include <shellapi.h>
#include <GL/gl.h>

#include "Diva3DRenderer.h"
#include "DivaA3DC.h"
#include "DivaMotion.h"
#include "DivaSkinBlocks.h"
#include "DivaExpression.h"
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
		bool animationOnly = false;
		std::unique_ptr<Graphics::ObjSet> cpu;
		std::vector<OsageDefinition> osage;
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
			if (isCharacter) out.osage = ReadOsageDefinitions(buf.get(), objEntry->OriginalSize);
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
		// pv_field also ships aet_front_list.N / aet_back_list.N / aet_front_low_list.N for fields that
		// composite several AET layers. Only the plain aet_front/aet_back key used to be parsed, so
		// those fields silently lost every extra 2D layer.
		std::vector<std::string> aetFrontExtra;
		std::vector<std::string> aetBackExtra;
		std::string light;
		i32 nprType = 0;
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
		int charaId = 0;
		bool visible = true;
	};

	struct PvMoveEvent
	{
		double dscSec = 0.0;
		int charaId = 0;
		vec3 pos { 0.0f };
	};

	struct PvRotEvent
	{
		double dscSec = 0.0;
		int charaId = 0;
		f32 rotYRad = 0.0f;
	};

	struct PvMouthEvent
	{
		double dscSec = 0.0;
		int charaId = 0;
		int mouthType = 0;
		f32 durationSec = 0.25f;
		f32 strength = 1.0f;
	};

	struct PvMotionEvent
	{
		double dscSec = 0.0;
		int charaId = 0;
		int motionId = 0;
		double originSec = 0.0;
		f32 speed = 1.0f;
	};

	struct PvMetadata
	{
		int pvId = 82;
		std::string title;
		std::string stageName;
		std::string songFile;
		std::unordered_map<int,std::string> motionNames[2];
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
		int currentPvId = 82;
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
		std::unordered_map<int, A3DCFile> cameraParts;
		struct CameraCue { double at, origin; int part; };
		struct HandCue { double at; int actor, side; float scale; };
		std::vector<CameraCue> cameraCues;
		std::vector<HandCue> handCues;
		BoneDataFile boneDataDb;
		bool texDbLoaded = false;
		MotDatabase motDb;
		ExpressionBank expressions;
		std::vector<MotClip> charaMotions; // PV motion clips from mot_PV<id>.bin
		std::vector<MotClip> cmnMotions;   // Common motion clips from mot_CMN.bin (e.g. CMN_MRA00_13_01 in pv_082!)
		SkinParamDatabase charaSkinParams;
		StageCollisionData stageColi;
		DivaHumanoidRig charaRigs[2];
		ObjMaterialOverride charaTexSwapOverride; // item.data.tex swaps (e.g. mikitm879 eyes/eyebrows -> mikitm000!)

		// DSC PV Timeline (CHANGE_FIELD, MUSIC_PLAY, DATA_CAMERA, SET_MOTION, MIKU_DISP/MOVE/ROT, MOUTH_ANIM)
		double dscMusicStartSec = 0.0;
		double dscCameraStartSec = 0.0;
		long long lastPhysicsTick[2] = { -1, -1 };
		std::vector<PvFieldEvent> dscFieldEvents;
		std::vector<PvDispEvent> dscMikuDispEvents, dscPartsDispEvents;
		std::vector<PvMoveEvent> dscMikuMoveEvents;
		std::vector<PvRotEvent> dscMikuRotEvents;
		std::vector<PvMouthEvent> dscMouthEvents;
		std::vector<PvMotionEvent> dscMotionEvents;
		struct PvSceneFadeEvent { double dscSec = 0.0; f32 durationSec = 0.0f; f32 startAlpha = 0.0f; f32 endAlpha = 0.0f; vec3 color { 0.0f }; };
		std::vector<PvSceneFadeEvent> dscSceneFadeEvents;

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

			// Auto-mount unpacked ROM folder ("Новая папка"), diva_main, and PDAFT SBZV_6.00 if present
			const fs::path mmRoot = L"e:\\SteamLibrary\\steamapps\\common\\Hatsune Miku Project DIVA Mega Mix Plus";
			addGameLayout(mmRoot / L"Новая папка");
			addGameLayout(mmRoot / L"diva_main");
			addGameLayout(L"e:\\Новая папка (2)\\PDAFT\\SBZV_6.00");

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
					else if (key.rfind("motion.",0)==0 || key.rfind("motion2P.",0)==0)
                        pvMeta.motionNames[key[6]=='2'].emplace(std::atoi(key.c_str()+key.find('.')+1),val);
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
								else if (sub.rfind("aet_front_list.", 0) == 0)
								{
									const size_t idx = static_cast<size_t>(std::atoi(sub.c_str() + 15));
									if (idx < 8) { if (fld.aetFrontExtra.size() <= idx) fld.aetFrontExtra.resize(idx + 1); fld.aetFrontExtra[idx] = val; }
								}
								else if (sub.rfind("aet_back_list.", 0) == 0)
								{
									const size_t idx = static_cast<size_t>(std::atoi(sub.c_str() + 14));
									if (idx < 8) { if (fld.aetBackExtra.size() <= idx) fld.aetBackExtra.resize(idx + 1); fld.aetBackExtra[idx] = val; }
								}
								// aet_front_low_* is a separate compositing slot drawn between stage and character;
								// it is merged into the front list because the viewer has a single 2D pass.
								else if (sub == "aet_front_low")
								{
									if (fld.aetFront.empty()) fld.aetFront = val;
									else fld.aetFrontExtra.push_back(val);
								}
								else if (sub.rfind("aet_front_low_list.", 0) == 0)
								{
									const size_t idx = static_cast<size_t>(std::atoi(sub.c_str() + 19));
									if (idx < 8) { if (fld.aetFrontExtra.size() <= idx) fld.aetFrontExtra.resize(idx + 1); fld.aetFrontExtra[idx] = val; }
								}
								else if (sub == "light") fld.light = val;
								else if (sub == "npr_type") fld.nprType = std::atoi(val.c_str());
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

		std::string lightStage;
        void LoadLightingParam(int pvId, const std::string& fieldStage = {})
		{
			lighting = {};
			lightStage = fieldStage.empty() ? pvMeta.stageName : fieldStage;
            std::string stage = ToLower(lightStage);
			if (stage.rfind("stg",0) == 0) stage.erase(0,3);
			const auto ibl = FindAsset("ibl/" + stage + ".ibl");
			std::vector<u8> iblBytes;
			if (!ibl.empty()) ReadFileBytes(ibl, iblBytes);
			const bool loaded = renderer.LoadIbl(iblBytes);
			std::printf("[PV3D] IBL %s: %s\n",stage.c_str(),loaded ? "6 maps" : "fallback");

			// Load stage collision file (e.g. stage_param/coli_stgpv082s62.txt -> chairs & floor!)
			stageColi.Clear();
			if (auto coliPath = FindAsset("stage_param/coli_stg" + stage + ".txt"); !coliPath.empty())
			{
				std::ifstream cf(coliPath);
				if (cf)
				{
					std::ostringstream ss; ss << cf.rdbuf();
					if (stageColi.LoadFromText(ss.str()))
						std::printf("[PV3D] Stage coli %s: %zu objects, floor=%.2f\n",
							stage.c_str(), stageColi.objects.size(), stageColi.ringHeight);
				}
			}

			// Load face_*.txt (authentic FT face_offset / scale lighting)
			if (auto facePath = FindAsset("light_param/face_" + stage + ".txt"); !facePath.empty())
			{
				std::ifstream ff(facePath);
				std::string row;
				while (std::getline(ff, row))
				{
					float v = 0.0f;
					if (std::sscanf(row.c_str(), "offset %f", &v) == 1) lighting.faceOffset = v;
					else if (std::sscanf(row.c_str(), "scale %f", &v) == 1) lighting.faceScale = v;
				}
			}

			// Load fog_*.txt (depth fog group 0 + height fog group 1)
			if (auto fogPath = FindAsset("light_param/fog_" + stage + ".txt"); !fogPath.empty())
			{
				std::ifstream ff(fogPath);
				std::string row;
				int fogGroup = -1;
				while (std::getline(ff, row))
				{
					int gid = -1;
					float a = 0, b = 0, c = 0;
					if (std::sscanf(row.c_str(), "group_start %d", &gid) == 1) { fogGroup = gid; continue; }
					if (row.rfind("group_end", 0) == 0) { fogGroup = -1; continue; }
					if (fogGroup == 0)
					{
						if (std::sscanf(row.c_str(), "density %f", &a) == 1) lighting.fogDensity = std::max(0.0f, a);
						else if (std::sscanf(row.c_str(), "linear %f %f", &a, &b) == 2) { lighting.fogStart = a; lighting.fogEnd = b; }
						else if (std::sscanf(row.c_str(), "color %f %f %f", &a, &b, &c) == 3) lighting.fogColor = vec3(a, b, c);
					}
					else if (fogGroup == 1)
					{
						if (std::sscanf(row.c_str(), "density %f", &a) == 1) lighting.fogHeightDensity = std::max(0.0f, a);
						else if (std::sscanf(row.c_str(), "linear %f %f", &a, &b) == 2) { lighting.fogHeightStart = a; lighting.fogHeightEnd = b; }
						else if (std::sscanf(row.c_str(), "color %f %f %f", &a, &b, &c) == 3) lighting.fogHeightColor = vec3(a, b, c);
					}
				}
			}
			if (auto glow = FindAsset("light_param/glow_" + stage + ".txt"); !glow.empty())
			{
				std::ifstream params(glow);
				std::string row;
				while (std::getline(params, row))
				{
					float v;
					int mode;
					if (std::sscanf(row.c_str(), "exposure %f", &v) == 1 && v > 0) lighting.nprExposure = v;
					else if (std::sscanf(row.c_str(), "gamma %f", &v) == 1 && v > 0) lighting.toneGamma = v;
					else if (std::sscanf(row.c_str(), "saturate_coef %f", &v) == 1) lighting.saturation = v;
					else if (std::sscanf(row.c_str(), "saturate_power %d", &mode) == 1) lighting.saturationPower = std::clamp(mode,0,8);
					else if (std::sscanf(row.c_str(), "auto_exposure %d", &mode) == 1) lighting.autoExposure = mode != 0;
					else if (std::sscanf(row.c_str(), "tone_map_method %d", &mode) == 1) lighting.toneMethod = mode;
					else
					{
						vec3 lo, hi;
						if (std::sscanf(row.c_str(), "sigma %f %f %f",&lo.x,&lo.y,&lo.z)==3)
							lighting.bloomSigma = glm::clamp(lo,vec3(0.1f),vec3(20.0f));
						else if (std::sscanf(row.c_str(), "intensity %f %f %f",&lo.x,&lo.y,&lo.z)==3)
							lighting.bloomGain = glm::max(lo,vec3(0.0f));
						else if (std::sscanf(row.c_str(), "tone_transform %f %f %f %f %f %f",
							&lo.x,&lo.y,&lo.z,&hi.x,&hi.y,&hi.z) == 6)
						{
							lighting.toneMin = lo;
							lighting.toneMax = hi;
						}
					}
				}
			}
			fs::path p = FindAsset("light_param/light_"+stage+".txt");
            for (const char* suffix : { "", "s01", "s02" })
			{
				if (!p.empty()) break;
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
				if (curId == 0 || curId == 1)
				{
					char key[32];
					if (std::sscanf(line.c_str(), "%31s %f %f %f", key, &a, &b, &c) != 4) continue;
					const vec3 v(a, b, c);
					const std::string prop(key);
					if (prop == "ambient") (curId ? lighting.stageAmbient : lighting.charaAmbient) = v;
					if (prop == "diffuse") (curId ? lighting.stageDiffuse : lighting.charaDiffuse) = v;
					if (prop == "specular") (curId ? lighting.stageSpecular : lighting.charaSpecular) = v;
					if (prop == "position" && glm::length(v) > 1e-5f)
						(curId ? lighting.stageLightDir : lighting.charaLightDir) = glm::normalize(v);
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
			cameraParts.clear();
			cameraCues.clear();
			handCues.clear();
			charaMotions.clear();
			expressions = {};
			charaSkinParams.chains.clear();
			stageColi.Clear();
			charaTexSwapOverride = {};
			charaRigs[0].Clear();
			charaRigs[1].Clear();
			if (pvSprSet && glBackend2D)
			{
				for (const auto& t : pvSprSet->TexSet.Textures)
					if (t) glBackend2D->FreeTexture(t.get());
			}
			pvAetSet.reset();
			pvSprSet.reset();
			dscMusicStartSec = 0.0;
			dscCameraStartSec = 0.0;
			lastPhysicsTick[0] = lastPhysicsTick[1] = -1;
			dscFieldEvents.clear();
			dscMikuDispEvents.clear();
			dscPartsDispEvents.clear();
			dscMikuMoveEvents.clear();
			dscMikuRotEvents.clear();
			dscMouthEvents.clear();
			dscMotionEvents.clear();
			dscSceneFadeEvents.clear();
		}

		void EnsureGlobalDatabases()
		{
			if (boneDataDb.skeletons.empty())
			{
				const fs::path bdPath = FindAsset("bone_data.bin");
				std::vector<u8> bytes;
				if (!bdPath.empty() && ReadFileBytes(bdPath, bytes) && boneDataDb.Parse(bytes.data(), bytes.size()))
					std::printf("[PV3D] Loaded bone_data.bin (%zu skeletons)\n", boneDataDb.skeletons.size());
			}
			if (!texDbLoaded)
			{
				for (const char* tdb : { "objset/tex_db.bin", "objset/mdata_tex_db.bin" })
				{
					const fs::path p = FindAsset(tdb);
					std::vector<u8> bytes;
					if (!p.empty() && ReadFileBytes(p, bytes))
					{
						renderer.RegisterTexDb(bytes.data(), bytes.size());
						texDbLoaded = true;
					}
				}
			}
		}

		void LoadSkinParamsForModule(const std::string& objSetStem)
		{
			const std::string prefix = "ext_skp_" + ToLower(objSetStem) + "_";
			std::error_code ec;
			for (const auto& root : romRoots)
			{
				const fs::path skpDir = root / L"skin_param";
				if (!fs::is_directory(skpDir, ec)) continue;
				for (const auto& ent : fs::directory_iterator(skpDir, ec))
				{
					if (!ent.is_regular_file()) continue;
					const std::string fn = ToLower(WideToUtf8(ent.path().filename().wstring()));
					if (fn.rfind(prefix, 0) != 0 || fn.size() < 5 || fn.compare(fn.size() - 4, 4, ".txt") != 0)
						continue;
					std::ifstream in(ent.path());
					if (!in) continue;
					std::ostringstream ss;
					ss << in.rdbuf();
					if (charaSkinParams.LoadFromText(ss.str()))
						std::printf("[PV3D] Loaded skin_param: %s\n", fn.c_str());
				}
			}
		}

		bool LoadPV(int pvId)
		{
			ClearCurrentPV();
			EnsureGlobalDatabases();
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
			const auto initialSets = stgCandidates.size();
            // Auth3D scene names identify additional prop archives independently of the light stage.
            for (const auto& entry : pvMeta.fields)
                for (auto name : entry.second.auth3dList) {
                    name = ToLower(name);
                    auto split = name.find("_eff_");
                    if (split == std::string::npos || name.rfind(baseStg,0)!=0) continue;
                    auto file = "objset/" + name.substr(0,split) + ".farc";
                    if (std::find(stgCandidates.begin(),stgCandidates.end(),file)==stgCandidates.end())
                        stgCandidates.push_back(file);
                }
            for (const std::string& stgFile : stgCandidates)
			{
				const fs::path p = FindAsset(stgFile, &sawEncrypted);
				if (!p.empty())
				{
					LoadedObjPair pair;
					if (LoadObjSetFromFArc(p, renderer, false, pair))
						{
                            pair.animationOnly = std::find(stgCandidates.begin(),stgCandidates.begin()+initialSets,stgFile)==stgCandidates.begin()+initialSets;
                            stageSets.push_back(std::move(pair));
                        }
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
						if (af.Parse(raw.get(), e.OriginalSize) && (!af.objects.empty() || !af.lights.empty() || af.exposure.HasData() || af.autoExposure.HasData()))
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
							const auto part = el.find("_parts");
							if (part != std::string::npos)
							{
								const int idx = std::atoi(el.c_str() + part + 6);
								if (idx > 0) cameraParts[idx] = cand;
							}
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
			const BoneDataSkeleton* skel = boneDataDb.FindSkeleton(pvMeta.chara);
			if (skel && std::getenv("PV_TRACE"))
				for (const auto& bd : skel->bones)
					std::printf("[BONE] %s type=%d parent=%s pole=%d pos=%.3f %.3f %.3f lengths=%.3f %.3f\n",
						bd.name.c_str(), bd.type, bd.hasParent && bd.parentObjIdx < skel->objNames.size()
							? skel->objNames[bd.parentObjIdx].c_str() : "-", bd.poleObjIdx,
						bd.pos[0].x, bd.pos[0].y, bd.pos[0].z, bd.pos[1].x, bd.pos[2].x);
			for (int ci = 0; ci < 2; ++ci)
			{
				charaRigs[ci].SetBoneData(skel);
				charaRigs[ci].SetSkinParams(&charaSkinParams);
				charaRigs[ci].SetStageCollision(&stageColi);
			}
			const std::vector<std::string> moduleFiles = ResolveRecommendedModuleObjSets(pvMeta.chara, pvMeta.pvCostume);
			for (const auto& mf : moduleFiles)
			{
				const fs::path p = FindAsset(mf);
				if (p.empty()) continue;
				LoadedObjPair pair;
				if (LoadObjSetFromFArc(p, renderer, true, pair))
				{
					// Detect DIVA texture-carrier dummy items (e.g. mikitm879: 3-tri head object carrying
					// custom eye_left / eye_right / eyebrow replacement textures for mikitm000!)
					size_t packTris = 0;
					for (const auto& o : pair.cpu->Objects)
						for (const auto& m : o.Meshes)
							for (const auto& s : m.SubMeshes)
								packTris += s.GetIndexCount() / 3;
					const std::string stemLow = ToLower(pair.cpu->Name);
					const bool isTexCarrierDummy = (packTris <= 6 && pair.cpu->Objects.size() == 1 &&
						ToLower(pair.cpu->Objects[0].Name).find("_atam_head_") != std::string::npos);
					if (isTexCarrierDummy && pair.gpu)
					{
						// Register its textures as face texture swaps on mikitm000 instead of drawing the dummy floor triangles!
						const std::string chLow = ToLower(pvMeta.chara.empty() ? "MIK" : pvMeta.chara);
						for (const auto& m : pair.gpu->objects[0].materials)
						{
							if (m.diffuseTex == 0 || m.diffuseTexName.empty()) continue;
							if (m.diffuseTexName.find("eye_left") != std::string::npos)
								charaTexSwapOverride.texSwapByName["f_diva_" + chLow + "000_eye_left"] = m.diffuseTex;
							else if (m.diffuseTexName.find("eye_right") != std::string::npos)
								charaTexSwapOverride.texSwapByName["f_diva_" + chLow + "000_eye_right"] = m.diffuseTex;
							else if (m.diffuseTexName.find("eyebrow") != std::string::npos || m.diffuseTexName.find("eyeblow") != std::string::npos)
								charaTexSwapOverride.texSwapByName["f_diva_" + chLow + "000_eyebrow"] = m.diffuseTex;
						}
						pair.animationOnly = true;
						std::printf("[PV3D] Detected face texture-carrier %s (%zu swaps mapped to %sitm000)\n",
							stemLow.c_str(), charaTexSwapOverride.texSwapByName.size(), chLow.c_str());
					}
					else
					{
						LoadSkinParamsForModule(pair.cpu->Name);
						for (auto& rig : charaRigs) rig.RegisterObjSet(*pair.cpu, pair.osage);
					}
					charaSets.push_back(std::move(pair));
				}
			}
			charaRigs[0].FinalizeRig();
			charaRigs[1].FinalizeRig();

			// 5. Load Motion Database + ALL Character Dance Motions (mot_PV<id>.farc -> P1 + P2!)
			if (motDb.boneNames.empty())
			{
				for (const char* dbName : { "rob/mot_db.farc", "rob/mod_mot_db.farc" })
				{
					const fs::path p = FindAsset(dbName);
					if (p.empty()) continue;
					if (auto farc = IO::FArc::Open(WideToUtf8(p.wstring())))
					{
						for (const auto& e : farc->GetEntries())
						{
							auto raw = e.ReadArray();
							MotDatabase db;
                            if (db.ParseMotDb(raw.get(), e.OriginalSize))
							{
								if (motDb.boneNames.empty()) motDb.boneNames = std::move(db.boneNames);
                                for (auto& pair : db.motionSlots) motDb.motionSlots.emplace(pair.first,std::move(pair.second));
                                std::printf("[PV3D] Loaded mot_db (%zu bone names)\n", motDb.boneNames.size());
								break;
							}
						}
					}

				}
			}
			if (cmnMotions.empty())
			{
				if (const fs::path cmnPath = FindAsset("rob/mot_CMN.farc"); !cmnPath.empty())
				{
					if (auto farc = IO::FArc::Open(WideToUtf8(cmnPath.wstring())))
					{
						for (const auto& e : farc->GetEntries())
						{
							auto raw = e.ReadArray();
							if (motDb.ParseAllMotions(raw.get(), e.OriginalSize, cmnMotions) > 0)
							{
								std::printf("[PV3D] Loaded %zu common motion(s) from %s\n", cmnMotions.size(), e.Name.c_str());
								break;
							}
						}
					}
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
						if (motDb.ParseAllMotions(raw.get(), e.OriginalSize, charaMotions) > 0)
						{
							std::printf("[PV3D] Loaded %zu dance motion(s) from %s (mot[0]: %u frames, %zu tracks, %zu bones)\n",
								charaMotions.size(), e.Name.c_str(),
								charaMotions[0].frameCount, charaMotions[0].keySets.size(), charaMotions[0].boneIds.size());
							break;
						}
					}
				}
			}

			durationSec = (cameraAnim.durationFrames > 60.0f)
				? (cameraAnim.durationFrames / cameraAnim.fps)
				: (!charaMotions.empty() ? (charaMotions[0].frameCount / 60.0) : 180.0);

			// 6. Load DSC PV Timeline (CHANGE_FIELD, MUSIC_PLAY, DATA_CAMERA, SET_MOTION, MIKU_DISP/MOVE/ROT, MOUTH_ANIM)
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
				bool gotMusic = false, gotCam = false;
				int branch = 0, activePart[3] = {-1,-1,-1};
				double cameraOrigin[3] = {};
				std::unordered_map<int, double> playOrigins[2];
				for (const auto& cmd : chart.commands)
				{
					if (cmd.Type == PVCommandType::Time)
					{
						curT = static_cast<i32>(cmd.Param[0]) / 100000.0;
					}
					else if (cmd.Type == PVCommandType::PVBranchMode)
						branch = static_cast<int>(cmd.Param[0]);
					else if (branch == 1) continue; // Play the success ending.
					else if (cmd.Type == PVCommandType::HandScale)
					{
						int side = static_cast<int>(cmd.Param[1]);
						if ((side == 0 || side == 1) && cmd.Param[2] > 0 && cmd.Param[2] < 10000)
							handCues.push_back({curT, static_cast<int>(cmd.Param[0]), side, cmd.Param[2] * 0.001f});
					}
					else if (cmd.Type == PVCommandType::MusicPlay && !gotMusic)
					{
						dscMusicStartSec = curT;
						gotMusic = true;
					}
					else if (cmd.Type == PVCommandType::DataCamera || cmd.Type == PVCommandType::DataCameraStart)
					{
						const int channel = static_cast<int>(cmd.Param[0]), part = static_cast<int>(cmd.Param[1]);
						if (channel < 0 || channel >= 3) continue;
						if (!gotCam) { dscCameraStartSec = curT; gotCam = true; }
						if (cmd.Type == PVCommandType::DataCameraStart || activePart[channel] != part)
						{
							activePart[channel] = part;
							cameraOrigin[channel] = curT;
						}
						if (cmd.Type == PVCommandType::DataCamera)
							cameraCues.push_back({curT, cameraOrigin[channel], part});
					}
					else if (cmd.Type == PVCommandType::SetPlaydata || cmd.Type == PVCommandType::SetMotion)
					{
						const int cid = static_cast<int>(cmd.Param[0]);
						if (cid < 0 || cid >= 2) continue;
						const int id = static_cast<int>(cmd.Param[1]);
						if (cmd.Type == PVCommandType::SetPlaydata)
							playOrigins[cid][id] = curT;
						else
						{
							// SET_MOTION[2] is a blend duration, not a frame offset.
							const i32 speed = static_cast<i32>(cmd.Param[3]);
							auto origin = playOrigins[cid].find(id);
							if (origin == playOrigins[cid].end()) origin = playOrigins[cid].find(0);
							dscMotionEvents.push_back({ curT, cid, id,
								origin == playOrigins[cid].end() ? curT : origin->second,
								speed == -1 ? 1.0f : std::max(0, speed) * 0.001f });
						}
					}
					else if (cmd.Type == PVCommandType::ChangeField)
					{
						const int fid = static_cast<int>(cmd.Param[0]);
						if (fid > 0) dscFieldEvents.push_back({ curT, fid });
					}
					else if (cmd.Type == PVCommandType::SceneFade)
					{
						const f32 dur = std::max(0.0f, static_cast<i32>(cmd.Param[0]) * 0.001f);
						const f32 a0 = std::clamp(static_cast<i32>(cmd.Param[1]) * 0.001f, 0.0f, 1.0f);
						const f32 a1 = std::clamp(static_cast<i32>(cmd.Param[2]) * 0.001f, 0.0f, 1.0f);
						const vec3 col(
							std::clamp(static_cast<i32>(cmd.Param[3]) * 0.001f, 0.0f, 1.0f),
							std::clamp(static_cast<i32>(cmd.Param[4]) * 0.001f, 0.0f, 1.0f),
							std::clamp(static_cast<i32>(cmd.Param[5]) * 0.001f, 0.0f, 1.0f));
						dscSceneFadeEvents.push_back({ curT, dur, a0, a1, col });
					}
					else if (cmd.Type == PVCommandType::PartsDisp && cmd.Param[1] == 31)
					{
						// Whole-model visibility is independent of MIKU_DISP.
						dscPartsDispEvents.push_back({curT, int(cmd.Param[0]), cmd.Param[2] != 0});
					}
					else if (cmd.Type == PVCommandType::MikuDisp)
					{
						const int cid = static_cast<int>(cmd.Param[0]);
						if (cid >= 0 && cid < 2)
							dscMikuDispEvents.push_back({ curT, cid, cmd.Param[1] != 0 });
					}
					else if (cmd.Type == PVCommandType::MikuMove)
					{
						const int cid = static_cast<int>(cmd.Param[0]);
						if (cid >= 0 && cid < 2)
						{
							vec3 pos(
								static_cast<i32>(cmd.Param[1]) / 1000.0f,
								static_cast<i32>(cmd.Param[2]) / 1000.0f,
								static_cast<i32>(cmd.Param[3]) / 1000.0f);
							dscMikuMoveEvents.push_back({ curT, cid, pos });
						}
					}
					else if (cmd.Type == PVCommandType::MikuRot)
					{
						const int cid = static_cast<int>(cmd.Param[0]);
						if (cid >= 0 && cid < 2)
							dscMikuRotEvents.push_back({ curT, cid, glm::radians(static_cast<i32>(cmd.Param[1]) / 1000.0f) });
					}
					else if (cmd.Type == PVCommandType::Expression)
					{
						const int cid = static_cast<int>(cmd.Param[0]);
						if (cid >= 0 && cid < 2)
						{
							const int exprId = static_cast<int>(cmd.Param[1]);
							const i32 rawStr = static_cast<i32>(cmd.Param[2]);
							const i32 rawDur = static_cast<i32>(cmd.Param[3]);
							const f32 str = (rawStr < 0) ? 1.0f : std::clamp(rawStr > 100 ? rawStr * 0.001f : rawStr * 0.01f, 0.0f, 1.0f);
							const f32 durF = (rawDur < 0) ? 6.0f : std::max(0.0f, rawDur * 0.001f * 60.0f);
							const int slot = ExpressionBank::FaceSlot(static_cast<size_t>(std::max(0, exprId)));
							if (slot >= 0)
								expressions.performers[cid].face.push_back({ static_cast<float>(curT * 60.0), str, durF, slot });
						}
					}
					else if (cmd.Type == PVCommandType::EyeAnim)
					{
						const int cid = static_cast<int>(cmd.Param[0]);
						if (cid >= 0 && cid < 2)
						{
							const i32 eyeMode = static_cast<i32>(cmd.Param[1]);
							const i32 blendMs = static_cast<i32>(cmd.Param[2]);
							const f32 durF = (blendMs <= 0) ? 2.0f : (blendMs * 0.001f * 60.0f);
							const float fNow = static_cast<float>(curT * 60.0);
							if (eyeMode == 1) // close
								expressions.performers[cid].eyelids.push_back({ fNow, 1.0f, durF, 3 });
							else if (eyeMode == 2) // open
								expressions.performers[cid].eyelids.push_back({ fNow, 0.0f, durF, 3 });
							else if (eyeMode == 0) // quick blink
							{
								expressions.performers[cid].eyelids.push_back({ fNow, 1.0f, 3.0f, 3 });
								expressions.performers[cid].eyelids.push_back({ fNow + 5.0f, 0.0f, 4.0f, 3 });
							}
						}
					}
					else if (cmd.Type == PVCommandType::MouthAnim)
					{
						const int cid = static_cast<int>(cmd.Param[0]);
						if (cid >= 0 && cid < 2)
						{
							const int mtype = static_cast<int>(cmd.Param[2]);
							const i32 rawDur = static_cast<i32>(cmd.Param[3]);
							const f32 dur = (rawDur < 0) ? 0.1f : std::max(0.0f, rawDur * 0.001f);
							const int slot = ExpressionBank::MouthSlot(static_cast<size_t>(std::max(0, mtype)));
							if (slot >= 0)
								expressions.performers[cid].mouth.push_back({ static_cast<float>(curT * 60.0), 1.0f, dur * 60.0f, slot });
							dscMouthEvents.push_back({ curT, cid, mtype, dur, 1.0f });
						}
					}
				}
				std::printf("[PV3D] Loaded DSC timeline %s (%zu field cuts, %zu disp, %zu mouth, musicStart=%.2fs)\n",
					dscRel, dscFieldEvents.size(), dscMikuDispEvents.size(), dscMouthEvents.size(), dscMusicStartSec);
				break;
			}

			// Use the base motion database for character clips even when the PV is supplied by a mod.
			auto readEntry = [&](std::string rel, const std::string& target) -> std::vector<u8> {
				const auto path = FindAsset(rel);
				if (!path.empty())
					if (auto archive = IO::FArc::Open(WideToUtf8(path.wstring())))
						for (const auto& entry : archive->GetEntries())
							if (ToLower(entry.Name) == target && entry.OriginalSize)
							{
								auto bytes = entry.ReadArray();
								if (bytes) return {bytes.get(), bytes.get() + entry.OriginalSize};
							}
				return {};
			};
			char expName[64];
			std::snprintf(expName, sizeof(expName), "pv_expression/exp_PV%03d.bin", pvId);
			std::vector<u8> events;
			if (auto path = FindAsset(expName); !path.empty() && ReadFileBytes(path, events))
			{
				// Modern PVs drive face/eyelids from exp_PV*.bin (superseding any DSC expression keys)
				expressions.performers[0].face.clear();
				expressions.performers[1].face.clear();
				expressions.performers[0].eyelids.clear();
				expressions.performers[1].eyelids.clear();
				expressions.ReadEvents(events);
			}
			expressions.LoadClips(motDb, pvMeta.chara, readEntry("rob/rob_mot_tbl.bin", "rob_cmn_mottbl.bin"),
				readEntry("rob/mot_db.farc", "mot_db.bin"), readEntry("rob/mot_" + pvMeta.chara + ".farc", "mot_" + ToLower(pvMeta.chara) + ".bin"));
			std::printf("[PV3D] Facial slots=%zu events=%zu/%zu blinks=%zu/%zu\n", expressions.clips.size(),
				expressions.performers[0].face.size(), expressions.performers[1].face.size(),
				expressions.performers[0].eyelids.size(), expressions.performers[1].eyelids.size());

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
						if (std::getenv("PV_TRACE_TEXTURES"))
						{
							for (size_t ti = 0; ti < pvSprSet->TexSet.Textures.size(); ++ti)
							{
								const auto& t = pvSprSet->TexSet.Textures[ti];
								if (!t) { std::printf("[2DTEX] %zu <null>\n", ti); continue; }
								std::printf("[2DTEX] %zu fmt=%d size=%dx%d mips=%zu\n", ti, static_cast<int>(t->GetFormat()),
									t->GetSize().x, t->GetSize().y, t->MipMapsArray.size());
							}
							for (const auto& sp : pvSprSet->Sprites)
								std::printf("[2DSPR] %s tex=%d region=%.0f,%.0f,%.0f,%.0f\n", sp.Name.c_str(), sp.TextureIndex,
									sp.PixelRegion.x, sp.PixelRegion.y, sp.PixelRegion.z, sp.PixelRegion.w);
						}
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
			lastPhysicsTick[0] = lastPhysicsTick[1] = -1;
			charaRigs[0].ResetPhysics();
			charaRigs[1].ResetPhysics();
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

		bool DrawPvAetLayer(const std::string& layerName, f32 elapsedFrames, bool clearTarget = false)
		{
			if (layerName.empty() || !pvAetSet || !pvSprSet || !renderer2D || !aetRenderer || !glBackend2D)
				return false;
			const std::string target = ToLower(layerName);
			std::string targetAlt = target;
			if (targetAlt.size() > 3 && (targetAlt.compare(targetAlt.size() - 3, 3, "__f") == 0 || targetAlt.compare(targetAlt.size() - 3, 3, "__b") == 0))
				targetAlt.resize(targetAlt.size() - 3);

			const Graphics::Aet::Scene* foundScene = nullptr;
			const Graphics::Aet::Layer* foundLayer = nullptr;
			auto matchComp = [&](const Graphics::Aet::Scene* sc, const Graphics::Aet::Composition* comp) {
				if (!comp) return false;
				for (const auto& layer : comp->GetLayers())
				{
					if (!layer) continue;
					const std::string ln = ToLower(layer->GetName());
					if (ln == target || ln == targetAlt)
					{
						foundScene = sc;
						foundLayer = layer.get();
						return true;
					}
				}
				return false;
			};
			for (const auto& scene : pvAetSet->GetScenes())
			{
				if (!scene) continue;
				if (matchComp(scene.get(), scene->RootComposition.get())) break;
				for (const auto& comp : scene->Compositions)
					if (matchComp(scene.get(), comp.get())) break;
				if (foundLayer) break;
			}
			if (std::getenv("PV_TRACE_SCENE"))
			{
				std::printf("[AET_LOOKUP] '%s' scenes=%zu found=%d", layerName.c_str(), pvAetSet->GetScenes().size(), foundLayer ? 1 : 0);
				if (!foundLayer)
				{
					std::printf(" layers=[");
					size_t printed = 0;
					for (const auto& scene : pvAetSet->GetScenes())
					{
						if (!scene) continue;
						auto dumpComp = [&](const Graphics::Aet::Composition* comp) {
							if (!comp) return;
							for (const auto& layer : comp->GetLayers())
							{
								if (!layer || printed >= 24) continue;
								std::printf("%s%s", printed ? "," : "", layer->GetName().c_str());
								++printed;
							}
						};
						dumpComp(scene->RootComposition.get());
						for (const auto& comp : scene->Compositions) dumpComp(comp.get());
					}
					std::printf("]");
				}
				std::printf("\n");
			}
			if (!foundLayer || !foundScene) return false;
			// Support looping AET layers (st_lp..ed_lp) as well as one-shot intro/outro effects
			f32 localFrame = foundLayer->StartFrame + elapsedFrames;
			if (localFrame > foundLayer->EndFrame)
			{
				const auto lpStart = foundLayer->FindMarkerFrame("st_lp");
				const auto lpEnd = foundLayer->FindMarkerFrame("ed_lp");
				if (lpStart && lpEnd && *lpEnd > *lpStart + 0.5f)
					localFrame = *lpStart + std::fmod(localFrame - *lpStart, *lpEnd - *lpStart);
				else
					return false;
			}
			if (localFrame < foundLayer->StartFrame) return false;
			if (std::getenv("PV_TRACE_SCENE"))
				std::printf("[AET] %s frame=%.2f range=%.1f..%.1f\n", foundLayer->GetName().c_str(), localFrame,
					foundLayer->StartFrame, foundLayer->EndFrame);

			bool anySpriteResolved = false;
			size_t spriteMisses = 0;
			aetRenderer->SetSprGetter([this,&anySpriteResolved,&spriteMisses](const Graphics::Aet::VideoSource& src) {
				auto view = Render::SprSetNameStringSprGetter(src, pvSprSet.get());
				if (view.Tex) anySpriteResolved = true; else ++spriteMisses;
				if (std::getenv("PV_TRACE_SCENE"))
					std::printf("[SPR] '%s' -> %s\n", src.Name.c_str(), view.Spr ? view.Spr->Name.c_str() : "MISSING");
				return view;
			});

			Render::Camera2D cam2D {};
			cam2D.ProjectionSize = vec2(
				foundScene->Resolution.x > 0 ? static_cast<f32>(foundScene->Resolution.x) : 1280.0f,
				foundScene->Resolution.y > 0 ? static_cast<f32>(foundScene->Resolution.y) : 720.0f);
			auto rt2D = Render::Renderer2D::CreateRenderTarget();
			rt2D->Param.Clear = clearTarget;
			rt2D->Param.ClearColor = vec4(0.0f, 0.0f, 0.0f, 1.0f);
			glBackend2D->SetViewport(width, height);
			renderer2D->Begin(cam2D, *rt2D);
			aetRenderer->DrawLayer(*foundLayer, localFrame);
			renderer2D->End();
			if (std::getenv("PV_TRACE_SCENE"))
				std::printf("[AET] %s frame=%.2f sprites=%d misses=%zu\n", foundLayer->GetName().c_str(), localFrame,
					anySpriteResolved ? 1 : 0, spriteMisses);
			return anySpriteResolved;
		}

		void RenderAtTime(double tSec)
		{
			const double dscSec = dscMusicStartSec + tSec;
			const f32 camFrame = static_cast<f32>(std::max(0.0, dscSec - dscCameraStartSec) * 60.0);
			const f32 aspect = static_cast<f32>(width) / static_cast<f32>(std::max(1, height));

			CameraState cam {};
			if (!freeCam)
			{
				A3DCFile::SampledCamera sc;
				const A3DCFile* camera = &cameraAnim;
				double origin = dscCameraStartSec;
				for (const auto& cue : cameraCues)
				{
					if (cue.at > dscSec + 1e-5) break;
					auto part = cameraParts.find(cue.part);
					camera = part == cameraParts.end() ? &cameraAnim : &part->second;
					origin = part == cameraParts.end() && cue.part != 1 ? dscCameraStartSec : cue.origin;
				}
				if (camera->SampleCamera(static_cast<float>((dscSec - origin) * camera->fps), aspect, sc))
				{
					cam.eye = sc.eye;
					cam.target = sc.target;
					cam.up = sc.up;
					if (std::getenv("PV_TRACE_CAMERA"))
						std::printf("[CAM] t=%.6f eye=%.6f,%.6f,%.6f target=%.6f,%.6f,%.6f up=%.6f,%.6f,%.6f\n",
							tSec,sc.eye.x,sc.eye.y,sc.eye.z,sc.target.x,sc.target.y,sc.target.z,sc.up.x,sc.up.y,sc.up.z);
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

			// Resolve active PV field from DSC CHANGE_FIELD timeline + preserve continuous auth_3d animations across cuts!
			int activeFieldId = 1;
			double activeFieldStartDsc = 0.0;
			double aetBackStartDsc = 0.0, aetFrontStartDsc = 0.0;
			std::string prevAetBack, prevAetFront;
			std::unordered_map<std::string, double> animStartSec;
			std::unordered_map<std::string, f32> animStartFrame;
			std::unordered_set<std::string> prevActiveAnims;
			if (!dscFieldEvents.empty())
			{
				for (const auto& ev : dscFieldEvents)
				{
					if (ev.dscSec > dscSec + 1e-4) break;
					activeFieldId = ev.fieldId;
					activeFieldStartDsc = ev.dscSec;
					std::unordered_set<std::string> curActiveAnims;
					std::string curAetBack, curAetFront;
					auto itF = pvMeta.fields.find(ev.fieldId);
					if (itF != pvMeta.fields.end())
					{
						curAetBack = ToLower(itF->second.aetBack);
						curAetFront = ToLower(itF->second.aetFront);
						for (size_t i = 0; i < itF->second.auth3dList.size(); ++i)
						{
							const std::string an = ToLower(itF->second.auth3dList[i]);
							if (an.empty()) continue;
							curActiveAnims.insert(an);
							const bool hasExplicitFrame = (i < itF->second.auth3dFrameList.size() && itF->second.auth3dFrameList[i] >= 0);
							// Only start/reset an auth_3d animation if it wasn't ALREADY playing in the previous field,
							// or if auth_3d_frame_list explicitly seeks it to a new frame!
							if (hasExplicitFrame || !prevActiveAnims.count(an))
							{
								animStartSec[an] = ev.dscSec;
								animStartFrame[an] = hasExplicitFrame ? static_cast<f32>(itF->second.auth3dFrameList[i]) : 0.0f;
							}
						}
					}
					if (curAetBack != prevAetBack) { aetBackStartDsc = ev.dscSec; prevAetBack = curAetBack; }
					if (curAetFront != prevAetFront) { aetFrontStartDsc = ev.dscSec; prevAetFront = curAetFront; }
					prevActiveAnims = std::move(curActiveAnims);
				}
			}
			const PvFieldDef* curField = nullptr;
			if (auto itF = pvMeta.fields.find(activeFieldId); itF != pvMeta.fields.end())
				curField = &itF->second;

			const f32 fieldElapsedFrames = static_cast<f32>(std::max(0.0, dscSec - activeFieldStartDsc) * 60.0);
			const f32 aetBackFrames = static_cast<f32>(std::max(0.0, dscSec - aetBackStartDsc) * 60.0);
			const f32 aetFrontFrames = static_cast<f32>(std::max(0.0, dscSec - aetFrontStartDsc) * 60.0);

			// Apply dynamic field lighting from STGPV*_EFF_LT_*.a3da + npr_type
			const auto& wantedStage = curField && !curField->stage.empty() ? curField->stage : pvMeta.stageName;
            if (wantedStage != lightStage) LoadLightingParam(currentPvId,wantedStage);
            SceneLighting frameLight = lighting;
			frameLight.frameTick = static_cast<i32>(std::floor(dscSec * 60.0 + 1e-7));
			frameLight.fieldId = activeFieldId;
			if (curField)
			{
				frameLight.nprType = curField->nprType;
				if (!curField->light.empty())
				{
					auto itLt = stageAnimByName.find(ToLower(curField->light));
					if (itLt != stageAnimByName.end())
					{
						const auto& ltAnim = stageAnims[itLt->second];
						f32 lf = fieldElapsedFrames;
						if (ltAnim.durationFrames > 1.0f) lf = std::min(lf, ltAnim.durationFrames);
						frameLight.ApplyLightControls(ltAnim, lf);
						const auto& fog = ltAnim.depthFog;
						if (fog.density.HasData())
						{
							frameLight.fogDensity = std::max(0.0f, fog.density.Sample(lf));
							frameLight.fogStart = fog.start.Sample(lf);
							frameLight.fogEnd = fog.end.Sample(lf);
							for (int k = 0; k < 3; ++k)
								frameLight.fogColor[k] = fog.color[k].Sample(lf, frameLight.fogColor[k]);
						}
						for (const auto& lt : ltAnim.lights)
						{
							const std::string ln = ToLower(lt.name);
							// CharColor (5) is a separate color control, not the character key light.
							const bool isChar = (lt.id == 0 || ln == "char");
							const bool isStg  = (lt.id == 1 || ln == "stage");
							if (!isChar && !isStg) continue;
							auto sampleColor = [&](const A3DCurve* rgb, vec3& value) {
								for (int k = 0; k < 3; ++k) value[k] = rgb[k].Sample(lf, value[k]);
							};
							sampleColor(lt.diffuse, isChar ? frameLight.charaDiffuse : frameLight.stageDiffuse);
							sampleColor(lt.ambient, isChar ? frameLight.charaAmbient : frameLight.stageAmbient);
							sampleColor(lt.specular, isChar ? frameLight.charaSpecular : frameLight.stageSpecular);
							if (lt.hasPos)
							{
								vec3 p(lt.pos[0].Sample(lf, 0.0f), lt.pos[1].Sample(lf, 1.0f), lt.pos[2].Sample(lf, 1.0f));
								if (glm::length(p) > 0.05f)
								{
									if (isChar) frameLight.charaLightDir = glm::normalize(p);
									else if (isStg) frameLight.stageLightDir = glm::normalize(p);
								}
							}
						}
					}
				}
			}

			// 0. If field has aet_back (2D backdrop behind 3D), draw it onto the default backbuffer FIRST!
			bool drewAetBack = false;
			if (curField && !curField->aetBack.empty())
				drewAetBack = DrawPvAetLayer(curField->aetBack, aetBackFrames, true);
			if (curField)
				for (const auto& extra : curField->aetBackExtra)
					if (!extra.empty()) drewAetBack = DrawPvAetLayer(extra, aetBackFrames, false) || drewAetBack;

			renderer.BeginFrame(cam, frameLight, drewAetBack);

			// 1. Render Stage: static base objects + ALL visible Auth3D objects with tex_transform & tex_pat!
			std::unordered_map<std::string, const GpuObj*> stageObjByName;
			for (const auto& stg : stageSets)
				if (stg.gpu)
					for (const auto& obj : stg.gpu->objects)
						stageObjByName[ToLower(obj.name)] = &obj;

			std::unordered_set<std::string> animatedStageObjNames;
			struct AnimStageDraw { const GpuObj* obj; mat4 world; std::string key; };
			std::vector<AnimStageDraw> animStageDraws;
			std::unordered_map<std::string, ObjMaterialOverride> objMatOverrides;

			auto sampleOverrides = [&](const A3DCFile& anim, const A3DAnimObject& ao, f32 af, ObjMaterialOverride& ov) {
				for (const auto& tt : ao.texTransforms)
					ov.uvByTexName[ToLower(tt.name)] = tt.SampleUvMatrix(af);
				for (const auto& tp : ao.texPats)
				{
					const auto curve = anim.namedCurves.find(tp.pat);
					if (curve == anim.namedCurves.end() || tp.name.size() <= 3) continue;
					const f32 offset = tp.patOffset.Sample(af);
					f32 frame = af + offset;
					if (offset != 0 && anim.durationFrames > 0 && frame >= anim.durationFrames)
						frame = std::fmod(frame, anim.durationFrames);
					const int index = static_cast<int>(std::round(curve->second.Sample(frame)));
					const std::string base = ToLower(tp.name);
					char suffix[16];
					std::snprintf(suffix, sizeof(suffix), "%03d", index);
					if (const u32 texture = renderer.FindGlTexByName(base.substr(0, base.size() - 3) + suffix))
						ov.texSwapByName[base] = texture;
				}
			};

			auto collectAnimDraws = [&](const A3DCFile& anim, f32 af) {
				if (anim.durationFrames > 1.0f)
				{
					// Loop stage auth_3d animations seamlessly (e.g. 89-frame looping backgrounds STGPV082S01/S02/S21!)
					if (af >= anim.durationFrames)
						af = std::fmod(af, anim.durationFrames);
					af = std::max(0.0f, af);
				}
				for (size_t oi = 0; oi < anim.objects.size(); ++oi)
				{
					const auto& ao = anim.objects[oi];
					const bool hasMatAnim = !ao.texTransforms.empty() || !ao.texPats.empty();
					if (!ao.transform.valid && !hasMatAnim) continue;
					std::string key = ToLower(!ao.uidName.empty() ? ao.uidName : ao.name);
					if (key.rfind("obj_", 0) == 0 && key.size() > 4) key = key.substr(4);

					if (hasMatAnim)
						sampleOverrides(anim, ao, af, objMatOverrides[key]);

					if (!ao.transform.valid) continue;
					animatedStageObjNames.insert(key);
					if (!anim.SampleObjectWorldVisible(oi, af)) continue;
					auto itObj = stageObjByName.find(key);
					std::string resolvedKey = key;
					if (itObj == stageObjByName.end() && !ao.name.empty())
					{
						std::string k2 = ToLower(ao.name);
						if (k2.rfind("obj_", 0) == 0 && k2.size() > 4) k2 = k2.substr(4);
						itObj = stageObjByName.find(k2);
						if (itObj != stageObjByName.end()) resolvedKey = k2;
					}
					if (itObj != stageObjByName.end())
					{
						animatedStageObjNames.insert(resolvedKey);
						if (hasMatAnim && resolvedKey != key)
							sampleOverrides(anim, ao, af, objMatOverrides[resolvedKey]);
						animStageDraws.push_back({ itObj->second, anim.SampleObjectWorldMatrix(oi, af), resolvedKey });
					}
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
			const std::string wantedStageLow = ToLower(wantedStage);
			char baseStgLow[32];
			std::snprintf(baseStgLow, sizeof(baseStgLow), "stgpv%03d", currentPvId);
			for (const auto& stg : stageSets)
			{
				if (!stg.gpu || stg.animationOnly) continue;
				if (!wantedStageLow.empty() && stg.cpu)
				{
					const std::string setLow = ToLower(stg.cpu->Name);
					// When a field specifies an explicit sub-stage (e.g. stgpvXXXs02), avoid drawing competing sub-stages (e.g. stgpvXXXs01)
					const bool isSubStage = (setLow.rfind(baseStgLow, 0) == 0 && setLow.size() > std::strlen(baseStgLow) &&
						setLow[std::strlen(baseStgLow)] == 's');
					if (isSubStage && setLow != wantedStageLow && setLow != wantedStageLow + "hrc")
						continue;
				}
				for (const auto& obj : stg.gpu->objects)
				{
					const std::string ln = ToLower(obj.name);
					if (ln.find("_eff_") != std::string::npos) continue;
					if (animatedStageObjNames.count(ln)) continue;
					auto itOv = objMatOverrides.find(ln);
					renderer.DrawSingleObj(obj, mat4(1.0f), false, nullptr,
						(itOv != objMatOverrides.end() && !itOv->second.Empty()) ? &itOv->second : nullptr);
					++staticStageDrawn;
				}
			}
			for (const auto& ad : animStageDraws)
			{
				auto itOv = objMatOverrides.find(ad.key);
				renderer.DrawSingleObj(*ad.obj, ad.world, false, nullptr,
					(itOv != objMatOverrides.end() && !itOv->second.Empty()) ? &itOv->second : nullptr);
			}

			// 2. Evaluate & Render ALL visible Performers (P1 = mot[0], P2 = mot[1]!) with real bone_data + OSAGE + lip-sync!
			bool mikuVis[2] = { true, false };
			for (const auto& dv : dscMikuDispEvents)
			{
				if (dv.dscSec > dscSec + 1e-4) break;
				if (dv.charaId >= 0 && dv.charaId < 2) mikuVis[dv.charaId] = dv.visible;
			}
			bool hiddenParts[2] = {};
			for (const auto& dv : dscPartsDispEvents)
			{
				if (dv.dscSec > dscSec + 1e-4) break;
				if (dv.charaId >= 0 && dv.charaId < 2) hiddenParts[dv.charaId] = !dv.visible;
			}
			for (int i = 0; i < 2; ++i) mikuVis[i] &= !hiddenParts[i];
			// Sample DSC MOUTH_ANIM for each performer
			f32 mouthOpen[2] = { 0.0f, 0.0f };
			f32 mouthWide[2] = { 0.0f, 0.0f };
			for (int ci = 0; ci < 2; ++ci)
			{
				const PvMouthEvent* lastM = nullptr;
				for (const auto& me : dscMouthEvents)
				{
					if (me.dscSec > dscSec + 1e-4) break;
					if (me.charaId == ci) lastM = &me;
				}
				if (lastM && (dscSec - lastM->dscSec) < lastM->durationSec + 0.12)
				{
					const f32 elapsed = static_cast<f32>(dscSec - lastM->dscSec);
					const f32 env = (elapsed < 0.04f) ? (elapsed / 0.04f)
						: std::clamp(1.0f - std::max(0.0f, elapsed - lastM->durationSec) / 0.12f, 0.0f, 1.0f);
					const f32 s = lastM->strength * env;
					// Common DIVA mouth IDs: 0=A, 1=I, 2=U, 3=E, 4=O, 8=Smile/Closed, 10/11=OpenSmile, 21=Sing
					switch (lastM->mouthType)
					{
					case 0: case 4: case 21: mouthOpen[ci] = 0.85f * s; mouthWide[ci] = 0.25f * s; break;
					case 1: case 3:          mouthOpen[ci] = 0.45f * s; mouthWide[ci] = 0.70f * s; break;
					case 2:                  mouthOpen[ci] = 0.55f * s; mouthWide[ci] = -0.25f * s; break;
					case 10: case 11:        mouthOpen[ci] = 0.65f * s; mouthWide[ci] = 0.55f * s; break;
					case 8:                  mouthOpen[ci] = 0.05f * s; mouthWide[ci] = 0.40f * s; break;
					default:                 mouthOpen[ci] = 0.35f * s; mouthWide[ci] = 0.20f * s; break;
					}
				}
			}

			// Natural periodic blink (~every 3.6s, 0.14s blink duration)
			const f32 blinkCycle = std::fmod(static_cast<f32>(std::max(0.0, tSec)), 3.6f);
			const f32 blinkAmt = (blinkCycle > 3.46f) ? std::sin((blinkCycle - 3.46f) / 0.14f * 3.14159265f) : 0.0f;

			const int performerCount = (charaMotions.size() >= 2) ? 2 : 1;
			for (int ci = 0; ci < performerCount; ++ci)
			{
				if (!mikuVis[ci]) { lastPhysicsTick[ci] = -1; continue; }
				const MotClip* clip = charaMotions.empty() ? nullptr : &charaMotions[ci];
				char setName[32];
                std::snprintf(setName,sizeof(setName),"PV%03d",currentPvId);
                const auto set = motDb.motionSlots.find(setName);
                int headObject = 0;
				auto samplePose = [&](double time, bool advance) {
					double frame = time * 60.0;
                    int motionId = -1;
					for (const auto& ev : dscMotionEvents)
					{
						if (ev.dscSec > time + 1e-5) break;
						if (ev.charaId != ci) continue;
						motionId = ev.motionId;
                        frame = ((ev.dscSec - ev.originSec) + (time - ev.dscSec) * ev.speed) * 60.0;
					}
					const auto name = pvMeta.motionNames[ci].find(motionId);
                    if (name != pvMeta.motionNames[ci].end()) {
                        bool resolved = false;
                        if (set != motDb.motionSlots.end()) {
                            const auto slot = set->second.find(name->second);
                            if (slot != set->second.end() && slot->second < charaMotions.size()) {
                                clip = &charaMotions[slot->second];
                                resolved = true;
                            }
                        }
                        if (!resolved && !cmnMotions.empty()) {
                            if (auto cmnSet = motDb.motionSlots.find("CMN"); cmnSet != motDb.motionSlots.end()) {
                                const auto slot = cmnSet->second.find(name->second);
                                if (slot != cmnSet->second.end() && slot->second < cmnMotions.size())
                                    clip = &cmnMotions[slot->second];
                            }
                        }
                    }
                    if (std::getenv("PV_TRACE_POSE"))
                        std::printf("[POSE] actor=%d motion=%d slot=%d frame=%.2f\n",ci,motionId,clip?int(clip-charaMotions.data()):-1,frame);
                    vec3 pos(0.0f);
                    f32 yaw = 0.0f;
					for (const auto& mv : dscMikuMoveEvents)
						if (mv.charaId == ci && mv.dscSec <= time + 1e-5) pos = mv.pos;
					for (const auto& rv : dscMikuRotEvents)
						if (rv.charaId == ci && rv.dscSec <= time + 1e-5) yaw = rv.rotYRad;
					const mat4 root = glm::rotate(glm::translate(mat4(1.0f), pos), yaw, vec3(0, 1, 0));
					// DSC EXPRESSION / EYE_ANIM / MOUTH_ANIM (and continuous exp_PV*.bin) are timestamped in song frames (time * 60)!
					const float exprFrame = static_cast<float>(time * 60.0);
					headObject = expressions.HeadObject(ci, exprFrame);
					vec2 hands(1.0f);
					for (const auto& cue : handCues)
						if (cue.actor == ci && cue.at <= time + 1e-5) hands[cue.side] = cue.scale;
					charaRigs[ci].Evaluate(clip, static_cast<f32>(frame), advance ? 1.0f / 60.0f : 0.0f,
						root, mouthOpen[ci], mouthWide[ci], blinkAmt, expressions.Sample(ci, exprFrame), hands);
                    if (advance && std::getenv("PV_VALIDATE_SKIRT"))
                        std::printf("[SKIRT] actor=%d t=%.4f %s\n",ci,time,charaRigs[ci].ValidateSkirt()?"OK":"FAIL");
				};
				// Step collisions and anchors at their actual timeline poses, including at low display FPS.
				const auto tick = static_cast<long long>(std::floor(dscSec * 60.0 + 1e-7));
				auto& last = lastPhysicsTick[ci];
				if (last < 0 || tick < last || tick - last > 8)
				{
					charaRigs[ci].ResetPhysics();
					last = tick - 1;
				}
				const bool stepped = last < tick;
				while (last < tick) samplePose(++last / 60.0, true);
				if (!stepped || dscSec * 60.0 - tick > 1e-7) samplePose(dscSec, false);
				renderer.IncludeShadowCenter(charaRigs[ci].ShadowCenter());

				for (const auto& ch : charaSets)
				{
					if (ch.animationOnly) continue; // skip dummy texture-carrier items (e.g. mikitm879)
					std::vector<std::vector<mat4>> palettes(ch.cpu->Objects.size());
					for (size_t oi = 0; oi < ch.cpu->Objects.size(); ++oi)
						charaRigs[ci].ComputeSkinPalette(ch.cpu->Objects[oi], palettes[oi]);

					const std::string lowName = ToLower(ch.cpu->Name);
					const bool isHeadFacePack = (lowName.size() >= 6 && lowName.compare(lowName.size() - 6, 6, "itm000") == 0 && ch.cpu->Objects.size() > 1);
					if (isHeadFacePack)
					{
						const std::string part = "_atam_head_0" + std::to_string(headObject) + "_";
						size_t selected = 0;
						for (size_t oi = 0; oi < ch.cpu->Objects.size(); ++oi)
							if (ToLower(ch.cpu->Objects[oi].Name).find(part) != std::string::npos) selected = oi;
						if (selected < ch.gpu->objects.size())
						{
							renderer.DrawSingleObj(ch.gpu->objects[selected], mat4(1.0f), true,
								&palettes[selected], charaTexSwapOverride.Empty() ? nullptr : &charaTexSwapOverride);
						}
					}
					else
					{
						renderer.DrawObjSet(*ch.gpu, mat4(1.0f), true, nullptr, nullptr, &palettes);
					}
				}
			}

			static bool loggedStageOnce = false;
			if (!loggedStageOnce)
			{
				loggedStageOnce = true;
				std::printf("[PV3D] t=%.1fs field=%d npr=%d aetBack='%s' aetFront='%s' mikuVis=(%d,%d) staticStage=%zu animStageDraws=%zu matOverrides=%zu\n",
					tSec, activeFieldId, frameLight.nprType,
					curField ? curField->aetBack.c_str() : "",
					curField ? curField->aetFront.c_str() : "",
					mikuVis[0] ? 1 : 0, mikuVis[1] ? 1 : 0,
					staticStageDrawn, animStageDraws.size(), objMatOverrides.size());
			}

			renderer.EndFrame();

			// 3. Render 2D PV Infographic / Title / HUD AET overlay on top of the 3D scene!
			if (curField)
			{
				if (!curField->aetFront.empty())
					DrawPvAetLayer(curField->aetFront, aetFrontFrames, false);
				for (const auto& extra : curField->aetFrontExtra)
					if (!extra.empty()) DrawPvAetLayer(extra, aetFrontFrames, false);
			}

			// 4. Render DSC SCENE_FADE screen transition overlay (white/black/color fade-in/out)
			if (!dscSceneFadeEvents.empty() && renderer2D && glBackend2D)
			{
				const PvSceneFadeEvent* lastFade = nullptr;
				for (const auto& fe : dscSceneFadeEvents)
				{
					if (fe.dscSec > dscSec + 1e-4) break;
					lastFade = &fe;
				}
				if (lastFade)
				{
					const f32 elapsed = static_cast<f32>(std::max(0.0, dscSec - lastFade->dscSec));
					const f32 t = (lastFade->durationSec > 1e-4f) ? std::clamp(elapsed / lastFade->durationSec, 0.0f, 1.0f) : 1.0f;
					const f32 alpha = lastFade->startAlpha + (lastFade->endAlpha - lastFade->startAlpha) * t;
					if (alpha > 0.004f)
					{
						Render::Camera2D cam2D {};
						cam2D.ProjectionSize = vec2(1280.0f, 720.0f);
						auto rt2D = Render::Renderer2D::CreateRenderTarget();
						rt2D->Param.Clear = false;
						glBackend2D->SetViewport(width, height);
						renderer2D->Begin(cam2D, *rt2D);
						renderer2D->Draw(Render::RenderCommand2D(vec2(0.0f), vec2(1280.0f, 720.0f), vec4(lastFade->color, alpha)));
						renderer2D->End();
					}
				}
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
		if (createAttribs) for (int major : {4,3})
		{
			const int attribs[] = {
				WGL_CONTEXT_MAJOR_VERSION_ARB, major,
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
	int captureFps = 60;
    bool fullRun = false;
	bool noAudio = false;
	bool startFreeCam = false;

	for (int i = 1; i < wargc; ++i)
	{
		const std::string a = argStr(i);
		if (a == "--pv" && i + 1 < wargc) startPv = std::atoi(argStr(++i).c_str());
		else if (a == "--rom" && i + 1 < wargc) cliRoms.push_back(argStr(++i));
		else if (a == "--screenshot" && i + 1 < wargc) screenshotPath = argStr(++i);
		else if (a == "--time" && i + 1 < wargc) screenshotTime = std::atof(argStr(++i).c_str());
		else if (a == "--full-run") fullRun = true;
        else if (a == "--capture-fps" && i + 1 < wargc) captureFps = std::clamp(std::atoi(argStr(++i).c_str()), 10, 240);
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
		// Prefer PV 82 if decrypted assets are present, otherwise pick the first available decrypted PV (e.g. PV 800)
		if (std::find(app.availablePvIds.begin(), app.availablePvIds.end(), 82) != app.availablePvIds.end())
			startPv = 82;
		else if (std::find(app.availablePvIds.begin(), app.availablePvIds.end(), 800) != app.availablePvIds.end())
			startPv = 800;
		else if (!app.availablePvIds.empty())
			startPv = app.availablePvIds.front();
		else
			startPv = 82;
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
		swapInt(0);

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
		// Keep the same half-second pre-roll across display rates for reproducible physics checks.
		if (fullRun) {
            for (int tick=0;tick<=int(app.durationSec*60);++tick)
                app.RenderAtTime(tick/60.0);
            std::printf("[PV3D] Full run %d frames\n",int(app.durationSec*60)+1);
        } else for (int k = captureFps / 2; k >= 0; --k)
			app.RenderAtTime(std::max(0.0, screenshotTime - double(k) / captureFps));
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

		app.RenderAtTime(app.playbackTime);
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
