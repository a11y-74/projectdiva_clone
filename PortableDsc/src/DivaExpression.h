#pragma once
#include "DivaMotion.h"

namespace Comfy::Diva3D
{
	// Classic PV expression and common motion table indices (ReDIVA, CRE/rob/rob.cpp).
	struct ExpressionBank
	{
		static constexpr int kMaxPerformers = 6;
		struct Key { float frame, strength, duration; int slot; };
		struct Performer { std::vector<Key> face, eyelids, mouth, hands[2]; };
		Performer performers[kMaxPerformers];
		std::unordered_map<std::string, Performer> motionFaces;
		std::unordered_map<int, MotClip> clips, commonHands;
		std::unordered_map<std::string, std::unordered_map<int, MotClip>> clipsByChara;
		std::string performerChara[kMaxPerformers] = { "MIK", "MIK", "MIK", "MIK", "MIK", "MIK" };

		static int FaceSlot(size_t id)
		{
			static constexpr int slots[] = {
				11,15,57,19,23,25,29,33,37,41,45,49,53,65,7,69,73,77,81,85,89,7,61,6,
				214,215,216,217,218,219,220,221,222,223,93,95,97,99,101,103,105,107,109,111,
				113,115,117,119,121,123,125,127,13,21,31,39,43,47,51,55,67,71,79,83,129,59,
				17,91,27,87,35,75,9,63,236,238,240,242 };
			return id < std::size(slots) ? slots[id] : -1;
		}

		static int MouthSlot(size_t id)
		{
			static constexpr int slots[] = {134,140,142,146,144,148,150,152,132,131,136,138,
				154,155,156,157,158,159,160,161,162,163,164,151,135,143,147,145,133,137,139,
				141,149,153,244,245,246,247,248,249,250,251,252};
			return id < std::size(slots) ? slots[id] : -1;
		}

		void ReadEvents(const std::vector<u8>& bytes, bool byMotion = false)
		{
			const auto* b = bytes.data();
			const size_t size = bytes.size();
			if (size < 16 || MotClip::ReadU32(b) != 100) return;
			const size_t count = MotClip::ReadU32(b + 4), offsets = MotClip::ReadU32(b + 8);
			if (count > 256 || offsets + 8 * count > size) return;
			const size_t names = MotClip::ReadU32(b + 12);
			if (byMotion && names + count * 4 > size) return;
			for (size_t i = 0; i < count; ++i)
			{
				Performer* dst;
				if (byMotion) {
					const auto name = BoneDataFile::ReadCStr(b,size,MotClip::ReadU32(b+names+4*i));
					if (name.empty()) continue;
					dst = &motionFaces[name];
				} else {
					if (i >= kMaxPerformers) break;
					dst = &performers[i];
				}
				for (int channel = 0; channel < 2; ++channel)
				{
					auto& keys = channel ? dst->eyelids : dst->face;
					size_t p = MotClip::ReadU32(b + offsets + 8 * i + 4 * channel);
					if (!p) continue;
					for (; p + 16 <= size; p += 16)
					{
						const float frame = MotClip::ReadF32(b + p);
						if (!std::isfinite(frame) || frame >= 999999 || MotClip::ReadU16(b + p + 4) != channel) break;
						const int id = MotClip::ReadU16(b + p + 6);
						const float weight = MotClip::ReadF32(b + p + 8), duration = MotClip::ReadF32(b + p + 12);
						if (!std::isfinite(weight) || !std::isfinite(duration) || (!keys.empty() && frame < keys.back().frame)) break;
						if (!channel && FaceSlot(id)<0) continue;
						keys.push_back({frame, std::clamp(weight, 0.f, 1.f), duration, channel ? id : FaceSlot(id)});
					}
				}
			}
		}

		void LoadClips(const MotDatabase& db, const std::string& code, const std::vector<u8>& table,
			const std::vector<u8>& index, const std::vector<u8>& data, const std::vector<MotClip>* common=nullptr)
		{
			LoadClipsForPerformer(0, db, code, table, index, data);
			if (auto it = clipsByChara.find(code); it != clipsByChara.end())
				clips = it->second;
		}

