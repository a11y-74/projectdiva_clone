#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#elif defined(__APPLE__)
#include <OpenGLES/ES3/gl.h>
#else
#include <GLES3/gl3.h>
#endif

#include "Diva3DPvPlayer.h"
#ifdef __ANDROID__
#include "AndroidGl.h"
#endif
#ifdef _WIN32
#include "WinMediaPlayer.h"
#else
#include "MobileStageVideo.h"
#endif
#include "Diva3DRenderer.h"
#include "DivaA3DC.h"
#include "DivaMotion.h"
#include "DivaSkinBlocks.h"
#include "DivaExpression.h"
#include "Dsc.h"
#include "PortableRenderer2D.h"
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

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <sstream>
#include <unordered_map>
#include <unordered_set>

namespace fs = std::filesystem;

namespace Comfy::Diva3D
{
	namespace
	{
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

		bool IsPlainFArcFile(const fs::path& p)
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

		struct LoadedObjPair
		{
			bool animationOnly = false;
			bool expressionPack = false;
			std::unique_ptr<Graphics::ObjSet> cpu;
			std::vector<OsageDefinition> osage;
			std::shared_ptr<GpuObjSet> gpu;
		};

		bool LoadObjSetFromFArc(const fs::path& farcPath, Diva3DRenderer& renderer, bool isCharacter, LoadedObjPair& out)
		{
			const std::string utf8Path = PortableDsc::PathToUtf8(farcPath);
			auto farc = IO::FArc::Open(utf8Path);
			if (!farc) return false;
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
			if (!objEntry) return false;

			auto objSet = std::make_unique<Graphics::ObjSet>();
			objSet->Name = PortableDsc::PathToUtf8(farcPath.stem());
			{
				auto buf = objEntry->ReadArray();
				if (isCharacter) out.osage = ReadOsageDefinitions(buf.get(), objEntry->OriginalSize);
				IO::MemoryStream ms;
				ms.FromBuffer(objEntry->OriginalSize, [&](void* dst, size_t sz) { std::memcpy(dst, buf.get(), sz); });
				IO::StreamReader reader(ms);
				if (objSet->Read(reader) != IO::StreamResult::Success) return false;
			}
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
			// Immediately release heavy CPU textures, vertex arrays, index buffers, and materials
			// after GPU upload! Only objSet->Name, obj.Name, and obj.Skeleton are used at runtime.
			// Cuts CPU RAM by 300-700 MB on heavy 3D PVs (prevents iOS Jetsam OOM kills).
			objSet->TexSet.reset();
			for (auto& obj : objSet->Objects)
			{
				obj.Materials.clear();
				obj.Materials.shrink_to_fit();
				obj.Meshes.clear();
				obj.Meshes.shrink_to_fit();
			}
			out.cpu = std::move(objSet);
			out.gpu = std::move(gpu);
			return true;
		}

		struct PvFieldDef
		{
			std::string stage;
			struct Cue { std::string name; int frame = -3; };
			std::vector<Cue> layers[3];
			int lightFrame = -3;
			std::string light;
			i32 nprType = 0;
			std::vector<std::string> auth3dList;
			std::vector<i32> auth3dFrameList;
		};

		struct PvFieldEvent  { double dscSec = 0.0; int fieldId = 1; };
		struct PvDispEvent   { double dscSec = 0.0; int charaId = 0; bool visible = true; };
		struct PvMoveEvent   { double dscSec = 0.0; int charaId = 0; vec3 pos { 0.0f }; };
		struct PvRotEvent    { double dscSec = 0.0; int charaId = 0; f32 rotYRad = 0.0f; };
		struct PvMouthEvent  { double dscSec = 0.0; int charaId = 0; int mouthType = 0; f32 durationSec = 0.25f; f32 strength = 1.0f; };
		struct PvMotionEvent { double dscSec = 0.0; int charaId = 0; int motionId = 0; double originSec = 0.0; f32 speed = 1.0f; };
		struct PvSceneFadeEvent { double dscSec = 0.0; f32 durationSec = 0.0f; f32 startAlpha = 0.0f; f32 endAlpha = 0.0f; vec3 color { 0.0f }; };
		struct CameraCue     { double at = 0.0, origin = 0.0; int part = 0; };
		struct HandCue       { double at = 0.0; int actor = 0, side = 0; float scale = 1.0f; };

		static constexpr int kMaxPerformers = ExpressionBank::kMaxPerformers;

		struct PerformerMeta
		{
			std::string chara = "MIK";
			int pvCostume = 1;
			std::string type;
		};

		struct PvMetadata
		{
			int pvId = -1;
			std::string title;
			std::string stageName;
			std::unordered_map<int, std::string> motionNames[kMaxPerformers];
			PerformerMeta performers[kMaxPerformers];
			int performerCount = 1;
			std::string chara = "MIK";
			int pvCostume = 1;
			std::unordered_map<int, PvFieldDef> fields;
		};

		std::string StripStageSubSuffix(const std::string& stgLower)
		{
			// Strip trailing sNN (e.g. stgpv096s09 -> stgpv096, pv096s09 -> pv096)
			if (stgLower.size() >= 4 && stgLower[stgLower.size() - 3] == 's' &&
				std::isdigit(static_cast<unsigned char>(stgLower[stgLower.size() - 2])) &&
				std::isdigit(static_cast<unsigned char>(stgLower[stgLower.size() - 1])))
			{
				return stgLower.substr(0, stgLower.size() - 3);
			}
			return stgLower;
		}
	}

	struct Diva3DPvPlayer::Impl
	{
		bool glInitialized = false;
		bool loaded = false;
		int currentPvId = -1;
		std::string lastError;
		i32 width = 1280;
		i32 height = 720;
		bool envTraceScene = false;
		bool envTraceTextures = false;
		bool envDisableAet = false;
		bool envDisableBloom = false;
		bool envDisableRing = false;
		bool envDisableFog = false;
		bool envDisableWeather = false;
		bool envValidateRig = false;
		bool cachedHasStageGeometry = false;
		std::unordered_map<std::string, const GpuObj*> cachedStageObjByName;
		std::unordered_map<std::string, const Graphics::Obj*> cachedStageSkins;
		i32 cachedFieldEventCount = -1;
		int cachedActiveFieldId = 1;
		double cachedActiveFieldStartDsc = 0.0;
		double cachedStageStart = 0.0;
		std::unordered_map<std::string, double> cachedCueStart;
		std::unordered_map<std::string, double> cachedAnimStartSec;
		std::unordered_map<std::string, f32> cachedAnimStartFrame;
		std::vector<std::vector<mat4>> scratchPalettes;
		struct AnimStageDraw { const GpuObj* obj; mat4 world; std::string key; ObjMaterialOverride overrides; };
		std::unordered_set<std::string> scratchAnimatedStageObjNames;
		std::vector<AnimStageDraw> scratchAnimStageDraws;
		std::unordered_map<std::string, ObjMaterialOverride> scratchObjMatOverrides;
		std::vector<std::string> scratchActiveTracks;
		std::vector<mat4> scratchTreeNodes;
		std::unordered_map<std::string, size_t> scratchTreeIndices;
		std::vector<mat4> scratchTreePalette;
		f32 emaRenderMs = 0.0f;
		f32 emaFps = 0.0f;
		std::chrono::steady_clock::time_point lastRenderWall {};
		bool hasRenderWall = false;

		std::vector<fs::path> baseRomRoots;
		std::vector<fs::path> activeRomRoots;
		std::vector<ModuleOverride> moduleOverrides;
		PvMetadata pvMeta {};

		Diva3DRenderer renderer;
		SceneLighting lighting {};
		std::string lightStage;

		std::shared_ptr<Comfy::PortableDsc::IRender2DBackend> glBackend2D;
		Comfy::Render::Renderer2D* renderer2D = nullptr;
		std::unique_ptr<Comfy::Render::AetRenderer> aetRenderer;
		std::unique_ptr<Graphics::Aet::AetSet> pvAetSet;
		std::unique_ptr<Graphics::SprSet> pvSprSet;

		std::vector<LoadedObjPair> stageSets;
		std::vector<LoadedObjPair> charaSets[kMaxPerformers];
		std::vector<A3DCFile> stageAnims;
		std::unordered_map<std::string, size_t> stageAnimByName;
		A3DCFile cameraAnim;
		std::unordered_map<int, A3DCFile> cameraParts;
		std::vector<CameraCue> cameraCues;
		std::vector<HandCue> handCues;
		struct ItemEvent { double time; int actor,index,side,mode,visible; };
		std::vector<ItemEvent> itemEvents;
		enum Effect { CharacterLight, StageLight, Focus, Bloom, Correction, Position, EffectCount };
		struct EffectCue { double at; Effect effect; int id; vec3 pos; };
		std::vector<EffectCue> effects;
		using Values=std::vector<float>;
		std::unordered_map<int,Values> presets[EffectCount];
		std::unordered_map<int,std::string> handNames,pvNames,handModels[2];
		std::unordered_map<std::string,LoadedObjPair> itemSets;
		std::unordered_map<int,std::unordered_map<int,A3DCFile>> itemAnims;

		BoneDataFile boneDataDb;
		bool texDbLoaded = false;
		MotDatabase motDb;
		std::vector<MotClip> cmnMotions;
		bool cmnMotionsLoaded = false;

		ExpressionBank expressions;
		std::vector<MotClip> charaMotions;
		std::vector<MotClip> charaFaceMotions[kMaxPerformers];
		SkinParamDatabase charaSkinParams[kMaxPerformers];
		StageCollisionData stageColi;
		struct StageWind {
			float scale=0,cycle=0,bias=0;
			vec3 axis=vec3(1,0,0);
			vec2 harmonics[16]={};
			void Read(const fs::path& file) {
				std::ifstream in(file);
				ReadStream(in);
			}
			void ReadStream(std::istream& in) {
				std::string line;
				while (std::getline(in,line)) {
					int index; float a,b;
					if (std::sscanf(line.c_str(),"scale %f",&a)==1) scale=a;
					else if (std::sscanf(line.c_str(),"cycle %f",&a)==1) cycle=a;
					else if (std::sscanf(line.c_str(),"bias %f",&a)==1) bias=a;
					else if (std::sscanf(line.c_str(),"rot %f %f",&a,&b)==2) {
						float y=glm::radians(a),z=glm::radians(b);
						axis=vec3(std::cos(y)*std::cos(z),std::sin(z),-std::sin(y)*std::cos(z));
					}
					else if (std::sscanf(line.c_str(),"spc %d %f %f",&index,&a,&b)==3 && index>=0 && index<16)
						harmonics[index]=vec2(a,b);
				}
			}
			vec3 Sample(double seconds) const {
				if (!scale) return vec3(0);
				float phase=cycle*float(std::fmod(seconds*60.0,65536.0)),value=bias;
				for (auto h:harmonics) {
					if (h.x!=0 || h.y!=0) value+=h.x*std::cos(phase)+h.y*std::sin(phase);
					phase*=2;
				}
				return axis*(value*scale*float(std::clamp(seconds,0.,1.)));
			}
		} wind;
		struct StageLightingCacheEntry
		{
			SceneLighting lighting;
			StageWind wind;
			fs::path iblPath;
			std::string iblKey;
			StageCollisionData coli;
			bool hasColi = false;
			bool iblChara = true;
			bool iblStage = true;
			bool hasIbl = false;
		};
		std::unordered_map<std::string, StageLightingCacheEntry> stageLightingCache;
		std::string activeIblKey;
		// Gameplay-first 60 FPS adaptive background pacing (mobile):
		// When heavy 3D background threatens 60 FPS gameplay, render 3D at 30 Hz into bgCacheTex
		// and replay cached background in <0.15ms on alternating frames so notes & input stay 60 FPS!
		bool bgHalfRate = false;
		bool bgLastWasCached = false;
		i32 bgFrameCounter = 0;
		i32 bgSlowStreak = 0;
		i32 bgFastStreak = 0;
		i32 bgHalfHoldFrames = 0;
		double bgLastTimeSec = -1.0;

		std::unordered_map<std::string,std::vector<fs::path>> skinFiles;
		DivaHumanoidRig charaRigs[kMaxPerformers];
		ObjMaterialOverride charaTexSwapOverride[kMaxPerformers];

		double dscMusicStartSec = 0.0;
		#ifdef _WIN32
		PortableDsc::MfVideoDecoder stageMovie;
#else
        std::unique_ptr<MobileStageVideo> stageMovie;
        std::vector<GpuMaterial*> movieMaterials;
#endif
		std::string movieFile, movieTarget, movieSurface, movieDiag;
		bool movieSurfaceBack = false;
		double movieStart = -1;
		std::vector<u8> moviePixels;
		GLuint movieTexture = 0;
		GLuint currentMovieTex = 0;
		int movieWidth=0, movieHeight=0;

		void UpdateMovie(double time)
		{
#ifdef _WIN32
			if (!movieTexture || !stageMovie.IsOpen()) return;
			stageMovie.SetTargetTime(std::max(0.,time));
			i32 w=0,h=0;
			bool dirty=false;
			if (!stageMovie.CopyLatestFrame(moviePixels,w,h,&dirty) || !dirty || w<=0 || h<=0) return;
			GLint old=0;
			glGetIntegerv(GL_TEXTURE_BINDING_2D,&old);
			glBindTexture(GL_TEXTURE_2D,movieTexture);
			if (w!=movieWidth || h!=movieHeight) {
				glTexImage2D(GL_TEXTURE_2D,0,GL_RGB,w,h,0,0x80E1 /* BGRA */,GL_UNSIGNED_BYTE,nullptr);
				movieWidth=w; movieHeight=h;
			}
			glTexSubImage2D(GL_TEXTURE_2D,0,0,0,w,h,0x80E1,GL_UNSIGNED_BYTE,moviePixels.data());
			glBindTexture(GL_TEXTURE_2D,old);
			currentMovieTex = movieTexture;
			if (std::getenv("PV_TRACE_SCENE")) std::printf("[MOVIE_FRAME] %.3f %dx%d\n",time,w,h);
#else
			if (!stageMovie) return;
			const unsigned texture=stageMovie->Frame(std::max(0.,time));
			if (texture) {
				currentMovieTex = texture;
				for (auto* material:movieMaterials) material->diffuseTex=texture;
			}
#endif
		}
		double dscCameraStartSec = 0.0;
		long long lastPhysicsTick[kMaxPerformers] = { -1, -1, -1, -1, -1, -1 };
		std::vector<PvFieldEvent> dscFieldEvents;
		std::vector<PvDispEvent> dscMikuDispEvents, dscPartsDispEvents;
		std::vector<PvMoveEvent> dscMikuMoveEvents;
		std::vector<PvRotEvent> dscMikuRotEvents;
		std::vector<PvMouthEvent> dscMouthEvents;
		std::vector<PvMotionEvent> dscMotionEvents;
		std::vector<PvSceneFadeEvent> dscSceneFadeEvents;

		static fs::path ResolveCaseInsensitivePath(const fs::path& root, const std::string& relUtf8)
		{
			std::error_code ec;
			const fs::path direct = root / PortableDsc::PathFromUtf8(relUtf8);
			if (fs::exists(direct, ec)) return direct;
#ifdef _WIN32
			return {};
#else
			// Case-sensitive filesystems (iOS APFS, Android ext4/F2FS): resolve each path segment
			// case-insensitively with a lightweight per-directory lookup cache.
			static std::unordered_map<std::string, std::unordered_map<std::string, std::string>> dirCache;
			fs::path cur = root;
			size_t pos = 0;
			while (pos < relUtf8.size())
			{
				size_t slash = relUtf8.find_first_of("/\\", pos);
				if (slash == std::string::npos) slash = relUtf8.size();
				const std::string seg = relUtf8.substr(pos, slash - pos);
				pos = (slash < relUtf8.size()) ? (slash + 1) : relUtf8.size();
				if (seg.empty() || seg == ".") continue;
				const fs::path exact = cur / seg;
				if (fs::exists(exact, ec))
				{
					cur = exact;
					continue;
				}
				const std::string dirKey = cur.string();
				auto itDir = dirCache.find(dirKey);
				if (itDir == dirCache.end())
				{
					auto& entries = dirCache[dirKey];
					for (const auto& ent : fs::directory_iterator(cur, ec))
					{
						const std::string name = ent.path().filename().string();
						entries.emplace(ToLower(name), name);
					}
					itDir = dirCache.find(dirKey);
				}
				const auto itEnt = itDir->second.find(ToLower(seg));
				if (itEnt == itDir->second.end()) return {};
				cur /= itEnt->second;
			}
			return fs::exists(cur, ec) ? cur : fs::path{};
#endif
		}

		static void AddRomRootUnique(std::vector<fs::path>& list, const fs::path& p)
		{
			std::error_code ec;
			if (!fs::is_directory(p, ec)) return;
			for (const auto& existing : list)
				if (fs::equivalent(existing, p, ec)) return;
			list.push_back(p);
		}

		static void AddGameLayout(std::vector<fs::path>& list, const fs::path& base)
		{
			// Future Tone / PC priority order matching standalone 3D viewer:
			// base rom -> ps4_patch -> ps4 -> ps4_dlc -> steam -> switch -> container root.
			// Never let Switch Mega Mix assets override PS4 Future Tone models/faces/stages!
			auto addSub = [&](const char* rel) {
				const fs::path p = ResolveCaseInsensitivePath(base, rel);
				if (!p.empty()) AddRomRootUnique(list, p);
			};
			addSub("rom");
			addSub("rom_ps4_patch/rom");
			addSub("rom_ps4/rom");
			addSub("rom_ps4_dlc/rom");
			addSub("rom_steam/rom");
			addSub("rom_switch/rom");
			AddRomRootUnique(list, base);
		}

		void DiscoverBaseRomRoots(const std::vector<std::string>& extraRoots)
		{
			baseRomRoots.clear();
			std::error_code ec;
			for (const auto& r : extraRoots)
			{
				if (r.empty()) continue;
				const fs::path p = PortableDsc::PathFromUtf8(r);
				// If user passed ...\Новая папка\rom_steam or ...\Новая папка\rom_steam\rom,
				// mount the container in canonical Future Tone layer order FIRST (not rom_steam above rom_ps4!).
				bool mountedContainer = false;
				const fs::path parent1 = p.parent_path();
				const fs::path parent2 = parent1.parent_path();
				for (const auto& cand : { parent1, parent2 })
				{
					if (!cand.empty() && fs::is_directory(cand / L"rom", ec) &&
						(fs::is_directory(cand / L"rom_steam", ec) || fs::is_directory(cand / L"rom_ps4", ec)))
					{
						AddGameLayout(baseRomRoots, cand);
						mountedContainer = true;
					}
				}
				if (!mountedContainer)
					AddGameLayout(baseRomRoots, p);
			}
			activeRomRoots = baseRomRoots;
			if (std::getenv("PV_TRACE_SCENE")) for (auto& root : activeRomRoots) std::printf("[ROM] %s\n", PortableDsc::PathToUtf8(root).c_str());
		}

		std::vector<fs::path> BuildRootsForSong(const std::string& perSongRomRoot) const
		{
			std::vector<fs::path> roots;
			std::error_code ec;
			if (!perSongRomRoot.empty())
			{
				const fs::path p = PortableDsc::PathFromUtf8(perSongRomRoot);
				// Only put perSongRomRoot ahead of baseRomRoots when it's a third-party mod,
				// NOT when it's rom_steam/rom (which belongs in canonical Future Tone order inside baseRomRoots).
				const bool isOfficialLayer = !ResolveCaseInsensitivePath(p, "pv_db_switch.txt").empty() ||
					!ResolveCaseInsensitivePath(p, "rom/pv_db_switch.txt").empty();
				if (!isOfficialLayer)
				{
					AddRomRootUnique(roots, p);
					const fs::path romSub = ResolveCaseInsensitivePath(p, "rom");
					if (!romSub.empty()) AddRomRootUnique(roots, romSub);
				}
			}
			for (const auto& b : baseRomRoots)
				AddRomRootUnique(roots, b);
			return roots;
		}

		static const fs::path& AftRom() {
#ifdef _WIN32
            static const fs::path source = L"E:/Новая папка (2)/PDAFT/SBZV_6.00/rom";
#else
            static const fs::path source = "/__unmounted_arcade_rom__";
#endif
            return source;
        }

