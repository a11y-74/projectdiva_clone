#pragma once
#include "ButtonAudio.h"
#include "Database/Game/GmBtnSfxDB.h"
#include "Database/SfxDB.h"
#include <array>
#include <string>
#include <vector>

namespace Comfy::PortableDsc
{
	struct ButtonSfxIDs
	{
		u32 buttonID = 0;
		u32 slideID = 0;
		u32 chainSlideID = 0;
		u32 sliderTouchID = 0;
	};

	struct DevRomSfxBank
	{
		std::array<Database::GmBtnSfxDB, EnumCount<Database::GmBtnSfxType>()> btnSfxDBs;
		std::vector<std::string> buttonNames;
		std::vector<std::string> slideNames;
		std::vector<std::array<std::string, 4>> chainSlideNames;
		std::vector<std::array<std::string, 32>> sliderTouchNames;
		size_t loadedArchiveCount = 0;
		size_t decodedSfxCount = 0;

		bool LoadFromDevRom(ButtonAudio& outAudio, const ButtonSfxIDs& ids = {});
		bool ApplyIDs(ButtonAudio& outAudio, const ButtonSfxIDs& ids) const;
	};
}