		void LoadClipsForPerformer(int performer, const MotDatabase& db, const std::string& code, const std::vector<u8>& table,
			const std::vector<u8>& index, const std::vector<u8>& data, const std::vector<MotClip>* common=nullptr)
		{
			if (performer < 0 || performer >= kMaxPerformers) return;
			performerChara[performer] = code;
			if (clipsByChara.find(code) != clipsByChara.end()) return;
			static const std::string codes[] = {"MIK","RIN","LEN","LUK","NER","HAK","KAI","MEI","SAK","TET"};
			const size_t role = std::find(std::begin(codes), std::end(codes), code) - std::begin(codes);
			if (role >= std::size(codes) || table.size() < 12 || index.size() < 24) return;
			const auto* t = table.data();
			const size_t directory = MotClip::ReadU32(t + 8), slots = MotClip::ReadU32(t + 4);
			if (role >= MotClip::ReadU32(t) || directory + role * 8 + 4 > table.size()) return;
			const size_t entry = MotClip::ReadU32(t + directory + role * 8);
			if (entry + 4 > table.size()) return;
			const size_t ids = MotClip::ReadU32(t + entry);
			if (slots > 4096 || ids + slots * 4 > table.size()) return;
			const auto* b = index.data();
			const size_t sets = MotClip::ReadU32(b + 4), count = MotClip::ReadU32(b + 12);
			if (sets + count * 16 > index.size()) return;
			auto& targetClips = clipsByChara[code];
			for (size_t i = 0; i < count; ++i)
			{
				const auto* set = b + sets + 16*i;
				auto setCode=BoneDataFile::ReadCStr(b, index.size(), MotClip::ReadU32(set));
				bool shared=common && setCode=="CMN";
				if (!shared && setCode!=code) continue;
				const size_t n = MotClip::ReadU32(set + 8), list = MotClip::ReadU32(set + 12);
				if (list + n * 4 > index.size() || (!shared && n > data.size()/16)) continue;
				std::unordered_map<u32,size_t> offsets;
				for (size_t j = 0; j < n; ++j) offsets[MotClip::ReadU32(b + list + 4*j)] = j;
				for (size_t j = 0; j < slots; ++j)
				{
					auto it = offsets.find(MotClip::ReadU32(t + ids + 4*j));
					if (it == offsets.end()) continue;
					if (shared) {
						if (j>=192 && j<=204 && it->second<common->size()) commonHands.emplace(j,(*common)[it->second]);
						continue;
					}
					MotClip clip;
					if (db.ParseMotionAt(data.data(), data.size(), it->second, clip)) targetClips.emplace(j, std::move(clip));
				}
			}
		}

		static const Key* Current(const std::vector<Key>& keys, float frame)
		{
			auto it = std::upper_bound(keys.begin(), keys.end(), frame,
				[](float f, const Key& k){ return f < k.frame; });
			return it == keys.begin() ? nullptr : &*std::prev(it);
		}

		int HeadObject(int performer, float frame, const Performer* motion=nullptr, float local=0) const
		{
			if (performer < 0 || performer >= kMaxPerformers) return 0;
			const Key* face = motion ? Current(motion->face,local) : nullptr;
			if (!face) face = Current(performers[performer].face, frame);
			if (!face) return 0;
			switch (face->slot)
			{
			case 57: return 1;
			case 59: return 7;
			case 117: return 2;
			case 119: return 3;
			case 121: return 4;
			case 123: return 5;
			case 125: return 6;
			default: return 0;
			}
		}

		FacialPose Sample(int performer, float frame, const Performer* motion=nullptr, float local=0) const
		{
			FacialPose pose;
			if (performer < 0 || performer >= kMaxPerformers) return pose;
			const auto& p = performers[performer];
			const auto itCh = clipsByChara.find(performerChara[performer]);
			const auto& activeClips = (itCh != clipsByChara.end() && !itCh->second.empty()) ? itCh->second : clips;
			auto layer = [&](const std::vector<Key>& keys, FacialLayer& layer, float frame) {
				const Key* key = Current(keys, frame);
				if (!key) return;
				auto resolve = [&](const Key& k) -> FacialSample {
					const auto it = activeClips.find(k.slot);
					if (it == activeClips.end()) {
						auto c=commonHands.find(k.slot);
						if (c==commonHands.end() || !c->second.frameCount) return {};
						return {&c->second,k.strength*(c->second.frameCount-1)};
					}
					return {&it->second, k.strength * (it->second.frameCount - 1)};
				};
				layer.current = resolve(*key);
				if (key != keys.data()) layer.previous = resolve(key[-1]);
				if (key->duration > 0) layer.mix = std::clamp((frame - key->frame)/key->duration, 0.f, 1.f);
			};
			const Key* face = motion ? Current(motion->face,local) : nullptr;
			if (face) layer(motion->face,pose.face,local);
			else {
				layer(p.face,pose.face,frame);
				face = Current(p.face,frame);
			}
			layer(p.mouth, pose.mouth,frame);
			for (int side=0;side<2;++side) layer(p.hands[side],pose.hands[side],frame);
			const bool localEyes = motion && Current(motion->eyelids,local);
			const auto& eyes = localEyes ? motion->eyelids : p.eyelids;
			const float eyeFrame = localEyes ? local : frame;
			const Key* eye = Current(eyes, eyeFrame);
			if (eye && eye->slot == 3)
			{
				auto closed = face ? activeClips.find(face->slot + 1) : activeClips.end();
				if (closed == activeClips.end() || !closed->second.HasNonZeroTrack("tl_mabu_l_u_a_wj"))
					closed = activeClips.find(12); // default closed-eyes pair for neutral face (11 + 1)
				if (closed != activeClips.end() && closed->second.HasNonZeroTrack("tl_mabu_l_u_a_wj"))
				{
					float v = eye->strength;
					if (eye->duration > 0)
						v = glm::mix(eye == eyes.data() ? 0.f : eye[-1].strength, v,
							std::clamp((eyeFrame - eye->frame)/eye->duration, 0.f, 1.f));
					pose.closed = {&closed->second, float(closed->second.frameCount - 1)};
					pose.closure = v;
				}
			}
			return pose;
		}
	};
}