		static fs::path FindAssetInRoots(const std::vector<fs::path>& roots, const std::string& relUtf8)
		{
			std::error_code ec;
			const bool wantFarc = (relUtf8.size() > 5 && ToLower(relUtf8.substr(relUtf8.size() - 5)) == ".farc");
			for (const auto& root : roots)
			{
				const fs::path p = ResolveCaseInsensitivePath(root, relUtf8);
				if (p.empty() || !fs::is_regular_file(p, ec)) continue;
				if (wantFarc && !IsPlainFArcFile(p)) continue;
				return p;
			}
			return {};
		}

		fs::path FindAsset(const std::string& relUtf8) const
		{
			auto file = FindAssetInRoots(activeRomRoots, relUtf8);
			if (file.empty() && preferAftLighting && relUtf8.find("..")==std::string::npos &&
				relUtf8.find_first_of(":\\")==std::string::npos &&
				(relUtf8=="hand_item_data.txt" || relUtf8.rfind("objset/itmpv",0)==0 ||
				relUtf8.rfind("objset/hnditm",0)==0 || relUtf8.rfind("auth_3d/",0)==0 || relUtf8.rfind("pv_expression/",0)==0 || relUtf8.rfind("stage_param/",0)==0))
			{
				std::error_code ec;
				auto alt = AftRom() / relUtf8;
				if (fs::is_regular_file(alt,ec)) return alt;
			}
			return file;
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
				// Register tex_db.bin & mdata_tex_db.bin across ALL mounted ROM layers (lowest to highest priority)
				std::error_code ec;
				for (auto it = activeRomRoots.rbegin(); it != activeRomRoots.rend(); ++it)
				{
					for (const char* tdb : { "objset/tex_db.bin", "objset/mdata_tex_db.bin" })
					{
						const fs::path p = ResolveCaseInsensitivePath(*it, tdb);
						if (p.empty() || !fs::is_regular_file(p, ec)) continue;
						std::vector<u8> bytes;
						if (ReadFileBytes(p, bytes))
						{
							renderer.RegisterTexDb(bytes.data(), bytes.size());
							texDbLoaded = true;
						}
					}
				}
			}
			if (!cmnMotionsLoaded)
			{
				// Merge mot_db.farc, mdata_mot_db.farc, and mod_mot_db.farc across ALL layers (covers base + PS4 DLC + Switch)
				std::error_code ec;
				for (const auto& root : activeRomRoots)
				{
					for (const char* dbName : { "rob/mot_db.farc", "rob/mdata_mot_db.farc", "rob/mod_mot_db.farc" })
					{
						const fs::path mdbPath = ResolveCaseInsensitivePath(root, dbName);
						if (mdbPath.empty() || !fs::is_regular_file(mdbPath, ec) || !IsPlainFArcFile(mdbPath)) continue;
						if (auto farc = IO::FArc::Open(PortableDsc::PathToUtf8(mdbPath)))
						{
							for (const auto& e : farc->GetEntries())
							{
								if (ToLower(e.Name).find("mot_db") == std::string::npos) continue;
								auto raw = e.ReadArray();
								MotDatabase db;
								if (db.ParseMotDb(raw.get(), e.OriginalSize))
								{
									if (motDb.boneNames.empty()) motDb.boneNames = std::move(db.boneNames);
									for (auto& pair : db.motionSlots)
									{
										auto& dst = motDb.motionSlots[pair.first];
										for (const auto& kv : pair.second) dst.emplace(kv.first, kv.second);
									}
									break;
								}
							}
						}
					}
				}
				if (const fs::path cmnPath = FindAsset("rob/mot_CMN.farc"); !cmnPath.empty())
				{
					if (auto farc = IO::FArc::Open(PortableDsc::PathToUtf8(cmnPath)))
					{
						for (const auto& e : farc->GetEntries())
						{
							auto raw = e.ReadArray();
							if (motDb.ParseAllMotions(raw.get(), e.OriginalSize, cmnMotions) > 0)
							{
								cmnMotionsLoaded = true;
								break;
							}
						}
					}
				}
			}
		}

		void UnloadPV()
		{
			#ifdef _WIN32
			stageMovie.Close();
#else
            movieMaterials.clear();
            stageMovie.reset();
#endif
			if (movieTexture) glDeleteTextures(1,&movieTexture);
			movieTexture=0; currentMovieTex=0; movieWidth=movieHeight=0; movieStart=-1;
			movieFile.clear(); movieTarget.clear(); movieSurface.clear(); movieDiag.clear();
			movieSurfaceBack = false;
			moviePixels.clear();
			for (auto& s : stageSets) if (s.gpu) renderer.FreeObjSet(*s.gpu);
			stageSets.clear();
			stageParts.clear();
			defaultLightStem="tst";
			stageLoops.clear();
			for (int ci = 0; ci < kMaxPerformers; ++ci)
			{
				for (auto& c : charaSets[ci]) if (c.gpu) renderer.FreeObjSet(*c.gpu);
				charaSets[ci].clear();
				charaFaceMotions[ci].clear();
				charaSkinParams[ci].chains.clear();
				charaTexSwapOverride[ci] = {};
				charaRigs[ci].Clear();
				lastPhysicsTick[ci] = -1;
			}
			stageAnims.clear();
			cutFiles.clear();
			stageAnimByName.clear();
			cameraAnim = {};
			cameraParts.clear();
			cameraCues.clear();
			handCues.clear();
			for (auto& pair:itemSets) if (pair.second.gpu) renderer.FreeObjSet(*pair.second.gpu);
			itemSets.clear(); itemAnims.clear(); itemEvents.clear(); effects.clear();
			for (auto& table:presets) table.clear();
			handNames.clear(); pvNames.clear();
			for (auto& side:handModels) side.clear();
			charaMotions.clear();
			expressions = {};
			stageColi.Clear();
			if (pvSprSet && glBackend2D)
			{
				for (const auto& t : pvSprSet->TexSet.Textures)
					if (t) glBackend2D->FreeTexture(t.get());
			}
			pvAetSet.reset();
			pvSprSet.reset();
			dscMusicStartSec = 0.0;
			dscCameraStartSec = 0.0;
			dscFieldEvents.clear();
			dscMikuDispEvents.clear();
			dscPartsDispEvents.clear();
			dscMikuMoveEvents.clear();
			dscMikuRotEvents.clear();
			dscMouthEvents.clear();
			dscMotionEvents.clear();
			dscSceneFadeEvents.clear();
			lightStage.clear();
			stageLightingCache.clear();
			activeIblKey.clear();
			renderer.ClearIblCache();
			bgHalfRate = false;
			bgLastWasCached = false;
			bgFrameCounter = 0;
			bgSlowStreak = 0;
			bgFastStreak = 0;
			bgHalfHoldFrames = 0;
			bgLastTimeSec = -1.0;
			renderer.SetCacheOutput(false);
			skinFiles.clear();
			wind={};
			cachedHasStageGeometry = false;
			cachedStageObjByName.clear();
			cachedStageSkins.clear();
			cachedFieldEventCount = -1;
			cachedActiveFieldId = 1;
			cachedActiveFieldStartDsc = 0.0;
			cachedStageStart = 0.0;
			cachedCueStart.clear();
			cachedAnimStartSec.clear();
			cachedAnimStartFrame.clear();
			loaded = false;
			currentPvId = -1;
		}

