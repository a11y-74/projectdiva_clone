#pragma once
#include "Types.h"
#include <memory>
#include <string>
#include <vector>

namespace Comfy::Render { class Renderer2D; }
namespace Comfy::PortableDsc { class IRender2DBackend; }

namespace Comfy::Diva3D
{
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
        void SetRomRoots(const std::vector<std::string>& extraRoots);

		// Returns true if a decrypted 3D PV (auth_3d/CAMPV<pvId>.farc) is available.
		// When ownRootOnly is true (for 3rd-party mods that reuse official PV IDs),
		// only checks inside perSongRomRoot so a video mod never accidentally triggers an official 3D PV.
		bool Has3DPv(int pvId, const std::string& perSongRomRoot = {}, bool ownRootOnly = false) const;

		// Loads 3D stage, character module, animations, expressions, lighting, IBL, and 2D AET PV overlays.
		bool LoadPV(int pvId, const std::string& perSongRomRoot = {}, const std::string& chartPathOverride = {});
		void UnloadPV();

		bool IsInitialized() const;
		bool IsLoaded() const;
		int LoadedPvId() const;

		// Render one 3D PV frame synchronized to song audio seconds (0.0 = MUSIC_PLAY).
		void RenderAtSongTime(double songTimeSec, i32 viewportW, i32 viewportH);
		void ResetPhysics();

	private:
		struct Impl;
		std::unique_ptr<Impl> impl;
	};
}
