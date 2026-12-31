#include "PortableSfxEngine.h"
#include "ModSongPack.h"
#include "PortablePath.h"
#include <cstring>
#include <set>
#include <fstream>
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

    namespace {
        // Arcade .diva stores interleaved DVI IMA nibbles, high nibble first.
        bool DecodeDiva(const u8* data, size_t size, PcmSound& pcm)
        {
            if(!data || size<64 || std::memcmp(data,"DIVA",4)) return false;
            auto word=[&](int i) { return u32(data[i]) | (u32(data[i+1])<<8) |
                (u32(data[i+2])<<16) | (u32(data[i+3])<<24); };
            pcm.rate=word(12);
            pcm.channels=data[28];
            const size_t frames=word(16);
            if(pcm.channels<1 || pcm.channels>2 || pcm.rate<8000 || pcm.rate>192000 ||
                !frames || frames>2*(size-64)/pcm.channels) return false;
            constexpr int steps[]={
                7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,
                73,80,88,97,107,118,130,143,157,173,190,209,230,253,279,307,337,371,408,
                449,494,544,598,658,724,796,876,963,1060,1166,1282,1411,1552,1707,1878,
                2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,5894,6484,7132,
                7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,
                24623,27086,29794,32767};
            constexpr int adjust[]={-1,-1,-1,-1,2,4,6,8};
            int sample[2]={},index[2]={};
            pcm.samples.resize(frames*pcm.channels);
            for(size_t i=0;i<pcm.samples.size();++i) {
                const int ch=i%pcm.channels;
                const int code=(data[64+i/2]>>((i&1)?0:4))&15;
                const int step=steps[index[ch]];
                int diff=step>>3;
                if(code&1) diff+=step>>2;
                if(code&2) diff+=step>>1;
                if(code&4) diff+=step;
                sample[ch]=std::clamp(sample[ch]+((code&8)?-diff:diff),-32768,32767);
                index[ch]=std::clamp(index[ch]+adjust[code&7],0,88);
                pcm.samples[i]=static_cast<i16>(sample[ch]);
            }
            return true;
        }

        void LoadModSounds(ButtonAudio& audio,DevRomSfxBank& bank)
        {
            namespace fs=std::filesystem;
            std::set<fs::path> packs;
            std::vector<fs::path> originals;
            std::error_code ec;
            for(const auto& r:GetGlobalModRoots()) {
                auto root=PathFromUtf8(r);
                for(const auto& dir:{root,root/"rom"}) {
                    ec.clear();
                    if(!fs::is_directory(dir/"sound",ec)) continue;
                    auto pack=dir.filename()=="rom"?dir.parent_path():dir;
                    ec.clear();
                    if(fs::is_regular_file(pack/"config.toml",ec)) {
                        std::ifstream cfg(pack/"config.toml");
                        std::string line;
                        bool enabled=true;
                        while(std::getline(cfg,line)) {
                            line.erase(std::remove_if(line.begin(),line.end(),[](char c){return c==' ' || c=='\t';}),line.end());
                            if(line.rfind("enabled=false",0)==0) enabled=false;
                        }
                        if(enabled) packs.insert(dir);
                    } else originals.push_back(dir);
                }
            }
            for(const auto& dir:packs) for(const char* file:{"button.farc","slide_se.farc","slide_long.farc"}) {
                auto path=dir/"sound"/file;
                ec.clear();
                if(!fs::is_regular_file(path,ec)) continue;
                auto archive=IO::FArc::Open(PathToUtf8(path));
                if(!archive) continue;
                // Full replacement banks commonly change only one clip.
                std::unique_ptr<IO::FArc> original;
                for(const auto& root:originals) {
                    auto src=root/"sound"/file;
                    ec.clear();
                    if(!fs::is_regular_file(src,ec)) continue;
                    auto candidate=IO::FArc::Open(PathToUtf8(src));
                    if(!candidate) continue;
                    if(std::any_of(candidate->GetEntries().begin(),candidate->GetEntries().end(),
                        [](const auto& e){return e.Name.find(".diva")!=std::string::npos;})) {
                        original=std::move(candidate); break;
                    }
                }
                const auto pack=dir.filename()=="rom"?dir.parent_path():dir;
                for(const auto& entry:archive->GetEntries()) {
                    if(fs::path(entry.Name).extension()!=".diva" || entry.OriginalSize<64 ||
                       entry.OriginalSize>16*1024*1024) continue;
                    auto bytes=entry.ReadArray();
                    if(!bytes) continue;
                    if(original) if(auto prev=original->FindFile(entry.Name); prev && prev->OriginalSize==entry.OriginalSize) {
                        auto old=prev->ReadArray();
                        if(old && !std::memcmp(bytes.get(),old.get(),entry.OriginalSize)) continue;
                    }
                    PcmSound pcm;
                    if(!DecodeDiva(bytes.get(),entry.OriginalSize,pcm)) continue;
                    const std::string name=PathToUtf8(pack.filename())+" / "+entry.Name.substr(0,entry.Name.size()-5);
                    audio.SetSource(name,std::move(pcm));
                    if(file[0]=='b') bank.buttonNames.push_back(name);
                    else if(std::string_view(file)=="slide_se.farc") bank.slideNames.push_back(name);
                    else bank.chainSlideNames.push_back({name,name,name,name});
                    std::printf("[SFX mod] %s\n",name.c_str());
                }
            }
            // Load New Classics sound archives (VAG/DIVA + property.txt) from mounted mods and ROM roots.
            Audio::HevagDecoder hevag;
            auto loadNcFarc = [&](const fs::path& path) {
                std::error_code lec;
                if (!fs::is_regular_file(path, lec)) return;
                auto farc = IO::FArc::Open(PathToUtf8(path));
                if (!farc) return;
                const auto* propEntry = farc->FindFile("property.txt");
                if (propEntry)
                {
                    auto propBytes = propEntry->ReadArray();
                    Database::SfxDB sfxDB;
                    sfxDB.Parse(propBytes.get(), propEntry->OriginalSize);
                    std::vector<u8> buf;
                    for (const auto& entry : sfxDB.Entries)
                    {
                        if (entry.FileName.empty() || entry.Name.empty()) continue;
                        const auto* seEntry = farc->FindFile(entry.FileName);
                        if (!seEntry || seEntry->OriginalSize == 0) continue;
                        buf.resize(seEntry->OriginalSize);
                        seEntry->ReadIntoBuffer(buf.data());
                        PcmSound pcm;
                        pcm.baseVolume = entry.Volume;
                        pcm.loopStart = entry.LoopStartFrame;
                        pcm.loopEnd = entry.LoopEndFrame;
                        bool ok = false;
                        Audio::DecoderOutputData decoded {};
                        if (hevag.DecodeParseAudio(buf.data(), buf.size(), decoded) == Audio::DecoderResult::Success &&
                            decoded.SampleData != nullptr && decoded.SampleCount > 0)
                        {
                            pcm.rate = decoded.SampleRate;
                            pcm.channels = decoded.ChannelCount;
                            pcm.samples.assign(decoded.SampleData.get(), decoded.SampleData.get() + decoded.SampleCount);
                            ok = true;
                        }
                        else if (DecodeDiva(buf.data(), buf.size(), pcm))
                        {
                            pcm.baseVolume = entry.Volume;
                            pcm.loopStart = entry.LoopStartFrame;
                            pcm.loopEnd = entry.LoopEndFrame;
                            ok = true;
                        }
                        if (ok)
                        {
                            audio.SetSource(entry.Name, std::move(pcm));
                            ++bank.decodedSfxCount;
                        }
                    }
                    ++bank.loadedArchiveCount;
                }
            };
            std::vector<fs::path> allSoundDirs;
            auto addSoundDir = [&](const fs::path& dir) {
                std::error_code dec;
                if (!fs::is_directory(dir, dec)) return;
                for (const auto& ex : allSoundDirs)
                {
                    dec.clear();
                    if (fs::equivalent(ex, dir, dec) && !dec) return;
                }
                allSoundDirs.push_back(dir);
            };
            auto probeSoundInside = [&](const fs::path& baseDir) {
                std::error_code dec;
                if (!fs::is_directory(baseDir, dec)) return;
                addSoundDir(baseDir / "sound");
                addSoundDir(baseDir / "rom" / "sound");
                dec.clear();
                for (fs::directory_iterator it(baseDir, dec), end; !dec && it != end; it.increment(dec))
                {
                    std::error_code iEc;
                    if (!it->is_directory(iEc)) continue;
                    std::string dn = PathToUtf8(it->path().filename());
                    for (char& c : dn) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (dn == "sound") addSoundDir(it->path());
                }
            };
            for (const auto& dir : originals) probeSoundInside(dir);
            for (const auto& dir : packs) probeSoundInside(dir);
            // Also check 1-level & 2-level nested wrapper folders inside mounted mod roots (e.g. mods/New Classics/New Classics/rom/sound)
            for (const auto& r : GetGlobalModRoots())
            {
                const fs::path root = PathFromUtf8(r);
                probeSoundInside(root);
                std::error_code rec;
                if (!fs::is_directory(root, rec)) continue;
                for (fs::directory_iterator it(root, rec), end; !rec && it != end; it.increment(rec))
                {
                    std::error_code iec;
                    if (!it->is_directory(iec)) continue;
                    probeSoundInside(it->path());
                }
            }
            for (const auto& sdir : allSoundDirs)
            {
                std::error_code sec;
                for (fs::directory_iterator it(sdir, sec), end; !sec && it != end; it.increment(sec))
                {
                    std::error_code fec;
                    if (!it->is_regular_file(fec)) continue;
                    std::string fn = PathToUtf8(it->path().filename());
                    std::string low = fn;
                    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (low == "button_nc.farc" || low == "se_nc.farc" || low == "pvchange.farc" ||
                        (low.size() > 5 && low.substr(low.size() - 5) == ".farc" &&
                         (low.find("nc") != std::string::npos || low.find("scratch") != std::string::npos || low.find("button_w") != std::string::npos)))
                        loadNcFarc(it->path());
                }
            }
        }
    }

	bool DevRomSfxBank::LoadFromDevRom(ButtonAudio& outAudio, const ButtonSfxIDs& ids)
	{
		loadedArchiveCount = 0;
		decodedSfxCount = 0;

		static constexpr std::array<const char*, 9> sfxArchivePaths =
		{
			"dev_rom/sound/button.farc",
			"dev_rom/sound/button_nc.farc",
			"dev_rom/sound/se_nc.farc",
			"dev_rom/sound/pvchange.farc",
			"dev_rom/sound/slide_se.farc",
			"dev_rom/sound/slide_long.farc",
			"dev_rom/sound/slide_windchime.farc",
			"dev_rom/sound/slide_laser.farc",
			"dev_rom/sound/se_ft.farc",
		};

		Audio::HevagDecoder hevag;
		for (const char* path : sfxArchivePaths)
		{
			if (!IO::File::Exists(path))
				continue;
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
				else
				{
					PcmSound pcm;
					if (DecodeDiva(vagBuffer.data(), vagBuffer.size(), pcm))
					{
						pcm.baseVolume = entry.Volume;
						outAudio.SetSource(entry.Name, std::move(pcm));
						++decodedSfxCount;
					}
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

		LoadModSounds(outAudio,*this);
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