		void LoadPvMetadata(int pvId, bool isOfficialSong)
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
					if (key.rfind("hand_item.",0)==0) handNames[std::atoi(key.c_str()+10)]=val;
					else if (key.rfind("pv_item.",0)==0) pvNames[std::atoi(key.c_str()+8)]=ToLower(val);
					else if ((key=="movie_file_name" || key=="movie_list.0" || key=="movie_list.0.name" || key=="movie_list.0.file_name") && !val.empty() && val.find("..")==val.npos)
					{
						if (val.rfind("rom/",0)==0) movieFile = val.substr(4);
						else movieFile = val;
					}
					else if (key=="movie_texture" && !val.empty()) movieTarget=ToLower(val);
					else if (key=="movie_surface" && !val.empty()) movieSurface=ToLower(val);
					else if (key == "song_name_en" && !val.empty()) pvMeta.title = val;
					else if (key == "song_name" && pvMeta.title.empty()) pvMeta.title = val;
					else if (key.rfind("motion.", 0) == 0)
						pvMeta.motionNames[0][std::atoi(key.c_str() + 7)] = val;
					else if (key.rfind("motion", 0) == 0 && key.size() >= 10 &&
						key[6] >= '2' && key[6] <= '6' && key[7] == 'P' && key[8] == '.')
					{
						const int pi = key[6] - '1';
						if (pi >= 0 && pi < kMaxPerformers)
							pvMeta.motionNames[pi][std::atoi(key.c_str() + 9)] = val;
					}
					else if (key == "performer.num")
					{
						pvMeta.performerCount = std::clamp(std::atoi(val.c_str()), 1, kMaxPerformers);
					}
					else if (key.rfind("performer.", 0) == 0)
					{
						const auto dot = key.find('.', 10);
						if (dot != std::string::npos)
						{
							const int pi = std::atoi(key.substr(10, dot - 10).c_str());
							const std::string sub = key.substr(dot + 1);
							if (pi >= 0 && pi < kMaxPerformers)
							{
								if (sub == "chara" && !val.empty()) pvMeta.performers[pi].chara = val;
								else if (sub == "pv_costume") pvMeta.performers[pi].pvCostume = std::atoi(val.c_str());
								else if (sub == "type") pvMeta.performers[pi].type = val;
							}
						}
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
								else if (sub.rfind("aet_",0)==0)
								{
									const std::string prefixes[] = {"aet_back","aet_front_low","aet_front"};
									for (int slot=0;slot<3;slot++)
									{
										if (sub.rfind(prefixes[slot],0)!=0) continue;
										auto tail=sub.substr(prefixes[slot].size());
										bool frame=tail.rfind("_frame",0)==0;
										if (frame) tail.erase(0,6);
										int idx=0;
										if (!tail.empty()) {
											if (tail.rfind("_list.",0)!=0 || tail.size()<=6 || tail.size()>8 ||
												tail.find_first_not_of("0123456789",6)!=std::string::npos) break;
											idx=std::atoi(tail.c_str()+6);
										}
										auto& cues=fld.layers[slot];
										if (cues.size()<=size_t(idx)) cues.resize(idx+1);
										if (frame) cues[idx].frame=std::atoi(val.c_str());
										else cues[idx].name=val;
										break;
									}
								}
								else if (sub=="light_frame") fld.lightFrame=std::atoi(val.c_str());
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
										if (fld.auth3dFrameList.size() <= idx) fld.auth3dFrameList.resize(idx + 1, -3);
										fld.auth3dFrameList[idx] = std::atoi(val.c_str());
									}
								}
							}
						}
					}
				}
			};
			if (isOfficialSong) {
				std::ifstream aft(AftRom()/"pv_db.txt");
				std::string line;
				while (std::getline(aft,line)) {
					if (line.rfind(pref,0)!=0) continue;
					if (!line.empty() && line.back()=='\r') line.pop_back();
					auto eq=line.find('=');
					if (eq==std::string::npos) continue;
					auto k=line.substr(pref.size(),eq-pref.size());
					auto v=line.substr(eq+1);
					if (k.rfind("hand_item.",0)==0) handNames[std::atoi(k.c_str()+10)]=v;
					else if (k.rfind("pv_item.",0)==0) pvNames[std::atoi(k.c_str()+8)]=ToLower(v);
					else if ((k=="movie_file_name" || k=="movie_list.0" || k=="movie_list.0.name" || k=="movie_list.0.file_name") && !v.empty() && v.find("..")==v.npos)
						movieFile = (v.rfind("rom/",0)==0) ? v.substr(4) : v;
					else if (k=="movie_texture" && !v.empty()) movieTarget=ToLower(v);
					else if (k=="movie_surface" && !v.empty()) movieSurface=ToLower(v);
				}
			}
			// Scan lowest-priority first so higher-priority roots override cleanly
			for (auto it = activeRomRoots.rbegin(); it != activeRomRoots.rend(); ++it)
			{
				for (const char* fn : { "pv_db.txt", "mdata_pv_db.txt", "pv_db_switch.txt", "mod_pv_db.txt", "pv_field.txt", "mdata_pv_field.txt", "mod_pv_field.txt" })
				{
					const fs::path p = ResolveCaseInsensitivePath(*it, fn);
					if (!p.empty()) scanTxt(p);
				}
			}
			if (isOfficialSong && pvMeta.fields.empty()) scanTxt(AftRom()/L"pv_field.txt");
			for (int pi = 1; pi < pvMeta.performerCount; ++pi)
			{
				if (pvMeta.performers[pi].type == "PSEUDO_SAME")
				{
					pvMeta.performers[pi].chara = pvMeta.performers[0].chara;
					if (pvMeta.performers[pi].pvCostume <= 1 && pvMeta.performers[0].pvCostume > 1)
						pvMeta.performers[pi].pvCostume = pvMeta.performers[0].pvCostume;
				}
			}
			pvMeta.chara = pvMeta.performers[0].chara;
			pvMeta.pvCostume = pvMeta.performers[0].pvCostume;
			if (auto itF1 = pvMeta.fields.find(1); itF1 != pvMeta.fields.end() && !itF1->second.stage.empty())
				pvMeta.stageName = itF1->second.stage;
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
			if (!FindAsset("objset/" + ch + "itm000.farc").empty())
				out.push_back("objset/" + ch + "itm000.farc");

			// Merge ALL chritm_prop.farc & mdata_chritm_prop.farc tables (base -> ps4_patch -> ps4_dlc -> switch)
			// so base FT, PS4 DLC, and Mega Mix+ costumes ALL resolve seamlessly!
			std::vector<fs::path> propCandidates;
			std::error_code ec;
			for (auto it = activeRomRoots.rbegin(); it != activeRomRoots.rend(); ++it)
			{
				for (const char* fn : { "chritm_prop.farc", "mdata_chritm_prop.farc" })
				{
					const fs::path p = ResolveCaseInsensitivePath(*it, fn);
					if (!p.empty() && fs::is_regular_file(p, ec) && IsPlainFArcFile(p))
						propCandidates.push_back(p);
				}
			}

			const int targetCosId = (pvCostume > 0) ? (pvCostume - 1) : 0;
			const std::string tblName = ch + "itm_tbl.txt";
			const std::string mdataTblName = "mdata_" + ch + "itm_tbl.txt";
			std::unordered_map<int, std::vector<int>> mergedCosItems;
			std::unordered_map<int, std::vector<std::string>> mergedItemObjsets;

			for (const auto& propPath : propCandidates)
			{
				auto farc = IO::FArc::Open(PortableDsc::PathToUtf8(propPath));
				if (!farc) continue;
				const auto* ent = farc->FindFile(tblName);
				if (!ent) ent = farc->FindFile(mdataTblName);
				if (!ent) continue;
				auto raw = ent->ReadArray();
				std::string txt(reinterpret_cast<const char*>(raw.get()), ent->OriginalSize);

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
					if (!cosIdxItems[cIdx].empty()) mergedCosItems[cid] = cosIdxItems[cIdx];
				for (const auto& [iIdx, ino] : itemIdxToNo)
					if (!itemIdxObjsets[iIdx].empty()) mergedItemObjsets[ino] = itemIdxObjsets[iIdx];
			}

			auto itCos = mergedCosItems.find(targetCosId);
			if (itCos == mergedCosItems.end() && targetCosId != 0) itCos = mergedCosItems.find(0);
			if (itCos != mergedCosItems.end() && !itCos->second.empty())
			{
				for (int ino : itCos->second)
				{
					auto itO = mergedItemObjsets.find(ino);
					if (itO == mergedItemObjsets.end()) continue;
					for (const auto& os : itO->second)
					{
						const std::string rel = "objset/" + os + ".farc";
						if (std::find(out.begin(), out.end(), rel) == out.end())
							out.push_back(rel);
					}
				}
				if (out.size() > 1) return out;
			}

			for (const std::string& def : { "objset/" + ch + "itm001.farc", "objset/" + ch + "itm500.farc", "objset/" + ch + "itm301.farc" })
				if (!FindAsset(def).empty() && std::find(out.begin(), out.end(), def) == out.end()) out.push_back(def);
			return out;
		}

		void LoadSkinParamsForModule(int ci,const std::string& objSetStem,const std::string& object={})
		{
			if (ci<0 || ci>=kMaxPerformers) return;
			const auto stem=ToLower(objSetStem);
			const std::string prefix="ext_skp_"+stem+"_";
			auto result=skinFiles.try_emplace(stem);
			auto& files=result.first->second;
			if (result.second) {
				std::unordered_set<std::string> seen;
				for (const auto& root:activeRomRoots) {
					std::error_code ec;
					std::vector<fs::path> matches;
					const fs::path skpDir = ResolveCaseInsensitivePath(root, "skin_param");
					if (!skpDir.empty()) for (const auto& ent:fs::directory_iterator(skpDir,ec)) {
						auto fn=ToLower(PortableDsc::PathToUtf8(ent.path().filename()));
						if (fn.rfind(prefix,0)!=0 || fn.size()<5 || fn.substr(fn.size()-4)!=".txt") continue;
						if (ent.is_regular_file(ec) && seen.insert(fn).second) matches.push_back(ent.path());
					}
					std::sort(matches.begin(),matches.end());
					files.insert(files.end(),matches.begin(),matches.end());
				}
			}
			for (auto& path:files) {
				if (!object.empty() && ToLower(PortableDsc::PathToUtf8(path.filename()))!="ext_skp_"+object+".txt") continue;
				std::ifstream in(path);
				if (!in) continue;
				std::ostringstream ss; ss<<in.rdbuf();
				SkinParamDatabase parsed;
				parsed.LoadFromText(ss.str());
				if (std::getenv("PV_TRACE")) std::printf("[SKP] actor=%d file=%s chains=%zu\n",ci,
					PortableDsc::PathToUtf8(path.filename()).c_str(),parsed.chains.size());
				for (auto& pair:parsed.chains)
					charaSkinParams[ci].chains.try_emplace(pair.first,std::move(pair.second));
			}
		}

		bool preferAftLighting = false;
		std::string defaultLightStem="tst";
		std::unordered_map<std::string,std::vector<std::string>> stageParts, stageLoops;

		// Classic STG records reference packed set/object IDs in the matching OBJ database.
		void ReadStageParts(std::vector<std::string>& files, std::vector<std::string>& archives,const std::string& prefix="")
		{
			std::vector<u8> st,db;
			auto path=FindAsset(prefix+"stage_data.bin");
			const fs::path objDbPath = path.empty() ? fs::path{} : ResolveCaseInsensitivePath(path.parent_path(), "objset/" + prefix + "obj_db.bin");
			if (path.empty() || objDbPath.empty() || !ReadFileBytes(path,st) || st.size()<20 ||
				!ReadFileBytes(objDbPath,db) || db.size()<20) return;
			auto word=[](const auto& data,size_t off) {
				u32 v; std::memcpy(&v,data.data()+off,4); return v;
			};
			auto str=[](const auto& data,size_t off) -> std::string {
				if (!off || off>=data.size()) return {};
				auto p=reinterpret_cast<const char*>(data.data()+off);
				auto end=static_cast<const char*>(std::memchr(p,0,std::min<size_t>(256,data.size()-off)));
				return end ? ToLower(std::string(p,end)) : std::string();
			};
			size_t count=word(st,0), start=word(st,4), end=word(st,8);
			if (!count || end<=start || end>st.size()) return;
			// The effects table starts on a 32-byte boundary.
			size_t stride=0;
			for (size_t candidate:{112u,108u,104u})
				if (start+count*candidate<=end && end-start-count*candidate<32) {stride=candidate; break;}
			if (!stride) return;
			end=start+count*stride;
			// FT initialises the default light parameter set from stage zero of the base database.
			if (prefix.empty()) {
				auto first=str(st,word(st,start));
				if (first.rfind("stg",0)==0 && first.size()>3 && first.find_first_not_of("abcdefghijklmnopqrstuvwxyz_0123456789")==std::string::npos)
					defaultLightStem=first.substr(3);
			}
			size_t num=word(db,12), off=word(db,16), sets=word(db,0), so=word(db,8);
			if (off>db.size() || num>(db.size()-off)/8 || so>db.size() || sets>(db.size()-so)/36) return;
			std::unordered_set<std::string> wanted{ToLower(pvMeta.stageName)};
			for (const auto& f:pvMeta.fields) wanted.insert(ToLower(f.second.stage));
			std::unordered_map<u32,std::string> objects;
			std::unordered_map<std::string,size_t> records;
			for (size_t i=start;i<end;i+=stride) {
				auto name=str(st,word(st,i));
				if (!wanted.count(name)) continue;
				records[name]=i;
				for (size_t j=i+12;j<=i+20;j+=4)
					if (word(st,j)!=0xffffffffu) objects.emplace(word(st,j),"");
			}
			for (size_t i=0;i<num;i++,off+=8) {
				auto it=objects.find(word(db,off));
				if (it!=objects.end()) it->second=str(db,word(db,off+4));
			}
			auto add=[](auto& list,const std::string& value) {
				for (auto& f:list) if (ToLower(f)==value) return;
				list.push_back(value);
			};
			// The stage has its own persistent AUTH_3D tracks, independent of DSC field cues.
			const size_t counts=word(st,12), lists=word(st,16);
			std::unordered_map<u32,std::string> uidNames;
			auto uidPath=FindAsset("auth_3d/"+prefix+"auth_3d_db.bin");
			if (!uidPath.empty()) {
				std::ifstream uidFile(uidPath);
				std::string row;
				while (std::getline(uidFile,row)) {
					unsigned uid=0;
					char name[256];
					if (std::sscanf(row.c_str(),"uid.%u.value=A %255s",&uid,name)==2)
						uidNames[uid]=ToLower(name);
				}
			}
			for (auto& rec:records) {
				size_t index=(rec.second-start)/stride;
				if (counts && lists && counts+4*count<=st.size() && lists+8*count<=st.size()) {
					const size_t n=word(st,counts+index*4), off=word(st,lists+index*8+4);
					if (off && off<=st.size() && n<1024 && n<=(st.size()-off)/4) {
						for (size_t j=0;j<n;++j) {
							auto uid=word(st,off+j*4);
							if (uid==0xffffffffu) break;
							auto it=uidNames.find(uid);
							if (it==uidNames.end()) continue;
							add(stageLoops[rec.first],it->second);
							if (std::getenv("PV_TRACE")) std::printf("[STAGE_LOOP] %s uid=%u %s\n",rec.first.c_str(),uid,it->second.c_str());
						}
					}
				}
				auto auth=str(st,word(st,rec.second+4));
				if (!auth.empty() && auth.find_first_not_of("abcdefghijklmnopqrstuvwxyz_0123456789")==std::string::npos)
					add(archives,"auth_3d/"+auth+".farc");
				std::vector<std::string> parts;
				bool ok=true;
				for (size_t j=12;j<=20;j+=4) {
					auto key=word(st,rec.second+j);
					if (key==0xffffffffu) continue;
					if (objects[key].empty()) { ok=false; break; }
					parts.push_back(objects[key]);
					for (size_t k=0;k<sets;++k) if (word(db,so+k*36+4)==(key>>16)) {
						auto set=str(db,word(db,so+k*36));
						if (!set.empty() && set.find_first_not_of("abcdefghijklmnopqrstuvwxyz_0123456789")==std::string::npos)
							add(files,"objset/"+set+".farc");
						break;
					}
					if (std::getenv("PV_TRACE")) std::printf("[STAGE] %s slot=%zu %s\n",rec.first.c_str(),(j-12)/4,parts.back().c_str());
				}
				if (ok) stageParts.emplace(rec.first,std::move(parts));
			}
		}
		std::unordered_map<std::string,std::string> cutFiles;
		int cutField=-1;
		double cutTime=-1,cutStageStart=-1,cutStart=-1;
		SceneLighting cutLighting;
		StageWind cutWind;
		void ApplyCut(int id)
		{
			char tail[48];
			std::snprintf(tail,sizeof(tail),"_pv%03d_c%03d.txt",currentPvId,id);
			for (const char* type:{"light","fog","glow","face","wind"}) {
				auto it=cutFiles.find(std::string(type)+tail);
				if (it==cutFiles.end()) continue;
				std::istringstream input(it->second);
				bool c=false,s=false;
				if (!std::strcmp(type,"light")) ReadLights(input,cutLighting,c,s);
				else if (!std::strcmp(type,"fog")) ReadFog(input,cutLighting);
				else if (!std::strcmp(type,"glow")) ReadGlow(input,cutLighting);
				else if (!std::strcmp(type,"face")) ReadFace(input,cutLighting);
				else {cutWind={};cutWind.ReadStream(input);}
				if (std::getenv("PV_TRACE")) std::printf("[CUT_APPLY] %s\n",it->first.c_str());
			}
		}

		void LoadCutFiles(int pvId)
		{
			cutFiles.clear();
			cutField=-1;
			char archive[64];
			std::snprintf(archive,sizeof(archive),"light_param/light_pv%03d.farc",pvId);
			// Merge archives in mount order. A loose file in the same layer overrides the packed entry.
			char suffix[48];
			std::snprintf(suffix,sizeof(suffix),"_pv%03d_c",pvId);
			auto layers=activeRomRoots;
			if (preferAftLighting) AddRomRootUnique(layers,AftRom());
			for (auto root=layers.rbegin();root!=layers.rend();++root) {
				std::error_code ec;
				auto path=ResolveCaseInsensitivePath(*root, archive);
				if (!path.empty() && fs::is_regular_file(path,ec) && IsPlainFArcFile(path)) {
					auto farc=IO::FArc::Open(PortableDsc::PathToUtf8(path));
					if (farc) for (const auto& e:farc->GetEntries()) {
						auto name=ToLower(e.Name);
						if (std::getenv("PV_TRACE_TEXTURES")) std::printf("[CUT_FILE] %s size=%u\n",name.c_str(),unsigned(e.OriginalSize));
						if (!e.OriginalSize || e.OriginalSize>4*1024*1024 || name.find(".txt")==std::string::npos) continue;
						auto raw=e.ReadArray();
						if (raw) cutFiles[name]=std::string(reinterpret_cast<const char*>(raw.get()),e.OriginalSize);
					}
				}
				const fs::path lpDir = ResolveCaseInsensitivePath(*root, "light_param");
				if (!lpDir.empty()) for (const auto& entry:fs::directory_iterator(lpDir,ec)) {
					auto name=ToLower(PortableDsc::PathToUtf8(entry.path().filename()));
					if (name.find(suffix)==std::string::npos || entry.path().extension()!=".txt" ||
						!entry.is_regular_file(ec) || entry.file_size(ec)>4*1024*1024) continue;
					std::ifstream input(entry.path());
					if (input) {std::ostringstream buf;buf<<input.rdbuf();cutFiles[name]=buf.str();}
				}
			}
		}

		static void ReadFace(std::istream& ff,SceneLighting& lighting)
		{
			std::string row;
			while (std::getline(ff, row))
			{
				float v = 0.0f;
				if (std::sscanf(row.c_str(), "offset %f", &v) == 1) lighting.faceOffset = v;
				else if (std::sscanf(row.c_str(), "scale %f", &v) == 1) lighting.faceScale = v;
			}
		}

		static void ReadFog(std::istream& ff,SceneLighting& lighting)
		{
			std::string row;
			int fogGroup = -1;
			while (std::getline(ff, row))
			{
				int gid = -1; float a = 0, b = 0, c = 0;
				if (std::sscanf(row.c_str(), "group_start %d", &gid) == 1) { fogGroup = gid; continue; }
				if (row.rfind("group_end", 0) == 0) { fogGroup = -1; continue; }
				if (fogGroup == 0)
				{
					if (std::sscanf(row.c_str(), "density %f", &a) == 1) lighting.fogDensity = std::max(0.0f, a);
					else if (std::sscanf(row.c_str(), "linear %f %f", &a, &b) == 2) { lighting.fogStart = a; lighting.fogEnd = b; }
					else if (std::sscanf(row.c_str(), "color %f %f %f", &a, &b, &c) == 3) lighting.fogColor = vec3(a, b, c);
				}
				else if (fogGroup == 2)
				{
					if (std::sscanf(row.c_str(),"density %f",&a)==1) lighting.bumpFogDensity=std::max(0.f,a);
					else if (std::sscanf(row.c_str(),"linear %f %f",&a,&b)==2) {lighting.bumpFogStart=a;lighting.bumpFogEnd=b;}
				}
				else if (fogGroup == 1)
				{
					if (std::sscanf(row.c_str(), "density %f", &a) == 1) lighting.fogHeightDensity = std::max(0.0f, a);
					else if (std::sscanf(row.c_str(), "linear %f %f", &a, &b) == 2) { lighting.fogHeightStart = a; lighting.fogHeightEnd = b; }
					else if (std::sscanf(row.c_str(), "color %f %f %f", &a, &b, &c) == 3) lighting.fogHeightColor = vec3(a, b, c);
				}
			}
		}

		static void ReadGlow(std::istream& params,SceneLighting& lighting)
		{
			// Each glow record resets these controls before applying its optional fields.
			lighting.autoExposure=true;
			lighting.toneMethod=0;
			lighting.saturation=1.f;
			lighting.fadeColor=vec4(0);
			lighting.fadeMode=0;
			lighting.toneMin=vec3(0);
			lighting.toneMax=vec3(1);
			std::string row;
			while (std::getline(params, row))
			{
				float v; int mode;
				vec4 fade;
				if (std::sscanf(row.c_str(),"fade_color %f %f %f %f %d",&fade.x,&fade.y,&fade.z,&fade.w,&mode)==5) {
					lighting.fadeColor=fade;
					lighting.fadeMode=std::clamp(mode,0,2);
				}
				else if (std::sscanf(row.c_str(), "exposure %f", &v) == 1 && v > 0) lighting.nprExposure = lighting.exposure = v;
				else if (std::sscanf(row.c_str(), "gamma %f", &v) == 1 && v > 0) lighting.toneGamma = v;
				else if (std::sscanf(row.c_str(), "saturate_coef %f", &v) == 1) lighting.saturation = v;
				else if (std::sscanf(row.c_str(), "saturate_power %d", &mode) == 1) lighting.saturationPower = std::clamp(mode, 0, 8);
				else if (std::sscanf(row.c_str(), "auto_exposure %d", &mode) == 1) lighting.autoExposure = mode != 0;
				else if (std::sscanf(row.c_str(), "tone_map_method %d", &mode) == 1) lighting.toneMethod = mode;
				else
				{
					vec3 lo, hi;
					if (std::sscanf(row.c_str(), "sigma %f %f %f", &lo.x, &lo.y, &lo.z) == 3)
						lighting.bloomSigma = glm::clamp(lo, vec3(0.1f), vec3(20.0f));
					else if (std::sscanf(row.c_str(), "intensity %f %f %f", &lo.x, &lo.y, &lo.z) == 3)
						lighting.bloomGain = glm::max(lo, vec3(0.0f));
					else if (std::sscanf(row.c_str(), "tone_transform %f %f %f %f %f %f",
						&lo.x, &lo.y, &lo.z, &hi.x, &hi.y, &hi.z) == 6)
					{
						lighting.toneMin = lo; lighting.toneMax = hi;
					}
				}
			}
		}

		static void ReadLights(std::istream& in,SceneLighting& lighting,bool& iblChara,bool& iblStage)
		{
			std::string line;
			bool toneActive=false;
			int curGroup = 0;
			int curId = -1;
			while (std::getline(in, line))
			{
				if (!line.empty() && line.back() == '\r') line.pop_back();
				f32 a = 0, b = 0, c = 0, d = 0; int idVal = -1;
				if (std::sscanf(line.c_str(), "group_start %d", &idVal) == 1) { curGroup = idVal; curId = -1; continue; }
				if (line.rfind("group_end", 0) == 0) { curGroup = -1; curId = -1; continue; }
				if (std::sscanf(line.c_str(), "id_start %d", &idVal) == 1) { curId = idVal; continue; }
				if (line.rfind("id_end", 0) == 0) { curId = -1; continue; }
				if (curGroup==0 && curId==6)
				{
					if (std::sscanf(line.c_str(),"type %d",&idVal)==1) toneActive=idVal!=0;
					else if (std::sscanf(line.c_str(),"ambient %f %f %f",&a,&b,&c)==3) lighting.toneCurveAmbient=vec3(a,b,c);
					else if (std::sscanf(line.c_str(),"diffuse %f %f %f",&a,&b,&c)==3) lighting.toneCurveDiffuse=vec3(a,b,c);
					else if (std::sscanf(line.c_str(),"position %f %f %f",&a,&b,&c)==3 && glm::length(vec3(a,b,c))>1e-5f)
						lighting.toneCurveDir=glm::normalize(vec3(a,b,c));
					else if (std::sscanf(line.c_str(),"tonecurve %f %f %f",&a,&b,&c)==3) {
						const float span=std::min(b,1.f)-a;
						lighting.toneCurveEnabled=toneActive && c!=0;
						lighting.toneCurveParam=vec4(a,span>1e-6f?1.f/span:0.f,c,0.f);
						if (std::getenv("PV_TRACE")) std::printf("[TONE] enabled=%d start=%.3f end=%.3f gain=%.3f\n",lighting.toneCurveEnabled,a,b,c);
					}
				}
				else if (curGroup == 0 && (curId == 0 || curId == 1))
				{
					char key[32];
					if (std::sscanf(line.c_str(), "%31s %f %f %f", key, &a, &b, &c) != 4) continue;
					const vec3 v(a, b, c);
					const std::string prop(key);
					// CHAR ambient in the group file is a debug override, normally disabled.
					if (prop == "ambient" && curId) lighting.stageAmbient = v;
					if (!curId) lighting.charaAmbient = vec3(0);
					if (prop == "diffuse") (curId ? lighting.stageDiffuse : lighting.charaDiffuse) = v;
					if (prop == "specular") (curId ? lighting.stageSpecular : lighting.charaSpecular) = v;
					if (prop=="position") {
						// Only unit directions inherit the authored IBL light. Positional lights keep their direction.
						const float len=glm::length(v);
						(curId ? iblStage : iblChara)=std::abs(len-1.f)<.02f;
						if (len>1e-5f) (curId ? lighting.stageLightDir : lighting.charaLightDir)=v/len;
					}
				}
				else if (curGroup == 0 && curId < 0)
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

		StageLightingCacheEntry BuildStageLightingEntry(int pvId, const std::string& fieldStage)
		{
			StageLightingCacheEntry entry {};
			entry.lighting = {};
			entry.lighting.toneMethod = 0;
			entry.lighting.autoExposure = true;
			entry.lighting.exposure = entry.lighting.nprExposure;
			const std::string targetStage = fieldStage.empty() ? pvMeta.stageName : fieldStage;
			std::string stage = ToLower(targetStage);
			if (stage.rfind("stg", 0) == 0) stage.erase(0, 3);
			const std::string stageBase = StripStageSubSuffix(stage);
			char pvStem[32];
			std::snprintf(pvStem, sizeof(pvStem), "pv%03d", pvId);
			const std::string pvBase(pvStem);

			std::vector<std::string> stageStems;
			auto addStem = [&](const std::string& s) {
				if (!s.empty() && std::find(stageStems.begin(), stageStems.end(), s) == stageStems.end())
					stageStems.push_back(s);
			};
			addStem(stage);
			addStem("stg" + stage);
			addStem(stageBase + "s01");
			addStem(stageBase);
			addStem("stg" + stageBase);
			addStem(pvBase + "s01");
			addStem(pvBase + "s02");
			addStem(pvBase);

			auto findParam = [&](const std::string& dirPrefix, const std::string& ext) -> fs::path {
				for (const auto& s : stageStems)
				{
					auto hit = FindAsset(dirPrefix + s + ext);
					if (hit.empty() && dirPrefix.rfind("light_param/", 0) == 0)
						hit = FindAsset("stage_param/" + dirPrefix.substr(12) + s + ext);
					if (hit.empty() && dirPrefix == "stage_param/coli_stg" && s.rfind("stg", 0) == 0)
						hit = FindAsset("stage_param/coli_" + s + ext);
					if (!hit.empty()) return hit;
					if (preferAftLighting && dirPrefix.rfind("light_param/", 0) == 0 &&
						s.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos) {
						std::error_code ec;
						const auto file = AftRom() / (dirPrefix + s + ext);
						if (fs::is_regular_file(file, ec)) return file;
					}
				}
				return {};
			};

			auto particles = [&](const std::string& kind, StageParticles& out) {
				if (stage.empty() || stage.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos) return;
				auto file = FindAsset("stage_param/" + kind + "_" + stage + ".txt");
				if (file.empty()) return;
				std::ifstream input(file);
				std::string row;
				while (std::getline(input, row)) {
					std::istringstream in(row);
					std::string key;
					in >> key;
					auto xyz = [&](vec3& v) { in >> v.x >> v.y >> v.z; };
					if (key == "tex_name") { in >> out.texture; out.texture = ToLower(out.texture); }
					else if (key == "num_ptcls" || key == "num_rain" || key == "num_snow") in >> out.count;
					else if (key == "num_snow_gpu") in >> out.farCount;
					else if (key == "ring_size") in >> out.ring;
					else if (key == "density") in >> out.density;
					else if (key == "density_offset") in >> out.bias;
					else if (key == "ptcl_size") { in >> out.size.x; out.size.y = out.size.x; }
					else if (key == "psize") in >> out.size.x >> out.size.y;
					else if (key == "color") in >> out.color.x >> out.color.y >> out.color.z >> out.color.w;
					else if (key == "velocity" || key == "wind_dir") xyz(out.velocity);
					else if (key == "vel_range") xyz(out.variation);
					else if (key == "range") xyz(out.extent);
					else if (key == "offset") xyz(out.offset);
					else if (key == "range_gpu") xyz(out.farExtent);
					else if (key == "offset_gpu") xyz(out.farOffset);
				}
				out.count = std::clamp(out.count, 0, 131072);
				out.farCount = std::clamp(out.farCount, 0, 131072);
			};
			particles("fog_ring", entry.lighting.fogRing);
			particles("snow", entry.lighting.snow);
			particles("rain", entry.lighting.rain);
			if (auto file = findParam("light_param/wind_", ".txt"); !file.empty()) entry.wind.Read(file);
			if (auto baseGlow = FindAsset("light_param/glow_" + defaultLightStem + ".txt"); !baseGlow.empty()) {
				std::ifstream gf(baseGlow);
				if (gf) ReadGlow(gf, entry.lighting);
			}
			auto ibl = findParam("ibl/", ".ibl");
			if (!ibl.empty()) {
				entry.iblPath = ibl;
				entry.iblKey = PortableDsc::PathToUtf8(ibl);
				entry.hasIbl = true;
			} else {
				ibl = FindAsset("ibl/" + defaultLightStem + ".ibl");
				if (!ibl.empty()) {
					entry.iblPath = ibl;
					entry.iblKey = PortableDsc::PathToUtf8(ibl);
					entry.hasIbl = true;
				} else {
					entry.iblPath.clear();
					entry.iblKey = "__synthetic__";
					entry.hasIbl = false;
				}
			}
			std::ifstream defaults(FindAsset("light_param/light_" + defaultLightStem + ".txt"));
			if (defaults) {
				bool ch = true, st = true;
				ReadLights(defaults, entry.lighting, ch, st);
			}
			if (auto coliPath = findParam("stage_param/coli_stg", ".txt"); !coliPath.empty()) {
				std::ifstream cf(coliPath);
				if (cf) {
					std::ostringstream ss; ss << cf.rdbuf();
					entry.coli.LoadFromText(ss.str());
					entry.hasColi = true;
				}
			}
			if (auto facePath = findParam("light_param/face_", ".txt"); !facePath.empty()) {
				std::ifstream ff(facePath);
				ReadFace(ff, entry.lighting);
			}
			if (auto fogPath = findParam("light_param/fog_", ".txt"); !fogPath.empty()) {
				std::ifstream ff(fogPath);
				ReadFog(ff, entry.lighting);
			}
			if (auto glow = findParam("light_param/glow_", ".txt"); !glow.empty()) {
				std::ifstream params(glow);
				ReadGlow(params, entry.lighting);
			}
			if (const fs::path p = findParam("light_param/light_", ".txt"); !p.empty()) {
				std::ifstream in(p);
				if (in) ReadLights(in, entry.lighting, entry.iblChara, entry.iblStage);
			}
			return entry;
		}

		void LoadLightingParam(int pvId, const std::string& fieldStage = {})
		{
			cutField = -1;
			lightStage = fieldStage.empty() ? pvMeta.stageName : fieldStage;
			const std::string key = ToLower(lightStage);
			auto it = stageLightingCache.find(key);
			if (it == stageLightingCache.end())
				it = stageLightingCache.emplace(key, BuildStageLightingEntry(pvId, lightStage)).first;
			const auto& entry = it->second;
			lighting = entry.lighting;
			wind = entry.wind;
			stageColi.Clear();
			if (entry.hasColi) stageColi = entry.coli;
			if (entry.iblKey != activeIblKey)
			{
				if (!renderer.BindCachedIbl(entry.iblKey))
				{
					std::vector<u8> iblBytes;
					if (entry.hasIbl && !entry.iblPath.empty())
						ReadFileBytes(entry.iblPath, iblBytes);
					renderer.PreloadIbl(entry.iblKey, iblBytes);
					renderer.BindCachedIbl(entry.iblKey);
				}
				activeIblKey = entry.iblKey;
			}
			if (entry.hasIbl)
				renderer.ApplyIblDirections(lighting, entry.iblChara, entry.iblStage);
		}

		void PreloadAllStageLighting(int pvId)
		{
			std::vector<std::string> stages;
			auto addStage = [&](const std::string& s) {
				if (s.empty()) return;
				const std::string low = ToLower(s);
				if (!stageLightingCache.count(low) &&
					std::find(stages.begin(), stages.end(), s) == stages.end())
					stages.push_back(s);
			};
			addStage(pvMeta.stageName);
			for (const auto& kv : pvMeta.fields)
				addStage(kv.second.stage);
			for (const auto& s : stages)
			{
				auto [it, inserted] = stageLightingCache.emplace(ToLower(s), BuildStageLightingEntry(pvId, s));
				const auto& entry = it->second;
				// Pre-upload every unique stage IBL cubemap set during Loading so mid-song stage switches take 0.000ms!
				std::vector<u8> iblBytes;
				if (entry.hasIbl && !entry.iblPath.empty())
					ReadFileBytes(entry.iblPath, iblBytes);
				renderer.PreloadIbl(entry.iblKey, iblBytes);
			}
			glFlush();
		}

		bool LoadPV(int pvId, const std::string& perSongRomRoot, const std::string& chartPathOverride)
		{
			if (!glInitialized || pvId < 0) return false;
			UnloadPV();
			std::error_code ec;
			const fs::path songRootPath = PortableDsc::PathFromUtf8(perSongRomRoot);
			const bool isOfficialSong = perSongRomRoot.empty() || fs::equivalent(songRootPath, AftRom(), ec) ||
				fs::is_regular_file(songRootPath / L"pv_db_switch.txt", ec) ||
				fs::is_regular_file(songRootPath / L"rom" / L"pv_db_switch.txt", ec);
			activeRomRoots = BuildRootsForSong(perSongRomRoot);
			EnsureGlobalDatabases();
			currentPvId = pvId;
			preferAftLighting = isOfficialSong;
			LoadPvMetadata(pvId, isOfficialSong);
			LoadCutFiles(pvId);
			LoadLightingParam(pvId);

			// 1. Load Stage ObjSets
			// Prepend shared base texture carriers (e.g. stgpv096.farc, stgns003.farc) BEFORE sub-stages so
			// high-res shared textures populate globalTexById ahead of any 8x8 sub-stage placeholders!
			const std::string stgLower = ToLower(pvMeta.stageName);
			char baseStg[32];
			std::snprintf(baseStg, sizeof(baseStg), "stgpv%03d", pvId);
			std::vector<std::string> baseTexCarriers;
			std::vector<std::string> fieldStageFiles;
			auto addUnique = [](std::vector<std::string>& vec, const std::string& s) {
				if (!s.empty() && std::find(vec.begin(), vec.end(), s) == vec.end())
					vec.push_back(s);
			};
			auto registerStageName = [&](const std::string& rawName) {
				if (rawName.empty()) return;
				const std::string low = ToLower(rawName);
				const std::string stem = StripStageSubSuffix(low);
				if (stem != low) addUnique(baseTexCarriers, "objset/" + stem + ".farc");
				addUnique(fieldStageFiles, "objset/" + low + ".farc");
				addUnique(fieldStageFiles, "objset/" + low + "hrc.farc");
			};
			addUnique(baseTexCarriers, std::string("objset/") + baseStg + ".farc");
			registerStageName(stgLower);
			addUnique(fieldStageFiles, "objset/" + stgLower + "s01.farc");
			addUnique(fieldStageFiles, "objset/" + stgLower + "s02.farc");
			addUnique(fieldStageFiles, std::string("objset/") + baseStg + "hrc.farc");
			for (const auto& entry : pvMeta.fields)
				registerStageName(entry.second.stage);

			std::vector<std::string> stgCandidates;
			for (const auto& f : baseTexCarriers) addUnique(stgCandidates, f);
			for (const auto& f : fieldStageFiles) addUnique(stgCandidates, f);
			std::vector<std::string> extraArchives;
			ReadStageParts(stgCandidates,extraArchives,"mdata_");
			ReadStageParts(stgCandidates,extraArchives);
			const size_t initialSets = stgCandidates.size();

			// Auth3D _eff_ archives are animation-only prop packs (only drawn when driven by A3DA)
			for (const auto& entry : pvMeta.fields)
			{
				for (auto name : entry.second.auth3dList)
				{
					name = ToLower(name);
					if (name.rfind("itmpv",0)==0 && name.find_first_not_of("0123456789",5)==name.find('_') && name.find('_')>5)
						addUnique(stgCandidates,"objset/"+name.substr(0,name.find('_'))+".farc");
					auto split = name.find("_eff_");
					if (split == std::string::npos) continue;
					auto file = "objset/" + name.substr(0, split) + ".farc";
					addUnique(stgCandidates, file);
				}
			}
			// Remember which mounted root actually supplied this PV's stage geometry.
			// The 2D AET/SPR pair must come from that same root: sprite indices are
			// authored per build, so mixing (e.g. PS4 3D + Switch 2D) paints the wrong
			// artwork on AET objects.
			fs::path stageAnchorPath;
			for (size_t idx = 0; idx < stgCandidates.size(); ++idx)
			{
				const fs::path p = FindAsset(stgCandidates[idx]);
				if (!p.empty())
				{
					LoadedObjPair pair;
					if (LoadObjSetFromFArc(p, renderer, false, pair))
					{
						pair.animationOnly = (idx >= initialSets);
						stageSets.push_back(std::move(pair));
						if (stageAnchorPath.empty()) stageAnchorPath = p;
					}
				}
			}

			// 2. Stage Auth3D animations (EFFSTGPV<id>.farc + any EFF<stageBase>.farc for STGNS* PVs)
			std::vector<std::string> effArchives;
			{
				char effName[64];
				std::snprintf(effName, sizeof(effName), "auth_3d/EFFSTGPV%03d.farc", pvId);
				addUnique(effArchives, effName);
				const std::string stgUpperBase = StripStageSubSuffix(stgLower);
				if (stgUpperBase != baseStg && !stgUpperBase.empty())
				{
					std::string up = stgUpperBase;
					for (char& c : up) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
					addUnique(effArchives, "auth_3d/EFF" + up + ".farc");
				}
			}
			for (const auto& field:pvMeta.fields) {
				auto includeEffect=[&](std::string name) {
					name=ToLower(name);
					if (name.rfind("itmpv",0)==0 && name.find_first_not_of("0123456789",5)==name.find('_') && name.find('_')>5)
						addUnique(effArchives,"auth_3d/"+name.substr(0,name.find('_'))+".farc");
					name=StripStageSubSuffix(name.substr(0,name.find("_eff_")));
					if (name.rfind("stg",0)!=0 || name.find_first_not_of("abcdefghijklmnopqrstuvwxyz_0123456789")!=std::string::npos) return;
					for (auto& c:name) c=char(std::toupper(c));
					addUnique(effArchives,"auth_3d/EFF"+name+".farc");
				};
				includeEffect(field.second.stage);
				includeEffect(field.second.light);
				for (auto& an:field.second.auth3dList) includeEffect(an);
			}
			for (auto& file:extraArchives) {
				bool seen=false;
				for (auto& old:effArchives) if (ToLower(old)==file) seen=true;
				if (!seen) effArchives.push_back(file);
			}
			for (const auto& effRel : effArchives)
			{
				if (const fs::path effPath = FindAsset(effRel); !effPath.empty())
				{
					if (auto farc = IO::FArc::Open(PortableDsc::PathToUtf8(effPath)))
					{
						for (const auto& e : farc->GetEntries())
						{
							const std::string el = ToLower(e.Name);
							if (el.find(".a3da") == std::string::npos) continue;
							auto raw = e.ReadArray();
							A3DCFile af;
							if (af.Parse(raw.get(), e.OriginalSize) && (!af.objects.empty() || !af.hierarchies.empty() || !af.lights.empty() || af.exposure.HasData() || af.autoExposure.HasData() || af.depthFog.HasData() || af.heightFog.HasData() || af.bumpFog.HasData()))
							{
								if (af.fileName.empty()) af.fileName = e.Name;
								std::string stem = ToLower(e.Name);
								if (auto dot = stem.rfind('.'); dot != std::string::npos) stem.resize(dot);
								if (stageAnimByName.count(stem)) continue;
								if (std::getenv("PV_TRACE_TEXTURES")) {
									std::printf("[TRACK] %s obj=%zu trees=%zu lights=%zu frames=%.1f\n",stem.c_str(),af.objects.size(),af.hierarchies.size(),af.lights.size(),af.durationFrames);
									for (const auto& h:af.hierarchies) std::printf("[HRC] %s uid=%s nodes=%zu instances=%zu\n",stem.c_str(),h.uid.c_str(),h.nodes.size(),h.instances.size());
								}
								stageAnimByName[stem] = stageAnims.size();
								stageAnims.push_back(std::move(af));
							}
						}
					}
				}
			}

			// 3. PV Camera (CAMPV<id>.farc)
			char camName[64];
			std::snprintf(camName, sizeof(camName), "auth_3d/CAMPV%03d.farc", pvId);
			if (const fs::path camPath = FindAsset(camName); !camPath.empty())
			{
				if (auto farc = IO::FArc::Open(PortableDsc::PathToUtf8(camPath)))
				{
					A3DCFile bestCam;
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
								bestIsBase = isBase;
							}
						}
					}
					if (!bestCam.cameras.empty())
						cameraAnim = std::move(bestCam);
				}
			}
			if (cameraAnim.cameras.empty() && stageSets.empty())
			{
				lastError = "No camera/stage in ROM";
				UnloadPV();
				return false;
			}

			// 4. Character Modules (per-performer recommended or user-selected modules!)
			const int loadPerformers = std::clamp(pvMeta.performerCount, 1, kMaxPerformers);
			for (int ci = 0; ci < loadPerformers; ++ci)
			{
				if (ci < static_cast<int>(moduleOverrides.size()) &&
					moduleOverrides[ci].cosId > 0 && !moduleOverrides[ci].chara.empty())
				{
					pvMeta.performers[ci].chara = moduleOverrides[ci].chara;
					pvMeta.performers[ci].pvCostume = moduleOverrides[ci].cosId;
					if (ci == 0)
					{
						pvMeta.chara = moduleOverrides[ci].chara;
						pvMeta.pvCostume = moduleOverrides[ci].cosId;
					}
				}
				const std::string& chCode = pvMeta.performers[ci].chara.empty() ? pvMeta.chara : pvMeta.performers[ci].chara;
				const int chCostume = pvMeta.performers[ci].pvCostume;
				const BoneDataSkeleton* skel = boneDataDb.FindSkeleton(chCode);
				charaRigs[ci].SetBoneData(skel);
				charaRigs[ci].SetSkinParams(&charaSkinParams[ci]);
				charaRigs[ci].SetStageCollision(&stageColi);

				const std::vector<std::string> moduleFiles = ResolveRecommendedModuleObjSets(chCode, chCostume);
				for (const auto& mf : moduleFiles)
				{
					const fs::path p = FindAsset(mf);
					if (p.empty()) continue;
					LoadedObjPair pair;
					if (LoadObjSetFromFArc(p, renderer, true, pair))
					{
						// Costume face sets contain texture swatches alongside mutually exclusive expressions.
						bool carrier=false;
						for (size_t i=0;i<pair.cpu->Objects.size() && i<pair.gpu->objects.size();++i) {
							const auto& obj=pair.cpu->Objects[i];
							const auto name=ToLower(obj.Name);
							if (name.find("_atam_head_")==std::string::npos) continue;
							if (name.find("_sp__")!=std::string::npos) {pair.expressionPack=true;continue;}
							size_t indices=0,parts=0;
							for (const auto& mesh:pair.gpu->objects[i].meshes) for (const auto& sub:mesh.subMeshes) {
								indices+=sub.indexCount;
								++parts;
							}
							if (!parts || indices>parts*6) continue;
							carrier=true;
							const std::string chLow = ToLower(chCode.empty() ? "MIK" : chCode);
							for (const auto& m : pair.gpu->objects[i].materials)
							{
								if (m.diffuseTex == 0 || m.diffuseTexName.empty()) continue;
								if (m.diffuseTexName.find("eye_left") != std::string::npos)
									charaTexSwapOverride[ci].texSwapByName["f_diva_" + chLow + "000_eye_left"] = m.diffuseTex;
								else if (m.diffuseTexName.find("eye_right") != std::string::npos)
									charaTexSwapOverride[ci].texSwapByName["f_diva_" + chLow + "000_eye_right"] = m.diffuseTex;
								else if (m.diffuseTexName.find("eyebrow") != std::string::npos || m.diffuseTexName.find("eyeblow") != std::string::npos)
									charaTexSwapOverride[ci].texSwapByName["f_diva_" + chLow + "000_eyebrow"] = m.diffuseTex;
								else if (m.diffuseTexName.find("eyelashes")!=std::string::npos)
									charaTexSwapOverride[ci].texSwapByName["f_diva_"+chLow+"000_eyelashes"]=m.diffuseTex;
								else if (m.diffuseTexName.size()>=5 && m.diffuseTexName.substr(m.diffuseTexName.size()-5)=="_face")
									charaTexSwapOverride[ci].texSwapByName["f_diva_"+chLow+"000_face"]=m.diffuseTex;
							}
						}
						pair.animationOnly=carrier && !pair.expressionPack;
						if (!pair.animationOnly && !pair.expressionPack)
						{
							LoadSkinParamsForModule(ci, pair.cpu->Name);
							charaRigs[ci].RegisterObjSet(*pair.cpu, pair.osage);
						}
						charaSets[ci].push_back(std::move(pair));
					}
				}
				
				// Optional per-PV facial motion archive (rob/mot_PV<id>_FACE_<CHARA>.farc, used by PV 232 "39" & DIVA F/F2nd/X PVs)
				char faceMotRel[96];
				std::snprintf(faceMotRel, sizeof(faceMotRel), "rob/mot_PV%03d_FACE_%s.farc", pvId, chCode.c_str());
				if (const fs::path fmPath = FindAsset(faceMotRel); !fmPath.empty())
				{
					if (auto farc = IO::FArc::Open(PortableDsc::PathToUtf8(fmPath)))
					{
						for (const auto& e : farc->GetEntries())
						{
							auto raw = e.ReadArray();
							if (motDb.ParseAllMotions(raw.get(), e.OriginalSize, charaFaceMotions[ci]) > 0)
								break;
						}
					}
				}
			}

			// 5. Dance motion (rob/mot_PV<id>.farc)
			char motName[64];
			std::snprintf(motName, sizeof(motName), "rob/mot_PV%03d.farc", pvId);
			if (const fs::path motPath = FindAsset(motName); !motPath.empty())
			{
				if (auto farc = IO::FArc::Open(PortableDsc::PathToUtf8(motPath)))
				{
					for (const auto& e : farc->GetEntries())
					{
						auto raw = e.ReadArray();
						if (motDb.ParseAllMotions(raw.get(), e.OriginalSize, charaMotions) > 0)
							break;
					}
				}
			}

			// 6. DSC Timeline (use exact chartPathOverride if provided, else fallback to script/pv_NNN_*.dsc)
			std::vector<fs::path> dscCandidates;
			if (!chartPathOverride.empty())
				dscCandidates.push_back(PortableDsc::PathFromUtf8(chartPathOverride));
			for (const char* diff : { "extreme", "hard", "normal", "easy" })
			{
				char dscRel[64];
				std::snprintf(dscRel, sizeof(dscRel), "script/pv_%03d_%s.dsc", pvId, diff);
				const fs::path p = FindAsset(dscRel);
				if (!p.empty()) dscCandidates.push_back(p);
			}
			for (const auto& dscPath : dscCandidates)
			{
				PortableDsc::Chart chart;
				std::string err;
				if (!PortableDsc::LoadFile(PortableDsc::PathToUtf8(dscPath), chart, err)) continue;
				double curT = 0.0;
				bool gotMusic = false, gotCam = false;
				int branch = 0, activePart[3] = { -1, -1, -1 };
				double cameraOrigin[3] = {};
				std::unordered_map<int, double> playOrigins[kMaxPerformers];
				for (const auto& cmd : chart.commands)
				{
					if (cmd.Type == PVCommandType::Time)
						curT = static_cast<i32>(cmd.Param[0]) / 100000.0;
					else if (cmd.Type == PVCommandType::PVBranchMode)
						branch = static_cast<int>(cmd.Param[0]);
					else if (branch == 1) continue;
					else if (cmd.Type==PVCommandType::MoviePlay && movieStart<0) movieStart=curT;
					else if (cmd.Type==PVCommandType::LightPos) {
						effects.push_back({curT,Position,int(cmd.Param[3]),vec3(int(cmd.Param[0]),int(cmd.Param[1]),int(cmd.Param[2]))*.001f});
					}
					else if (cmd.Type==PVCommandType::CharaLight || cmd.Type==PVCommandType::StageLight ||
						cmd.Type==PVCommandType::Bloom || cmd.Type==PVCommandType::ColorColle || cmd.Type==PVCommandType::DOG) {
						auto kind=cmd.Type==PVCommandType::CharaLight ? CharacterLight :
							cmd.Type==PVCommandType::StageLight ? StageLight : cmd.Type==PVCommandType::Bloom ? Bloom :
							cmd.Type==PVCommandType::ColorColle ? Correction : Focus;
						int id=(kind==Correction || kind==Focus) ? (cmd.Param[0]==1 ? int(cmd.Param[1]) : -1) : int(cmd.Param[0]);
						effects.push_back({curT,kind,id,vec3(0)});
					}
					else if (cmd.Type==PVCommandType::HandAnim)
					{
						const int actor=int(cmd.Param[0]),side=int(cmd.Param[1]),gesture=int(cmd.Param[2]);
						static constexpr int slots[]={195,196,194,197,201,198,199,202,203,192,200,204,204,204,193};
						const int slot=gesture>=0 && gesture<15 ? slots[gesture] : 192;
						if (actor>=0 && actor<kMaxPerformers && side>=0 && side<2) {
							const float strength=int(cmd.Param[4])<0 ? 1.f : std::clamp(int(cmd.Param[4])*.001f,0.f,1.f);
							expressions.performers[actor].hands[side].push_back({float(curT*60),strength,
								std::max(0,int(cmd.Param[3]))*.06f,slot});
						}
					}
					else if (cmd.Type==PVCommandType::HandItem)
						itemEvents.push_back({curT,int(cmd.Param[0]),int(cmd.Param[2]),int(cmd.Param[1]),0,0});
					else if (cmd.Type==PVCommandType::ItemAnim || cmd.Type==PVCommandType::ItemAnimAttach)
						itemEvents.push_back({curT,int(cmd.Param[0]),int(cmd.Param[1]),cmd.Type==PVCommandType::ItemAnim ? -1 : -2,
							int(cmd.Param[2]),cmd.Type==PVCommandType::ItemAnim ? int(cmd.Param[3]) : -1});
					else if (cmd.Type == PVCommandType::HandScale)
					{
						int side = static_cast<int>(cmd.Param[1]);
						if ((side == 0 || side == 1) && cmd.Param[2] > 0 && cmd.Param[2] < 10000)
							handCues.push_back({ curT, static_cast<int>(cmd.Param[0]), side, cmd.Param[2] * 0.001f });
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
							cameraCues.push_back({ curT, cameraOrigin[channel], part });
					}
					else if (cmd.Type == PVCommandType::SetPlaydata || cmd.Type == PVCommandType::SetMotion)
					{
						const int cid = static_cast<int>(cmd.Param[0]);
						if (cid < 0 || cid >= kMaxPerformers) continue;
						const int id = static_cast<int>(cmd.Param[1]);
						if (cmd.Type == PVCommandType::SetPlaydata)
							playOrigins[cid][id] = curT;
						else
						{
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
						if (cid >= 0 && cid < kMaxPerformers) dscMikuDispEvents.push_back({ curT, cid, cmd.Param[1] != 0 });
					}
					else if (cmd.Type == PVCommandType::MikuMove)
					{
						const int cid = static_cast<int>(cmd.Param[0]);
						if (cid >= 0 && cid < kMaxPerformers)
						{
							dscMikuMoveEvents.push_back({ curT, cid, vec3(
								static_cast<i32>(cmd.Param[1]) / 1000.0f,
								static_cast<i32>(cmd.Param[2]) / 1000.0f,
								static_cast<i32>(cmd.Param[3]) / 1000.0f) });
						}
					}
					else if (cmd.Type == PVCommandType::MikuRot)
					{
						const int cid = static_cast<int>(cmd.Param[0]);
						if (cid >= 0 && cid < kMaxPerformers)
							dscMikuRotEvents.push_back({ curT, cid, glm::radians(static_cast<i32>(cmd.Param[1]) / 1000.0f) });
					}
					else if (cmd.Type == PVCommandType::Expression)
					{
						const int cid = static_cast<int>(cmd.Param[0]);
						if (cid >= 0 && cid < kMaxPerformers)
						{
							const int exprId = static_cast<int>(cmd.Param[1]);
							const i32 rawStr = static_cast<i32>(cmd.Param[3]);
                            const i32 rawDur = static_cast<i32>(cmd.Param[2]);
							const f32 str = rawStr < 0 || rawStr > 1000 ? 1.0f : rawStr * 0.001f;
							const f32 durF = (rawDur < 0) ? 6.0f : std::max(0.0f, rawDur * 0.001f * 60.0f);
							const int slot = ExpressionBank::FaceSlot(static_cast<size_t>(std::max(0, exprId)));
							if (slot >= 0)
								expressions.performers[cid].face.push_back({ static_cast<float>(curT * 60.0), str, durF, slot });
						}
					}
					else if (cmd.Type == PVCommandType::EyeAnim)
					{
						const int cid = static_cast<int>(cmd.Param[0]);
						if (cid >= 0 && cid < kMaxPerformers)
						{
							const i32 eyeMode = static_cast<i32>(cmd.Param[1]);
							const i32 blendMs = static_cast<i32>(cmd.Param[2]);
							const f32 durF = (blendMs < 0) ? 6.0f : (blendMs * 0.001f * 60.0f);
							const float fNow = static_cast<float>(curT * 60.0);
							if (eyeMode == 1)
								expressions.performers[cid].eyelids.push_back({ fNow, 1.0f, durF, 3 });
							else if (eyeMode == 2)
								expressions.performers[cid].eyelids.push_back({ fNow, 0.0f, durF, 3 });
							// Mode zero preserves the eyelid state of the current face.
                        }
                    }
                    else if (cmd.Type == PVCommandType::MouthAnim)
					{
						const int cid = static_cast<int>(cmd.Param[0]);
						if (cid >= 0 && cid < kMaxPerformers)
						{
							const int mtype = static_cast<int>(cmd.Param[2]);
                            const i32 value = static_cast<i32>(cmd.Param[4]);
                            const float strength = value<0 || value>1000 ? 1.0f : value*0.001f;
							const i32 rawDur = static_cast<i32>(cmd.Param[3]);
							const f32 dur = (rawDur < 0) ? 0.1f : std::max(0.0f, rawDur * 0.001f);
							const int slot = ExpressionBank::MouthSlot(static_cast<size_t>(std::max(0, mtype)));
							if (slot >= 0)
								expressions.performers[cid].mouth.push_back({ static_cast<float>(curT * 60.0), strength, dur * 60.0f, slot });
							dscMouthEvents.push_back({ curT, cid, mtype, dur, strength });
						}
					}
				}
				break;
			}

			// Expressions
			auto readEntry = [&](std::string rel, const std::string& target) -> std::vector<u8> {
				const auto path = FindAsset(rel);
				if (!path.empty())
					if (auto archive = IO::FArc::Open(PortableDsc::PathToUtf8(path)))
						for (const auto& entry : archive->GetEntries())
							if (ToLower(entry.Name) == target && entry.OriginalSize)
							{
								auto bytes = entry.ReadArray();
								if (bytes) return { bytes.get(), bytes.get() + entry.OriginalSize };
							}
				return {};
			};
			LoadItems(pvId);
			for (int ci=0;ci<loadPerformers;++ci) {
				std::unordered_set<std::string> registered;
				for (const auto& cue:itemEvents) {
					if (cue.actor!=ci || cue.side<0 || cue.side>1) continue;
					auto name=HandModel(ci,cue.side,cue.index);
					if (name.empty() || !registered.insert(name).second) continue;
					auto stem=name.substr(0,name.find('_'));
					auto found=itemSets.find(stem);
					if (found==itemSets.end()) continue;
					auto& item=found->second;
					if (!item.cpu || item.osage.empty()) continue;
					for (size_t i=0;i<item.cpu->Objects.size();++i) {
						if (ToLower(item.cpu->Objects[i].Name)!=name) continue;
						LoadSkinParamsForModule(ci,stem,name);
						charaRigs[ci].RegisterObjSet(*item.cpu,item.osage,i);
					}
				}
				charaRigs[ci].FinalizeRig();
			}
			LoadPresets(pvId);
			char expName[64];
			std::snprintf(expName, sizeof(expName), "pv_expression/exp_PV%03d.bin", pvId);
			std::vector<u8> expEvents;
			if (auto path = FindAsset(expName); !path.empty() && ReadFileBytes(path, expEvents))
			{
				expressions.ReadEvents(expEvents,true);
				if (std::getenv("PV_TRACE_SCENE"))
					for (const auto& pair:expressions.motionFaces)
						std::printf("[FACE_TRACK] %s face=%zu eyes=%zu\n",pair.first.c_str(),pair.second.face.size(),pair.second.eyelids.size());
			}
			const auto robMotTbl = readEntry("rob/rob_mot_tbl.bin", "rob_cmn_mottbl.bin");
			const auto motDbBin = readEntry("rob/mot_db.farc", "mot_db.bin");
			for (int ci = 0; ci < loadPerformers; ++ci)
			{
				const std::string& chCode = pvMeta.performers[ci].chara.empty() ? pvMeta.chara : pvMeta.performers[ci].chara;
				expressions.LoadClipsForPerformer(ci, motDb, chCode, robMotTbl, motDbBin,
					readEntry("rob/mot_" + chCode + ".farc", "mot_" + ToLower(chCode) + ".bin"),&cmnMotions);
			}
			if (std::getenv("PV_TRACE_SCENE")) {
				std::printf("[COMMON] hand clips=%zu\n",expressions.commonHands.size());
			}
			if (auto it0 = expressions.clipsByChara.find(pvMeta.chara); it0 != expressions.clipsByChara.end())
				expressions.clips = it0->second;

			// 7. 2D PV AET Overlays
			if (renderer2D && glBackend2D)
			{
				char aetRel[64], sprRel[64];
				std::snprintf(aetRel, sizeof(aetRel), "2d/aet_gam_pv%03d.bin", pvId);
				std::snprintf(sprRel, sizeof(sprRel), "2d/spr_gam_pv%03d.farc", pvId);
				// The AET script and its sprite atlas must come from the SAME mounted root.
				// Sprite indices are authored per build, so pairing an AET from one layer with
				// a sprite set from another (e.g. PS4 3D + Switch 2D) resolves every object to
				// the wrong artwork. Pick one root that owns both files.
				std::error_code ec2;
				auto rootHasBoth = [&](const fs::path& root) {
					return !root.empty() &&
						fs::is_regular_file(root / PortableDsc::PathFromUtf8(aetRel), ec2) &&
						fs::is_regular_file(root / PortableDsc::PathFromUtf8(sprRel), ec2);
				};
				fs::path pairRoot;
				if (!stageAnchorPath.empty())
				{
					// The root that supplied the stage is the best candidate by definition.
					fs::path dir = stageAnchorPath.parent_path();
					for (int depth = 0; depth < 3 && !dir.empty(); ++depth)
					{
						if (rootHasBoth(dir)) { pairRoot = dir; break; }
						const fs::path up = dir.parent_path();
						if (up == dir) break;
						dir = up;
					}
				}
				if (pairRoot.empty())
					for (const auto& root : activeRomRoots)
						if (rootHasBoth(root)) { pairRoot = root; break; }

				fs::path aetPath, sprPath;
				if (!pairRoot.empty())
				{
					aetPath = pairRoot / PortableDsc::PathFromUtf8(aetRel);
					sprPath = pairRoot / PortableDsc::PathFromUtf8(sprRel);
				}
				else
				{
					// No coherent pair anywhere: better to draw nothing than the wrong artwork.
					aetPath = FindAsset(aetRel);
					sprPath = FindAsset(sprRel);
					if (!aetPath.empty() != !sprPath.empty()) { aetPath.clear(); sprPath.clear(); }
				}
				if (std::getenv("PV_TRACE_SCENE"))
				{
					std::printf("[2D_SOURCE] pv%03d %s root=%s\n", pvId,
						!pairRoot.empty() ? "paired"
							: (aetPath.empty() ? "missing" : "UNPAIRED"),
						pairRoot.empty() ? "-" : PortableDsc::PathToUtf8(pairRoot).c_str());
				}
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
					if (auto farc = IO::FArc::Open(PortableDsc::PathToUtf8(sprPath)))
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
								if (renderer2D) renderer2D->UploadToGPUFreeCPUMemory(*pvSprSet);
								break;
							}
						}
					}
				}
			}

			if (std::getenv("PV_TRACE"))
                for (int ci=0;ci<loadPerformers;++ci) {
                    auto& p=expressions.performers[ci];
                    std::printf("[FACE] actor=%d clips=%zu face=%zu eyelids=%zu mouth=%zu\n",
                        ci,expressions.clipsByChara[expressions.performerChara[ci]].size(),p.face.size(),p.eyelids.size(),p.mouth.size());
                }
            if (std::getenv("PV_TRACE")) std::printf("[PVDB] stages=%zu aet=%d spr=%d renderer=%d\n",stageParts.size(),!!pvAetSet,!!pvSprSet,!!aetRenderer);
			// Screen props use a test card in the static atlas. Replace authored movie
			// slots on stage geometry, AND support movie_surface=BACK backdrop videos!
			if (!movieFile.empty() && !std::getenv("PV_DISABLE_STAGE_MOVIE")) {
				auto openStageMovieFile = [&](const fs::path& primary) -> bool {
#ifdef _WIN32
					return !primary.empty() && stageMovie.Open(PortableDsc::PathToUtf8(primary));
#else
					if (!stageMovie) stageMovie = CreateMobileStageVideo();
					if (!primary.empty() && stageMovie->Open(PortableDsc::PathToUtf8(primary)))
						return true;
					for (const char* ext : { ".mp4", ".usm", ".wmv" }) {
						auto converted = fs::path(movieFile);
						converted.replace_extension(ext);
						const auto alternative = FindAsset(PortableDsc::PathToUtf8(converted));
						if (!alternative.empty() && alternative != primary &&
							stageMovie->Open(PortableDsc::PathToUtf8(alternative)))
							return true;
					}
					stageMovie.reset();
					return false;
#endif
				};
				// On mobile, prefer hardware-decoded .mp4 if present alongside .wmv, else exact file, .usm, .wmv.
				fs::path file;
#ifndef _WIN32
				{
					auto altMp4 = fs::path(movieFile); altMp4.replace_extension(".mp4");
					file = FindAsset(PortableDsc::PathToUtf8(altMp4));
				}
#endif
				if (file.empty()) file = FindAsset(movieFile);
				if (file.empty()) {
					auto altUsm = fs::path(movieFile); altUsm.replace_extension(".usm");
					file = FindAsset(PortableDsc::PathToUtf8(altUsm));
				}
				if (file.empty()) {
					auto altMp4 = fs::path(movieFile); altMp4.replace_extension(".mp4");
					file = FindAsset(PortableDsc::PathToUtf8(altMp4));
				}
				if (file.empty()) {
					auto altWmv = fs::path(movieFile); altWmv.replace_extension(".wmv");
					file = FindAsset(PortableDsc::PathToUtf8(altWmv));
				}
				auto ensureMovieReady = [&]() -> bool {
					if (movieTexture) return true;
					if (!openStageMovieFile(file)) return false;
					glGenTextures(1, &movieTexture);
					glBindTexture(GL_TEXTURE_2D, movieTexture);
					glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
					glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
					glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
					glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
					const u8 black[4] = { 0, 0, 0, 255 };
					glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, black);
					glBindTexture(GL_TEXTURE_2D, 0);
					currentMovieTex = movieTexture;
					return true;
				};
				int matchedMats = 0;
				if (!file.empty()) {
					for (auto& set : stageSets) if (set.gpu)
						for (auto& obj : set.gpu->objects) for (auto& mat : obj.materials) {
							const auto& name = mat.diffuseTexName;
							bool match = false;
							if (!movieTarget.empty()) {
								match = (name == movieTarget);
							} else {
								const std::string matLow = ToLower(mat.name);
								match = (name.find("_movie") != std::string::npos) ||
									(name.rfind("movie_", 0) == 0) ||
									(matLow.find("_movie") != std::string::npos);
							}
							if (!match) continue;
							if (!ensureMovieReady()) break;
							if (std::getenv("PV_TRACE_SCENE"))
								std::printf("[MOVIE_SLOT] %s %s start=%.3f\n", name.c_str(), movieFile.c_str(), movieStart);
							mat.diffuseTex = movieTexture;
#ifndef _WIN32
							movieMaterials.push_back(&mat);
#endif
							matchedMats++;
						}
					// If movie_surface=BACK (e.g. pv_601, pv_618, pv_625, pv_630) or no stage mesh
					// claimed the video texture (unless explicitly FRONT), play it as 3D backdrop!
					if (movieSurface == "back" || (matchedMats == 0 && movieSurface != "front")) {
						if (ensureMovieReady())
							movieSurfaceBack = true;
					}
				}
				movieDiag = "movie=" + movieFile +
					" resolved=" + (file.empty() ? "NONE" : PortableDsc::PathToUtf8(file.filename())) +
					" surf=" + (movieSurface.empty() ? "-" : movieSurface) +
					" mats=" + std::to_string(matchedMats) +
					" back=" + std::to_string(movieSurfaceBack ? 1 : 0) +
					" open=" + std::to_string(movieTexture != 0 ? 1 : 0);
			}

			// Pre-cache stage lookup maps & geometry flag once at load time (avoids rebuilding every frame!)
			cachedStageObjByName.clear();
			cachedStageSkins.clear();
			size_t totalStageTris = 0;
			for (const auto& set : stageSets)
			{
				if (set.gpu)
				{
					for (const auto& obj : set.gpu->objects)
					{
						cachedStageObjByName[obj.lowerName] = &obj;
						if (totalStageTris < 64)
						{
							for (const auto& mesh : obj.meshes)
								for (const auto& sub : mesh.subMeshes)
									totalStageTris += sub.indexCount / 3;
						}
					}
				}
				if (set.cpu)
				{
					for (auto& obj : set.cpu->Objects)
					{
						if (set.gpu && obj.Skeleton)
						{
							// Normalize inverse-bind matrices ONCE at load time instead of per-frame
							for (auto& bone : obj.Skeleton->Bones)
							{
								bone.Name = ToLower(bone.Name);
								if (glm::length(vec3(bone.Transform[3])) < 1e-4f && glm::length(vec3(glm::transpose(bone.Transform)[3])) > 1e-4f)
									bone.Transform = glm::transpose(bone.Transform);
							}
							cachedStageSkins[ToLower(obj.Name)] = &obj;
						}
					}
				}
			}
			// Pre-lowercase A3DA stage animation names ONCE at load time (eliminates thousands of per-frame ToLower allocations!)
			for (auto& af : stageAnims)
			{
				for (auto& tree : af.hierarchies)
				{
					tree.uid = ToLower(tree.uid);
					for (auto& n : tree.nodes) n.name = ToLower(n.name);
					for (auto& inst : tree.instances) inst.uid = ToLower(inst.uid);
				}
				for (auto& ao : af.objects)
				{
					ao.uidName = ToLower(ao.uidName);
					ao.name = ToLower(ao.name);
					for (auto& tt : ao.texTransforms) tt.name = ToLower(tt.name);
					for (auto& tp : ao.texPats) tp.name = ToLower(tp.name);
				}
			}
			cachedHasStageGeometry = !(stageSets.empty() && stageParts.empty()) && totalStageTris >= 64;
			cachedFieldEventCount = -1;
			// Preload every stage's lighting/fog/glow/wind/coli/IBL into RAM so mid-song stage switches do ZERO disk I/O!
			PreloadAllStageLighting(pvId);

            loaded = (!stageSets.empty() || !charaSets[0].empty());
			std::printf("[PV3D] Embedded PV %03d (%s) loaded=%d (stages=%zu, performers=%d, P0=%s/cos%d[%zu], faceMot0=%zu, anims=%zu, cam=%.0f)\n",
				pvId, pvMeta.title.c_str(), loaded ? 1 : 0, stageSets.size(), loadPerformers,
				pvMeta.performers[0].chara.c_str(), pvMeta.performers[0].pvCostume, charaSets[0].size(),
				charaFaceMotions[0].size(), stageAnims.size(), cameraAnim.durationFrames);
			return loaded;
		}

		void LoadPresets(int pvId)
		{
			if (effects.empty()) return;
			const char* names[]={"chara_light","stage_light","dof","bloom","cc"};
			const size_t columns[]={16,16,5,7,8};
			for (int k=0;k<Position;k++) {
				char file[96]; std::snprintf(file,sizeof(file),"pv_param/pv%03d/%s.txt",pvId,names[k]);
				auto path=FindAsset(file);
				if (path.empty()) continue;
				std::ifstream in(path);
				std::string row;
				std::getline(in,row);
				int index=0;
				while (std::getline(in,row)) {
					auto comma=row.find(',');
					if (comma==std::string::npos) continue;
					bool light=k==CharacterLight || k==StageLight;
					int id=light ? index++ : std::atoi(row.c_str());
					std::istringstream input(row.substr(comma+1));
					std::string token;
					Values values;
					while (values.size()<columns[k] && std::getline(input,token,',')) {
						char* end=nullptr;
						float v=std::strtof(token.c_str(),&end);
						if (end==token.c_str() || !std::isfinite(v)) break;
						values.push_back(v);
					}
					if (values.size()==columns[k]) presets[k][id]=std::move(values);
				}
				if (std::getenv("PV_TRACE")) std::printf("[PRESET] %s rows=%zu\n",file,presets[k].size());
			}
		}

		void ApplyPresets(double t,SceneLighting& light) const
		{
			if (effects.empty()) return;
			int selected[EffectCount]={-1,-1,-1,-1,-1,-1};
			vec3 directions[2]={};
			for (const auto& cue:effects) {
				if (cue.at>t+1e-5) break;
				if (cue.effect==Position) {
					if (cue.id==0 || cue.id==1) directions[cue.id]=cue.pos;
				} else {
					selected[cue.effect]=cue.id;
					if (cue.effect<=StageLight) directions[cue.effect]=vec3(0);
				}
			}
			for (int k=0;k<Position;k++) {
				auto it=presets[k].find(selected[k]);
				if (it==presets[k].end()) continue;
				const auto& v=it->second;
				auto rgb=[&](int i){return vec3(v[i],v[i+1],v[i+2]);};
				if (k<=StageLight) {
					(k ? light.stageAmbient : light.charaAmbient)=rgb(0);
					(k ? light.stageDiffuse : light.charaDiffuse)=rgb(3);
					(k ? light.stageSpecular : light.charaSpecular)=rgb(6);
					if (glm::length(directions[k])<1e-6f) directions[k]=rgb(10);
					if (!k && v[14]>v[13]) {
						light.toneCurveEnabled=v[15]>0;
						light.toneCurveAmbient=rgb(0);
						light.toneCurveDiffuse=rgb(3);
						light.toneCurveParam=vec4(v[13],1.f/(v[14]-v[13]),v[15],0);
					}
				} else if (k==Focus) light.focus=vec4(v[0],v[1],v[2],glm::clamp(v[3],0.f,1.f));
				else if (k==Bloom) {
					light.bloomGain=rgb(0);
					light.bloomSigma=vec3(glm::clamp(v[6],0.1f,20.f));
				} else if (k==Correction) {
					light.saturation=v[1];
					light.nprExposure*=v[2]*v[3];
					light.exposure*=v[2]*v[3];
					light.grade=vec4(rgb(4),v[7]);
				}
			}
			for (int i=0;i<2;++i) if (glm::length(directions[i])>1e-6f)
				(i ? light.stageLightDir : light.charaLightDir)=glm::normalize(directions[i]);
			if (selected[CharacterLight]>=0) light.toneCurveDir=light.charaLightDir;
			if (std::getenv("PV_TRACE_SCENE")) std::printf("[CUE] char=%d stage=%d dof=%d amount=%.2f bloom=%d cc=%d\n",
				selected[0],selected[1],selected[2],light.focus.w,selected[3],selected[4]);
		}

		std::string HandModel(int actor,int side,int index) const
		{
			auto it=handModels[side].find(index);
			if (it==handModels[side].end()) return {};
			const auto& base=it->second;
			const auto suffix=base.rfind("__divskn");
			auto set=itemSets.find(base.substr(0,base.find('_')));
			if (suffix!=std::string::npos && set!=itemSets.end() && set->second.cpu) {
				auto name=base.substr(0,suffix)+"_"+ToLower(pvMeta.performers[actor].chara)+base.substr(suffix);
				for (auto& obj:set->second.cpu->Objects) if (ToLower(obj.Name)==name) return name;
			}
			return base;
		}

		void LoadItems(int pvId)
		{
			if (itemEvents.empty()) return;
			std::unordered_map<std::string,std::string> handObjects[2];
			std::ifstream in(FindAsset("hand_item_data.txt"));
			std::unordered_map<std::string,std::string> table;
			std::string line;
			while (std::getline(in,line)) {
				if (!line.empty() && line.back()=='\r') line.pop_back();
				auto eq=line.find('=');
				if (eq!=std::string::npos) table[line.substr(0,eq)]=line.substr(eq+1);
			}
			for (auto& entry:table) {
				auto split=entry.first.find(".objname_");
				if (split==std::string::npos) continue;
				auto key=table.find(entry.first.substr(0,split)+".item_str");
				if (key!=table.end()) {
					const auto side=entry.first.substr(split+9);
					if (side=="left" || side=="right") handObjects[side=="right"][key->second]=ToLower(entry.second);
				}
			}
			for (auto& pair:handNames) for (int side=0;side<2;side++) {
				auto obj=handObjects[side].find(pair.second);
				if (obj!=handObjects[side].end()) handModels[side][pair.first]=obj->second;
			}
			auto loadSet=[&](const std::string& name) {
				auto set=name.substr(0,name.find('_'));
				if (set.empty() || itemSets.count(set) || set.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789")!=std::string::npos) return;
				auto path=FindAsset("objset/"+set+".farc");
				if (!path.empty()) LoadObjSetFromFArc(path,renderer,true,itemSets[set]);
			};
			for (auto& side:handModels) for (auto& pair:side) loadSet(pair.second);
			for (auto& pair:pvNames) loadSet(pair.second);
			char file[64]; std::snprintf(file,sizeof(file),"auth_3d/ITMPV%03d.farc",pvId);
			auto path=FindAsset(file);
			if (path.empty()) return;
			if (auto arc=IO::FArc::Open(PortableDsc::PathToUtf8(path))) for (auto& e:arc->GetEntries()) {
				int id=0,actor=0,index=1;
				const auto fileName=ToLower(e.Name);
				if (std::sscanf(fileName.c_str(),"itmpv%d_%dp_%d",&id,&actor,&index)<2 ||
					id!=pvId || actor<1 || actor>kMaxPerformers || index<0) continue;
				auto bytes=e.ReadArray();
				A3DCFile anim;
				if (!bytes || !anim.Parse(bytes.get(),e.OriginalSize)) continue;
				// DSC indices address animation tracks per performer. The track owns the mesh names.
				for (const auto& tree:anim.hierarchies) {
					loadSet(ToLower(tree.uid));
					for (const auto& inst:tree.instances) loadSet(ToLower(inst.uid));
				}
				for (const auto& obj:anim.objects) loadSet(ToLower(obj.uidName));
				itemAnims[actor-1][index]=std::move(anim);
			}
		}

		void DrawItems(int actor,double time,const mat4& root)
		{
			struct State { bool enabled=false, visible=true, attached=false; double start=0; };
			std::unordered_map<int,State> active;
			int hands[2]={-1,-1};
			for (auto& e:itemEvents) {
				if (e.actor!=actor || e.time>time+1e-5) continue;
				if (e.side==0 || e.side==1) { hands[e.side]=e.index; continue; }
				auto& state=active[e.index];
				if (e.side==-2) { state.attached=e.mode==1; continue; }
				if (e.mode==0 || e.mode==1) {state.enabled=e.mode==1;state.start=e.time;}
				if (e.visible>=0) state.visible=e.visible!=0;
			}
			auto draw=[&](const std::string& name,const A3DCFile::ItemHierarchy* tree,float frame,const mat4& parent) {
				auto it=itemSets.find(name.substr(0,name.find('_')));
				if (it==itemSets.end() || !it->second.gpu) return;
				auto& set=it->second;
				for (size_t i=0;i<set.cpu->Objects.size() && i<set.gpu->objects.size();i++) {
					auto& obj=set.cpu->Objects[i];
					if (ToLower(obj.Name)!=name) continue;
					std::vector<mat4> palette;
					if (!tree && frame<0) charaRigs[actor].ComputeSkinPalette(obj,palette);
					else if (tree && obj.Skeleton) {
						std::vector<mat4> world;
						std::unordered_map<std::string,size_t> indices;
						for (auto& node:tree->nodes) {
							if (world.empty() && !node.transform.SampleVisible(frame)) return;
							auto base=size_t(node.parent)<world.size() ? world[node.parent] : parent;
							indices[ToLower(node.name)]=world.size();
							world.push_back(base*node.transform.SampleMatrix(frame));
						}
						for (auto& bone:obj.Skeleton->Bones) {
							auto index=indices.find(ToLower(bone.Name));
							auto inv=bone.Transform;
							if (glm::length(vec3(inv[3]))<1e-4f && glm::length(vec3(glm::transpose(inv)[3]))>1e-4f) inv=glm::transpose(inv);
							palette.push_back(index==indices.end() ? parent : world[index->second]*inv);
						}
					}
					if (std::getenv("PV_TRACE_SCENE")) std::printf("[ITEM] %s bones=%zu frame=%.1f\n",name.c_str(),palette.size(),frame);
					renderer.DrawSingleObj(set.gpu->objects[i],palette.empty()?parent:mat4(1),true,palette.empty()?nullptr:&palette,nullptr);
				}
			};
			for (int side=0;side<2;side++) if (hands[side]>=0) draw(HandModel(actor,side,hands[side]),nullptr,-1,root);
			if (!itemAnims.count(actor)) return;
			for (auto& entry:active) {
				auto& state=entry.second;
				if (!state.visible || !state.enabled) continue;
				auto& tracks=itemAnims.at(actor);
				auto track=tracks.find(entry.first);
				if (track==tracks.end()) continue;
				const auto& anim=track->second;
				const float f=float((time-state.start)*anim.fps);
				const mat4 base=state.attached?root:mat4(1);
				for (const auto& tree:anim.hierarchies) {
					if (!tree.root.SampleVisible(f)) continue;
					const mat4 parent=base*tree.root.SampleMatrix(f);
					if (!tree.uid.empty()) draw(ToLower(tree.uid),&tree,f,parent);
					for (const auto& inst:tree.instances) if (inst.transform.SampleVisible(f))
						draw(ToLower(inst.uid),&tree,f,base*inst.transform.SampleMatrix(f)*tree.root.SampleMatrix(f));
				}
				for (size_t i=0;i<anim.objects.size();++i)
					if (!anim.objects[i].uidName.empty() && anim.SampleObjectWorldVisible(i,f))
						draw(ToLower(anim.objects[i].uidName),nullptr,f,base*anim.SampleObjectWorldMatrix(i,f));
			}
		}

		bool DrawPvAetLayer(const std::string& layerName, f32 elapsedFrames, bool clearTarget)
		{
			if (envDisableAet || layerName.empty() || !pvAetSet || !pvSprSet || !renderer2D || !aetRenderer || !glBackend2D)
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
						foundScene = sc; foundLayer = layer.get(); return true;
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
			if (!foundLayer || !foundScene) return false;

			f32 localFrame = foundLayer->StartFrame + elapsedFrames;
			if (localFrame >= foundLayer->EndFrame)
			{
				const auto lpStart = foundLayer->FindMarkerFrame("st_lp");
				const auto lpEnd = foundLayer->FindMarkerFrame("ed_lp");
				if (lpStart && lpEnd && *lpEnd > *lpStart + 0.5f)
					localFrame = *lpStart + std::fmod(localFrame - *lpStart, *lpEnd - *lpStart);
				else
					return false;
			}
			if (localFrame < foundLayer->StartFrame) return false;

			// AET object count is unknown up front, so track how many objects actually resolved
			// to a sprite. A layer that resolves nothing must not suppress the 3D backdrop/sky.
			bool anySpriteResolved = false;
			size_t spriteMisses = 0;
			aetRenderer->SetSprGetter([this,&anySpriteResolved,&spriteMisses](const Graphics::Aet::VideoSource& src) {
				const auto& set=*pvSprSet;
				auto best=src.SprSetCache==&set ? src.SprCache : nullptr;
				if (!best) {
					const auto name=ToLower(src.Name);
					for (const auto& sprite:set.Sprites) {
						auto suffix=ToLower(sprite.Name);
						if (suffix.empty() || suffix.size()>name.size() || (best && suffix.size()<=best->Name.size())) continue;
						if (name.compare(name.size()-suffix.size(),suffix.size(),suffix)==0) best=&sprite;
					}
					if (envTraceScene) std::printf("[SPR] %s -> %s\n",src.Name.c_str(),best ? best->Name.c_str() : "missing");
					src.SprSetCache=&set;
					src.SprCache=best;
				}
				if (!best || size_t(best->TextureIndex)>=set.TexSet.Textures.size()) { ++spriteMisses; return Render::TexSprView{nullptr,nullptr}; }
				anySpriteResolved = true;
				return Render::TexSprView{set.TexSet.Textures[best->TextureIndex].get(),best};
			});
			Render::Camera2D cam2D {};
			const vec2 sceneSz(
				foundScene->Resolution.x > 0 ? static_cast<f32>(foundScene->Resolution.x) : 1280.0f,
				foundScene->Resolution.y > 0 ? static_cast<f32>(foundScene->Resolution.y) : 720.0f);
			// Center 16:9 PV AET overlay and scale proportionally until all black bars are eliminated (matches 3D viewport!)
			cam2D.ProjectionSize = vec2(static_cast<f32>(width), static_cast<f32>(height));
			cam2D.Zoom = std::max(cam2D.ProjectionSize.x / sceneSz.x, cam2D.ProjectionSize.y / sceneSz.y);
			cam2D.Position = (sceneSz * cam2D.Zoom - cam2D.ProjectionSize) * 0.5f;
			auto rt2D = Render::Renderer2D::CreateRenderTarget();
			rt2D->Param.Clear = clearTarget;
			rt2D->Param.ClearColor = vec4(0.0f, 0.0f, 0.0f, 1.0f);
			glBackend2D->SetViewport(width, height);
			renderer2D->Begin(cam2D, *rt2D);
			aetRenderer->DrawLayer(*foundLayer, localFrame);
			aetRenderer->SetSprGetter({});
			if (envTraceScene) std::printf("[AET] %s frame=%.2f sprites=%d misses=%zu\n",layerName.c_str(),localFrame,anySpriteResolved ? 1 : 0,spriteMisses);
			renderer2D->End();
			// Only claim the frame when the layer really produced pixels. Otherwise the caller would
			// treat this as an authored 2D backdrop and skip the 3D background / fallback sky.
			return anySpriteResolved;
		}

		void RenderAtSongTime(double tSec, i32 vpW, i32 vpH)
		{
			if (!glInitialized || !loaded) return;
			static const bool kProf = (std::getenv("PV_PROFILE") != nullptr);
			using Clock = std::chrono::high_resolution_clock;
			auto ms = [](Clock::time_point a, Clock::time_point b) {
				return std::chrono::duration<double, std::milli>(b - a).count();
			};
			const auto c0 = Clock::now();
			{
				const auto nowWall = std::chrono::steady_clock::now();
				if (hasRenderWall)
				{
					const f32 dtSec = std::chrono::duration<f32>(nowWall - lastRenderWall).count();
					if (dtSec > 0.001f && dtSec < 1.0f)
					{
						const f32 instFps = 1.0f / dtSec;
						emaFps = (emaFps <= 0.0f) ? instFps : (emaFps * 0.90f + instFps * 0.10f);
					}
				}
				lastRenderWall = nowWall;
				hasRenderWall = true;
			}
			vpW = std::max(1, vpW);
			vpH = std::max(1, vpH);
			if (vpW != width || vpH != height)
			{
				width = vpW;
				height = vpH;
				renderer.Resize(width, height);
			}

			const double dscSec = std::max(0.0, dscMusicStartSec + tSec);
			renderer.SetCacheOutput(false);
			if (movieTexture) UpdateMovie(dscSec-(movieStart>=0 ? movieStart : dscMusicStartSec));
			const f32 camFrame = static_cast<f32>(std::max(0.0, dscSec - dscCameraStartSec) * 60.0);
			// Render camera at exact 16:9 matching the 16:9 3D FBO; EndFrame centers & cover-fills the screen!
			const f32 aspect = 16.0f / 9.0f;

			CameraState cam {};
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
					cam.verticalFovRad = sc.verticalFovRad;
				}
			}

			// Binary-search active field event count and only replay timeline when it changes!
			const i32 fieldEventCount = static_cast<i32>(
				std::upper_bound(dscFieldEvents.begin(), dscFieldEvents.end(), dscSec + 1e-4,
					[](double t, const PvFieldEvent& ev) { return t < ev.dscSec; }) - dscFieldEvents.begin());
			if (fieldEventCount != cachedFieldEventCount)
			{
				cachedFieldEventCount = fieldEventCount;
				cachedActiveFieldId = 1;
				cachedActiveFieldStartDsc = 0.0;
				cachedStageStart = 0.0;
				std::string lastStage = pvMeta.stageName;
				auto restart = [](int frame, bool active) {
					return frame >= 0 || frame == -4 || (!active && frame != -1 && frame != -5);
				};
				cachedCueStart.clear();
				cachedAnimStartSec.clear();
				cachedAnimStartFrame.clear();
				std::unordered_map<std::string, double> cueOrigins;
				std::unordered_set<std::string> prevActiveAnims;
				for (i32 ei = 0; ei < fieldEventCount; ++ei)
				{
					const auto& ev = dscFieldEvents[static_cast<size_t>(ei)];
					cachedActiveFieldId = ev.fieldId;
					cachedActiveFieldStartDsc = ev.dscSec;
					std::unordered_set<std::string> curActiveAnims;
					std::unordered_map<std::string, double> nextCue;
					auto schedule = [&](int slot, const std::string& name, int frame) {
						if (name.empty()) return;
						auto key = std::to_string(slot) + ToLower(name);
						if (!cueOrigins.count(key) || restart(frame, cachedCueStart.count(key) != 0))
							cueOrigins[key] = ev.dscSec - std::max(frame, 0) / 60.0;
						nextCue[key] = cueOrigins.at(key);
					};
					auto itF = pvMeta.fields.find(ev.fieldId);
					if (itF != pvMeta.fields.end())
					{
						const auto& stageName = itF->second.stage.empty() ? pvMeta.stageName : itF->second.stage;
						if (stageName != lastStage) { cachedStageStart = ev.dscSec; lastStage = stageName; }
						for (int slot = 0; slot < 3; slot++)
							for (const auto& cue : itF->second.layers[slot]) schedule(slot, cue.name, cue.frame);
						schedule(3, itF->second.light, itF->second.lightFrame);
						for (size_t i = 0; i < itF->second.auth3dList.size(); ++i)
						{
							const std::string an = ToLower(itF->second.auth3dList[i]);
							if (an.empty()) continue;
							curActiveAnims.insert(an);
							const int frame = i < itF->second.auth3dFrameList.size() ? itF->second.auth3dFrameList[i] : -3;
							if (!cachedAnimStartSec.count(an) || restart(frame, prevActiveAnims.count(an) != 0))
							{
								cachedAnimStartSec[an] = ev.dscSec;
								cachedAnimStartFrame[an] = float(std::max(0, frame));
							}
						}
					}
					cachedCueStart = std::move(nextCue);
					prevActiveAnims = std::move(curActiveAnims);
				}
			}
			const int activeFieldId = cachedActiveFieldId;
			const double activeFieldStartDsc = cachedActiveFieldStartDsc;
			const double stageStart = cachedStageStart;
			const auto& cueStart = cachedCueStart;
			const PvFieldDef* curField = nullptr;
			if (auto itF = pvMeta.fields.find(activeFieldId); itF != pvMeta.fields.end())
				curField = &itF->second;

			const f32 fieldElapsedFrames = static_cast<f32>(std::max(0.0, dscSec - activeFieldStartDsc) * 60.0);
			auto cueFrames=[&](int slot,const std::string& name,int frame) {
				auto it=cueStart.find(std::to_string(slot)+ToLower(name));
				return it==cueStart.end() ? fieldElapsedFrames+std::max(frame,0) : f32(std::max(0.0,dscSec-it->second)*60);
			};
			auto drawLayers=[&](int slot, bool allowClear = true) {
				bool drawn=false;
				if (curField) for (const auto& cue : curField->layers[slot])
					if (DrawPvAetLayer(cue.name,cueFrames(slot,cue.name,cue.frame),allowClear && slot==0 && !drawn)) drawn=true;
				return drawn;
			};

			const auto& wantedStage = (curField && !curField->stage.empty()) ? curField->stage : pvMeta.stageName;
			auto& activeTracks = scratchActiveTracks;
			activeTracks.clear();
			size_t loopTrackCount = 0;
			if (curField) {
				if (auto loops=stageLoops.find(ToLower(wantedStage));loops!=stageLoops.end()) {
					for (const auto& name:loops->second) {
						if (std::any_of(curField->auth3dList.begin(),curField->auth3dList.end(),
							[&](const auto& cue){return ToLower(cue)==name;})) continue;
						activeTracks.push_back(name);
					}
					loopTrackCount = activeTracks.size();
				}
				activeTracks.insert(activeTracks.end(),curField->auth3dList.begin(),curField->auth3dList.end());
			}
			auto resolveAnimTiming = [&](const std::string& name, bool isLoopTrack, double& outStartSec, f32& outStartFrame) {
				if (isLoopTrack) { outStartSec = stageStart; outStartFrame = 0.0f; return; }
				auto itS = cachedAnimStartSec.find(name);
				outStartSec = (itS != cachedAnimStartSec.end()) ? itS->second : activeFieldStartDsc;
				auto itF = cachedAnimStartFrame.find(name);
				outStartFrame = (itF != cachedAnimStartFrame.end()) ? itF->second : 0.0f;
			};
			if (wantedStage != lightStage) LoadLightingParam(currentPvId, wantedStage);
			// Replay sparse cut parameters since stage entry, including on seeks.
			if (cutField!=activeFieldId || cutStageStart!=stageStart || dscSec<cutTime || activeFieldStartDsc!=cutStart) {
				cutLighting=lighting;
				cutWind=wind;
				if (!cutFiles.empty()) {
					for (const auto& ev:dscFieldEvents) {
						if (ev.dscSec>dscSec+1e-4) break;
						if (ev.dscSec>=stageStart) ApplyCut(ev.fieldId);
					}
				}
				cutStart=activeFieldStartDsc;
				cutStageStart=stageStart;
				cutField=activeFieldId;
			}
			cutTime=dscSec;
			SceneLighting frameLight = cutLighting;
			frameLight.drawFallbackSky = !cachedHasStageGeometry;
			frameLight.frameTick = static_cast<i32>(std::floor(dscSec * 60.0 + 1e-7));
			frameLight.fieldId = activeFieldId;
			if (curField)
			{
				frameLight.nprType = curField->nprType;
				auto sampleFog=[&](const A3DCFile& ltAnim,float lf) {
					auto applyFog=[&](const auto& fog,float& density,float& start,float& end,vec3& color) {
						density=std::max(0.f,fog.density.Sample(lf,density));
						start=fog.start.Sample(lf,start);
						end=fog.end.Sample(lf,end);
						for (int k=0;k<3;++k) color[k]=fog.color[k].Sample(lf,color[k]);
					};
					applyFog(ltAnim.depthFog,frameLight.fogDensity,frameLight.fogStart,frameLight.fogEnd,frameLight.fogColor);
					applyFog(ltAnim.heightFog,frameLight.fogHeightDensity,frameLight.fogHeightStart,frameLight.fogHeightEnd,frameLight.fogHeightColor);
					const auto& bump=ltAnim.bumpFog;
					frameLight.bumpFogDensity=std::max(0.f,bump.density.Sample(lf,frameLight.bumpFogDensity));
					frameLight.bumpFogStart=bump.start.Sample(lf,frameLight.bumpFogStart);
					frameLight.bumpFogEnd=bump.end.Sample(lf,frameLight.bumpFogEnd);
				};
				for (size_t ti = 0; ti < activeTracks.size(); ++ti) {
					const auto name=ToLower(activeTracks[ti]);
					auto it=stageAnimByName.find(name);
					if (it==stageAnimByName.end() || name==ToLower(curField->light)) continue;
					const auto& anim=stageAnims[it->second];
					if (!anim.depthFog.HasData() && !anim.heightFog.HasData() && !anim.bumpFog.HasData()) continue;
					double st = activeFieldStartDsc; f32 sf = 0.0f;
					resolveAnimTiming(name, ti < loopTrackCount, st, sf);
					float t=sf+float(std::max(0.,dscSec-st)*anim.fps);
					if (anim.durationFrames>1.f) t=std::fmod(std::max(0.f,t),anim.durationFrames);
					sampleFog(anim,t);
				}
				if (!curField->light.empty())
				{
					auto itLt = stageAnimByName.find(ToLower(curField->light));
					if (itLt != stageAnimByName.end())
					{
						const auto& ltAnim = stageAnims[itLt->second];
						f32 lf = cueFrames(3,curField->light,curField->lightFrame);
						if (ltAnim.durationFrames > 1.0f) lf = std::min(lf, ltAnim.durationFrames);
						frameLight.ApplyLightControls(ltAnim, lf);
						sampleFog(ltAnim,lf);
						if (envTraceScene) std::printf("[LIGHT_ANIM] %s frame=%.2f lights=%zu\n",curField->light.c_str(),lf,ltAnim.lights.size());
						for (const auto& lt : ltAnim.lights)
						{
							const std::string ln = ToLower(lt.name);
							const bool isChar = (lt.id == 0 || ln == "char");
							const bool isStg = (lt.id == 1 || ln == "stage");
							if (!isChar && !isStg) continue;
							auto sampleColor = [&](const A3DCurve* rgb, vec3& value) {
								for (int k = 0; k < 3; ++k) value[k] = rgb[k].Sample(lf, value[k]);
							};
							sampleColor(lt.diffuse, isChar ? frameLight.charaDiffuse : frameLight.stageDiffuse);
							sampleColor(lt.ambient, isChar ? frameLight.charaAmbient : frameLight.stageAmbient);
							sampleColor(lt.specular, isChar ? frameLight.charaSpecular : frameLight.stageSpecular);
							if (lt.hasPos)
							{
								vec3 p=isChar ? frameLight.charaLightDir : frameLight.stageLightDir;
								for (int k=0;k<3;k++) p[k]=lt.pos[k].Sample(lf,p[k]);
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

			ApplyPresets(dscSec,frameLight);
			if (envTraceScene)
				std::printf("[CHAR_LIGHT] diff=%.2f %.2f %.2f amb=%.2f %.2f %.2f spec=%.2f tone=%d exp=%.2f npr=%d\n",
					frameLight.charaDiffuse.x,frameLight.charaDiffuse.y,frameLight.charaDiffuse.z,frameLight.charaAmbient.x,
					frameLight.charaAmbient.y,frameLight.charaAmbient.z,frameLight.charaSpecular.x,frameLight.toneMethod,frameLight.nprExposure,frameLight.nprType);
			if (envTraceScene) std::printf("[FOG_RANGE] field=%d %.3f %.3f rgb=%.3f %.3f %.3f\n",activeFieldId,frameLight.fogStart,frameLight.fogEnd,frameLight.fogColor.x,frameLight.fogColor.y,frameLight.fogColor.z);
			if (envDisableBloom) frameLight.bloomGain=vec3(0);
			if (envDisableRing) frameLight.fogRing={};
			if (envDisableFog) {
				frameLight.fogDensity=frameLight.fogHeightDensity=frameLight.bumpFogDensity=0;
				frameLight.fogRing={};
			}
			if (envDisableWeather) frameLight.rain=frameLight.snow={};
			bool drewMovieBack = false;
			if (movieSurfaceBack && currentMovieTex != 0)
			{
				renderer.DrawBackgroundTexture(currentMovieTex, true);
				drewMovieBack = true;
			}
			bool drewAetBack = drawLayers(0, !drewMovieBack);
			renderer.BeginFrame(cam, frameLight, drewAetBack || drewMovieBack);

			// 1. Stage (reuse pre-built maps from LoadPV instead of rebuilding every frame!)
			const auto& stageObjByName = cachedStageObjByName;
			const auto& stageSkins = cachedStageSkins;

			auto& animatedStageObjNames = scratchAnimatedStageObjNames;
			auto& animStageDraws = scratchAnimStageDraws;
			auto& objMatOverrides = scratchObjMatOverrides;
			animatedStageObjNames.clear();
			animStageDraws.clear();
			objMatOverrides.clear();

			auto sampleOverrides = [&](const A3DCFile& anim, const A3DAnimObject& ao, f32 af, ObjMaterialOverride& ov) {
				for (const auto& tt : ao.texTransforms)
					ov.uvByTexName[tt.name] = tt.SampleUvMatrix(af);
				for (const auto& tp : ao.texPats)
				{
					const auto curve = anim.namedCurves.find(tp.pat);
					if (curve == anim.namedCurves.end() || tp.name.size() <= 3) continue;
					const f32 offset = tp.patOffset.Sample(af);
					f32 frame = af + offset;
					if (offset != 0 && anim.durationFrames > 0 && frame >= anim.durationFrames)
						frame = std::fmod(frame, anim.durationFrames);
					const int index = static_cast<int>(std::round(curve->second.Sample(frame)));
					const std::string& base = tp.name;
					if (envTraceTextures) std::printf("[PAT] %s %s %d frame=%.1f\n",base.c_str(),tp.pat.c_str(),index,af);
					char suffix[16];
					std::snprintf(suffix, sizeof(suffix), "%03d", index);
					if (const u32 texture = renderer.FindGlTexByName(base.substr(0, base.size() - 3) + suffix))
						ov.texSwapByName[base] = texture;
				}
			};

			auto collectAnimDraws = [&](const A3DCFile& anim, f32 af) {
				if (anim.durationFrames > 1.0f)
				{
					if (af >= anim.durationFrames) af = std::fmod(af, anim.durationFrames);
					// DSC already selects the start of the cut. play_control.begin is
					// its location on the authoring timeline. Keys are clip-local.
					af = std::max(0.0f, af);
				}
				// Single and instanced stage rigs share an animated node hierarchy.
				for (const auto& tree:anim.hierarchies) {
					if (tree.nodes.empty()) continue;
					if (envTraceTextures) std::printf("[TREE] %s f=%.1f root=%d node=%d pos=%.2f %.2f %.2f\n",
						tree.uid.c_str(),af,tree.root.SampleVisible(af),tree.nodes.front().transform.SampleVisible(af),
						tree.nodes.front().transform.SampleTrans(af).x,tree.nodes.front().transform.SampleTrans(af).y,tree.nodes.front().transform.SampleTrans(af).z);
					if (!tree.root.SampleVisible(af)) continue;
					const mat4 root=tree.root.SampleMatrix(af);
					auto& nodes = scratchTreeNodes;
					auto& indices = scratchTreeIndices;
					nodes.clear();
					indices.clear();
					nodes.reserve(tree.nodes.size());
					for (const auto& n:tree.nodes) {
						const auto base=size_t(n.parent)<nodes.size() ? nodes[n.parent] : root;
						indices[n.name]=nodes.size();
						nodes.push_back(base*n.transform.SampleMatrix(af));
					}
					if (!tree.nodes.front().transform.SampleVisible(af)) continue;
					auto submit=[&](const std::string& key,const mat4& instance) {
						auto skin=stageSkins.find(key);
						auto obj=stageObjByName.find(key);
						if (skin==stageSkins.end() || obj==stageObjByName.end()) return;
						auto& palette = scratchTreePalette;
						palette.clear();
						palette.reserve(skin->second->Skeleton->Bones.size());
						size_t matched=0;
						for (const auto& bone:skin->second->Skeleton->Bones) {
							auto index=indices.find(bone.Name);
							if (index==indices.end()) {palette.push_back(root);continue;}
							palette.push_back(nodes[index->second]*bone.Transform);
							++matched;
						}
						if (!matched) return;
						animatedStageObjNames.insert(key);
						// Animated secondary actors can live in stage sets. Use the
						// material family to select character IBL and the skin pass.
						const auto& materials=obj->second->materials;
						const bool actor=key.rfind("itmpv",0)==0 || std::any_of(materials.begin(),materials.end(),
							[](const auto& m){return m.shaderMode==1 || m.shaderMode==2 || m.shaderMode==5;});
						renderer.DrawSingleObj(*obj->second,instance,actor,&palette,nullptr);
						if (envTraceScene) std::printf("[STAGE_SKIN] %s bones=%zu/%zu frame=%.2f\n",
							key.c_str(),matched,palette.size(),af);
					};
					if (!tree.uid.empty()) submit(tree.uid,mat4(1));
					for (const auto& inst:tree.instances) if (inst.transform.SampleVisible(af))
						submit(inst.uid,inst.transform.SampleMatrix(af));
				}
				for (size_t oi = 0; oi < anim.objects.size(); ++oi)
				{
					const auto& ao = anim.objects[oi];
					const bool hasMatAnim = !ao.texTransforms.empty() || !ao.texPats.empty();
					if (!ao.transform.valid && !hasMatAnim) continue;
					const std::string& rawKey = !ao.uidName.empty() ? ao.uidName : ao.name;
					std::string key = (rawKey.rfind("obj_", 0) == 0 && rawKey.size() > 4) ? rawKey.substr(4) : rawKey;
					if (hasMatAnim && !ao.transform.valid) sampleOverrides(anim, ao, af, objMatOverrides[key]);
					if (!ao.transform.valid) continue;
					animatedStageObjNames.insert(key);
					if (!anim.SampleObjectWorldVisible(oi, af)) continue;
					auto itObj = stageObjByName.find(key);
					std::string resolvedKey = key;
					if (itObj == stageObjByName.end() && !ao.name.empty())
					{
						std::string k2 = (ao.name.rfind("obj_", 0) == 0 && ao.name.size() > 4) ? ao.name.substr(4) : ao.name;
						itObj = stageObjByName.find(k2);
						if (itObj != stageObjByName.end()) resolvedKey = k2;
					}
					if (itObj != stageObjByName.end())
					{
						animatedStageObjNames.insert(resolvedKey);
						const GpuObj* shape=itObj->second;
						ObjMaterialOverride morph;
						auto curve=anim.namedCurves.find(ao.morph);
						if (!ao.morph.empty() && curve!=anim.namedCurves.end() && resolvedKey.size()>3) {
							float weight=curve->second.Sample(af+ao.morphOffset.Sample(af));
							if (weight>=0 && weight<=999) {
								auto shapeAt=[&](int index) -> const GpuObj* {
									char suffix[16]; std::snprintf(suffix,sizeof(suffix),"%03d",index);
									auto found=stageObjByName.find(resolvedKey.substr(0,resolvedKey.size()-3)+suffix);
									return found==stageObjByName.end()?nullptr:found->second;
								};
								const int start=int(weight);
								if (auto a=shapeAt(start)) {
									shape=a;
									morph.morphWeight=weight-start;
									if (morph.morphWeight>0.0001f) morph.morphTarget=shapeAt(start+1);
									if (envTraceTextures) std::printf("[MORPH] %s %.3f\n",resolvedKey.c_str(),weight);
								}
							}
						}
						if (envTraceTextures) std::printf("[STAGE_DRAW] %s frame=%.2f\n",resolvedKey.c_str(),af);
						animStageDraws.push_back({shape,anim.SampleObjectWorldMatrix(oi,af),resolvedKey,std::move(morph)});
                        if (hasMatAnim) sampleOverrides(anim, ao, af, animStageDraws.back().overrides);
					}
				}
			};
			if (curField && !activeTracks.empty())
			{
				for (size_t ti = 0; ti < activeTracks.size(); ++ti)
				{
					const std::string an = ToLower(activeTracks[ti]);
					auto itIdx = stageAnimByName.find(an);
					if (itIdx == stageAnimByName.end()) continue;
					double st = activeFieldStartDsc; f32 sf = 0.0f;
					resolveAnimTiming(an, ti < loopTrackCount, st, sf);
					const auto& anim = stageAnims[itIdx->second];
                    collectAnimDraws(anim, sf + static_cast<f32>(std::max(0.0, dscSec-st)*anim.fps));
				}
			}
			else if (!curField)
			{
				for (const auto& anim : stageAnims)
					collectAnimDraws(anim, camFrame);
			}

			if (envTraceScene)
                std::printf("[SCENE] field=%d stage=%s draws=%zu\n",activeFieldId,wantedStage.c_str(),animStageDraws.size());
            const std::string wantedStageLow = ToLower(wantedStage);
			const std::string wantedStageBase = StripStageSubSuffix(wantedStageLow);
			auto parts=stageParts.find(wantedStageLow);
			bool resolved=parts!=stageParts.end();
			if (resolved) for (auto& name:parts->second) if (!stageObjByName.count(name)) resolved=false;
			if (envTraceScene) std::printf("[STATIC] %s resolved=%d count=%zu\n",wantedStageLow.c_str(),resolved,resolved ? parts->second.size() : size_t(0));
			if (resolved) {
				for (auto& key:parts->second) {
					if (animatedStageObjNames.count(key)) continue;
					auto ov=objMatOverrides.find(key);
					renderer.DrawSingleObj(*stageObjByName.at(key),mat4(1),false,nullptr,
						ov!=objMatOverrides.end() && !ov->second.Empty() ? &ov->second : nullptr);
				}
			} else
			for (const auto& stg : stageSets)
			{
				if (!stg.gpu || stg.animationOnly) continue;
				if (!wantedStageLow.empty() && stg.cpu && !stg.gpu->objects.empty())
				{
					const std::string setLow = ToLower(stg.cpu->Name);
					const std::string setBase = StripStageSubSuffix(setLow);
					const bool isSubStage = (setBase != setLow);
					if (isSubStage && setLow != wantedStageLow && setLow != wantedStageLow + "hrc")
						continue;
					if (!isSubStage && !wantedStageBase.empty() && setLow != wantedStageLow &&
						setLow != wantedStageBase && setLow != wantedStageLow + "hrc" && setLow != wantedStageBase + "hrc")
						continue;
				}
				for (const auto& obj : stg.gpu->objects)
				{
					const std::string& ln = obj.lowerName;
					if (obj.isEffectObj || ln.find("hrc_")!=std::string::npos || animatedStageObjNames.count(ln)) continue;
					// Skip reflection/refraction/shadow-proxy stage meshes in the main pass (avoids Z-fighting walls!)
					auto endsWith = [&](const char* suf) {
						const size_t n = std::strlen(suf);
						return ln.size() >= n && ln.compare(ln.size() - n, n, suf) == 0;
					};
					if (endsWith("_reflect") || endsWith("_refract") || endsWith("_shadow")) continue;
					auto itOv = objMatOverrides.find(ln);
					renderer.DrawSingleObj(obj, mat4(1.0f), false, nullptr,
						(itOv != objMatOverrides.end() && !itOv->second.Empty()) ? &itOv->second : nullptr);
				}
			}
			for (const auto& ad : animStageDraws)
			{
				auto itOv = objMatOverrides.find(ad.key);
				if (!ad.overrides.Empty()) {
                    auto merged = ad.overrides;
                    if (itOv!=objMatOverrides.end()) {
                        merged.uvByTexName.insert(itOv->second.uvByTexName.begin(),itOv->second.uvByTexName.end());
                        merged.texSwapByName.insert(itOv->second.texSwapByName.begin(),itOv->second.texSwapByName.end());
                    }
                    renderer.DrawSingleObj(*ad.obj,ad.world,false,nullptr,&merged);
                    continue;
                }
                renderer.DrawSingleObj(*ad.obj, ad.world, false, nullptr,
					(itOv != objMatOverrides.end() && !itOv->second.Empty()) ? &itOv->second : nullptr);
			}

			const auto c1 = kProf ? Clock::now() : Clock::time_point{};
			// 2. Performers
			const int performerCount = std::clamp(pvMeta.performerCount, 1, kMaxPerformers);
			bool hasDispEvt[kMaxPerformers] = {};
			for (const auto& dv : dscMikuDispEvents)
				if (dv.charaId >= 0 && dv.charaId < kMaxPerformers) hasDispEvt[dv.charaId] = true;
			bool mikuVis[kMaxPerformers] = {};
			for (int ci = 0; ci < performerCount; ++ci)
				mikuVis[ci] = (ci == 0) ? true : !hasDispEvt[ci];
			for (const auto& dv : dscMikuDispEvents)
			{
				if (dv.dscSec > dscSec + 1e-4) break;
				if (dv.charaId >= 0 && dv.charaId < kMaxPerformers) mikuVis[dv.charaId] = dv.visible;
			}
			bool hiddenParts[kMaxPerformers] = {};
			for (const auto& dv : dscPartsDispEvents)
			{
				if (dv.dscSec > dscSec + 1e-4) break;
				if (dv.charaId >= 0 && dv.charaId < kMaxPerformers) hiddenParts[dv.charaId] = !dv.visible;
			}
			for (int i = 0; i < kMaxPerformers; ++i) mikuVis[i] &= !hiddenParts[i];
			f32 mouthOpen[kMaxPerformers] = {}, mouthWide[kMaxPerformers] = {};
			for (int ci = 0; ci < performerCount; ++ci)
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
			const f32 blinkCycle = std::fmod(static_cast<f32>(std::max(0.0, tSec)), 3.6f);
			const f32 blinkAmt = (blinkCycle > 3.46f) ? std::sin((blinkCycle - 3.46f) / 0.14f * 3.14159265f) : 0.0f;

			char setName[32];
			std::snprintf(setName, sizeof(setName), "PV%03d", currentPvId);
			const auto set = motDb.motionSlots.find(setName);
			for (int ci = 0; ci < performerCount; ++ci)
			{
				if (!mikuVis[ci] || charaSets[ci].empty()) { lastPhysicsTick[ci] = -1; continue; }
				const MotClip* clip = (static_cast<size_t>(ci) < charaMotions.size()) ? &charaMotions[ci]
					: (charaMotions.empty() ? nullptr : &charaMotions[0]);
				const MotClip* faceClip = charaFaceMotions[ci].empty() ? nullptr : &charaFaceMotions[ci][0];
				int headObject = 0;
				mat4 performerRoot(1);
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
					if (name != pvMeta.motionNames[ci].end())
					{
						bool resolved = false;
						if (set != motDb.motionSlots.end())
						{
							const auto slot = set->second.find(name->second);
							if (slot != set->second.end() && slot->second < charaMotions.size())
							{
								clip = &charaMotions[slot->second];
								if (slot->second < charaFaceMotions[ci].size())
									faceClip = &charaFaceMotions[ci][slot->second];
								resolved = true;
							}
						}
						if (!resolved && !cmnMotions.empty())
						{
							if (auto cmnSet = motDb.motionSlots.find("CMN"); cmnSet != motDb.motionSlots.end())
							{
								const auto slot = cmnSet->second.find(name->second);
								if (slot != cmnSet->second.end() && slot->second < cmnMotions.size())
									clip = &cmnMotions[slot->second];
							}
						}
					}
					vec3 pos(0.0f); f32 yaw = 0.0f;
					for (const auto& mv : dscMikuMoveEvents) if (mv.charaId == ci && mv.dscSec <= time + 1e-5) pos = mv.pos;
					for (const auto& rv : dscMikuRotEvents) if (rv.charaId == ci && rv.dscSec <= time + 1e-5) yaw = rv.rotYRad;
					const mat4 root = glm::rotate(glm::translate(mat4(1.0f), pos), yaw, vec3(0, 1, 0));
					performerRoot=root;
					const float exprFrame = static_cast<float>(time * 60.0);
					const ExpressionBank::Performer* track = nullptr;
					if (name!=pvMeta.motionNames[ci].end()) {
						auto it=expressions.motionFaces.find(name->second);
						if (it!=expressions.motionFaces.end()) {
							track=&it->second;
							if (envTraceScene && advance)
								std::printf("[FACE_MOTION] actor=%d %s frame=%.2f\n",ci,it->first.c_str(),frame);
						}
					}
					headObject = expressions.HeadObject(ci, exprFrame,track,float(frame));
					vec2 hands(1.0f);
					for (const auto& cue : handCues) if (cue.actor == ci && cue.at <= time + 1e-5) hands[cue.side] = cue.scale;
					const auto windForce=cutWind.Sample(time);
					charaRigs[ci].SetWind(windForce);
					if (advance && cutWind.scale!=0 && ci==0 && envTraceScene)
						std::printf("[WIND] %s %.6f %.6f %.6f\n",lightStage.c_str(),windForce.x,windForce.y,windForce.z);
					charaRigs[ci].Evaluate(clip, static_cast<f32>(frame), advance ? 1.0f / 60.0f : 0.0f,
						root, mouthOpen[ci], mouthWide[ci], blinkAmt, expressions.Sample(ci, exprFrame,track,float(frame)), hands, faceClip);
				};
				const auto tick = static_cast<long long>(std::floor(dscSec * 60.0 + 1e-7));
				auto& last = lastPhysicsTick[ci];
				if (last < 0 || tick < last || tick - last > 8)
				{
					charaRigs[ci].ResetPhysics();
					last = tick - 1;
				}
#ifndef _WIN32
				// Prevent CPU physics death-spiral on mobile when frame drops below 60fps:
				// cap catch-up to 1 step per frame instead of evaluating up to 8 full cloth/hair steps!
				if (tick - last > 2)
					last = tick - 1;
#endif
				const bool stepped = last < tick;
				while (last + 1 < tick) samplePose(++last / 60.0, true);
				if (last < tick) { ++last; samplePose(dscSec, true); }
				else if (!stepped) samplePose(dscSec, false);
				if (envTraceScene && !itemEvents.empty()) {
                    auto pose=expressions.Sample(ci,float(dscSec*60));
                    std::printf("[GRIP] actor=%d left=%d right=%d\n",ci,!!pose.hands[0].current.clip,!!pose.hands[1].current.clip);
                }
                if (envValidateRig && stepped)
                    std::printf("[RIG] %d %lld %s\n",ci,tick,charaRigs[ci].ValidatePhysics() ? "OK" : "FAIL");
                renderer.IncludeShadowCenter(charaRigs[ci].ShadowCenter());
				renderer.IncludeExposureHead(charaRigs[ci].ExposureHead());
				DrawItems(ci,dscSec,performerRoot);

				const std::string part = "_atam_head_0" + std::to_string(headObject) + "_";
				const LoadedObjPair* special=nullptr;
				if (headObject) for (const auto& pack:charaSets[ci]) if (pack.expressionPack)
					for (const auto& obj:pack.gpu->objects)
						if (obj.lowerName.find(part+"sp__")!=std::string::npos) special=&pack;
				for (const auto& ch : charaSets[ci])
				{
					if (ch.animationOnly || (ch.expressionPack && special!=&ch)) continue;
					const std::string lowName = ToLower(ch.cpu->Name);
					const bool isHeadFacePack = (lowName.size() >= 6 && lowName.compare(lowName.size() - 6, 6, "itm000") == 0 && ch.cpu->Objects.size() > 1);
					if (isHeadFacePack || ch.expressionPack)
					{
						if (special && special!=&ch) continue;
						size_t selected = 0;
						for (size_t oi = 0; oi < ch.gpu->objects.size(); ++oi)
							if (ch.gpu->objects[oi].lowerName.find(part) != std::string::npos) selected = oi;
						if (selected < ch.gpu->objects.size() && selected < ch.cpu->Objects.size())
						{
							if (scratchPalettes.empty()) scratchPalettes.resize(1);
							charaRigs[ci].ComputeSkinPalette(ch.cpu->Objects[selected], scratchPalettes[0]);
							if (!scratchPalettes[0].empty())
								scratchPalettes[0].push_back(charaRigs[ci].GetBoneDelta("kl_kosi_etc_wj"));
							if (envTraceScene)
								std::printf("[HEAD] actor=%d %s\n",ci,ch.gpu->objects[selected].name.c_str());
							renderer.DrawSingleObj(ch.gpu->objects[selected], mat4(1.0f), true,
								&scratchPalettes[0], charaTexSwapOverride[ci].Empty() ? nullptr : &charaTexSwapOverride[ci]);
						}
					}
					else
					{
						scratchPalettes.resize(ch.cpu->Objects.size());
						const mat4 waistDelta = charaRigs[ci].GetBoneDelta("kl_kosi_etc_wj");
						for (size_t oi = 0; oi < ch.cpu->Objects.size(); ++oi)
						{
							charaRigs[ci].ComputeSkinPalette(ch.cpu->Objects[oi], scratchPalettes[oi]);
							if (!scratchPalettes[oi].empty()) scratchPalettes[oi].push_back(waistDelta);
						}
						renderer.DrawObjSet(*ch.gpu, mat4(1.0f), true, nullptr, nullptr, &scratchPalettes);
					}
				}
			}

			const auto c2 = kProf ? Clock::now() : Clock::time_point{};
			renderer.EndFrame();
			const auto c3 = kProf ? Clock::now() : Clock::time_point{};
			if (kProf)
				std::printf("[PROF_CPU] stageSubmit=%.2fms rig+physics+chrSubmit=%.2fms endFrame=%.2fms TOTAL=%.2fms\n",
					ms(c0, c1), ms(c1, c2), ms(c2, c3), ms(c0, c3));

			// 3. 2D PV AET Front Overlay
			drawLayers(1);
			drawLayers(2);

			// 4. DSC SCENE_FADE transition overlay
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

			// Restore clean 2D-friendly GL state for gameplay notes/HUD drawn right after us!
			glDisable(GL_DEPTH_TEST);
			glDepthMask(GL_TRUE);
			glDisable(GL_CULL_FACE);
			glDisable(GL_BLEND);
			glViewport(0, 0, width, height);
			const f32 frameMs = static_cast<f32>(ms(c0, Clock::now()));
			emaRenderMs = (emaRenderMs <= 0.0f) ? frameMs : (emaRenderMs * 0.90f + frameMs * 0.10f);
		}
	};

	Diva3DPvPlayer::Diva3DPvPlayer() : impl(std::make_unique<Impl>()) {}
	Diva3DPvPlayer::~Diva3DPvPlayer() { DestroyGL(); }

	bool Diva3DPvPlayer::InitGL(i32 width, i32 height,
		std::shared_ptr<Comfy::PortableDsc::IRender2DBackend> shared2DBackend,
		Comfy::Render::Renderer2D* sharedRenderer2D)
	{
		impl->width = std::max(1, width);
		impl->height = std::max(1, height);
		impl->envTraceScene = (std::getenv("PV_TRACE_SCENE") != nullptr);
		impl->envTraceTextures = (std::getenv("PV_TRACE_TEXTURES") != nullptr);
		impl->envDisableAet = (std::getenv("PV_DISABLE_AET") != nullptr);
		impl->envDisableBloom = (std::getenv("PV_DISABLE_BLOOM") != nullptr);
		impl->envDisableRing = (std::getenv("PV_DISABLE_RING") != nullptr);
		impl->envDisableFog = (std::getenv("PV_DISABLE_FOG") != nullptr);
		impl->envDisableWeather = (std::getenv("PV_DISABLE_WEATHER") != nullptr);
		impl->envValidateRig = (std::getenv("PV_VALIDATE_RIG") != nullptr);
		impl->glBackend2D = std::move(shared2DBackend);
		impl->renderer2D = sharedRenderer2D;
		if (impl->renderer2D)
			impl->aetRenderer = std::make_unique<Comfy::Render::AetRenderer>(*impl->renderer2D);
		if (!impl->renderer.InitGL(impl->width, impl->height))
		{
			impl->lastError = impl->renderer.LastError().empty() ? "InitGL failed" : impl->renderer.LastError();
			return false;
		}
		impl->lastError.clear();
		impl->glInitialized = true;
		impl->DiscoverBaseRomRoots({});
		return true;
	}

	void Diva3DPvPlayer::DestroyGL()
	{
		if (!impl) return;
		impl->UnloadPV();
		if (impl->glInitialized)
		{
			impl->renderer.DestroyGL();
			impl->glInitialized = false;
		}
		impl->aetRenderer.reset();
		impl->glBackend2D.reset();
		impl->renderer2D = nullptr;
	}

	void Diva3DPvPlayer::Resize(i32 width, i32 height)
	{
		if (!impl || !impl->glInitialized) return;
		impl->width = std::max(1, width);
		impl->height = std::max(1, height);
		impl->renderer.Resize(impl->width, impl->height);
	}

    void Diva3DPvPlayer::SetShaderCacheDirectory(const std::string& directory)
    {
        if (impl) impl->renderer.SetShaderCacheDirectory(directory);
    }

    void Diva3DPvPlayer::SetTextureCacheDirectory(const std::string& directory)
    {
        if (impl) impl->renderer.SetTextureCacheDirectory(directory);
    }

    int Diva3DPvPlayer::PrecompileShaders(const std::function<void(int done, int total)>& progress)
    {
        return impl ? impl->renderer.PrecompileCoreShaders(progress) : 0;
    }

    void Diva3DPvPlayer::SetQuality(i32 quality, i32 renderHeight)
    {
        if (impl) impl->renderer.SetQuality(quality, renderHeight);
    }

    void Diva3DPvPlayer::SetTextureQuality(i32 texQuality)
    {
        if (impl) impl->renderer.SetTextureQuality(texQuality);
    }

	void Diva3DPvPlayer::SetRomRoots(const std::vector<std::string>& extraRoots)
	{
		if (!impl) return;
		impl->DiscoverBaseRomRoots(extraRoots);
	}

	void Diva3DPvPlayer::SetModuleOverrides(const std::vector<ModuleOverride>& overrides)
	{
		if (impl) impl->moduleOverrides = overrides;
	}

	std::vector<ModuleEntry> Diva3DPvPlayer::LoadModuleCatalog(const std::vector<std::string>& romRoots)
	{
		std::vector<fs::path> roots;
		for (const auto& r : romRoots)
			if (!r.empty()) Impl::AddGameLayout(roots, PortableDsc::PathFromUtf8(r));
#ifdef _WIN32
		Impl::AddRomRootUnique(roots, Impl::AftRom());
#endif
		auto mapChara = [](const std::string& raw) -> std::string {
			std::string u;
			u.reserve(raw.size());
			for (char c : raw) u.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
			if (u == "MIKU" || u == "MIK") return "MIK";
			if (u == "RIN") return "RIN";
			if (u == "LEN") return "LEN";
			if (u == "LUKA" || u == "LUK") return "LUK";
			if (u == "KAITO" || u == "KAI") return "KAI";
			if (u == "MEIKO" || u == "MEI") return "MEI";
			if (u == "SAKINE" || u == "SAK") return "SAK";
			if (u == "HAKU" || u == "HAK") return "HAK";
			if (u == "NERU" || u == "NER") return "NER";
			if (u == "TETO" || u == "TET") return "TET";
			return u.size() >= 3 ? u.substr(0, 3) : u;
		};

		std::unordered_map<i32, ModuleEntry> byId;
		auto parseModuleTable = [&](const char* data, size_t size) {
			struct RawMod { i32 id = -1; i32 cosId = 1; i32 sortIndex = 0; std::string chara; std::string name; };
			std::unordered_map<i32, RawMod> raw;
			std::istringstream in(std::string(data, size));
			std::string line;
			while (std::getline(in, line))
			{
				if (!line.empty() && line.back() == '\r') line.pop_back();
				if (line.empty() || line[0] == '#') continue;
				if (line.rfind("module.", 0) != 0) continue;
				const auto dot = line.find('.', 7);
				const auto eq = line.find('=');
				if (dot == std::string::npos || eq == std::string::npos || eq < dot) continue;
				const i32 idx = std::atoi(line.substr(7, dot - 7).c_str());
				const std::string key = line.substr(dot + 1, eq - dot - 1);
				const std::string val = line.substr(eq + 1);
				auto& m = raw[idx];
				if (key == "id") m.id = std::atoi(val.c_str());
				else if (key == "chara") m.chara = mapChara(val);
				else if (key == "name" && !val.empty()) m.name = val;
				else if (key == "sort_index") m.sortIndex = std::atoi(val.c_str());
				else if (key == "cos")
				{
					const auto us = val.rfind('_');
					m.cosId = std::max(1, std::atoi((us != std::string::npos ? val.substr(us + 1) : val).c_str()));
				}
			}
			for (auto& kv : raw)
			{
				const auto& r = kv.second;
				if (r.id < 0 || r.chara.empty()) continue;
				auto& dst = byId[r.id];
				dst.id = r.id;
				if (!r.chara.empty()) dst.chara = r.chara;
				if (r.cosId > 0) dst.cosId = r.cosId;
				if (r.sortIndex > 0) dst.sortIndex = r.sortIndex;
				if (!r.name.empty()) dst.name = r.name;
			}
		};

		for (auto it = roots.rbegin(); it != roots.rend(); ++it)
		{
			for (const char* fn : { "gm_module_tbl.farc", "mdata_gm_module_tbl.farc", "mod_gm_module_tbl.farc", "gm_module_tbl_en.farc" })
			{
				const fs::path p = Impl::ResolveCaseInsensitivePath(*it, fn);
				if (p.empty()) continue;
				if (auto farc = IO::FArc::Open(PortableDsc::PathToUtf8(p)))
				{
					for (const auto& e : farc->GetEntries())
					{
						if (e.OriginalSize == 0 || e.OriginalSize > 8 * 1024 * 1024) continue;
						auto buf = e.ReadArray();
						if (buf) parseModuleTable(reinterpret_cast<const char*>(buf.get()), e.OriginalSize);
					}
				}
			}
		}

		if (byId.empty())
		{
			const std::pair<const char*, const char*> defaults[] = {
				{ "MIK", "Hatsune Miku" }, { "RIN", "Kagamine Rin" }, { "LEN", "Kagamine Len" },
				{ "LUK", "Megurine Luka" }, { "KAI", "KAITO" }, { "MEI", "MEIKO" },
				{ "SAK", "Sakine Meiko" }, { "HAK", "Yowane Haku" }, { "NER", "Akita Neru" }, { "TET", "Kasane Teto" }
			};
			for (i32 i = 0; i < 10; ++i)
				byId[i] = { i, 1, i + 1, defaults[i].first, defaults[i].second };
		}

		auto charaRank = [](const std::string& ch) -> int {
			if (ch == "MIK") return 0;
			if (ch == "RIN") return 1;
			if (ch == "LEN") return 2;
			if (ch == "LUK") return 3;
			if (ch == "KAI") return 4;
			if (ch == "MEI") return 5;
			if (ch == "SAK") return 6;
			if (ch == "HAK") return 7;
			if (ch == "NER") return 8;
			if (ch == "TET") return 9;
			return 10;
		};
		std::vector<ModuleEntry> out;
		out.reserve(byId.size());
		for (auto& kv : byId)
		{
			if (kv.second.name.empty())
				kv.second.name = kv.second.chara + " COS_" + std::to_string(kv.second.cosId);
			out.push_back(std::move(kv.second));
		}
		std::sort(out.begin(), out.end(), [&](const ModuleEntry& a, const ModuleEntry& b) {
			const int ra = charaRank(a.chara), rb = charaRank(b.chara);
			if (ra != rb) return ra < rb;
			if (a.sortIndex != b.sortIndex) return a.sortIndex < b.sortIndex;
			return a.id < b.id;
		});
		return out;
	}

	bool Diva3DPvPlayer::Has3DPv(int pvId, const std::string& perSongRomRoot, bool ownRootOnly) const
	{
		if (!impl || pvId < 0) return false;
		char camRel[64];
		std::snprintf(camRel, sizeof(camRel), "auth_3d/CAMPV%03d.farc", pvId);
		if (ownRootOnly)
		{
			if (perSongRomRoot.empty()) return false;
			std::vector<fs::path> ownRoots;
			const fs::path p = PortableDsc::PathFromUtf8(perSongRomRoot);
			Impl::AddRomRootUnique(ownRoots, p);
			const fs::path romSub = Impl::ResolveCaseInsensitivePath(p, "rom");
			if (!romSub.empty()) Impl::AddRomRootUnique(ownRoots, romSub);
			return !Impl::FindAssetInRoots(ownRoots, camRel).empty();
		}
		const auto roots = impl->BuildRootsForSong(perSongRomRoot);
		return !Impl::FindAssetInRoots(roots, camRel).empty();
	}

	bool Diva3DPvPlayer::LoadPV(int pvId, const std::string& perSongRomRoot, const std::string& chartPathOverride)
	{
		return impl && impl->LoadPV(pvId, perSongRomRoot, chartPathOverride);
	}

	void Diva3DPvPlayer::UnloadPV()
	{
		if (impl) impl->UnloadPV();
	}

	bool Diva3DPvPlayer::IsInitialized() const { return impl && impl->glInitialized; }
	bool Diva3DPvPlayer::IsLoaded() const { return impl && impl->loaded; }
	int Diva3DPvPlayer::LoadedPvId() const { return impl ? impl->currentPvId : -1; }
	const std::string& Diva3DPvPlayer::LastError() const
	{
		static const std::string kEmpty;
		return impl ? impl->lastError : kEmpty;
	}
	const std::string& Diva3DPvPlayer::MovieDiag() const
	{
		static const std::string kEmpty;
		return impl ? impl->movieDiag : kEmpty;
	}
	f32 Diva3DPvPlayer::AverageFrameMs() const { return impl ? impl->emaRenderMs : 0.0f; }
	f32 Diva3DPvPlayer::AverageFps() const { return impl ? impl->emaFps : 0.0f; }
	i32 Diva3DPvPlayer::LastDrawCount() const { return impl ? impl->renderer.LastDrawCount() : 0; }
	i32 Diva3DPvPlayer::ProcessMemoryMB() { return Diva3DRenderer::GetProcessMemoryMB(); }

	void Diva3DPvPlayer::RenderAtSongTime(double songTimeSec, i32 viewportW, i32 viewportH)
	{
		if (impl) impl->RenderAtSongTime(songTimeSec, viewportW, viewportH);
	}

	void Diva3DPvPlayer::ResetPhysics()
	{
		if (!impl) return;
		for (int ci = 0; ci < kMaxPerformers; ++ci)
		{
			impl->lastPhysicsTick[ci] = -1;
			impl->charaRigs[ci].ResetPhysics();
		}
	}
}
