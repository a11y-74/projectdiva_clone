#include "PortableSfxEngine.h"
#include "Audio/Decoder/Detail/Decoders.h"
#include "IO/Archive/FArc.h"
#include "IO/File.h"
#include <algorithm>

namespace Comfy::PortableDsc
{
	namespace
	{
		const Database::GmBtnSfxEntry* TryFindByID(const Database::GmBtnSfxDB& db, u32 id)
		{
			if (InBounds(id, db.Entries) && db.Entries[id].ID == id)
				return &db.Entries[id];
			return FindIfOrNull(db.Entries, [id](const auto& e) { return e.ID == id; });
		}

		u32 FindIDCount(const Database::GmBtnSfxDB& db)
		{
			if (db.Entries.empty())
				return 0;
			const auto it = std::max_element(db.Entries.begin(), db.Entries.end(),
				[](const auto& a, const auto& b) { return a.ID < b.ID; });
			return it->ID + 1;
		}
	}

	bool DevRomSfxBank::LoadFromDevRom(ButtonAudio& outAudio, const ButtonSfxIDs& ids)
	{
		loadedArchiveCount = 0;
		decodedSfxCount = 0;

		static constexpr std::array<const char*, 6> sfxArchivePaths =
		{
			"dev_rom/sound/button.farc",
			"dev_rom/sound/slide_se.farc",
			"dev_rom/sound/slide_long.farc",
			"dev_rom/sound/slide_windchime.farc",
			"dev_rom/sound/slide_laser.farc",
			"dev_rom/sound/se_ft.farc",
		};

		Audio::HevagDecoder hevag;
		for (const char* path : sfxArchivePaths)
		{
			auto farc = IO::FArc::Open(path);
			if (!farc)
				continue;
			const auto* propEntry = farc->FindFile("property.txt");
			if (!propEntry)
				continue;
			auto propBytes = propEntry->ReadArray();
			Database::SfxDB sfxDB;
			sfxDB.Parse(propBytes.get(), propEntry->OriginalSize);

			std::vector<u8> vagBuffer;
			for (const auto& entry : sfxDB.Entries)
			{
				const auto* vagEntry = farc->FindFile(entry.FileName);
				if (!vagEntry)
					continue;
				vagBuffer.resize(vagEntry->OriginalSize);
				vagEntry->ReadIntoBuffer(vagBuffer.data());
				Audio::DecoderOutputData decoded {};
				if (hevag.DecodeParseAudio(vagBuffer.data(), vagBuffer.size(), decoded) == Audio::DecoderResult::Success &&
					decoded.SampleData != nullptr && decoded.SampleCount > 0)
				{
					PcmSound pcm;
					pcm.rate = decoded.SampleRate;
					pcm.channels = decoded.ChannelCount;
					pcm.baseVolume = entry.Volume;
					pcm.samples.assign(decoded.SampleData.get(), decoded.SampleData.get() + decoded.SampleCount);
					outAudio.SetSource(entry.Name, std::move(pcm));
					++decodedSfxCount;
				}
			}
			++loadedArchiveCount;
		}

		auto readBtnSfxDB = [this](Database::GmBtnSfxType type, std::string_view filePath)
		{
			auto& db = btnSfxDBs[static_cast<u8>(type)];
			db.Entries.clear();
			const auto [bytes, size] = IO::File::ReadAllBytes(filePath);
			if (bytes && size > 0)
				db.Parse(bytes.get(), size);
		};

		readBtnSfxDB(Database::GmBtnSfxType::Button, "dev_rom/gm_btn_se_tbl.farc<gm_btn_se_id.bin>");
		readBtnSfxDB(Database::GmBtnSfxType::Slide, "dev_rom/gm_slide_se_tbl.farc<gm_slide_se_id.bin>");
		readBtnSfxDB(Database::GmBtnSfxType::ChainSlide, "dev_rom/gm_chainslide_se_tbl.farc<gm_chainslide_se_id.bin>");
		readBtnSfxDB(Database::GmBtnSfxType::SliderTouch, "dev_rom/gm_slidertouch_se_tbl.farc<gm_slidertouch_se_id.bin>");

		const auto& btnDB = btnSfxDBs[static_cast<u8>(Database::GmBtnSfxType::Button)];
		const auto& slideDB = btnSfxDBs[static_cast<u8>(Database::GmBtnSfxType::Slide)];
		const auto& chainDB = btnSfxDBs[static_cast<u8>(Database::GmBtnSfxType::ChainSlide)];
		const auto& touchDB = btnSfxDBs[static_cast<u8>(Database::GmBtnSfxType::SliderTouch)];

		buttonNames.resize(FindIDCount(btnDB));
		for (u32 id = 0; id < buttonNames.size(); ++id)
		{
			// Exact SoundEffectManager.cpp:172 rule: id == 0 maps to DB id 1
			if (const auto* e = TryFindByID(btnDB, (id == 0) ? 1 : id))
				buttonNames[id] = e->SfxName;
		}

		slideNames.resize(FindIDCount(slideDB));
		for (u32 id = 0; id < slideNames.size(); ++id)
		{
			if (const auto* e = TryFindByID(slideDB, id))
				slideNames[id] = e->SfxName;
		}

		chainSlideNames.resize(FindIDCount(chainDB));
		for (u32 id = 0; id < chainSlideNames.size(); ++id)
		{
			if (const auto* e = TryFindByID(chainDB, id))
			{
				chainSlideNames[id][0] = e->Chain.SfxNameFirst;
				chainSlideNames[id][1] = e->Chain.SfxNameSub;
				chainSlideNames[id][2] = e->Chain.SfxNameSuccess;
				chainSlideNames[id][3] = e->Chain.SfxNameFailure;
			}
		}

		sliderTouchNames.resize(FindIDCount(touchDB));
		for (u32 id = 0; id < sliderTouchNames.size(); ++id)
		{
			if (const auto* e = TryFindByID(touchDB, id))
			{
				char buf[256];
				for (size_t i = 0; i < 32; ++i)
				{
					sprintf_s(buf, "%s_%02zu", e->SfxName.c_str(), i + 1);
					sliderTouchNames[id][i] = buf;
				}
			}
		}

		return ApplyIDs(outAudio, ids) && loadedArchiveCount > 0 && decodedSfxCount > 0;
	}

	bool DevRomSfxBank::ApplyIDs(ButtonAudio& outAudio, const ButtonSfxIDs& ids) const
	{
		if (!InBounds(ids.buttonID, buttonNames) || buttonNames[ids.buttonID].empty()) return false;
		if (!InBounds(ids.slideID, slideNames) || slideNames[ids.slideID].empty()) return false;
		if (!InBounds(ids.chainSlideID, chainSlideNames) || chainSlideNames[ids.chainSlideID][0].empty()) return false;
		if (!InBounds(ids.sliderTouchID, sliderTouchNames) || sliderTouchNames[ids.sliderTouchID][0].empty()) return false;

		outAudio.SetResolvedNames(
			buttonNames[ids.buttonID],
			slideNames[ids.slideID],
			chainSlideNames[ids.chainSlideID],
			sliderTouchNames[ids.sliderTouchID]);
		return true;
	}
}
