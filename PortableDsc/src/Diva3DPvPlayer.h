#pragma once
#include "Types.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace Comfy::Render { class Renderer2D; }
namespace Comfy::PortableDsc { class IRender2DBackend; }

namespace Comfy::Diva3D
{
	struct ModuleEntry
	{
		i32 id = 0;
		i32 cosId = 1;
		i32 sortIndex = 0;
		std::string chara; // 3-letter code: MIK, RIN, LEN, LUK, KAI, MEI, SAK, HAK, NER, TET
		std::string name;
	};

	struct ModuleOverride
	{
		std::string chara; // empty = use PV default
		i32 cosId = -1;    // <= 0 = use PV default
		i32 moduleId = -1; // gm_module_tbl ID for spr_sel_mdNNNcmn portrait
		std::string name;
	};

	class Diva3DPvPlayer
	{
	public:
		Diva3DPvPlayer();
		~Diva3DPvPlayer();
		Diva3DPvPlayer(const Diva3DPvPlayer&) = delete;
		Diva3DPvPlayer& operator=(const Diva3DPvPlayer&) = delete;

		bool InitGL(i32 width, i32 height,
			std::shared_ptr<Comfy::PortableDsc::IRender2DBackend> shared2DBackend = nullptr,
			Comfy::Render::Renderer2D* sharedRenderer2D = nullptr);
		void DestroyGL();
		void Resize(i32 width, i32 height);

		void SetShaderCacheDirectory(const std::string& directory);
		void SetTextureCacheDirectory(const std::string& directory);
		int PrecompileShaders(const std::function<void(int done, int total)>& progress = nullptr);
		void SetAntiAliasing(i32 mode);
        void SetQuality(i32 quality, i32 renderHeight = -1);
		void SetMegaMix(bool enabled);
		void SetTextureQuality(i32 texQuality);
        void SetRomRoots(const std::vector<std::string>& extraRoots);
		void SetModuleOverrides(const std::vector<ModuleOverride>& overrides);
		static std::vector<ModuleEntry> LoadModuleCatalog(const std::vector<std::string>& romRoots);

		// Returns true if a decrypted 3D PV (auth_3d/CAMPV<pvId>.farc) is available.
		// When ownRootOnly is true (for 3rd-party mods that reuse official PV IDs),
		// only checks inside perSongRomRoot so a video mod never accidentally triggers an official 3D PV.
		bool Has3DPv(int pvId, const std::string& perSongRomRoot = {}, bool ownRootOnly = false, bool allowEditCameraFallback = true) const;

		// Loads 3D stage, character module, animations, expressions, lighting, IBL, and 2D AET PV overlays.
		bool LoadPV(int pvId, const std::string& perSongRomRoot = {}, const std::string& chartPathOverride = {});
		void UnloadPV();

		bool IsInitialized() const;
		bool IsLoaded() const;
		int LoadedPvId() const;
		const std::string& LastError() const;
		const std::string& MovieDiag() const;
		f32 AverageFrameMs() const;
		f32 AverageFps() const;
		i32 LastDrawCount() const;
		static i32 ProcessMemoryMB();

		// Render one 3D PV frame synchronized to song audio seconds (0.0 = MUSIC_PLAY).
		void RenderAtSongTime(double songTimeSec, i32 viewportW, i32 viewportH);
		void ResetPhysics();

	private:
		struct Impl;
		std::unique_ptr<Impl> impl;
	};
}
