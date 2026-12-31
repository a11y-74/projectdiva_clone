#pragma once
#include "DivaRetarget.h"
#include "Types.h"
#include "DivaSkinBlocks.h"
#include "Graphics/Auth3D/ObjSet.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Comfy::Diva3D
{
	// =========================================================================
	// 1. SEGA bone_data.bin Parser (Exact 185-bone skeleton + 195 rest offsets)
	// =========================================================================
	struct BoneDataSkeleton
	{
		struct BoneDef
		{
			u8 type = 0;        // 0=Rot, 2=Pos, 3=Root(n_hara_cp), 4=AimIK(cl_mune/cl_kao), 5=ArmIK(c_kata), 6=LegIK(cl_momo)
			u8 hasParent = 0;
			u8 parentObjIdx = 0;
			u8 poleObjIdx = 0;
			u8 mirrorIdx = 0xFF;
			u8 flags = 0;
			std::string name;
			vec3 pos[3] = { vec3(0.0f), vec3(0.0f), vec3(0.0f) };
			u8 posCount = 1;
		};

		std::string name;
		f32 heelHeight = 0.0f;
		std::vector<BoneDef> bones;
		std::vector<std::string> objNames;
		std::vector<std::string> motNames;
		std::vector<u16> motParents;

		bool IsValid() const { return !bones.empty() && !objNames.empty(); }
	};

	struct BoneDataFile
	{
		std::unordered_map<std::string, BoneDataSkeleton> skeletons;

		static u16 ReadU16(const u8* p) { return u16(p[0]) | (u16(p[1]) << 8); }
		static u32 ReadU32(const u8* p) { return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24); }
		static f32 ReadF32(const u8* p)
		{
			u32 u = ReadU32(p);
			f32 f = 0.0f;
			std::memcpy(&f, &u, sizeof(f));
			return f;
		}
		static std::string ReadCStr(const u8* data, size_t size, u32 off)
		{
			if (off == 0 || off >= size) return {};
			const char* s = reinterpret_cast<const char*>(data + off);
			size_t len = 0;
			const size_t maxLen = size - off;
			while (len < maxLen && s[len] != '\0') ++len;
			return std::string(s, len);
		}

		bool Parse(const u8* data, size_t size)
		{
			skeletons.clear();
			if (!data || size < 0x20) return false;
			const u32 sig = ReadU32(data + 0x00);
			if (sig != 0x09102720u) return false;
			const u32 skelCnt = ReadU32(data + 0x04);
			const u32 skelsOff = ReadU32(data + 0x08);
			const u32 namesOff = ReadU32(data + 0x0C);
			if (skelCnt == 0 || skelCnt > 64 || skelsOff + skelCnt * 4 > size || namesOff + skelCnt * 4 > size)
				return false;

			for (u32 i = 0; i < skelCnt; ++i)
			{
				const u32 so = ReadU32(data + skelsOff + i * 4);
				const u32 no = ReadU32(data + namesOff + i * 4);
				if (so + 36 > size) continue;

				BoneDataSkeleton skel;
				skel.name = ReadCStr(data, size, no);
				const u32 bOff = ReadU32(data + so + 0);
				const u32 posCnt = ReadU32(data + so + 4);
				const u32 posOff = ReadU32(data + so + 8);
				skel.heelHeight = ReadF32(data + so + 12);
				const u32 objCnt = ReadU32(data + so + 16);
				const u32 objOff = ReadU32(data + so + 20);
				const u32 motCnt = ReadU32(data + so + 24);
				const u32 motOff = ReadU32(data + so + 28);
				const u32 parOff = ReadU32(data + so + 32);

				std::vector<vec3> positions;
				if (posOff + posCnt * 12 <= size)
				{
					positions.resize(posCnt);
					for (u32 k = 0; k < posCnt; ++k)
					{
						positions[k] = vec3(
							ReadF32(data + posOff + k * 12 + 0),
							ReadF32(data + posOff + k * 12 + 4),
							ReadF32(data + posOff + k * 12 + 8));
					}
				}
				if (objOff + objCnt * 4 <= size)
				{
					skel.objNames.resize(objCnt);
					for (u32 k = 0; k < objCnt; ++k)
						skel.objNames[k] = ReadCStr(data, size, ReadU32(data + objOff + k * 4));
				}
				if (motOff + motCnt * 4 <= size)
				{
					skel.motNames.resize(motCnt);
					for (u32 k = 0; k < motCnt; ++k)
						skel.motNames[k] = ReadCStr(data, size, ReadU32(data + motOff + k * 4));
				}
				if (parOff + motCnt * 2 <= size)
				{
					skel.motParents.resize(motCnt);
					for (u32 k = 0; k < motCnt; ++k)
						skel.motParents[k] = ReadU16(data + parOff + k * 2);
				}

				size_t p = bOff;
				size_t posIdx = 0;
				while (p + 12 <= size && skel.bones.size() < 256)
				{
					const u8 btype = data[p + 0];
					if (btype == 0xFF) break;
					BoneDataSkeleton::BoneDef bd;
					bd.type = btype;
					bd.hasParent = data[p + 1];
					bd.parentObjIdx = data[p + 2];
					bd.poleObjIdx = data[p + 3];
					bd.mirrorIdx = data[p + 4];
					bd.flags = data[p + 5];
					bd.name = ReadCStr(data, size, ReadU32(data + p + 8));
					p += 12;

					bd.posCount = (btype == 4) ? 2 : ((btype == 5 || btype == 6) ? 3 : 1);
					for (u8 k = 0; k < bd.posCount; ++k)
					{
						if (posIdx < positions.size())
							bd.pos[k] = positions[posIdx++];
					}
					skel.bones.push_back(std::move(bd));
				}
				if (skel.IsValid())
					skeletons[skel.name] = std::move(skel);
			}
			return !skeletons.empty();
		}

		const BoneDataSkeleton* FindSkeleton(const std::string& charaCode) const
		{
			auto it = skeletons.find(charaCode);
			if (it != skeletons.end()) return &it->second;
			it = skeletons.find("MIK");
			if (it != skeletons.end()) return &it->second;
			it = skeletons.find("CMN");
			if (it != skeletons.end()) return &it->second;
			return skeletons.empty() ? nullptr : &skeletons.begin()->second;
		}
	};

	// =========================================================================
	// 2. SEGA .mot & mot_db.bin Parser (Supports ALL motions inside a mot_*.bin)
	// =========================================================================
	struct MotKeySet
	{
		u8 type = 0; // 0=none, 1=static, 2=linear, 3=hermite
		f32 staticVal = 0.0f;
		std::vector<u16> frames;
		std::vector<f32> values;
		std::vector<f32> tangents;
		mutable size_t lastKeyIdx = 0;

		f32 Sample(f32 frame) const
		{
			if (type == 0) return 0.0f;
			if (type == 1 || frames.empty()) return staticVal;
			const size_t n = frames.size();
			if (n == 1 || frame <= static_cast<f32>(frames.front())) { lastKeyIdx = 0; return values.front(); }
			if (frame >= static_cast<f32>(frames.back())) { lastKeyIdx = n - 2; return values.back(); }

			const u16 frameU16 = static_cast<u16>(frame);
			size_t idx0 = lastKeyIdx;
			if (idx0 + 1 < n && frames[idx0] <= frameU16 && frameU16 < frames[idx0 + 1])
			{
				// O(1) cache hit
			}
			else if (idx0 + 2 < n && frames[idx0 + 1] <= frameU16 && frameU16 < frames[idx0 + 2])
			{
				++idx0;
				lastKeyIdx = idx0;
			}
			else
			{
				auto it = std::upper_bound(frames.begin(), frames.end(), frameU16);
				const size_t idx1 = static_cast<size_t>(it - frames.begin());
				if (idx1 == 0) { lastKeyIdx = 0; return values.front(); }
				if (idx1 >= n) { lastKeyIdx = n - 2; return values.back(); }
				idx0 = idx1 - 1;
				lastKeyIdx = idx0;
			}
			const size_t idx1 = idx0 + 1;
			const f32 f0 = static_cast<f32>(frames[idx0]);
			const f32 f1 = static_cast<f32>(frames[idx1]);
			const f32 df = f1 - f0;
			if (df <= 1e-5f) return values[idx1];
			const f32 t = std::clamp((frame - f0) / df, 0.0f, 1.0f);
			if (type == 2 || tangents.size() != values.size())
				return values[idx0] + (values[idx1] - values[idx0]) * t;

			const f32 t2 = t * t;
			const f32 t3 = t2 * t;
			const f32 h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
			const f32 h10 = t3 - 2.0f * t2 + t;
			const f32 h01 = -2.0f * t3 + 3.0f * t2;
			const f32 h11 = t3 - t2;
			return h00 * values[idx0] + h10 * (tangents[idx0] * df) + h01 * values[idx1] + h11 * (tangents[idx1] * df);
		}
	};

	struct MotClip
	{
		u16 frameCount = 0;
		std::vector<MotKeySet> keySets;
		std::vector<u16> boneIds;
		std::unordered_map<std::string, size_t> boneTrackOffset; // bone name -> first keySet index

		static u16 ReadU16(const u8* p) { return u16(p[0]) | (u16(p[1]) << 8); }
		static u32 ReadU32(const u8* p) { return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24); }
		static f32 ReadF32(const u8* p)
		{
			u32 u = ReadU32(p);
			f32 f = 0.0f;
			std::memcpy(&f, &u, sizeof(f));
			return f;
		}

		bool HasBone(const std::string& boneName) const
		{
			return boneTrackOffset.find(boneName) != boneTrackOffset.end();
		}

		vec3 SampleVec3(const std::string& boneName, f32 frame, size_t subOffset = 0) const
		{
			auto it = boneTrackOffset.find(boneName);
			if (it == boneTrackOffset.end()) return vec3(0.0f);
			const size_t base = it->second + subOffset;
			if (base + 2 >= keySets.size()) return vec3(0.0f);
			return vec3(keySets[base].Sample(frame), keySets[base + 1].Sample(frame), keySets[base + 2].Sample(frame));
		}

		bool HasNonZeroTrack(const std::string& boneName, size_t subOffset = 0) const
		{
			auto it = boneTrackOffset.find(boneName);
			if (it == boneTrackOffset.end()) return false;
			const size_t base = it->second + subOffset;
			if (base + 2 >= keySets.size()) return false;
			return keySets[base].type != 0 || keySets[base + 1].type != 0 || keySets[base + 2].type != 0;
		}
	};

	struct FacialSample
	{
		const MotClip* clip = nullptr;
		float frame = 0;
		vec3 Sample(const std::string& name, vec3 fallback) const
		{
			return clip && clip->HasNonZeroTrack(name) ? clip->SampleVec3(name, frame) : fallback;
		}
	};

	struct FacialLayer
	{
		FacialSample current, previous;
		float mix = 1;
		vec3 Sample(const std::string& name, vec3 fallback) const
		{
			return glm::mix(previous.Sample(name, fallback), current.Sample(name, fallback), mix);
		}
	};

	struct FacialPose
	{
		FacialLayer face, mouth, hands[2];
		FacialSample closed;
		float closure = 0;
	};

	struct MotDatabase
	{
		std::vector<std::string> boneNames;

		std::unordered_map<std::string,std::unordered_map<std::string,size_t>> motionSlots;

        bool ParseMotDb(const u8* data, size_t size)
		{
			if (!data || size < 0x18) return false;
			const u32 boneOff = MotClip::ReadU32(data + 0x10);
			const u32 boneCnt = MotClip::ReadU32(data + 0x14);
			if (boneOff == 0 || boneCnt == 0 || boneCnt > 4096 || boneOff + boneCnt * 4 > size)
				return false;
			motionSlots.clear();
            auto stringAt = [&](size_t offset) -> std::string {
                if (!offset || offset >= size) return {};
                const char* p = reinterpret_cast<const char*>(data + offset);
                size_t len = 0;
                while (len < size-offset && len < 256 && p[len]) ++len;
                return len < size-offset && len < 256 ? std::string(p,len) : std::string();
            };
            const size_t sets = MotClip::ReadU32(data+4), count = MotClip::ReadU32(data+12);
            if (sets < size && count <= (size-sets)/16)
                for (size_t i=0; i<count; ++i) {
                    const auto* rec = data+sets+i*16;
                    auto name = stringAt(MotClip::ReadU32(rec));
                    const size_t names = MotClip::ReadU32(rec+4), n = MotClip::ReadU32(rec+8);
                    if (name.empty() || !names || names >= size || n > (size-names)/4 || n>65536) continue;
                    auto& slots = motionSlots[name];
                    for (size_t j=0; j<n; ++j) {
                        auto key = stringAt(MotClip::ReadU32(data+names+j*4));
                        if (!key.empty()) slots.emplace(key,j);
                    }
                }
            boneNames.resize(boneCnt);
			for (u32 i = 0; i < boneCnt; ++i)
			{
				const u32 soff = MotClip::ReadU32(data + boneOff + i * 4);
				if (soff > 0 && soff < size)
				{
					const char* s = reinterpret_cast<const char*>(data + soff);
					size_t maxLen = size - soff;
					size_t len = 0;
					while (len < maxLen && s[len] != '\0') ++len;
					boneNames[i].assign(s, len);
				}
			}
			return true;
		}

		bool ParseMotionAt(const u8* data, size_t size, size_t motionIndex, MotClip& out) const
		{
			const size_t hdrOff = motionIndex * 16;
			if (!data || hdrOff + 16 > size) return false;
			const u32 infoOff = MotClip::ReadU32(data + hdrOff + 0);
			const u32 typesOff = MotClip::ReadU32(data + hdrOff + 4);
			const u32 keysOff = MotClip::ReadU32(data + hdrOff + 8);
			const u32 bonesOff = MotClip::ReadU32(data + hdrOff + 12);
			if (infoOff == 0 || typesOff == 0 || keysOff == 0 || bonesOff == 0 || bonesOff >= size || size_t(infoOff) + 4 > size || typesOff >= size || keysOff >= size)
				return false;

			const u16 infoWord = MotClip::ReadU16(data + infoOff);
			out.frameCount = MotClip::ReadU16(data + infoOff + 2);
			const u16 ksCount = infoWord & 0x3FFFu;

			out.boneIds.clear();
			size_t bp = bonesOff;
			while (bp + 2 <= size)
			{
				const u16 bid = MotClip::ReadU16(data + bp);
				bp += 2;
				if (!out.boneIds.empty() && bid == 0) break;
				out.boneIds.push_back(bid);
			}

			out.keySets.assign(ksCount, MotKeySet {});
			for (u16 i = 0; i < ksCount; ++i)
			{
				const size_t wOff = size_t(typesOff) + (i / 8) * 2;
				if (wOff + 2 > size) return false;
				const u16 w = MotClip::ReadU16(data + wOff);
				out.keySets[i].type = static_cast<u8>((w >> ((i % 8) * 2)) & 3u);
			}

			size_t p = keysOff;
			for (u16 i = 0; i < ksCount; ++i)
			{
				auto& ks = out.keySets[i];
				if (ks.type == 0) continue;
				if (ks.type == 1)
				{
					if (p + 4 > size) return false;
					ks.staticVal = MotClip::ReadF32(data + p);
					p += 4;
				}
				else if (ks.type == 2 || ks.type == 3)
				{
					if (p + 2 > size) return false;
					const u16 cnt = MotClip::ReadU16(data + p);
					p += 2;
					if (p + cnt * 2 > size) return false;
					ks.frames.resize(cnt);
					for (u16 k = 0; k < cnt; ++k)
					{
						ks.frames[k] = MotClip::ReadU16(data + p);
						p += 2;
					}
					if (p & 2u) p += 2; // 4-byte align
					ks.values.resize(cnt);
					if (ks.type == 2)
					{
						if (p + cnt * 4 > size) return false;
						for (u16 k = 0; k < cnt; ++k)
						{
							ks.values[k] = MotClip::ReadF32(data + p);
							p += 4;
						}
					}
					else
					{
						if (p + cnt * 8 > size) return false;
						ks.tangents.resize(cnt);
						for (u16 k = 0; k < cnt; ++k)
						{
							ks.values[k] = MotClip::ReadF32(data + p);
							ks.tangents[k] = MotClip::ReadF32(data + p + 4);
							p += 8;
						}
					}
				}
			}

			// The root (n_hara_cp) uses 6 tracks (pos XYZ + rot XYZ); every subsequent bone uses 3 tracks.
			out.boneTrackOffset.clear();
			size_t cursor = 0;
			for (size_t i = 0; i < out.boneIds.size(); ++i)
			{
				const u16 bid = out.boneIds[i];
				const std::string name = (bid < boneNames.size()) ? boneNames[bid] : ("bone_" + std::to_string(bid));
				out.boneTrackOffset[name] = cursor;
				cursor += (name == "n_hara_cp") ? 6 : 3;
			}
			return !out.keySets.empty();
		}

		bool ParseFirstMotion(const u8* data, size_t size, MotClip& out) const
		{
			return ParseMotionAt(data, size, 0, out);
		}

		size_t ParseAllMotions(const u8* data, size_t size, std::vector<MotClip>& outClips) const
		{
			outClips.clear();
			if (!data || size < 16) return 0;
			// The first data offset bounds the header table. EDT has 67 slots.
			const size_t tableEnd = MotClip::ReadU32(data);
			if (tableEnd > size) return 0;
			for (size_t i = 0; i < tableEnd / 16; ++i)
			{
				const size_t hdrOff = i * 16;
				if (hdrOff + 16 > size) break;
				// Keep database slot indices stable across missing or invalid clips.
				MotClip clip;
				if (ParseMotionAt(data, size, i, clip) && !clip.boneIds.empty()) {
					outClips.resize(i + 1);
					outClips[i] = std::move(clip);
				}
			}
			return outClips.size();
		}
	};

	// =========================================================================
	// 3. SEGA ext_skp_*.txt SkinParam OSAGE Physics Descriptor Parser
	// =========================================================================
	struct StageCollisionObject
	{
		i32 type = 0; // 1=sphere, 2=capsule, 5=AABB (center=pos0, halfExtents=pos1)
		vec3 pos0 { 0.0f };
		vec3 pos1 { 0.0f };
		f32 radius = 0.0f;
		f32 friction = 1.0f;
	};

	struct StageMeshTri
	{
		vec3 a { 0.0f };
		vec3 b { 0.0f };
		vec3 c { 0.0f };
		vec3 n { 0.0f, 1.0f, 0.0f };
		vec3 bmin { 0.0f };
		vec3 bmax { 0.0f };
	};

	struct StageCollisionData
	{
		std::vector<StageCollisionObject> objects;
		std::vector<StageMeshTri> localStageTris;
		f32 ringHeight = -1000.0f;
		f32 ringOutHeight = -1000.0f;
		f32 rectX = -8.0f, rectY = -8.0f, rectW = 16.0f, rectH = 16.0f;

		void Clear()
		{
			objects.clear();
			localStageTris.clear();
			ringHeight = -1000.0f;
			ringOutHeight = -1000.0f;
		}

		bool LoadFromText(const std::string& text)
		{
			Clear();
			std::istringstream iss(text);
			std::string line;
			while (std::getline(iss, line))
			{
				while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' '))
					line.pop_back();
				if (line.empty() || line[0] == '#') continue;
				const size_t eq = line.find('=');
				if (eq == std::string::npos) continue;
				const std::string k = line.substr(0, eq);
				const std::string v = line.substr(eq + 1);
				const f32 fv = static_cast<f32>(std::atof(v.c_str()));
				if (k == "ring.ring_height") ringHeight = fv;
				else if (k == "ring.out_height") ringOutHeight = fv;
				else if (k == "ring.rect.x") rectX = fv;
				else if (k == "ring.rect.y") rectY = fv;
				else if (k == "ring.rect.width") rectW = fv;
				else if (k == "ring.rect.height") rectH = fv;
				else if (k.rfind("object.", 0) == 0)
				{
					const std::string rest = k.substr(7);
					if (rest == "length")
					{
						const int n = std::clamp(std::atoi(v.c_str()), 0, 128);
						if (static_cast<int>(objects.size()) < n) objects.resize(n);
						continue;
					}
					const size_t d = rest.find('.');
					if (d == std::string::npos) continue;
					const int idx = std::atoi(rest.substr(0, d).c_str());
					if (idx < 0 || idx >= 128) continue;
					if (static_cast<int>(objects.size()) <= idx) objects.resize(idx + 1);
					auto& ob = objects[idx];
					const std::string f = rest.substr(d + 1);
					if (f == "type") ob.type = std::atoi(v.c_str());
					else if (f == "radius") ob.radius = fv;
					else if (f == "friction") ob.friction = fv;
					else if (f == "pos.0.x") ob.pos0.x = fv;
					else if (f == "pos.0.y") ob.pos0.y = fv;
					else if (f == "pos.0.z") ob.pos0.z = fv;
					else if (f == "pos.1.x") ob.pos1.x = fv;
					else if (f == "pos.1.y") ob.pos1.y = fv;
					else if (f == "pos.1.z") ob.pos1.z = fv;
				}
			}
			return !objects.empty() || ringHeight > -999.0f;
		}
	};

	struct SkinParamColi
	{
		i32 type = 0; // 1=ball, 2=capsule, 3=plane, 4=ellipse, 5=AABB
		std::string bone0;
		vec3 pos0 { 0.0f };
		std::string bone1;
		vec3 pos1 { 0.0f };
		f32 radius = 0.05f;
	};

	struct SkinParamNode
	{
		f32 coliR = 0.02f;
		f32 weight = 1.0f;
		f32 inertialCancel = 0.0f;
		f32 hingeYMin = -90.0f;
		f32 hingeYMax = 90.0f;
		f32 hingeZMin = -90.0f;
		f32 hingeZMax = 90.0f;
	};

	struct SkinParamChain
	{
		std::string name; // e.g. "c_tail_r_osg"
		f32 force = 0.02f;
		f32 forceGain = 1.0f;
		f32 friction = 0.8f;
		f32 airRes = 0.5f;
		f32 stiffness = 0.0f;
		f32 windAfc = 0.5f;
		f32 rotY = 0.0f;
		f32 rotZ = 0.0f;
		f32 initRotY = 0.0f;
		f32 initRotZ = 0.0f;
		f32 moveCancel = 0.0f;
		std::string collisionTarget;
		SkinParamNode defaults;
		i32 coliType = 0; // 0=point, 1=segment-capsule, 2=segment-capsule-with-root
		std::vector<SkinParamNode> nodes;
		struct Link { std::string target; int start = -1, end = -1; };
		std::vector<Link> links;
		struct NormalRef {
			struct Point { std::string chain; int index=-1; };
			Point points[5]; // N, U, D, L, R
		};
		std::vector<NormalRef> normalRefs;
		std::vector<SkinParamColi> colis;
	};

	struct SkinParamDatabase
	{
		std::unordered_map<std::string, SkinParamChain> chains; // lowercase chain key -> chain params

		static std::string ToLowerStr(std::string s)
		{
			for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			return s;
		}

		bool LoadFromText(const std::string& text)
		{
			std::istringstream iss(text);
			std::string line;
			size_t loaded = 0;
			std::unordered_set<std::string> touchedChains;
			std::unordered_map<std::string, std::vector<u32>> nodeExplicitMasks;
			while (std::getline(iss, line))
			{
				while (!line.empty() && (line.back() == '\r' || line.back() == '\n' || line.back() == ' '))
					line.pop_back();
				if (line.empty() || line[0] == '#') continue;
				const size_t eq = line.find('=');
				if (eq == std::string::npos) continue;
				const std::string key = line.substr(0, eq);
				const std::string val = line.substr(eq + 1);
				const size_t d1 = key.find('.');
				if (d1 == std::string::npos) continue;

				const std::string chainRaw = key.substr(0, d1);
				const std::string chainKey = ToLowerStr(chainRaw);
				const std::string rest = key.substr(d1 + 1);
				auto& ch = chains[chainKey];
				touchedChains.insert(chainKey);
				if (ch.name.empty()) { ch.name = chainRaw; ++loaded; }

				auto parseF = [&]() -> f32 { return static_cast<f32>(std::atof(val.c_str())); };
				auto parseI = [&]() -> i32 { return std::atoi(val.c_str()); };

				if (rest.rfind("root.", 0) == 0)
				{
					const std::string r = rest.substr(5);
					if (r == "force") ch.force = parseF();
					else if (r == "force_gain") ch.forceGain = parseF();
					else if (r == "friction") ch.friction = parseF();
					else if (r == "air_res") ch.airRes = parseF();
					else if (r == "stiffness") ch.stiffness = parseF();
					else if (r == "wind_afc") ch.windAfc = parseF();
					else if (r == "rot_y") ch.rotY = parseF();
					else if (r == "rot_z") ch.rotZ = parseF();
					else if (r == "init_rot_y") ch.initRotY = parseF();
					else if (r == "init_rot_z") ch.initRotZ = parseF();
					else if (r == "move_cancel") ch.moveCancel = parseF();
					else if (r == "colli_tgt_osg") ch.collisionTarget = ToLowerStr(val);
					else if (r == "coli_r") ch.defaults.coliR = std::max(0.f,parseF());
					else if (r == "hinge_y") { ch.defaults.hingeYMax=std::abs(parseF()); ch.defaults.hingeYMin=-ch.defaults.hingeYMax; }
					else if (r == "hinge_z") { ch.defaults.hingeZMax=std::abs(parseF()); ch.defaults.hingeZMin=-ch.defaults.hingeZMax; }
					else if (r == "coli_type") ch.coliType = parseI();
					else if (r.rfind("normal_ref.",0)==0)
					{
						int slot=-1,idx=-1;
						char key=0;
						if (std::sscanf(r.c_str(),"normal_ref.%d.%c",&slot,&key)!=2 || slot<0 || slot>=256) continue;
						const std::string keys="NUDLR";
						auto kind=keys.find(key),comma=val.rfind(',');
						if (kind==std::string::npos || comma==std::string::npos || comma==0 ||
							std::sscanf(val.c_str()+comma+1,"%d",&idx)!=1 || idx<0 || idx>=256) continue;
						if (ch.normalRefs.size()<=size_t(slot)) ch.normalRefs.resize(slot+1);
						ch.normalRefs[slot].points[kind]={ToLowerStr(val.substr(0,comma)),idx};
					}
					else if (r.rfind("boc.", 0) == 0)
					{
						const auto dot = r.find('.', 4);
						if (dot == std::string::npos) continue;
						const int idx = std::atoi(r.c_str() + 4);
						if (idx < 0 || idx >= 256) continue;
						if (ch.links.size() <= size_t(idx)) ch.links.resize(idx + 1);
						auto& link = ch.links[idx];
						const auto field = r.substr(dot + 1);
						if (field == "ed_root") link.target = ToLowerStr(val);
						if (field == "st_node") link.start = parseI();
						if (field == "ed_node") link.end = parseI();
					}
					else if (r.rfind("coli.", 0) == 0)
					{
						const std::string cr = r.substr(5);
						if (cr == "length")
						{
							const int n = std::clamp(parseI(), 0, 64);
							if (static_cast<int>(ch.colis.size()) < n) ch.colis.resize(n);
						}
						else
						{
							const size_t dc = cr.find('.');
							if (dc != std::string::npos)
							{
								const int idx = std::atoi(cr.substr(0, dc).c_str());
								if (idx >= 0 && idx < 64)
								{
									if (static_cast<int>(ch.colis.size()) <= idx) ch.colis.resize(idx + 1);
									auto& co = ch.colis[idx];
									const std::string cf = cr.substr(dc + 1);
									if (cf == "type") co.type = parseI();
									else if (cf == "radius") co.radius = parseF();
									else if (cf == "bone.0.name") co.bone0 = val;
									else if (cf == "bone.0.posx") co.pos0.x = parseF();
									else if (cf == "bone.0.posy") co.pos0.y = parseF();
									else if (cf == "bone.0.posz") co.pos0.z = parseF();
									else if (cf == "bone.1.name") co.bone1 = val;
									else if (cf == "bone.1.posx") co.pos1.x = parseF();
									else if (cf == "bone.1.posy") co.pos1.y = parseF();
									else if (cf == "bone.1.posz") co.pos1.z = parseF();
								}
							}
						}
					}
				}
				else if (rest.rfind("node.", 0) == 0)
				{
					const std::string nr = rest.substr(5);
					if (nr == "length")
					{
						const int n = std::clamp(parseI(), 0, 64);
						if (static_cast<int>(ch.nodes.size()) < n) ch.nodes.resize(n,ch.defaults);
					}
					else
					{
						const size_t dn = nr.find('.');
						if (dn != std::string::npos)
						{
							const int idx = std::atoi(nr.substr(0, dn).c_str());
							if (idx >= 0 && idx < 64)
							{
								if (static_cast<int>(ch.nodes.size()) <= idx) ch.nodes.resize(idx + 1,ch.defaults);
								auto& masks = nodeExplicitMasks[chainKey];
								if (static_cast<int>(masks.size()) <= idx) masks.resize(idx + 1, 0u);
								auto& nd = ch.nodes[idx];
								const std::string nf = nr.substr(dn + 1);
								if (nf == "coli_r") { nd.coliR = parseF(); masks[idx] |= 1u; }
								else if (nf == "weight") nd.weight = parseF();
								else if (nf == "inertial_cancel") nd.inertialCancel = parseF();
								else if (nf == "hinge_ymin") { nd.hingeYMin = parseF(); masks[idx] |= 2u; }
								else if (nf == "hinge_ymax") { nd.hingeYMax = parseF(); masks[idx] |= 4u; }
								else if (nf == "hinge_zmin") { nd.hingeZMin = parseF(); masks[idx] |= 8u; }
								else if (nf == "hinge_zmax") { nd.hingeZMax = parseF(); masks[idx] |= 16u; }
							}
						}
					}
				}
			}
			// Apply root.* defaults to any node fields that were not explicitly authored
			// (ext_skp_*.txt files are sorted alphabetically so node.* appears before root.*!)
			for (const auto& ck : touchedChains)
			{
				auto& ch = chains[ck];
				auto itM = nodeExplicitMasks.find(ck);
				for (size_t ni = 0; ni < ch.nodes.size(); ++ni)
				{
					const u32 mask = (itM != nodeExplicitMasks.end() && ni < itM->second.size()) ? itM->second[ni] : 0u;
					auto& nd = ch.nodes[ni];
					if (!(mask & 1u)) nd.coliR = ch.defaults.coliR;
					if (!(mask & 2u)) nd.hingeYMin = ch.defaults.hingeYMin;
					if (!(mask & 4u)) nd.hingeYMax = ch.defaults.hingeYMax;
					if (!(mask & 8u)) nd.hingeZMin = ch.defaults.hingeZMin;
					if (!(mask & 16u)) nd.hingeZMax = ch.defaults.hingeZMax;
				}
			}
			return loaded > 0;
		}

		// Match a bone chain prefix like "j_tail_r" or "j_hair_f01" to "c_tail_r_osg" or "c_hair_f01_osg"
		const SkinParamChain* FindForBonePrefix(const std::string& bonePrefix) const
		{
			const std::string low = ToLowerStr(bonePrefix);
			std::vector<std::string> candidates;
			candidates.push_back(low + "_osg");
			candidates.push_back(low);
			if (low.size() > 2 && low[0] == 'j' && low[1] == '_')
			{
				const std::string cVar = "c_" + low.substr(2);
				candidates.push_back(cVar + "_osg");
				candidates.push_back(cVar);
			}
			for (const auto& cand : candidates)
			{
				auto it = chains.find(cand);
				if (it != chains.end()) return &it->second;
			}
			// Deterministic fuzzy match: pick the shortest matching chain key
			const std::string stem = (low.size() > 2 && (low[1] == '_')) ? low.substr(2) : low;
			const SkinParamChain* best = nullptr;
			size_t bestLen = SIZE_MAX;
			for (const auto& [k, ch] : chains)
			{
				if (k.find(stem) != std::string::npos && k.size() < bestLen)
				{
					best = &ch;
					bestLen = k.size();
				}
			}
			return best;
		}
	};

	// =========================================================================
	// 4. Authentic SEGA Project DIVA Character Rig + Real OSAGE Physics Solver
	// =========================================================================
	// OPD stores one parent-space endpoint per OSG joint. Each axis has
	// a fixed-point exponent, even samples and odd absolute frame markers.
	struct OsagePlayback
	{
		struct Key { u16 frame; int16_t value; };
		struct Axis {
			std::vector<Key> keys;
			float scale = 1;
			mutable size_t lastKeyIdx = 0;
			float Sample(float time) const {
				const size_t n = keys.size();
				if (n == 0) return 0.0f;
				if (!std::isfinite(time) || time <= keys.front().frame) { lastKeyIdx = 0; return keys.front().value * scale; }
				if (time >= keys.back().frame) { lastKeyIdx = n - 1; return keys.back().value * scale; }
				size_t idx = lastKeyIdx;
				if (idx + 1 < n && time >= keys[idx].frame)
				{
					if (time < keys[idx + 1].frame)
					{
						const auto& lo = keys[idx];
						const auto& hi = keys[idx + 1];
						return glm::mix(float(lo.value), float(hi.value), (time - lo.frame) / (hi.frame - lo.frame)) * scale;
					}
					if (idx + 2 < n && time < keys[idx + 2].frame)
					{
						++idx;
						lastKeyIdx = idx;
						const auto& lo = keys[idx];
						const auto& hi = keys[idx + 1];
						return glm::mix(float(lo.value), float(hi.value), (time - lo.frame) / (hi.frame - lo.frame)) * scale;
					}
				}
				const auto hi = std::upper_bound(keys.begin(), keys.end(), time,
					[](float t, const Key& k) { return t < k.frame; });
				if (hi == keys.begin()) { lastKeyIdx = 0; return keys.front().value * scale; }
				const size_t loIdx = static_cast<size_t>((hi - keys.begin()) - 1);
				lastKeyIdx = loIdx;
				const auto& lo = keys[loIdx];
				if (hi == keys.end()) return lo.value * scale;
				return glm::mix(float(lo.value), float(hi->value), (time - lo.frame) / (hi->frame - lo.frame)) * scale;
			}
		};
		std::vector<std::array<Axis,3>> nodes;
		bool Read(const u8* data, size_t size, size_t expected)
		{
			if (!data || size < 20 || !expected || expected > 4096 || MotClip::ReadU32(data) != 0) return false;
			const u32 frames = MotClip::ReadU32(data+12);
			auto word = [&](size_t i) { return unsigned(data[i]) | (unsigned(data[i+1]) << 8); };
			if (!frames || frames > 32768 || word(16) != expected) return false;
			size_t cursor = 20;
			nodes.resize(expected);
			for (auto& node : nodes) for (auto& axis : node) {
				if (size-cursor < 4) return false;
				const unsigned count = word(cursor), shift = word(cursor+2);
				cursor += 4;
				if (!count || shift > 31 || count > (size-cursor)/2) return false;
				axis.scale = std::ldexp(1.f, -int(shift));
				axis.keys.reserve(std::min(count,frames));
				unsigned frame = 0;
				for (unsigned i=0; i<count; ++i, cursor+=2) {
					const unsigned value = word(cursor);
					if (value & 1) {
						if (!i || (value>>1) < frame || (value>>1) >= frames || i+1 == count) return false;
						frame = value>>1;
					} else {
						if (frame >= frames) return false;
						axis.keys.push_back({u16(frame++),int16_t(value)});
					}
				}
				if (axis.keys.empty() || frame != frames) return false;
			}
			return cursor == size;
		}
	};

	class DivaHumanoidRig
	{
	public:
		struct ObjBoneInfo
		{
			std::string name;
			std::string parentName;
			mat4 bindWorld { 1.0f };
			mat4 invBind { 1.0f };
			mat4 localFromParent { 1.0f }; // inv(parentBindWorld) * bindWorld
		};

		struct OsageChain
		{
			std::string prefix;
			std::string parentBone;
			std::vector<std::string> boneNames;
			std::vector<mat4> restBindWorld;
			std::vector<f32> segLengths;

			// Simulation state (world positions & previous positions for Verlet integration)
			std::vector<vec3> curPos;
			std::vector<vec3> prevPos;
			vec3 prevRootPos { 0.0f };
			bool initialized = false;
			bool linked = false;
			bool skirt = false;
			bool upperGarment = false;
			mat4 previousPelvis{1.0f};
			std::vector<vec3> skirtRest;

			// Cohesive tether for child hair sub-locks rooted on another hair chain
			// (e.g. c_tail_l_u/u2/f2/b rooted on c_tail_l_osg) so arms never split them apart.
			size_t parentHairChain = size_t(-1);
			size_t parentHairJoint = 0;
			std::vector<f32> parentBindSep;

			// SkinParam physics properties
			bool hasSkinParam = false;
			SkinParamChain param;
			bool isHair = false;
			bool ignoreArmColliders = false;
			bool chest = false;
			bool bodyContacts = true;
            void ConfigureBodyContacts(const std::string& /*prefix*/) {
                // Authentic Project DIVA OSAGE: keep all authored ext_skp_*.txt body colliders
                // (head/face/chest/shoulder/arm/leg capsules) enabled for both hair and cloth!
                bodyContacts = true;
            }
			mat4 forceFrame = mat4(1);
			mat4 initialFrame = mat4(1);
			size_t contactChain = size_t(-1);
			bool isLongHair = false;
			size_t nodeStart = 0;
			std::vector<OsageParent> helpers;
			mat4 helperBindInverse{1};
			bool animatedHelper = false;
			bool playing = false;
			std::unordered_map<int, size_t> playback;

			struct ResolvedColi
			{
				i32 type = 0; // 1=ball, 2=capsule, 3=plane, 4=ellipse
				vec3 p0 { 0.0f };
				vec3 p1 { 0.0f }; // capsule/ellipse end or normalized plane normal
				f32 radius = 0.0f;
			};
			std::vector<ResolvedColi> resolvedColis;
		};

		void SetBoneData(const BoneDataSkeleton* skel)
		{
			boneData = skel;
		}

		void SetWind(const vec3& acceleration) { windAcceleration=acceleration; }

		// Moves the eyes (eyeballs, highlights, eyelids, lashes) relative to the head.
		// Offsets are metres in head space: x = up, y = forward, z = side (+ toward the character's left).
		void SetEyeOffset(const vec3& left, const vec3& right)
		{
			eyeOffset[0] = left;
			eyeOffset[1] = right;
		}

		void SetSkinParams(const SkinParamDatabase* sp)
		{
			skinParams = sp;
		}

		void SetStageCollision(const StageCollisionData* sc)
		{
			stageColi = sc;
		}

		void SetMoveCancelOverride(f32 v)
		{
			moveCancelOverride = std::clamp(v, 0.0f, 1.0f);
		}

		vec3 GroundPivot() const
		{
			// CHARA_SIZE scales character height relative to the world ground plane (y=0),
			// keeping XZ centered under the performer (n_hara_cp) so elevated motions
			// (e.g. pv_623 STGPV623S02 screens) scale vertically into each monitor frame.
			vec3 p(lastMotionOrigin.x, 0.0f, lastMotionOrigin.z);
			if (auto it = boneWorld.find("n_hara_cp"); it != boneWorld.end())
			{
				p.x = it->second[3].x;
				p.z = it->second[3].z;
			}
			else if (auto it2 = boneWorld.find("kl_kosi_etc_wj"); it2 != boneWorld.end())
			{
				p.x = it2->second[3].x;
				p.z = it2->second[3].z;
			}
			return p;
		}

		void Clear()
		{
			objBones.clear();
			definitions.clear();
			playbacks.clear();
			surfaces.clear();
			links.clear();
			boneWorld.clear();
			boneDelta.clear();
			osageChains.clear();
			paletteNameCache.clear();
			paletteIdxCache.clear();
			boneNameToIdx.clear();
			boneDeltaVec.clear();
			cdExSourceCache.clear();
			cachedEyeBones.clear();
			cachedEyeBonesObjCount = SIZE_MAX;
			exNodes.clear();
			boneLocalTrans.clear();
			boneLocalRotRad.clear();
			lastEvalHadMotion = false;
			lastEvalFrame = -1e9f;
			diagLogged = false;
		}

		// Register all bones & exact ParentID relationships from loaded character module ObjSets
		void RegisterObjSet(const Comfy::Graphics::ObjSet& objSet, const std::vector<OsageDefinition>& blocks,
			size_t selected=size_t(-1), const std::vector<ExNodeDefinition>* extraExNodes = nullptr)
		{
			for (const auto& def:blocks) if (selected==size_t(-1) || def.objectIndex==selected)
				definitions.push_back(def);
			if (extraExNodes)
			{
				for (const auto& en : *extraExNodes)
					if (selected == size_t(-1) || en.objectIndex == selected)
						exNodes.push_back(en);
			}
			for (size_t oi=0;oi<objSet.Objects.size();oi++)
			{
				if (selected!=size_t(-1) && selected!=oi) continue;
				const auto& obj=objSet.Objects[oi];
				if (!obj.Skeleton.has_value()) continue;
				const auto& bones = obj.Skeleton->Bones;

				// Build local map of BoneID -> index for ParentID resolution inside this object
				std::unordered_map<u32, size_t> idToIdx;
				for (size_t i = 0; i < bones.size(); ++i)
					idToIdx[static_cast<u32>(bones[i].ID)] = i;

				std::vector<mat4> invBinds(bones.size(), mat4(1.0f));
				std::vector<mat4> bindWorlds(bones.size(), mat4(1.0f));
				for (size_t i = 0; i < bones.size(); ++i)
				{
					mat4 invBind = bones[i].Transform;
					const vec3 col3(invBind[3][0], invBind[3][1], invBind[3][2]);
					const vec3 row3(invBind[0][3], invBind[1][3], invBind[2][3]);
					if (glm::length(row3) > 1e-4f && glm::length(col3) < 1e-4f)
						invBind = glm::transpose(invBind);
					invBinds[i] = invBind;
					bindWorlds[i] = glm::inverse(invBind);
				}

				for (size_t i = 0; i < bones.size(); ++i)
				{
					const std::string& bn = bones[i].Name;
					if (bn.empty()) continue;
					if (objBones.find(bn) != objBones.end()) continue;

					ObjBoneInfo info;
					info.name = bn;
					info.invBind = invBinds[i];
					info.bindWorld = bindWorlds[i];

					const u32 pid = static_cast<u32>(bones[i].ParentID);
					if (pid != 0xFFFFFFFFu)
					{
						auto itP = idToIdx.find(pid);
						if (itP != idToIdx.end() && itP->second != i)
						{
							info.parentName = bones[itP->second].Name;
							info.localFromParent = invBinds[itP->second] * bindWorlds[i];
						}
					}
					if (selected==size_t(-1) || !objBones.count(bn)) objBones[bn] = std::move(info);
				}
			}
		}

		// Bind offsets preserve the original twist while neighbouring chains bend.
		struct SurfaceFrame {
			std::string bones[5];
			size_t tips[5]={}; // one-based chain indices for unweighted endpoints
			mat3 offset{1.f};
		};
		std::vector<SurfaceFrame> surfaces;

		static bool SurfaceBasis(const vec3* p,mat3& basis)
		{
			vec3 down=p[2]-p[1];
			if (glm::dot(down,down)<=1e-6f) return false;
			down=glm::normalize(down);
			vec3 normal=glm::cross(p[4]-p[3],down);
			if (glm::dot(normal,normal)<=1e-6f) return false;
			normal=glm::normalize(normal);
			basis=mat3(glm::cross(down,normal),normal,down);
			return true;
		}

		void ResolveSurfaceFrames(const std::unordered_map<std::string,size_t>& byName)
		{
			surfaces.clear();
			for (const auto& ch:osageChains) for (const auto& ref:ch.param.normalRefs) {
				SurfaceFrame frame;
				vec3 bind[5];
				bool valid=true;
				for (int k=0;k<5;k++) {
					auto& pt=ref.points[k];
					auto it=byName.find(pt.chain);
					if (it!=byName.end() && size_t(pt.index)<osageChains[it->second].boneNames.size())
						frame.bones[k]=osageChains[it->second].boneNames[pt.index];
					else if (k && it!=byName.end() && size_t(pt.index)==osageChains[it->second].boneNames.size()) {
						const auto& chain=osageChains[it->second];
						frame.tips[k]=it->second+1;
						frame.bones[k]=chain.boneNames.front();
						bind[k]=vec3(chain.restBindWorld.back()[3]);
						continue;
					}
					else if (k) frame.bones[k]=frame.bones[0];
					else {valid=false;break;}
					bind[k]=vec3(objBones.at(frame.bones[k]).bindWorld[3]);
				}
				mat3 basis;
				if (!valid || !SurfaceBasis(bind,basis)) continue;
				frame.offset=glm::transpose(basis)*mat3(objBones.at(frame.bones[0]).bindWorld);
				surfaces.push_back(std::move(frame));
			}
			if (std::getenv("PV_TRACE")) std::printf("[OSG_NORMAL] resolved=%zu\n",surfaces.size());
		}

		void UpdateSurfaceFrames()
		{
			for (const auto& frame:surfaces) {
				vec3 p[5];
				bool valid=true;
				for (int k=0;k<5;k++) {
					auto node=boneWorld.find(frame.bones[k]);
					if (node==boneWorld.end()) {valid=false;break;}
					p[k]=vec3(node->second[3]);
					if (frame.tips[k]) {
						const auto& positions=osageChains[frame.tips[k]-1].curPos;
						if (positions.empty()) {valid=false;break;}
						p[k]+=positions.back()-positions.front();
					}
				}
				mat3 basis;
				if (!valid || !SurfaceBasis(p,basis)) continue;
				const auto& name=frame.bones[0];
				mat4 result(basis*frame.offset);
				result[3]=vec4(p[0],1);
				boneWorld[name]=result;
				boneDelta[name]=result*objBones.at(name).invBind;
			}
		}

		void FinalizeRig()
		{
			// Some shoe meshes (including MIK 138) omit the toe helper parent.
			// Preserve the bind offset instead of falling through to the torso.
			for (const char* side : { "l", "r" }) {
				const std::string suffix = std::string(side) + "_wj_ex";
				auto toe = objBones.find("n_toe_" + suffix);
				if (toe == objBones.end() || !toe->second.parentName.empty()) continue;
				auto ankle = objBones.find("n_nude_asi_" + suffix);
				if (ankle == objBones.end()) continue;
				toe->second.parentName = ankle->first;
				toe->second.localFromParent = ankle->second.invBind * toe->second.bindWorld;
			}
			// Build set of canonical skeleton bones from bone_data.bin + custom ExData (EXP/CNS) nodes
			std::unordered_set<std::string> skelBoneSet;
			if (boneData)
			{
				for (const auto& s : boneData->objNames) skelBoneSet.insert(s);
				for (const auto& s : boneData->motNames) skelBoneSet.insert(s);
			}
			for (const auto& en : exNodes)
				if (!en.name.empty()) skelBoneSet.insert(en.name);

			// Read ordered OSG nodes, including two-digit skirt names and branches on other chains.
			osageChains.clear();
			std::unordered_set<std::string> registered;
			for (const auto& block : definitions)
			{
				if (block.joints.empty() || !registered.insert(block.joints.front()).second) continue;
				const auto& nodes = block.joints;
				// Unweighted intermediate nodes are absent from the mesh's palette.
				// Reconstruct them from the nearest weighted joint and the OSG lengths.
				size_t anchor = 0;
				while (anchor < nodes.size() && !objBones.count(nodes[anchor])) ++anchor;
				if (anchor == nodes.size()) continue;
				auto addLink = [&](size_t i, size_t from, float dx) {
					if (objBones.count(nodes[i])) return;
					ObjBoneInfo bi;
					bi.name = nodes[i];
					bi.bindWorld = glm::translate(objBones.at(nodes[from]).bindWorld, vec3(dx, 0, 0));
					bi.invBind = glm::inverse(bi.bindWorld);
					objBones.emplace(bi.name, bi);
				};
				for (size_t i = anchor; i > 0; --i) addLink(i - 1, i, -block.lengths[i - 1]);
				for (size_t i = anchor + 1; i < nodes.size(); ++i) addLink(i, i - 1, block.lengths[i - 1]);
				const auto& first = nodes.front();
				const auto suffix = first.rfind('_', first.size() > 3 ? first.size() - 4 : 0);
				const auto prefix = first.substr(0, suffix);
				const SkinParamChain* spChain = skinParams ? skinParams->FindForBonePrefix(block.name) : nullptr;
				if (!spChain && skinParams) spChain = skinParams->FindForBonePrefix(prefix);
				const std::string low = SkinParamDatabase::ToLowerStr(prefix);
				const bool isHair = (low.find("hair") != std::string::npos || low.find("kami") != std::string::npos ||
				    low.find("twin") != std::string::npos || low.find("tail") != std::string::npos ||
				    low.find("atama") != std::string::npos || low.find("mimi") != std::string::npos ||
				    low.find("hat") != std::string::npos || low.find("poni") != std::string::npos ||
				    low.find("side") != std::string::npos || low.find("bang") != std::string::npos);
				std::string parentBone = block.parent;
				if (parentBone.empty() || !objBones.count(parentBone) || (!skelBoneSet.count(parentBone) && !registered.count(parentBone) && objBones.at(parentBone).parentName.empty() && parentBone.find("_wj_ex") != std::string::npos))
					parentBone = FindSkeletonAncestor(nodes[0], skelBoneSet);
				if (parentBone.empty())
				{
					if (isHair) parentBone = "j_kao_wj";
					else if (low.find("sode") != std::string::npos || low.find("sleeve") != std::string::npos)
						parentBone = (low.find("_l") != std::string::npos) ? "j_ude_l_wj" : "j_ude_r_wj";
					else
					{
						const f32 y0 = low.find("skirt") != std::string::npos ? 0.0f : objBones.at(nodes[0]).bindWorld[3].y;
						parentBone = (y0 > 1.05f) ? "kl_mune_b_wj" : "kl_kosi_etc_wj";
					}
				}

				OsageChain ch;
				ch.prefix = prefix;
				ch.nodeStart = block.nodeStart;
				ch.helpers = block.helpers;
				mat4 helperBind(1);
				for (const auto& helper : ch.helpers) {
					helperBind = glm::translate(helperBind, helper.translation) * EulerZYX(helper.rotation);
					if (!helper.drivers.empty()) ch.animatedHelper = true;
				}
				ch.helperBindInverse = RigidInverse(helperBind);
				const auto chainName = SkinParamDatabase::ToLowerStr(block.name);
				auto hasAny = [](const std::string& s, std::initializer_list<const char*> needles) {
					for (const char* ndl : needles) if (s.find(ndl) != std::string::npos) return true;
					return false;
				};
				ch.upperGarment = hasAny(low, { "jacket", "coat", "vest", "shirt", "blouse", "cardigan", "blazer", "hoodie" }) ||
					hasAny(chainName, { "jacket", "coat", "vest", "shirt", "blouse", "cardigan", "blazer", "hoodie" });
				ch.skirt = ch.upperGarment ||
					hasAny(low, { "skirt", "dress", "suso", "hakama", "kimono", "onepiece", "apron", "frill", "robe", "cape" }) ||
					hasAny(chainName, { "skirt", "dress", "suso", "hakama", "kimono", "onepiece", "apron", "frill", "robe", "cape" });
				ch.parentBone = parentBone;
				const bool isHeadAccessory =
					hasAny(low, { "hat", "mimi", "ear", "ribbon", "veil", "hood", "cap", "beret", "crown", "headphone", "glass", "scarf", "collar", "tie", "acc" }) ||
					hasAny(chainName, { "hat", "mimi", "ear", "ribbon", "veil", "hood", "cap", "beret", "crown", "headphone", "glass", "scarf", "collar", "tie", "acc" });
				const bool isNamedHair =
					hasAny(low, { "hair", "kami", "twin", "tail", "poni", "bang", "ahoge", "maegami", "yokogami", "usirogami", "mhair", "fhair", "level_" }) ||
					hasAny(chainName, { "hair", "kami", "twin", "tail", "poni", "bang", "ahoge", "maegami", "yokogami", "usirogami", "mhair", "fhair", "level_" });
				const bool isHeadHair = (!isHeadAccessory && !ch.skirt && !ch.upperGarment) &&
					(isNamedHair || parentBone == "j_kao_wj");
				ch.isHair = isHair || isHeadHair;
				ch.ignoreArmColliders = isHeadHair;
				ch.chest = hasAny(chainName, { "mune_l", "mune_r", "opai", "oppai", "bust", "breast" }) ||
					hasAny(low, { "mune_l", "mune_r", "opai", "oppai", "bust", "breast" });
				if (spChain)
				{
					ch.hasSkinParam = true;
					ch.param = *spChain;

				}
				else
				{
					ch.param.force = isHair ? 0.022f : 0.018f;
					ch.param.forceGain = 0.8f;
					ch.param.friction = 0.75f;
					ch.param.airRes = 0.45f;
					ch.param.stiffness = isHair ? 0.15f : 0.25f;
				}

				ch.forceFrame = EulerZYX(vec3(block.rotation[0],block.rotation[1],block.rotation[2]))
					* EulerZYX(glm::radians(vec3(0,ch.param.rotY,ch.param.rotZ)));
				ch.initialFrame = EulerZYX(vec3(block.rotation[0],block.rotation[1],block.rotation[2]))
					* EulerZYX(glm::radians(vec3(0,ch.param.rotY+ch.param.initRotY,ch.param.rotZ+ch.param.initRotZ)));
				if (ch.hasSkinParam && ch.param.nodes.size()<nodes.size())
					ch.param.nodes.resize(nodes.size(),ch.param.defaults);
				ch.boneNames = nodes;
				ch.segLengths.push_back(0);
				for (size_t i = 0; i < nodes.size(); ++i)
				{
					ch.restBindWorld.push_back(objBones.at(nodes[i]).bindWorld);
					ch.segLengths.push_back(block.lengths[i]);
				}
				const mat4 tip = glm::translate(ch.restBindWorld.back(), vec3(block.lengths.back(), 0, 0));
				ch.restBindWorld.push_back(tip);
				ch.ConfigureBodyContacts(low);
                ch.isLongHair = ch.isHair && ch.restBindWorld.size() >= 5 && ch.param.nodes.size() == ch.restBindWorld.size() - 1 &&
					std::all_of(ch.param.nodes.begin(), ch.param.nodes.end(), [](const auto& node) {
						return node.hingeYMin <= -170 && node.hingeYMax >= 170 && node.hingeZMin <= -170 && node.hingeZMax >= 170;
					});
				if (std::getenv("PV_TRACE"))
					std::printf("[OSG] %s parent=%s first=%s joints=%zu tip=%.4f param=%s\n",
						block.name.c_str(), parentBone.c_str(), first.c_str(), nodes.size(), block.lengths.back(), ch.param.name.c_str());
				osageChains.push_back(std::move(ch));
			}

			boneWorld.reserve(512);
			boneDelta.reserve(512);
			paletteNameCache.clear();
			paletteIdxCache.clear();
			boneNameToIdx.clear();
			boneDeltaVec.clear();
			cdExSourceCache.clear();
			cachedEyeBones.clear();
			cachedEyeBonesObjCount = SIZE_MAX;
			lastEvalHadMotion = false;

			links.clear();
			std::unordered_map<std::string, size_t> byName;
			for (size_t i = 0; i < osageChains.size(); ++i)
				if (!osageChains[i].param.name.empty())
					byName[SkinParamDatabase::ToLowerStr(osageChains[i].param.name)] = i;
			for (size_t i = 0; i < osageChains.size(); ++i)
				if (const auto& name=osageChains[i].param.collisionTarget; !name.empty() && byName.count(name) && byName.at(name)!=i) {
					osageChains[i].contactChain=byName.at(name);
					if (std::getenv("PV_TRACE")) std::printf("[OSG_CONTACT] %s -> %s\n",osageChains[i].param.name.c_str(),name.c_str());
				}
			// Detect child hair sub-locks rooted on a parent hair chain (e.g. c_tail_l_u -> j_tail_l_008_wj)
			// and record their bind-pose separation so they stay cohesively bundled with the parent lock.
			for (size_t i = 0; i < osageChains.size(); ++i)
			{
				auto& ch = osageChains[i];
				if (!ch.isHair || ch.parentBone.empty()) continue;
				for (size_t p = 0; p < osageChains.size(); ++p)
				{
					if (p == i || !osageChains[p].isHair) continue;
					const auto& pBones = osageChains[p].boneNames;
					auto itJ = std::find(pBones.begin(), pBones.end(), ch.parentBone);
					if (itJ == pBones.end()) continue;
					ch.parentHairChain = p;
					ch.parentHairJoint = static_cast<size_t>(std::distance(pBones.begin(), itJ));
					ch.parentBindSep.resize(ch.restBindWorld.size(), 0.0f);
					const auto& pRest = osageChains[p].restBindWorld;
					for (size_t k = 0; k < ch.restBindWorld.size(); ++k)
					{
						const size_t pIdx = std::min(ch.parentHairJoint + k, pRest.size() - 1);
						ch.parentBindSep[k] = glm::length(vec3(ch.restBindWorld[k][3]) - vec3(pRest[pIdx][3]));
					}
					break;
				}
			}
			for (size_t i = 0; i < osageChains.size(); ++i)
				for (const auto& link : osageChains[i].param.links)
				{
					auto other = byName.find(link.target);
					if (other == byName.end() || other->second == i || link.start < 0 || link.end < 0) continue;
                    if (osageChains[i].bodyContacts != osageChains[other->second].bodyContacts) continue;
					const size_t a = size_t(link.start) + 1, b = size_t(link.end) + 1;
					const auto& left = osageChains[i].restBindWorld;
					const auto& right = osageChains[other->second].restBindWorld;
					if (a >= left.size() || b >= right.size()) continue;
					const float width = glm::length(vec3(left[a][3] - right[b][3]));
					links.push_back({i, other->second, a, b, width});
					osageChains[i].linked = osageChains[other->second].linked = true;
				}
			ResolveSurfaceFrames(byName);
			std::printf("[PV3D] OSG cross-links: %zu\n", links.size());
			std::printf("[PV3D] Rig finalized: %zu objBones, %zu OSAGE chains (%zu with ext_skp params)\n",
				objBones.size(), osageChains.size(),
				std::count_if(osageChains.begin(), osageChains.end(), [](const OsageChain& c) { return c.hasSkinParam; }));
			lastEvalFrame = -1e9f;
		}

		bool AddPlayback(int motion, size_t object, const std::vector<OsageDefinition>& blocks, const u8* data, size_t size)
		{
			OsagePlayback track;
			size_t matched = 0;
			for (const auto& block : blocks) {
				if (block.objectIndex != object || block.joints.empty()) continue;
				if (track.nodes.empty() && !track.Read(data, size, block.nodeTotal)) return false;
				for (auto& chain : osageChains) {
					// Recorded positions bake in body impacts. Hair needs live simulation.
                    if (!chain.bodyContacts) continue;
                    if (chain.boneNames != block.joints || chain.nodeStart + chain.boneNames.size() > track.nodes.size()) continue;
					if (chain.playback.emplace(motion, playbacks.size()).second) ++matched;
				}
			}
			if (!matched) return false;
			playbacks.push_back(std::move(track));
			return true;
		}

		void ResetPhysics()
		{
			for (auto& ch : osageChains) ch.initialized = false;
			lastEvalFrame = -1e9f;
		}

		static mat4 EulerZYX(vec3 r)
		{
			const f32 cx = std::cos(r.x), sx = std::sin(r.x);
			const f32 cy = std::cos(r.y), sy = std::sin(r.y);
			const f32 cz = std::cos(r.z), sz = std::sin(r.z);
			mat4 m(1.0f);
			m[0][0] = cz * cy;
			m[0][1] = sz * cy;
			m[0][2] = -sy;
			m[1][0] = cz * sy * sx - sz * cx;
			m[1][1] = sz * sy * sx + cz * cx;
			m[1][2] = cy * sx;
			m[2][0] = cz * sy * cx + sz * sx;
			m[2][1] = sz * sy * cx - cz * sx;
			m[2][2] = cy * cx;
			return m;
		}

		static mat4 RotationFromTo(vec3 fromDir, vec3 toDir)
		{
			const f32 lf = glm::length(fromDir), lt = glm::length(toDir);
			if (lf < 1e-6f || lt < 1e-6f) return mat4(1.0f);
			fromDir /= lf;
			toDir /= lt;
			const f32 d = std::clamp(glm::dot(fromDir, toDir), -1.0f, 1.0f);
			if (d > 0.9999f) return mat4(1.0f);
			if (d < -0.9999f)
			{
				vec3 ortho = (std::abs(fromDir.x) < 0.9f) ? vec3(1, 0, 0) : vec3(0, 1, 0);
				vec3 axis = glm::normalize(glm::cross(fromDir, ortho));
				return glm::rotate(mat4(1.0f), 3.14159265f, axis);
			}
			vec3 axis = glm::normalize(glm::cross(fromDir, toDir));
			return glm::rotate(mat4(1.0f), std::acos(d), axis);
		}

		static mat4 RigidInverse(const mat4& m)
		{
			const mat3 rt = glm::transpose(mat3(m));
			const vec3 t = vec3(m[3]);
			mat4 inv(rt);
			inv[3] = vec4(-(rt * t), 1.0f);
			return inv;
		}

		// SEGA Type 4 (1-bone aim IK: cl_mune -> j_mune_wj/e_mune_cp, cl_kao -> j_kao_wj/e_kao_cp)
		// Uses Rz(atan2(y, x)) * Ry(-atan2(z, hypot(x, y))) which aligns +X toward target with zero gimbal flip!
		static void SolveType4Aim(
			const mat4& parentWorld, vec3 pos0, f32 lenX, vec3 clRot, vec3 targetWorld,
			mat4& outCl, mat4& outJ, mat4& outE)
		{
			outCl = parentWorld * glm::translate(mat4(1.0f), pos0) * EulerZYX(clRot);
			const vec3 lt = vec3(RigidInverse(outCl) * vec4(targetWorld, 1.0f));
			const f32 d = glm::length(lt);
			if (d < 1e-5f)
			{
				outJ = outCl;
			}
			else
			{
				const f32 rz = std::atan2(lt.y, lt.x);
				const f32 ry = -std::atan2(lt.z, std::hypot(lt.x, lt.y));
				outJ = outCl * glm::rotate(mat4(1.0f), rz, vec3(0, 0, 1)) * glm::rotate(mat4(1.0f), ry, vec3(0, 1, 0));
			}
			outE = outJ * glm::translate(mat4(1.0f), vec3(lenX, 0.0f, 0.0f));
		}

		// SEGA Type 5 (2-bone Arm IK with pole vector tl_up_kata_l / tl_up_kata_r)
		static void SolveType5ArmIK(
			const mat4& parentWorld, vec3 pos0, f32 L1, f32 L2, vec3 cRot,
			vec3 targetWorld, const vec3* poleWorld,
			mat4& outC, mat4& outJ1, mat4& outJ2, mat4& outE)
		{
			outC = parentWorld * glm::translate(mat4(1.0f), pos0) * EulerZYX(cRot);
			const mat4 invC = RigidInverse(outC);
			const vec3 lt = vec3(invC * vec4(targetWorld, 1.0f));
			const f32 dRaw = glm::length(lt);
			if (dRaw < 1e-5f)
			{
				outJ1 = outC;
				outJ2 = outJ1 * glm::translate(mat4(1.0f), vec3(L1, 0.0f, 0.0f));
				outE = outJ2 * glm::translate(mat4(1.0f), vec3(L2, 0.0f, 0.0f));
				return;
			}
			const vec3 dx = lt / dRaw;
			vec3 up(0.0f, 1.0f, 0.0f);
			if (poleWorld)
			{
				const vec3 lp = vec3(invC * vec4(*poleWorld, 1.0f));
				vec3 proj = lp - dx * glm::dot(lp, dx);
				if (glm::length(proj) > 1e-5f) up = glm::normalize(proj);
			}
			else
			{
				vec3 proj = up - dx * glm::dot(up, dx);
				if (glm::length(proj) > 1e-5f) up = glm::normalize(proj);
				else up = vec3(0.0f, 0.0f, 1.0f);
			}
			vec3 za = glm::cross(dx, up);
			if (glm::length(za) < 1e-5f)
				za = glm::cross(dx, std::abs(dx.y) > 0.99f ? vec3(0,0,1) : vec3(0,1,0));
			za = glm::normalize(za);
			up = glm::cross(za, dx);

			mat4 basis(1.0f);
			basis[0] = vec4(dx, 0.0f);
			basis[1] = vec4(up, 0.0f);
			basis[2] = vec4(za, 0.0f);

			const f32 dist = std::clamp(dRaw, std::max(std::abs(L1 - L2), 1e-6f), L1 + L2);
			const f32 cosA = std::clamp((L1 * L1 + dist * dist - L2 * L2) / (2.0f * L1 * dist), -1.0f, 1.0f);
			const f32 cosB = std::clamp((L1 * L1 + L2 * L2 - dist * dist) / (2.0f * L1 * L2), -1.0f, 1.0f);
			const f32 angA = std::acos(cosA);
			const f32 angKnee = 3.14159265f - std::acos(cosB);

			// Elbow bends toward +Y (pole target tl_up_kata_l/r)
			outJ1 = outC * basis * glm::rotate(mat4(1.0f), angA, vec3(0, 0, 1));
			outJ2 = outJ1 * glm::translate(mat4(1.0f), vec3(L1, 0.0f, 0.0f)) * glm::rotate(mat4(1.0f), -angKnee, vec3(0, 0, 1));
			outE  = outJ2 * glm::translate(mat4(1.0f), vec3(L2, 0.0f, 0.0f));
		}

		// SEGA Type 6 (2-bone Leg IK: cl_momo_l / cl_momo_r -> j_momo / j_sune / e_sune_cp)
		// In cl_momo local frame (+Z = world LEFT, -Y = world FORWARD), aim via Rz*Ry then bend knee toward -Y around +Z!
		static void SolveType6LegIK(
			const mat4& parentWorld, vec3 pos0, f32 L1, f32 L2, vec3 clRot, vec3 targetWorld,
			mat4& outCl, mat4& outJ1, mat4& outJ2, mat4& outE)
		{
			outCl = parentWorld * glm::translate(mat4(1.0f), pos0) * EulerZYX(clRot);
			const vec3 lt = vec3(RigidInverse(outCl) * vec4(targetWorld, 1.0f));
			const f32 dRaw = glm::length(lt);
			if (dRaw < 1e-5f)
			{
				outJ1 = outCl;
				outJ2 = outJ1 * glm::translate(mat4(1.0f), vec3(L1, 0.0f, 0.0f));
				outE = outJ2 * glm::translate(mat4(1.0f), vec3(L2, 0.0f, 0.0f));
				return;
			}
			const f32 rz = std::atan2(lt.y, lt.x);
			const f32 ry = -std::atan2(lt.z, std::hypot(lt.x, lt.y));
			const mat4 aimM = outCl * glm::rotate(mat4(1.0f), rz, vec3(0, 0, 1)) * glm::rotate(mat4(1.0f), ry, vec3(0, 1, 0));

			const f32 dist = std::clamp(dRaw, std::max(std::abs(L1 - L2), 1e-6f), L1 + L2);
			const f32 cosA = std::clamp((L1 * L1 + dist * dist - L2 * L2) / (2.0f * L1 * dist), -1.0f, 1.0f);
			const f32 cosB = std::clamp((L1 * L1 + L2 * L2 - dist * dist) / (2.0f * L1 * L2), -1.0f, 1.0f);
			const f32 angA = std::acos(cosA);
			const f32 angKnee = 3.14159265f - std::acos(cosB);

			// Knee bends toward -Y (world FORWARD) around +Z (world LEFT)
			outJ1 = aimM * glm::rotate(mat4(1.0f), -angA, vec3(0, 0, 1));
			outJ2 = outJ1 * glm::translate(mat4(1.0f), vec3(L1, 0.0f, 0.0f)) * glm::rotate(mat4(1.0f), angKnee, vec3(0, 0, 1));
			outE  = outJ2 * glm::translate(mat4(1.0f), vec3(L2, 0.0f, 0.0f));
		}

		// Evaluate authentic SEGA bone_data.bin skeleton + DSC lip-sync/blink + real SkinParam OSAGE physics!
		void Evaluate(
			const MotClip* mot, f32 frame, f32 dt,
			const mat4& charaRootTransform = mat4(1.0f),
			f32 mouthOpen = 0.0f, f32 mouthWide = 0.0f, f32 blinkAmount = 0.0f, const FacialPose& pose = {}, glm::vec2 handScale = glm::vec2(1.0f),
			const MotClip* faceMot = nullptr, int motionId = -1)
		{
			boneWorld.clear();
			boneDelta.clear();

			if (!mot || mot->frameCount == 0 || !boneData || !boneData->IsValid())
			{
				// Clean idle bind pose if no motion or bone_data
				for (const auto& [bn, bi] : objBones)
				{
					boneWorld[bn] = charaRootTransform * bi.bindWorld;
					boneDelta[bn] = charaRootTransform;
				}
				SyncBoneDeltaVec();
				return;
			}

			const f32 f = std::clamp(frame, 0.0f, static_cast<f32>(mot->frameCount - 1));
			const f32 ff = (faceMot && faceMot->frameCount > 0)
				? std::clamp(frame, 0.0f, static_cast<f32>(faceMot->frameCount - 1)) : 0.0f;

			// Both root translation and IK effectors are in the motion's global control space.
			const mat4 motionWorld = glm::translate(charaRootTransform, mot->SampleVec3("gblctr", f))
				* EulerZYX(mot->SampleVec3("kg_ya_ex", f));
			lastMotionOrigin = vec3(motionWorld[3]);
			auto xformTarget = [&](vec3 raw) { return vec3(motionWorld * vec4(raw, 1.0f)); };

			// 1. Evaluate all 185 bones of SEGA's bone_data.bin in exact dependency order!
			for (size_t i = 0; i < boneData->bones.size(); ++i)
			{
				const auto& bd = boneData->bones[i];
				mat4 parentW = motionWorld;
				if (bd.hasParent && bd.parentObjIdx < boneData->objNames.size())
				{
					const auto itP = boneWorld.find(boneData->objNames[bd.parentObjIdx]);
					if (itP != boneWorld.end()) parentW = itP->second;
				}

				if (bd.type == 3) // Root: n_hara_cp
				{
					const vec3 rootPos = mot->SampleVec3(bd.name, f, 0);
					const vec3 rootRot = mot->SampleVec3(bd.name, f, 3);
					boneWorld[bd.name] = glm::translate(motionWorld, rootPos) * EulerZYX(rootRot);
				}
				else if (bd.type == 0) // Standard Rotation bone (ZYX Euler)
				{
					vec3 rot = mot->SampleVec3(bd.name, f);
					if (bd.name.rfind("nl_",0)==0) {
						const auto& grip=pose.hands[bd.name.find("_l_")!=std::string::npos ? 0 : 1];
						rot=grip.Sample(bd.name,rot);
					}
					// Apply per-PV face motion (mot_PV*_FACE_<CHARA>) or facial/mouth expression rotations onto jaw & eyes/highlights
					if (bd.name == "kl_ago_wj")
					{
						if (faceMot && faceMot->HasNonZeroTrack(bd.name))
							rot = faceMot->SampleVec3(bd.name, ff);
						else
						{
							if (pose.face.current.clip) rot = pose.face.Sample(bd.name, rot);
							if (pose.mouth.current.clip) rot = pose.mouth.Sample(bd.name, rot);
							else if (mouthOpen > 0.01f && !mot->HasNonZeroTrack("kl_ago_wj"))
								rot.x += mouthOpen * 0.24f;
						}
					}
					else if (bd.name == "kl_eye_l" || bd.name == "kl_eye_r" ||
						bd.name == "kl_highlight_l_wj" || bd.name == "kl_highlight_r_wj")
					{
						if (faceMot && faceMot->HasNonZeroTrack(bd.name))
							rot = faceMot->SampleVec3(bd.name, ff);
						else if (pose.face.current.clip)
							rot = pose.face.Sample(bd.name, rot);
					}
					// Evaluate twist joints locally, in skeleton order, so children inherit the corrected parent.
					const auto& name = bd.name;
					const bool left = name.find("_l_") != std::string::npos;
					auto relativeTo = [&](const char* target, const mat4& origin) {
						const auto it = boneWorld.find(target);
						return it == boneWorld.end() ? vec3(0) : vec3(RigidInverse(origin) * it->second[3]);
					};
					if (name.rfind("n_sude_", 0) == 0 || name.rfind("n_ste_", 0) == 0)
					{
						const float twist = mot->SampleVec3(left ? "kl_te_l_wj" : "kl_te_r_wj", f).x;
						rot.x = name.rfind("n_ste_", 0) == 0 ? twist : std::remainder(twist, 6.2831853f) / 3;
					}
					else if (name.rfind("n_hiji_", 0) == 0 || name.rfind("n_hiza_", 0) == 0)
					{
						const bool knee = name.rfind("n_hiza_", 0) == 0;
						const char* child = knee ? (left ? "j_sune_l_wj" : "j_sune_r_wj")
							: (left ? "j_ude_l_wj" : "j_ude_r_wj");
						if (auto it = boneWorld.find(child); it != boneWorld.end())
						{
							const vec3 dir = glm::transpose(mat3(parentW)) * vec3(it->second[0]);
							rot.z = std::atan2(dir.y, dir.x) * 0.5f;
						}
					}
					else if (name.rfind("n_momo_b_", 0) == 0 || name.rfind("n_momo_c_", 0) == 0)
					{
						const vec3 thigh = mot->SampleVec3(left ? "cl_momo_l" : "cl_momo_r", f);
						rot.y = std::remainder(thigh.y + thigh.x, 6.2831853f) / 3;
					}
					else if (name == "n_hara_b_wj_ex" || name == "n_hara_c_wj_ex")
						rot.y = glm::mix(mot->SampleVec3("kl_kosi_y", f).y, mot->SampleVec3("cl_mune", f).y,
							name == "n_hara_b_wj_ex" ? 1.0f / 3 : 2.0f / 3);
					mat4 w = glm::translate(parentW, bd.pos[0]) * EulerZYX(rot);
					if (name.rfind("n_momo_a_", 0) == 0 || name == "n_hara_cd_ex")
					{
						const vec3 target = name == "n_hara_cd_ex" ? relativeTo("kl_mune_b_wj", w)
							: -relativeTo(left ? "j_sune_l_wj" : "j_sune_r_wj", w);
						const mat4 aim = RotationFromTo(vec3(0, 1, 0), target);
						if (name != "n_hara_cd_ex")
							thighRotation[left ? 0 : 1] = vec3(std::atan2(aim[1].z,aim[2].z),
								std::asin(glm::clamp(-aim[0].z,-1.f,1.f)),std::atan2(aim[0].y,aim[0].x));
						w *= aim;
					}
					else if (name == "n_skata_l_wj_cd_ex" || name == "n_skata_r_wj_cd_ex")
						w *= RotationFromTo(vec3(1, 0, 0), relativeTo(left ? "j_ude_l_wj" : "j_ude_r_wj", w));
					else if (name.rfind("n_skata_b_", 0) == 0 || name.rfind("n_skata_c_", 0) == 0)
					{
						const vec3 v = relativeTo(left ? "n_up_kata_l_ex" : "n_up_kata_r_ex", w);
						if (std::hypot(v.y, v.z) > 1e-5f)
							w = glm::rotate(w, std::atan2(v.z, v.y) / (name[8] == 'b' ? 3.0f : 2.0f), vec3(1,0,0));
					}
					if (name == "kl_te_l_wj" || name == "kl_te_r_wj")
						w = glm::scale(w, vec3(handScale[left ? 0 : 1]));
					boneWorld[name] = w;
					boneLocalTrans[name] = bd.pos[0];
					boneLocalRotRad[name] = rot;
				}
				else if (bd.type == 2) // Position bone (tl_up_kata_l/r, facial tl_kuti_*, tl_mabu_*, tl_eyelid_*)
				{
					vec3 pos = bd.pos[0];
					const bool hasFaceMotTrack = (faceMot != nullptr && faceMot->HasNonZeroTrack(bd.name));
					if (hasFaceMotTrack)
						pos = faceMot->SampleVec3(bd.name, ff);
					else if (mot->HasNonZeroTrack(bd.name))
						pos = mot->SampleVec3(bd.name, f);
					// Apply facial & lip-sync expression clips onto mouth, eyelids, eyelashes, eyebrows
					const bool lips = bd.name.rfind("tl_kuti_", 0) == 0 || bd.name.rfind("tl_tooth_", 0) == 0;
					const bool lid = bd.name.rfind("tl_mabu_", 0) == 0 || bd.name.rfind("tl_eye", 0) == 0;
					if (hasFaceMotTrack)
					{
						// Authentic per-PV mot_PV*_FACE_<CHARA> track drives eyelids, brows, cheeks, and lips directly.
						if (lips && pose.mouth.current.clip && !faceMot->HasNonZeroTrack("tl_kuti_d_wj"))
							pos = pose.mouth.Sample(bd.name, pos);
					}
					else if (lips && (pose.mouth.current.clip || pose.face.current.clip))
					{
						if (pose.face.current.clip) pos = pose.face.Sample(bd.name, pos);
						if (pose.mouth.current.clip) pos = pose.mouth.Sample(bd.name, pos);
					}
					else if ((lid || bd.name.rfind("tl_mayu_", 0) == 0) && (pose.face.current.clip || pose.closed.clip))
					{
						if (pose.face.current.clip) pos = pose.face.Sample(bd.name, pos);
						if (lid && pose.closed.clip) pos = glm::mix(pos, pose.closed.Sample(bd.name, pos), pose.closure);
					}
					else if (!mot->HasNonZeroTrack(bd.name))
					{
						if (mouthOpen > 0.005f || mouthWide > 0.005f)
						{
							if (bd.name == "tl_kuti_d_wj")       pos.y -= mouthOpen * 0.014f;
							else if (bd.name == "tl_kuti_d_l_wj" || bd.name == "tl_kuti_d_r_wj") pos.y -= mouthOpen * 0.009f;
							else if (bd.name == "tl_kuti_u_wj")  pos.y += mouthOpen * 0.004f;
							else if (bd.name == "tl_kuti_l_wj")  pos.x += mouthWide * 0.006f;
							else if (bd.name == "tl_kuti_r_wj")  pos.x -= mouthWide * 0.006f;
						}
						if (blinkAmount > 0.005f)
						{
							if (bd.name.find("tl_mabu_") == 0 && bd.name.find("_u_") != std::string::npos)
								pos.y -= blinkAmount * 0.013f;
							else if (bd.name.find("tl_eyelashes_") == 0)
								pos.y -= blinkAmount * 0.013f;
							else if (bd.name.find("tl_eyelid_") == 0 && bd.name.find("_a_") != std::string::npos)
								pos.y -= blinkAmount * 0.012f;
						}
					}
					boneWorld[bd.name] = parentW * glm::translate(mat4(1.0f), pos);
					boneLocalTrans[bd.name] = pos - bd.pos[0];
				}
				else if (bd.type == 4) // 1-bone Aim IK (cl_mune, cl_kao)
				{
					const bool isMune = (bd.name == "cl_mune");
					const char* jName = isMune ? "j_mune_wj" : "j_kao_wj";
					const char* eName = isMune ? "e_mune_cp" : "e_kao_cp";
					const vec3 clRot = mot->SampleVec3(bd.name, f);
					vec3 tgt = mot->HasBone(eName) ? xformTarget(mot->SampleVec3(eName, f))
						: vec3((parentW * glm::translate(mat4(1.0f), bd.pos[0] + vec3(bd.pos[1].x, 0, 0)))[3]);
					mat4 clM, jM, eM;
					SolveType4Aim(parentW, bd.pos[0], bd.pos[1].x, clRot, tgt, clM, jM, eM);
					boneWorld[bd.name] = clM;
					boneWorld[jName] = jM;
					boneWorld[eName] = eM;
				}
				else if (bd.type == 5) // 2-bone Arm IK (c_kata_l, c_kata_r)
				{
					const bool isL = (bd.name == "c_kata_l");
					const char* j1Name = isL ? "j_kata_l_wj_cu" : "j_kata_r_wj_cu";
					const char* j2Name = isL ? "j_ude_l_wj"     : "j_ude_r_wj";
					const char* eName  = isL ? "e_ude_l_cp"     : "e_ude_r_cp";
					const vec3 cRot = mot->SampleVec3(bd.name, f);
					vec3 tgt = mot->HasBone(eName)
						? xformTarget(mot->SampleVec3(eName, f))
						: vec3(parentW * vec4(bd.pos[0] + vec3(bd.pos[1].x + bd.pos[2].x, 0.0f, 0.0f), 1.0f));
					vec3 polePos(0.0f);
					const vec3* polePtr = nullptr;
					if (bd.poleObjIdx < boneData->objNames.size())
					{
						auto itPole = boneWorld.find(boneData->objNames[bd.poleObjIdx]);
						if (itPole != boneWorld.end())
						{
							polePos = vec3(itPole->second[3]);
							polePtr = &polePos;
						}
					}
					mat4 cM, j1M, j2M, eM;
					SolveType5ArmIK(parentW, bd.pos[0], bd.pos[1].x, bd.pos[2].x, cRot, tgt, polePtr, cM, j1M, j2M, eM);
					boneWorld[bd.name] = cM;
					boneWorld[j1Name] = j1M;
					boneWorld[j2Name] = j2M;
					boneWorld[eName] = eM;
				}
				else if (bd.type == 6) // 2-bone Leg IK (cl_momo_l, cl_momo_r)
				{
					const bool isL = (bd.name == "cl_momo_l");
					const char* j1Name = isL ? "j_momo_l_wj" : "j_momo_r_wj";
					const char* j2Name = isL ? "j_sune_l_wj" : "j_sune_r_wj";
					const char* eName  = isL ? "e_sune_l_cp" : "e_sune_r_cp";
					const vec3 clRot = mot->SampleVec3(bd.name, f);
					vec3 tgt = mot->HasBone(eName)
						? xformTarget(mot->SampleVec3(eName, f))
						: vec3(parentW * vec4(bd.pos[0] + vec3(bd.pos[1].x + bd.pos[2].x, 0.0f, 0.0f), 1.0f));
					mat4 clM, j1M, j2M, eM;
					SolveType6LegIK(parentW, bd.pos[0], bd.pos[1].x, bd.pos[2].x, clRot, tgt, clM, j1M, j2M, eM);
					boneWorld[bd.name] = clM;
					boneWorld[j1Name] = j1M;
					boneWorld[j2Name] = j2M;
					boneWorld[eName] = eM;
				}
			}

			// Source/TF2 rigged modules: drive each foreign bone from its DIVA counterpart.
			for (const auto& [bn, bi] : objBones)
			{
				if (boneWorld.count(bn) || !DivaRetarget::IsForeign(bn)) continue;
				const auto bind = DivaRetarget::Resolve(bn, vec3(bi.bindWorld[3]));
				const auto it = boneWorld.find(bind.target);
				if (it == boneWorld.end()) continue;
				const mat4 w = it->second;
				boneDelta[bn] = w * DivaRetarget::InverseBinds().at(bind.target) * bind.fit;
				boneWorld[bn] = w;
			}

			// MegaMix+ full-model modules weight their mesh to "<name>_wj_cd_ex" bones
			// (n_kata_l_wj_cd_ex, n_te_l_wj_cd_ex, n_momo_l_wj_cd_ex, ...). In the game these are expression
			// copies of the animated skeleton bone. Without this, every one of them falls through the
			// Obj::Skeleton parent chain to kl_kosi_etc_wj and the whole body moves as one rigid piece.
			for (const auto& [bn, bi] : objBones)
			{
				if (boneWorld.count(bn)) continue;
				const std::string target = FindCdExSource(bn);
				if (target.empty()) continue;
				const mat4 w = boneWorld.at(target);
				boneWorld[bn] = w;
				boneDelta[bn] = w * bi.invBind;
			}

			// Evaluate ExData EXP (expression) and CNS (Orientation/Position/Direction constraint) nodes
			// in exact block order so custom-rigged modules (e.g. DivaBlender / Mixamo / F2nd ports like Mr. Wolf)
			// bind their custom skeletons (Pelvis, Spine, L.UpperArm, Head, Wolf_Eye_L, Wolf_Jaw...) cleanly
			// onto Diva's animated bone_data skeleton BEFORE child propagation & OSAGE simulation!
			if (!exNodes.empty())
			{
				constexpr f32 kRadToDeg = 57.2957795f;
				constexpr f32 kDegToRad = 0.0174532925f;
				using OpKind = ExNodeDefinition::OpKind;
				auto evalCompiledExpr = [&](const ExNodeDefinition::CompiledExpr& ce,
					const vec3& curT, const vec3& curRRad, const vec3& curS, f32& outVal) -> bool
				{
					f32 st[32];
					int sp = 0;
					for (const auto& op : ce.ops)
					{
						switch (op.kind)
						{
						case OpKind::Num:
							st[sp++] = op.num;
							break;
						case OpKind::VarSelf:
							if (op.varAxis < 3) st[sp++] = curT[op.varAxis];
							else if (op.varAxis < 6) st[sp++] = curRRad[op.varAxis - 3] * kRadToDeg;
							else st[sp++] = curS[op.varAxis - 6];
							break;
						case OpKind::VarBone:
						{
							f32 val = (op.varAxis >= 6) ? 1.0f : 0.0f;
							if (op.varAxis < 3)
							{
								if (auto it = boneLocalTrans.find(op.varBone); it != boneLocalTrans.end())
									val = it->second[op.varAxis];
							}
							else if (op.varAxis < 6)
							{
								if (auto it = boneLocalRotRad.find(op.varBone); it != boneLocalRotRad.end())
									val = it->second[op.varAxis - 3] * kRadToDeg;
							}
							st[sp++] = val;
							break;
						}
						case OpKind::Add: { const f32 b = st[--sp]; st[sp - 1] += b; break; }
						case OpKind::Sub: { const f32 b = st[--sp]; st[sp - 1] -= b; break; }
						case OpKind::Mul: { const f32 b = st[--sp]; st[sp - 1] *= b; break; }
						case OpKind::Div: { const f32 b = st[--sp]; st[sp - 1] = (std::abs(b) > 1e-7f) ? (st[sp - 1] / b) : 0.0f; break; }
						case OpKind::Min: { const f32 b = st[--sp]; st[sp - 1] = std::min(st[sp - 1], b); break; }
						case OpKind::Max: { const f32 b = st[--sp]; st[sp - 1] = std::max(st[sp - 1], b); break; }
						case OpKind::Neg: st[sp - 1] = -st[sp - 1]; break;
						case OpKind::Abs: st[sp - 1] = std::abs(st[sp - 1]); break;
						case OpKind::Sin: st[sp - 1] = std::sin(st[sp - 1] * kDegToRad); break;
						case OpKind::Cos: st[sp - 1] = std::cos(st[sp - 1] * kDegToRad); break;
						case OpKind::Rad: st[sp - 1] *= kDegToRad; break;
						case OpKind::Deg: st[sp - 1] *= kRadToDeg; break;
						}
					}
					if (sp != 1 || !std::isfinite(st[0])) return false;
					outVal = st[0];
					return true;
				};

				for (const auto& en : exNodes)
				{
					// Never clobber core Diva skeleton bones already solved by FK/IK
					if (boneWorld.count(en.name) && en.parent.empty()) continue;
					auto itP = boneWorld.find(en.parent);
					const mat4 parentW = (itP != boneWorld.end()) ? itP->second : mat4(1.0f);
					mat4 world(1.0f);
					if (en.kind == ExNodeDefinition::Kind::Exp)
					{
						vec3 t = en.translation;
						vec3 r = en.rotation;
						vec3 s = en.scale;
						for (const auto& ce : en.compiledExprs)
						{
							f32 val = 0.0f;
							if (evalCompiledExpr(ce, t, r, s, val))
							{
								if (ce.axis < 3) t[ce.axis] = val;
								else if (ce.axis < 6) r[ce.axis - 3] = val * kDegToRad;
								else s[ce.axis - 6] = val;
							}
						}
						world = parentW * glm::translate(mat4(1.0f), t) * EulerZYX(r) * glm::scale(mat4(1.0f), s);
					}
					else // Cns
					{
						const vec3 worldPos = vec3(parentW * vec4(en.translation, 1.0f));
						auto itSrc = boneWorld.find(en.cnsSource);
						if (en.cnsType == "Orientation" && itSrc != boneWorld.end())
						{
							mat3 srcRot(itSrc->second);
							if (glm::length(en.cnsVec) > 1e-6f)
								srcRot = srcRot * mat3(EulerZYX(en.cnsVec));
							world = glm::translate(mat4(1.0f), worldPos) * mat4(srcRot) * glm::scale(mat4(1.0f), en.scale);
						}
						else if (en.cnsType == "Position" && itSrc != boneWorld.end())
						{
							const vec3 dstPos = vec3(itSrc->second * vec4(en.cnsVec, 1.0f));
							world = glm::translate(mat4(1.0f), dstPos) * mat4(mat3(parentW) * mat3(EulerZYX(en.rotation))) * glm::scale(mat4(1.0f), en.scale);
						}
						else if (en.cnsType == "Direction" && itSrc != boneWorld.end())
						{
							const vec3 aimDir = vec3(itSrc->second[3]) - worldPos;
							const mat3 baseRot = mat3(parentW) * mat3(EulerZYX(en.rotation));
							if (glm::dot(aimDir, aimDir) > 1e-8f)
							{
								const vec3 xAxis = glm::normalize(aimDir);
								vec3 zAxis = glm::cross(xAxis, baseRot[1]);
								if (glm::dot(zAxis, zAxis) < 1e-6f) zAxis = glm::cross(xAxis, vec3(0.0f, 1.0f, 0.0f));
								if (glm::dot(zAxis, zAxis) < 1e-6f) zAxis = vec3(0.0f, 0.0f, 1.0f);
								zAxis = glm::normalize(zAxis);
								const vec3 yAxis = glm::cross(zAxis, xAxis);
								world = glm::translate(mat4(1.0f), worldPos) * mat4(mat3(xAxis, yAxis, zAxis)) * glm::scale(mat4(1.0f), en.scale);
							}
							else
							{
								world = glm::translate(mat4(1.0f), worldPos) * mat4(baseRot) * glm::scale(mat4(1.0f), en.scale);
							}
						}
						else
						{
							world = parentW * glm::translate(mat4(1.0f), en.translation) * EulerZYX(en.rotation) * glm::scale(mat4(1.0f), en.scale);
						}
					}
					boneWorld[en.name] = world;
					if (auto itB = objBones.find(en.name); itB != objBones.end())
						boneDelta[en.name] = world * itB->second.invBind;
				}
			}

			// Compute skinning deltas for all resolved skeleton bones: delta = animWorld * invBind
			for (const auto& [bn, bi] : objBones)
			{
				if (boneDelta.count(bn)) continue;
				auto itW = boneWorld.find(bn);
				if (itW != boneWorld.end())
					boneDelta[bn] = itW->second * bi.invBind;
			}

			// Propagate any non-skeleton rigid custom bones (e.g. n_asi_*_ex, j_breast_*, sleeve helpers)
			// through their exact Obj::Skeleton::ParentID hierarchy!
			for (size_t pass = 0; pass < objBones.size(); ++pass)
			{
				bool anyNew = false;
				for (const auto& [bn, bi] : objBones)
				{
					if (boneWorld.count(bn)) continue;
					if (!bi.parentName.empty())
					{
						auto itP = boneWorld.find(bi.parentName);
						if (itP != boneWorld.end())
						{
							const mat4 w = itP->second * bi.localFromParent;
							boneWorld[bn] = w;
							boneDelta[bn] = w * bi.invBind;
							anyNew = true;
						}
					}
				}
				if (!anyNew) break;
			}

			// 2. Simulate ALL OSAGE hair/cloth chains using real SkinParam (ext_skp_*.txt) + bone-attached collisions!
			// Only detect timeline jumps and advance lastEvalFrame on real physics ticks (dt > 0).
			// Display-pose sub-frame evaluations (dt == 0) must NEVER corrupt lastEvalFrame or reset OSAGE!
			bool jumped = false;
			lastEvalHadMotion = true;
			if (dt > 0.0f)
			{
				const bool backwardJump = (lastEvalFrame > -1e8f) && (frame < lastEvalFrame - 0.5f);
				const bool forwardJump = (lastEvalFrame > -1e8f) && (frame - lastEvalFrame > 48.0f);
				jumped = (lastEvalFrame < -1e8f) || backwardJump || forwardJump || motionId != physicsMotion;
				physicsMotion = motionId;
				const vec3 origin = ShadowCenter();
				vec3 rootFwd(0.0f, 0.0f, 1.0f);
				if (auto itR = boneWorld.find("n_hara_cp"); itR != boneWorld.end())
				{
					// Projecting onto XZ flips the direction at vertical during a roll.
					const vec3 fDir = vec3(itR->second[2]);
					if (glm::length(fDir) > 1e-4f) rootFwd = glm::normalize(fDir);
				}
				const vec3 travel = origin - previousOrigin;
				const f32 travelLen = glm::length(travel);
				const f32 forwardDot = glm::dot(rootFwd, previousRootFwd);
				// Detect a scene/camera-cut performer teleport or instant >65-deg orientation snap
				// so hair/cloth cleanly settles instead of violently whipping across the body!
				if (!jumped && (travelLen > 0.45f || forwardDot < 0.42f))
				{
					jumped = true;
				}
				else if (!jumped && travelLen > 0.08f)
				{
					// Carry only excess displacement so crossing the threshold is continuous.
					const vec3 carry = travel * (1.f - .08f / travelLen);
					for (auto& ch : osageChains)
					{
						if (!ch.initialized || ch.skirt) continue;
						for (auto& point : ch.curPos) point += carry;
						for (auto& point : ch.prevPos) point += carry;
						ch.prevRootPos += carry;
					}
				}
				previousOrigin = origin;
				previousRootFwd = rootFwd;
				lastEvalFrame = frame;
			}
			currentMotion = motionId;
			playbackFrame = f;
			// Pre-resolve bone-attached colliders into world space ONCE per chain per Evaluate()
			// so multi-pass Verlet/cross-link physics does zero unordered_map lookups in inner loops!
			fallbackHeadPos = vec3(0.0f); fallbackHeadValid = false;
			fallbackChestPos = vec3(0.0f); fallbackChestValid = false;
			fallbackWaistPos = vec3(0.0f); fallbackWaistValid = false;
			if (auto it = boneWorld.find("j_kao_wj"); it != boneWorld.end())
			{
				fallbackHeadPos = vec3(it->second * vec4(0.015f, 0.0f, 0.075f, 1.0f));
				fallbackHeadValid = true;
			}
			if (auto it = boneWorld.find("kl_mune_b_wj"); it != boneWorld.end())
			{
				fallbackChestPos = vec3(it->second * vec4(0.0f, 0.02f, 0.0f, 1.0f));
				fallbackChestValid = true;
			}
			if (auto it = boneWorld.find("kl_kosi_etc_wj"); it != boneWorld.end())
			{
				fallbackWaistPos = vec3(it->second[3]);
				fallbackWaistValid = true;
			}
			for (auto& ch : osageChains)
				ResolveChainColliders(ch);

			for (auto& ch : osageChains)
				SimulateOsageChain(ch, jumped, dt > 0.0f);
			if (dt > 0 && !links.empty())
			{
				SolveCrossLinks();
				for (auto& ch : osageChains)
					if (ch.linked && !ch.playing) SimulateOsageChain(ch, false, false);
			}
			UpdateSurfaceFrames();
			ApplyEyeOffsets();
			SyncBoneDeltaVec();
		}

		bool ValidatePhysics() const
		{
			for (const auto& surface:surfaces) {
				auto node=boneDelta.find(surface.bones[0]);
				if (node==boneDelta.end()) return false;
				for (int col=0;col<4;col++) for (int row=0;row<4;row++)
					if (!std::isfinite(node->second[col][row])) return false;
			}
			bool hasSkirt=false;
			for (const auto& ch:osageChains) {
				if (!ch.initialized || ch.curPos.empty() || ch.curPos.size()!=ch.segLengths.size()) return false;
				if (ch.skirt) { hasSkirt=true; continue; }
				for (size_t i=1;i<ch.curPos.size();++i) {
					const float length=glm::distance(ch.curPos[i],ch.curPos[i-1]);
					if (!(std::abs(length-ch.segLengths[i])<0.0002f)) {
						std::printf("[PHYSICS] %s segment %zu length %.6f rest %.6f\n",ch.prefix.c_str(),i,length,ch.segLengths[i]);
						return false;
					}
				}
			}
			return !hasSkirt || ValidateSkirt();
		}

        bool ValidateSkirt() const
        {
            size_t strips = 0;
            for (const auto& ch : osageChains) {
                if (!ch.skirt) continue;
                if (!ch.initialized || ch.skirtRest.size()!=ch.curPos.size() || ch.curPos.empty()) return false;
                ++strips;
                if (!(glm::distance(ch.curPos[0],ch.skirtRest[0])<0.001f)) return false;
                for (size_t i=1;i<ch.curPos.size();++i) {
                    const vec3 d=ch.curPos[i]-ch.curPos[i-1];
                    const vec3 axis=ch.skirtRest[i]-ch.skirtRest[i-1];
                    if (!(std::abs(glm::length(d)-ch.segLengths[i])<0.002f)) {
                        std::printf("[SKIRT] %s segment %zu length %f rest %f\n",ch.prefix.c_str(),i,glm::length(d),ch.segLengths[i]);
                        return false;
                    }
                    // Allow authentic wide-leg flare & sitting lap drape up to 110 deg, while rejecting inversion
                    if (!(glm::dot(glm::normalize(d),glm::normalize(axis)) >= std::cos(glm::radians(115.0f)))) {
                        std::printf("[SKIRT] %s segment %zu inverted\n",ch.prefix.c_str(),i);
                        return false;
                    }
                }
            }
            return strips>0;
        }

        mat4 ExposureHead() const
		{
			auto it=boneWorld.find("j_kao_wj");
			return it!=boneWorld.end()?it->second:glm::translate(mat4(1),ShadowCenter()+vec3(0,.45f,0));
		}

		vec3 ShadowCenter() const
		{
			auto root = boneWorld.find("n_hara_cp");
			return root != boneWorld.end() ? vec3(root->second[3]) : vec3(0,1,0);
		}

		mat4 GetBoneDelta(const std::string& name) const
		{
			auto it = boneDelta.find(name);
			if (it != boneDelta.end()) return it->second;

			// Walk Obj::Skeleton parent chain if available
			auto itO = objBones.find(name);
			if (itO != objBones.end())
			{
				std::string cur = itO->second.parentName;
				for (int hop = 0; hop < 8 && !cur.empty(); ++hop)
				{
					auto itD = boneDelta.find(cur);
					if (itD != boneDelta.end()) return itD->second;
					auto itNext = objBones.find(cur);
					if (itNext == objBones.end()) break;
					cur = itNext->second.parentName;
				}
			}

			// Fallback by anatomical naming conventions
			if (name.find("hair") != std::string::npos || name.find("kami") != std::string::npos ||
			    name.find("kao") != std::string::npos || name.find("eye") != std::string::npos ||
			    name.find("mabu") != std::string::npos || name.find("kuti") != std::string::npos ||
			    name.find("mayu") != std::string::npos || name.find("atama") != std::string::npos ||
			    name.find("tooth") != std::string::npos || name.find("face") != std::string::npos ||
			    name.find("tail") != std::string::npos || name.find("twin") != std::string::npos)
			{
				if (auto h = boneDelta.find("j_kao_wj"); h != boneDelta.end()) return h->second;
			}
			if (name.find("asi") != std::string::npos || name.find("toe") != std::string::npos)
			{
				const char* side = (name.find("_l_") != std::string::npos || name.find("_l") == name.size() - 2) ? "kl_asi_l_wj_co" : "kl_asi_r_wj_co";
				if (auto a = boneDelta.find(side); a != boneDelta.end()) return a->second;
			}
			if (name.find("sode") != std::string::npos || name.find("sleeve") != std::string::npos || name.find("ude") != std::string::npos)
			{
				const char* side = (name.find("_l_") != std::string::npos) ? "j_ude_l_wj" : "j_ude_r_wj";
				if (auto a = boneDelta.find(side); a != boneDelta.end()) return a->second;
			}
			if (name.find("_te_") != std::string::npos || name.rfind("nl_", 0) == 0)
			{
				const char* side = (name.find("_l_") != std::string::npos) ? "kl_te_l_wj" : "kl_te_r_wj";
				if (auto a = boneDelta.find(side); a != boneDelta.end()) return a->second;
			}
			if (name.find("skirt") != std::string::npos || name.find("kosi") != std::string::npos || name.find("suso") != std::string::npos)
			{
				if (auto k = boneDelta.find("kl_kosi_etc_wj"); k != boneDelta.end()) return k->second;
			}
			auto c = boneDelta.find("kl_mune_b_wj");
			return c != boneDelta.end() ? c->second : mat4(1.0f);
		}

		void ComputeSkinPalette(const Comfy::Graphics::Obj& obj, std::vector<mat4>& outPalette) const
		{
			if (!obj.Skeleton.has_value())
			{
				outPalette.clear();
				return;
			}
			const auto& bones = obj.Skeleton->Bones;
			outPalette.resize(bones.size(), mat4(1.0f));
			if (!lastEvalHadMotion)
			{
				for (size_t i = 0; i < bones.size(); ++i)
				{
					auto itD = boneDelta.find(bones[i].Name);
					outPalette[i] = (itD != boneDelta.end()) ? itD->second : mat4(1.0f);
				}
				return;
			}
			auto itIdx = paletteIdxCache.find(&obj);
			if (itIdx == paletteIdxCache.end() || itIdx->second.size() != bones.size())
			{
				std::vector<i32> indices(bones.size(), -1);
				for (size_t i = 0; i < bones.size(); ++i)
				{
					// Catch the Wave's rigid stars share the hair gear helpers. Use
					// the head's skinning delta, preserving each star's bind offset.
					const auto& name = bones[i].Name;
					const bool headGear = name == "n_head_l_giarot_wj_ex" || name == "n_head_r_giarot_wj_ex";
					const std::string key = headGear ? "j_kao_wj" : ResolveBoneDeltaKey(name);
					if (headGear && std::getenv("PV_TRACE"))
						std::printf("[HEAD_GEAR] %s -> %s\n", name.c_str(), key.c_str());
					if (!key.empty())
					{
						auto [itB, inserted] = boneNameToIdx.emplace(key, static_cast<u32>(boneDeltaVec.size()));
						if (inserted)
						{
							auto itD = boneDelta.find(key);
							boneDeltaVec.push_back(itD != boneDelta.end() ? itD->second : mat4(1.0f));
						}
						indices[i] = static_cast<i32>(itB->second);
					}
				}
				itIdx = paletteIdxCache.insert_or_assign(&obj, std::move(indices)).first;
			}
			const auto& idxs = itIdx->second;
			const size_t vecSz = boneDeltaVec.size();
			static const mat4 kIdentity(1.0f);
			for (size_t i = 0; i < bones.size(); ++i)
			{
				const i32 idx = idxs[i];
				outPalette[i] = (idx >= 0 && static_cast<size_t>(idx) < vecSz) ? boneDeltaVec[static_cast<size_t>(idx)] : kIdentity;
			}
		}

	private:
		std::string FindSkeletonAncestor(const std::string& boneName, const std::unordered_set<std::string>& skelSet) const
		{
			std::string cur = boneName;
			for (int hop = 0; hop < 16; ++hop)
			{
				auto it = objBones.find(cur);
				if (it == objBones.end() || it->second.parentName.empty()) break;
				cur = it->second.parentName;
				if (skelSet.count(cur)) return cur;
			}
			return {};
		}

		static vec3 ClosestPointOnSegment(vec3 p, vec3 a, vec3 b)
		{
			const vec3 ab = b - a;
			const f32 len2 = glm::dot(ab, ab);
			if (len2 < 1e-8f) return a;
			const f32 t = std::clamp(glm::dot(p - a, ab) / len2, 0.0f, 1.0f);
			return a + ab * t;
		}

		// Closest points between segment (p1..q1) and segment (p2..q2) — exact Ericson algorithm
		static void ClosestPointsSegments(vec3 p1, vec3 q1, vec3 p2, vec3 q2, f32& s, f32& t, vec3& c1, vec3& c2)
		{
			const vec3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
			const f32 a = glm::dot(d1, d1), e = glm::dot(d2, d2), f = glm::dot(d2, r);
			if (a <= 1e-8f && e <= 1e-8f) { s = t = 0.0f; c1 = p1; c2 = p2; return; }
			if (a <= 1e-8f) { s = 0.0f; t = std::clamp(f / e, 0.0f, 1.0f); }
			else {
				const f32 c = glm::dot(d1, r);
				if (e <= 1e-8f) { t = 0.0f; s = std::clamp(-c / a, 0.0f, 1.0f); }
				else {
					const f32 b = glm::dot(d1, d2);
					const f32 denom = a * e - b * b;
					s = (denom > 1e-8f) ? std::clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
					t = (b * s + f) / e;
					if (t < 0.0f) { t = 0.0f; s = std::clamp(-c / a, 0.0f, 1.0f); }
					else if (t > 1.0f) { t = 1.0f; s = std::clamp((b - c) / a, 0.0f, 1.0f); }
				}
			}
			c1 = p1 + d1 * s;
			c2 = p2 + d2 * t;
		}

		static vec3 ClosestPointOnTriangle(vec3 p, vec3 a, vec3 b, vec3 c)
		{
			const vec3 ab = b - a, ac = c - a, ap = p - a;
			const f32 d1 = glm::dot(ab, ap), d2 = glm::dot(ac, ap);
			if (d1 <= 0.0f && d2 <= 0.0f) return a;
			const vec3 bp = p - b;
			const f32 d3 = glm::dot(ab, bp), d4 = glm::dot(ac, bp);
			if (d3 >= 0.0f && d4 <= d3) return b;
			const f32 vc = d1 * d4 - d3 * d2;
			if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
			{
				const f32 v = d1 / std::max(1e-8f, d1 - d3);
				return a + v * ab;
			}
			const vec3 cp = p - c;
			const f32 d5 = glm::dot(ab, cp), d6 = glm::dot(ac, cp);
			if (d6 >= 0.0f && d5 <= d6) return c;
			const f32 vb = d5 * d2 - d1 * d6;
			if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
			{
				const f32 w = d2 / std::max(1e-8f, d2 - d6);
				return a + w * ac;
			}
			const f32 va = d3 * d6 - d5 * d4;
			if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f)
			{
				const f32 w = (d4 - d3) / std::max(1e-8f, (d4 - d3) + (d5 - d6));
				return b + w * (c - b);
			}
			const f32 denom = 1.0f / std::max(1e-8f, va + vb + vc);
			const f32 v = vb * denom;
			const f32 w = vc * denom;
			return a + ab * v + ac * w;
		}

		void ResolveStageCollisions(vec3& pos, f32 nodeRadius, const vec3* prevPos = nullptr) const
		{
			if (!stageColi) return;
			const f32 floorH = (pos.x >= stageColi->rectX && pos.x <= stageColi->rectX + stageColi->rectW &&
				pos.z >= stageColi->rectY && pos.z <= stageColi->rectY + stageColi->rectH)
				? stageColi->ringHeight : stageColi->ringOutHeight;
			if (floorH > -500.0f && pos.y < floorH + nodeRadius)
				pos.y = floorH + nodeRadius;

			for (const auto& ob : stageColi->objects)
			{
				if (ob.type == 5) // AABB (center = pos0, half-extents = pos1)
				{
					const vec3 bmin = ob.pos0 - ob.pos1 - vec3(nodeRadius);
					const vec3 bmax = ob.pos0 + ob.pos1 + vec3(nodeRadius);
					if (pos.x > bmin.x && pos.x < bmax.x &&
						pos.y > bmin.y && pos.y < bmax.y &&
						pos.z > bmin.z && pos.z < bmax.z)
					{
						const f32 dx0 = pos.x - bmin.x, dx1 = bmax.x - pos.x;
						const f32 dy0 = pos.y - bmin.y, dy1 = bmax.y - pos.y;
						const f32 dz0 = pos.z - bmin.z, dz1 = bmax.z - pos.z;
						f32 best = dy1; int axis = 3; // +Y
						if (dx0 < best) { best = dx0; axis = 0; }
						if (dx1 < best) { best = dx1; axis = 1; }
						if (dy0 < best) { best = dy0; axis = 2; }
						if (dz0 < best) { best = dz0; axis = 4; }
						if (dz1 < best) { best = dz1; axis = 5; }
						switch (axis) {
						case 0: pos.x = bmin.x; break;
						case 1: pos.x = bmax.x; break;
						case 2: pos.y = bmin.y; break;
						case 3: pos.y = bmax.y; break;
						case 4: pos.z = bmin.z; break;
						case 5: pos.z = bmax.z; break;
						}
					}
				}
				else if (ob.type == 1 && ob.radius > 1e-4f)
				{
					const vec3 d = pos - ob.pos0;
					const f32 minR = ob.radius + nodeRadius;
					const f32 l2 = glm::dot(d, d);
					if (l2 < minR * minR && l2 > 1e-10f)
						pos = ob.pos0 + (d / std::sqrt(l2)) * minR;
				}
				else if (ob.type == 2 && ob.radius > 1e-4f)
				{
					const vec3 c = ClosestPointOnSegment(pos, ob.pos0, ob.pos1);
					const vec3 d = pos - c;
					const f32 minR = ob.radius + nodeRadius;
					const f32 l2 = glm::dot(d, d);
					if (l2 < minR * minR && l2 > 1e-10f)
						pos = c + (d / std::sqrt(l2)) * minR;
				}
				else if (ob.type == 3) // Plane (point = pos0, normal = pos1)
				{
					const f32 nLen = glm::length(ob.pos1);
					if (nLen > 1e-5f)
					{
						const vec3 n = ob.pos1 / nLen;
						const f32 dist = glm::dot(pos - ob.pos0, n);
						if (dist < nodeRadius)
							pos += n * (nodeRadius - dist);
					}
				}
			}

			// Resolve against real 3D solid stage geometry (chairs, thrones, benches, walls, floors)
			if (!stageColi->localStageTris.empty())
			{
				const f32 effR = std::max(nodeRadius, 0.032f);
				const f32 effR2 = effR * effR;
				for (int iter = 0; iter < 2; ++iter)
				{
					bool anyHit = false;
					for (const auto& t : stageColi->localStageTris)
					{
						if (pos.x < t.bmin.x - effR || pos.x > t.bmax.x + effR ||
							pos.y < t.bmin.y - effR || pos.y > t.bmax.y + effR ||
							pos.z < t.bmin.z - effR || pos.z > t.bmax.z + effR)
						{
							if (!prevPos) continue;
							if (prevPos->x < t.bmin.x - effR || prevPos->x > t.bmax.x + effR ||
								prevPos->y < t.bmin.y - effR || prevPos->y > t.bmax.y + effR ||
								prevPos->z < t.bmin.z - effR || prevPos->z > t.bmax.z + effR)
								continue;
						}
						const f32 sdCur = glm::dot(pos - t.a, t.n);
						const bool hadPrev = (prevPos != nullptr);
						const f32 sdPrev = hadPrev ? glm::dot(*prevPos - t.a, t.n) : sdCur;
						if (hadPrev && sdPrev >= -0.015f && sdCur < effR && (sdPrev - sdCur) > 1e-5f)
						{
							const f32 alpha = std::clamp((sdPrev - effR) / (sdPrev - sdCur), 0.0f, 1.0f);
							const vec3 hit = glm::mix(*prevPos, pos, alpha);
							const vec3 qHit = ClosestPointOnTriangle(hit, t.a, t.b, t.c);
							const vec3 dh = hit - qHit;
							if (glm::dot(dh, dh) <= effR2 * 1.44f)
							{
								const vec3 qCur = ClosestPointOnTriangle(pos, t.a, t.b, t.c);
								pos = qCur + t.n * effR;
								anyHit = true;
								continue;
							}
						}
						const vec3 q = ClosestPointOnTriangle(pos, t.a, t.b, t.c);
						const vec3 diff = pos - q;
						const f32 d2 = glm::dot(diff, diff);
						if (d2 < effR2)
						{
							if (sdCur >= -0.055f || (hadPrev && sdPrev >= -0.015f))
								pos = q + t.n * effR;
							else if (d2 > 1e-10f)
								pos = q + (diff / std::sqrt(d2)) * effR;
							else
								pos = q - t.n * effR;
							anyHit = true;
						}
					}
					if (!anyHit) break;
				}
			}
		}

		// Type 4 stores the foci of a prolate ellipsoid and its minor radius.
		static vec3 EllipsePush(vec3 p,vec3 a,vec3 b,float radius)
		{
			const vec3 axis=b-a,da=p-a,db=p-b;
			const float half=glm::length(axis)*0.5f;
			const float major=std::hypot(half,radius);
			const float la=glm::length(da),lb=glm::length(db),level=(la+lb)*0.5f;
			if (level>=major || level<1e-6f || la<1e-6f || lb<1e-6f) return vec3(0);
			if (half<1e-6f) return da*(radius/la-1.f);
			const vec3 normal=da/la+db/lb;
			const float len=glm::length(normal);
			const float minor=std::sqrt(std::max(0.f,level*level-half*half));
			if (minor<1e-6f || len<1e-6f) return vec3(0);
			const vec3 centered=p-(a+b)*0.5f;
			const float axial=glm::dot(centered,axis)/(half*2.f);
			const float radial=std::sqrt(std::max(0.f,glm::dot(centered,centered)-axial*axial));
			return normal*(std::hypot(axial*(major/level-1.f),radial*(radius/minor-1.f))/len);
		}

		// Maps a "n_<part>_wj_cd_ex" skin bone to the animated skeleton bone it mirrors, or "" when
		// the name is not a cd_ex bone or no matching bone is currently evaluated.
		mutable std::unordered_map<std::string, std::string> cdExSourceCache;
		struct CachedEyeBone { std::string name; int side = 0; }; // 0=left, 1=right, 2=center
		mutable std::vector<CachedEyeBone> cachedEyeBones;
		mutable size_t cachedEyeBonesObjCount = SIZE_MAX;

		std::string FindCdExSource(const std::string& name) const
		{
			if (auto it = cdExSourceCache.find(name); it != cdExSourceCache.end())
			{
				if (it->second.empty() || boneWorld.count(it->second))
					return it->second;
			}
			static const std::string kPrefix = "n_", kSuffix = "_cd_ex";
			if (name.size() <= kPrefix.size() + kSuffix.size() || name.compare(0, 2, kPrefix) != 0 ||
				name.compare(name.size() - kSuffix.size(), kSuffix.size(), kSuffix) != 0)
			{
				cdExSourceCache.emplace(name, std::string{});
				return {};
			}
			const std::string stem = name.substr(2, name.size() - 2 - kSuffix.size()); // e.g. "kata_l_wj"
			std::string stems[2];
			int stemCount = 1;
			stems[0] = stem;
			if (stem.size() > 3 && stem.compare(stem.size() - 3, 3, "_wj") == 0)
				stems[stemCount++] = stem.substr(0, stem.size() - 3); // e.g. "eye_l" -> kl_eye_l
			std::string cand;
			cand.reserve(name.size() + 8);
			for (int si = 0; si < stemCount; ++si)
				for (const char* pre : { "j_", "kl_", "nl_", "cl_", "n_" })
					for (const char* post : { "", "_cu", "_co", "_ex" })
					{
						cand.clear();
						cand.append(pre).append(stems[si]).append(post);
						if (cand != name && boneWorld.count(cand))
						{
							cdExSourceCache[name] = cand;
							return cand;
						}
					}
			return {};
		}

		static bool IsEyeBoneName(const std::string& raw)
		{
			std::string n = raw;
			for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			return n.find("eye") != std::string::npos || n.find("highlight") != std::string::npos ||
				n.find("mabu") != std::string::npos || n.find("_lid_") != std::string::npos;
		}

		void ApplyEyeOffsets()
		{
			if (glm::dot(eyeOffset[0], eyeOffset[0]) + glm::dot(eyeOffset[1], eyeOffset[1]) < 1e-12f) return;
			const auto head = boneWorld.find("j_kao_wj");
			if (head == boneWorld.end()) return;
			if (cachedEyeBonesObjCount != objBones.size())
			{
				cachedEyeBones.clear();
				for (const auto& [bn, bi] : objBones)
				{
					if (!IsEyeBoneName(bn)) continue;
					const bool left = bn.find("_l_") != std::string::npos || (bn.size() > 2 && bn.compare(bn.size() - 2, 2, "_l") == 0);
					const bool right = bn.find("_r_") != std::string::npos || (bn.size() > 2 && bn.compare(bn.size() - 2, 2, "_r") == 0);
					cachedEyeBones.push_back({ bn, left ? 0 : (right ? 1 : 2) });
				}
				cachedEyeBonesObjCount = objBones.size();
			}
			const mat3 headBasis(head->second);
			for (const auto& eb : cachedEyeBones)
			{
				const vec3 o = (eb.side == 0) ? eyeOffset[0] : (eb.side == 1) ? eyeOffset[1] : (eyeOffset[0] + eyeOffset[1]) * 0.5f;
				if (glm::dot(o, o) < 1e-12f) continue;
				mat4 base(1.0f);
				if (auto it = boneDelta.find(eb.name); it != boneDelta.end()) base = it->second;
				else if (auto it2 = boneDelta.find(ResolveBoneDeltaKey(eb.name)); it2 != boneDelta.end()) base = it2->second;
				const vec3 world = headBasis * vec3(o.x, o.z, o.y); // head bone: +X up, +Z forward, +Y side
				boneDelta[eb.name] = glm::translate(mat4(1.0f), world) * base;
			}
		}

		std::string ResolveBoneDeltaKey(const std::string& name) const
		{
			if (boneDelta.find(name) != boneDelta.end()) return name;
			auto itO = objBones.find(name);
			if (itO != objBones.end())
			{
				std::string cur = itO->second.parentName;
				for (int hop = 0; hop < 8 && !cur.empty(); ++hop)
				{
					if (boneDelta.find(cur) != boneDelta.end()) return cur;
					auto itNext = objBones.find(cur);
					if (itNext == objBones.end()) break;
					cur = itNext->second.parentName;
				}
			}
			if (name.find("hair") != std::string::npos || name.find("kami") != std::string::npos ||
			    name.find("kao") != std::string::npos || name.find("eye") != std::string::npos ||
			    name.find("mabu") != std::string::npos || name.find("kuti") != std::string::npos ||
			    name.find("mayu") != std::string::npos || name.find("atama") != std::string::npos ||
			    name.find("tooth") != std::string::npos || name.find("face") != std::string::npos ||
			    name.find("tail") != std::string::npos || name.find("twin") != std::string::npos)
			{
				if (boneDelta.find("j_kao_wj") != boneDelta.end()) return "j_kao_wj";
			}
			if (name.find("asi") != std::string::npos || name.find("toe") != std::string::npos)
			{
				const char* side = (name.find("_l_") != std::string::npos || name.find("_l") == name.size() - 2) ? "kl_asi_l_wj_co" : "kl_asi_r_wj_co";
				if (boneDelta.find(side) != boneDelta.end()) return side;
			}
			if (name.find("sode") != std::string::npos || name.find("sleeve") != std::string::npos || name.find("ude") != std::string::npos)
			{
				const char* side = (name.find("_l_") != std::string::npos) ? "j_ude_l_wj" : "j_ude_r_wj";
				if (boneDelta.find(side) != boneDelta.end()) return side;
			}
			if (name.find("_te_") != std::string::npos || name.rfind("nl_", 0) == 0)
			{
				const char* side = (name.find("_l_") != std::string::npos) ? "kl_te_l_wj" : "kl_te_r_wj";
				if (boneDelta.find(side) != boneDelta.end()) return side;
			}
			if (name.find("skirt") != std::string::npos || name.find("kosi") != std::string::npos || name.find("suso") != std::string::npos)
			{
				if (boneDelta.find("kl_kosi_etc_wj") != boneDelta.end()) return "kl_kosi_etc_wj";
			}
			return "kl_mune_b_wj";
		}

		static bool IsArmOrHandColliderBone(const std::string& boneName)
		{
			const std::string low = SkinParamDatabase::ToLowerStr(boneName);
			return low.find("kata") != std::string::npos ||
			       low.find("ude") != std::string::npos ||
			       low.find("hiji") != std::string::npos ||
			       low.find("_te_") != std::string::npos ||
			       low.find("yubi") != std::string::npos ||
			       low.find("hand") != std::string::npos ||
			       low.find("arm") != std::string::npos ||
			       low.find("elbow") != std::string::npos ||
			       low.find("wrist") != std::string::npos;
		}

		void ResolveChainColliders(OsageChain& ch) const
		{
			ch.resolvedColis.clear();
			ch.resolvedColis.reserve(ch.param.colis.size());
			for (const auto& co : ch.param.colis)
			{
				if (co.type < 1 || co.type > 4) continue;
				if ((co.radius <= 1e-4f && co.type != 3) || co.bone0.empty()) continue;
				// Disable arm/hand colliders for hair chains ONLY so hair does not get caught/flung by arms/hands
				if (ch.ignoreArmColliders &&
					(IsArmOrHandColliderBone(co.bone0) || (!co.bone1.empty() && IsArmOrHandColliderBone(co.bone1))))
					continue;
				auto it0 = boneWorld.find(co.bone0);
				if (it0 == boneWorld.end()) continue;
				OsageChain::ResolvedColi rc {};
				rc.p0 = vec3(it0->second * vec4(co.pos0, 1.0f));
				rc.radius = co.radius;
				if (co.type == 3)
				{
					auto it1 = co.bone1.empty() ? it0 : boneWorld.find(co.bone1);
					if (it1 == boneWorld.end()) continue;
					vec3 n = mat3(it1->second) * co.pos1;
					const f32 nl = glm::length(n);
					if (nl < 1e-5f) continue;
					rc.type = 3;
					rc.p1 = n / nl;
					ch.resolvedColis.push_back(rc);
				}
				else if ((co.type == 2 || co.type == 4) && !co.bone1.empty())
				{
					auto it1 = boneWorld.find(co.bone1);
					if (it1 != boneWorld.end())
					{
						rc.type = co.type;
						rc.p1 = vec3(it1->second * vec4(co.pos1, 1.0f));
						ch.resolvedColis.push_back(rc);
					}
					else
					{
						rc.type = 1;
						ch.resolvedColis.push_back(rc);
					}
				}
				else
				{
					rc.type = 1;
					ch.resolvedColis.push_back(rc);
				}
			}
		}

		void ResolveBoneCollisions(vec3& pos, f32 nodeRadius, const OsageChain& chain, size_t nodeIdx,
			const vec3* segStart = nullptr, bool isSkirt = false, const vec3* prevPos = nullptr) const
		{
			if (!chain.bodyContacts) {
                ResolveStageCollisions(pos, nodeRadius, prevPos);
                return;
            }
            const auto& colis = chain.resolvedColis;
            const bool hadAuthorColis = !chain.param.colis.empty();
            const bool isHair = chain.isHair;
            // Tiny 2mm clearance so fabric sits cleanly outside authored SEGA capsules without puffing out
			const f32 extraMargin = isSkirt ? 0.002f : 0.0f;

			// Only test the movable half of the segment [0.45..1.0] so a waist anchor sitting
			// inside a hip capsule NEVER levers the skirt hem upward into a horizontal tutu!
			vec3 movableSegStart(0.0f);
			const bool hasSeg = (segStart != nullptr);
			if (hasSeg) movableSegStart = glm::mix(*segStart, pos, 0.45f);

			// 1. Resolve pre-transformed ext_skp_*.txt bone-attached balls, capsules, planes & ellipsoids!
			for (const auto& co : colis)
			{
				const vec3& p0 = co.p0;
				const f32 minDist = co.radius + nodeRadius + extraMargin;

				if (co.type == 3) // Plane collision (p0 = point, p1 = normalized normal)
				{
					const f32 signedDist = glm::dot(pos - p0, co.p1);
					if (signedDist < nodeRadius)
					{
						const vec3 planar = (pos - p0) - co.p1 * signedDist;
						const f32 maxR = std::max(co.radius * 3.0f, 0.25f);
						if (glm::dot(planar, planar) <= maxR * maxR)
							pos += co.p1 * (nodeRadius - signedDist);
					}
					continue;
				}

				if (co.type == 4) // Prolate ellipsoid
				{
					if (hasSeg)
					{
						float s = 0, t = 0;
						vec3 x, y;
						ClosestPointsSegments(movableSegStart, pos, p0, co.p1, s, t, x, y);
						pos += EllipsePush(x, p0, co.p1, minDist);
					}
					pos += EllipsePush(pos, p0, co.p1, minDist);
					continue;
				}

				if (co.type == 2) // Capsule
				{
					const f32 minDistSq = minDist * minDist;
					if (hasSeg)
					{
						f32 s = 1.0f, t = 0.0f;
						vec3 cSeg, cCap;
						ClosestPointsSegments(movableSegStart, pos, p0, co.p1, s, t, cSeg, cCap);
						const vec3 diff = cSeg - cCap;
						const f32 distSq = glm::dot(diff, diff);
						if (distSq < minDistSq)
						{
							const f32 dist = std::sqrt(distSq);
							const vec3 n = (dist > 1e-5f) ? (diff / dist) : vec3(0.0f, 0.0f, 1.0f);
							pos += n * (minDist - dist);
						}
					}
					const vec3 closest = ClosestPointOnSegment(pos, p0, co.p1);
					const vec3 diff = pos - closest;
					const f32 distSq = glm::dot(diff, diff);
					if (distSq < minDistSq)
					{
						const f32 dist = std::sqrt(distSq);
						const vec3 n = (dist > 1e-5f) ? (diff / dist) : vec3(0.0f, 0.0f, 1.0f);
						pos = closest + n * minDist;
					}
					continue;
				}

				// Type 1: Ball (sphere)
				const f32 minDistSq = minDist * minDist;
				if (hasSeg)
				{
					const vec3 cSeg = ClosestPointOnSegment(p0, movableSegStart, pos);
					const vec3 diff = cSeg - p0;
					const f32 distSq = glm::dot(diff, diff);
					if (distSq < minDistSq && distSq > 1e-10f)
					{
						const f32 dist = std::sqrt(distSq);
						pos += (diff / dist) * (minDist - dist);
					}
				}
				const vec3 diff = pos - p0;
				const f32 distSq = glm::dot(diff, diff);
				if (distSq < minDistSq)
				{
					const f32 dist = std::sqrt(distSq);
					const vec3 n = (dist > 1e-5f) ? (diff / dist) : vec3(0.0f, 0.0f, 1.0f);
					pos = p0 + n * minDist;
				}
			}

			// 2. Fallback basic torso/head/thigh collision ONLY if NO ext_skp SkinParam was loaded at all!
			// When hasSkinParam == true and SEGA authored coli.length = 0 (e.g. c_opai_l/r_osg, collars, sleeves,
			// ribbons, belts), we MUST respect coli.length = 0 instead of exploding them out of a 12.5cm chest sphere!
			if (!chain.hasSkinParam && !hadAuthorColis)
			{
				auto pushSphere = [&](bool valid, const vec3& c, f32 r) {
					if (!valid) return;
					const vec3 diff = pos - c;
					const f32 lim = r + nodeRadius;
					const f32 distSq = glm::dot(diff, diff);
					if (distSq < lim * lim && distSq > 1e-10f)
						pos = c + (diff / std::sqrt(distSq)) * lim;
				};
				if (!(isHair && nodeIdx <= 1))
					pushSphere(fallbackHeadValid, fallbackHeadPos, 0.095f);
				pushSphere(fallbackChestValid, fallbackChestPos, 0.125f);
				pushSphere(fallbackWaistValid, fallbackWaistPos, 0.130f);
			}

			// 3. Resolve stage collisions (chairs, benches, stage floor & nearby 3D stage meshes)
			ResolveStageCollisions(pos, nodeRadius, prevPos);
		}

		// Anti-inversion guard ONLY (allows full 95-deg sitting lap drape & wide-leg flare,
		// while preventing skirt pleats from ever flipping backward or inverting inside out!)
		static void LimitSkirt(OsageChain& ch)
        {
            const float deg1 = ch.upperGarment ? 22.0f : 72.0f;
            const float degN = ch.upperGarment ? 28.0f : 86.0f;
            for (size_t i=1;i<ch.curPos.size();++i) {
                const vec3 axis = ch.skirtRest[i]-ch.skirtRest[i-1];
                if (glm::length(axis)<1e-6f) continue;
                const vec3 unit = glm::normalize(axis);
                const vec3 d = ch.curPos[i]-ch.curPos[i-1];
                const vec3 tangent = d-unit*glm::dot(unit,d);
                // Keep a positive projection onto the moving bind segment.
                // A bend past 90 degrees lets the next link fold through the waist;
                // short upper-garment hems (jackets/shirts) stay below 34-44 deg so they never wing out horizontally.
                const float angle = glm::radians(i==1 ? deg1 : degN);
                const float length = glm::length(d);
                vec3 dir = unit;
                if (length>1e-6f && glm::dot(unit,d) >= std::cos(angle)*length)
                    dir = d/length;
                else if (glm::length(tangent)>1e-6f)
                    dir = unit*std::cos(angle)+glm::normalize(tangent)*std::sin(angle);
                const vec3 limited = ch.curPos[i-1]+dir*ch.segLengths[i];
                ch.prevPos[i] += limited-ch.curPos[i];
                ch.curPos[i] = limited;
            }
        }

        void SolveCrossLinks()
		{
			constexpr int kCrossLinkPasses = 6;
			for (int pass = 0; pass < kCrossLinkPasses; ++pass)
			{
				for (const auto& l : links)
				{
					auto& ca = osageChains[l.a];
					auto& cb = osageChains[l.b];
					if (ca.playing || cb.playing) continue;
					vec3& a = ca.curPos[l.i];
					vec3& b = cb.curPos[l.j];
					const vec3 delta = b - a;
					const float d = glm::length(delta);
					const float maxW = l.width * 1.12f;
					// Fabric folds inward. A hard minimum bind width holds a flared hem open.
					const float minW = (!ca.isHair && !cb.isHair) ? 0.0f : l.width * 0.78f;
					if (d > maxW && d > 1e-6f)
					{
						const vec3 correction = delta * (0.48f * (d - maxW) / d);
						a += correction;
						b -= correction;
					}
					else if (d < minW && d > 1e-6f)
					{
						const vec3 correction = delta * (0.35f * (minW - d) / d);
						a -= correction;
						b += correction;
					}
					// Resolve cloth fabric midpoint between adjacent linked panels against legs/torso!
					const vec3 mid = 0.5f * (a + b);
					const vec3 anchorMid = 0.5f * (ca.curPos[l.i - 1] + cb.curPos[l.j - 1]);
					vec3 resolved = mid;
					const float radius = l.i <= ca.param.nodes.size() ? ca.param.nodes[l.i - 1].coliR : 0.01f;
					const bool useSegMid = (ca.param.coliType >= 1) || (!ca.hasSkinParam && ca.skirt);
					ResolveBoneCollisions(resolved, radius, ca, l.i,
						useSegMid ? &anchorMid : nullptr, ca.skirt && !ca.upperGarment);
					const vec3 push = resolved - mid;
					a += push;
					b += push;
					// Collision projection should not become an outward impulse on
					// the next Verlet tick for ANY linked cloth panel (skirts, dresses, coats, jackets!).
					if (!ca.isHair) ca.prevPos[l.i] += push;
					if (!cb.isHair) cb.prevPos[l.j] += push;
				}
				for (auto& chain : osageChains)
				{
					if (!chain.linked || chain.playing) continue;
					const bool useSegNode = (chain.param.coliType >= 1) || (!chain.hasSkinParam && chain.skirt);
					for (size_t i = 1; i < chain.curPos.size(); ++i)
					{
						vec3& end = chain.curPos[i];
						const vec3 before = end;
						const vec3 anchor = chain.curPos[i - 1];
						const float radius = i <= chain.param.nodes.size() ? chain.param.nodes[i - 1].coliR : 0.01f;
						ResolveBoneCollisions(end, radius, chain, i,
							useSegNode ? &anchor : nullptr, chain.skirt && !chain.upperGarment);
						const vec3 dir = end - anchor;
						const float length = glm::length(dir);
						if (length > 1e-6f) end = anchor + dir * (chain.segLengths[i] / length);
						if (!chain.isHair) chain.prevPos[i] += (end - before);
                    }
                    if (chain.skirt) LimitSkirt(chain);
				}
			}
		}

		// Long, unconstrained locks: evaluate every acceleration from the same
		// pose before projecting contacts and lengths (CRE/rob/ex_block.cpp).
		void SeparateChains(const OsageChain& ch,size_t i,vec3& point) const
		{
			if (ch.contactChain>=osageChains.size() || i<2 || i>ch.param.nodes.size()) return;
			const auto& other=osageChains[ch.contactChain];
            if (other.bodyContacts != ch.bodyContacts) return;
			const vec3& rootPos = ch.curPos[0];
			for (size_t j=1;j<other.curPos.size() && j<=other.param.nodes.size();++j) {
				// Never repel a child sub-lock away from its own attachment joint on the parent twin-tail!
				const vec3 toRoot = other.curPos[j] - rootPos;
				if (glm::dot(toRoot, toRoot) < 0.0081f) continue; // < 9cm from attachment point
				const float radius=(ch.param.nodes[i-1].coliR+other.param.nodes[j-1].coliR) * 0.75f;
				const vec3 delta=point-other.curPos[j];
				const float d2=glm::dot(delta,delta);
				if (d2>1e-12f && d2<radius*radius)
					point+=delta*(radius/std::sqrt(d2)-1.f) * 0.5f;
			}
		}

		static vec3 GravityAt(vec3 /*delta*/, float weight)
		{
			// Authentic Project DIVA OSAGE gravity: straight world -Y (the segment-length
			// projection automatically provides the exact conservative tension force!).
			constexpr float g = 0.00360f;
			return vec3(0.0f, -g * weight, 0.0f);
		}

		static vec3 NodeGravity(const std::vector<vec3>& points,size_t i,float weight)
		{
			vec3 g=GravityAt(points[i]-points[i-1],weight);
			if (i+1<points.size()) g=(g+GravityAt(points[i]-points[i+1],weight))*0.5f;
			return g;
		}

		void StepLongHair(OsageChain& ch, const std::vector<vec3>& rest, const mat4& parent)
		{
			const size_t n = ch.curPos.size();
			auto& pos = ch.curPos;
			auto& prev = ch.prevPos;
			vec3 axis = vec3((parent * ch.forceFrame)[0]);
			// Only legacy chains without a rotation helper use the head's
			// forward axis (+Z in j_kao_wj; +X is head UP!). EXP parents already orient the authored force.
			if (ch.helpers.empty() && ch.parentBone == "j_kao_wj")
			{
				const vec3 forward(parent[2]);
				axis -= 2.0f * std::max(0.0f, glm::dot(axis, forward)) * forward;
			}
			// Authentic Project DIVA force scaling: gentle root arch on head-parented twin-tails,
			// and minimal force on mid-tail child locks (c_tail_l_u/u2/f2) so they never balloon sideways over arms!
			const float kForceScale = (ch.parentBone == "j_kao_wj") ? 0.065f : 0.025f;
			vec3 force = glm::length(axis) > 1e-6f ? glm::normalize(axis) * (ch.param.force * kForceScale) : vec3(0);
			// SEGA air_res (0.70..0.95) is velocity retention per 60Hz tick; preserve authentic responsiveness.
			const float airKeep = std::clamp(ch.param.airRes, 0.55f, 0.94f);
			const float effMoveCancel = std::max(std::clamp(ch.param.moveCancel, 0.0f, 1.0f), moveCancelOverride);
			const vec3 anchor = rest[0];
			const vec3 move = anchor - pos[0];
			// A timeline cut must not turn a teleport into a velocity impulse.
			if (glm::length(move) > 0.45f) pos = prev = rest;
			else for (size_t i = 1; i < n; ++i)
			{
				const float t = float(i) / float(n - 1);
				const float cancel = std::clamp(ch.param.nodes[i - 1].inertialCancel, 0.0f, 1.0f);
				const vec3 follow = move * glm::mix(cancel * (1.f - 0.35f * t), 1.f, effMoveCancel);
				pos[i] += follow;
				prev[i] += follow;
			}
			pos[0] = prev[0] = anchor;
			const OsageChain* parentHair = (ch.parentHairChain < osageChains.size() && osageChains[ch.parentHairChain].initialized)
				? &osageChains[ch.parentHairChain] : nullptr;
			auto tetherToParentHair = [&](size_t i, vec3& p, float stiffness) {
				if (!parentHair || i >= ch.parentBindSep.size() || parentHair->curPos.empty()) return;
				const size_t pIdx = std::min(ch.parentHairJoint + i, parentHair->curPos.size() - 1);
				const vec3& pPos = parentHair->curPos[pIdx];
				const vec3 diff = p - pPos;
				const float d = glm::length(diff);
				const float maxSep = ch.parentBindSep[i] + 0.018f + 0.004f * static_cast<float>(i);
				if (d > maxSep && d > 1e-6f)
					p = pPos + (diff / d) * glm::mix(d, maxSep, stiffness);
			};

			vec3 prevNodeVel = move;
			float invMass[64];
			invMass[0] = 0.0f;
			for (size_t i = 1; i < n; ++i)
			{
				const auto& nd = ch.param.nodes[i - 1];
				const float effW = std::clamp(nd.weight, 0.25f, 4.0f);
				if (i < 64) invMass[i] = 1.0f / effW;
				const vec3 oldPos = pos[i];
				const vec3 g = GravityAt(vec3(0.0f), effW);
				const vec3 v = oldPos - prev[i];
				vec3 dampedV = v * airKeep;
				// Authentic SEGA stiffness for long hanging hair: couple relative velocity along the strand
				if (ch.param.stiffness > 0.0f)
					dampedV = glm::mix(dampedV, prevNodeVel * airKeep, std::clamp(ch.param.stiffness * 0.25f, 0.0f, 0.30f));
				// Subtle velocity cohesion for child sub-locks so they swing with their parent twin-tail
				if (parentHair && !parentHair->curPos.empty())
				{
					const size_t pIdx = std::min(ch.parentHairJoint + i, parentHair->curPos.size() - 1);
					const vec3 pVel = (parentHair->curPos[pIdx] - parentHair->prevPos[pIdx]) * airKeep;
					dampedV = glm::mix(dampedV, pVel, 0.20f);
				}
				prevNodeVel = v;
				vec3 step = dampedV + g + force + windAcceleration * (ch.param.windAfc * 0.65f);
				// Subtle root-only silhouette support on node 1 of head-parented twin-tails
				if (i == 1 && ch.parentBone == "j_kao_wj")
					step += (rest[i] - oldPos) * 0.035f;
				const float speed = glm::length(step);
				if (speed > 0.11f) step *= (0.11f / speed);
				prev[i] = oldPos;
				pos[i] = oldPos + step;
				force *= ch.param.forceGain;
			}
			// Symmetric two-sided PBD solver (bidirectional mass-weighted distance constraints + body/stage collisions):
			// Unlike 1-way top-down projection, lower heavy hair nodes pull back on upper nodes so a draped
			// twin-tail NEVER siphons upward over an arm like a motorized pulley or launches above the head!
			bool nodeContacted[64] = {};
			constexpr int kPbdIters = 20;
			for (int iter = 0; iter < kPbdIters; ++iter)
			{
				const bool reverse = (iter & 1) != 0;
				if (!reverse)
				{
					for (size_t i = 1; i < n; ++i)
					{
						const float w0 = (i - 1 < 64) ? invMass[i - 1] : 1.0f;
						const float w1 = (i < 64) ? invMass[i] : 1.0f;
						const float wSum = w0 + w1;
						if (wSum < 1e-8f) continue;
						const vec3 d = pos[i] - pos[i - 1];
						const float len = glm::length(d);
						if (len < 1e-6f) continue;
						const vec3 corr = d * ((len - ch.segLengths[i]) / len);
						pos[i - 1] += corr * (w0 / wSum);
						pos[i]     -= corr * (w1 / wSum);
					}
				}
				else
				{
					for (size_t i = n - 1; i >= 1; --i)
					{
						const float w0 = (i - 1 < 64) ? invMass[i - 1] : 1.0f;
						const float w1 = (i < 64) ? invMass[i] : 1.0f;
						const float wSum = w0 + w1;
						if (wSum < 1e-8f) continue;
						const vec3 d = pos[i] - pos[i - 1];
						const float len = glm::length(d);
						if (len < 1e-6f) continue;
						const vec3 corr = d * ((len - ch.segLengths[i]) / len);
						pos[i - 1] += corr * (w0 / wSum);
						pos[i]     -= corr * (w1 / wSum);
					}
				}
				pos[0] = anchor;
				if ((iter & 1) == 1 || iter == kPbdIters - 1)
				{
					for (size_t i = 1; i < n; ++i)
					{
						const f32 coliR = ch.param.nodes[i - 1].coliR;
						const vec3 before = pos[i];
						SeparateChains(ch, i, pos[i]);
						tetherToParentHair(i, pos[i], 0.65f);
						ResolveBoneCollisions(pos[i], coliR, ch, i,
							(ch.param.coliType == 2 || (ch.param.coliType == 1 && i > 1)) ? &pos[i - 1] : nullptr, false, &prev[i]);
						const vec3 push = pos[i] - before;
						if (glm::dot(push, push) > 1e-10f && i < 64)
							nodeContacted[i] = true;
					}
				}
			}
			// Final exact-length projection + smooth anti-fold (conservative: does NOT inject 1-way creep velocity!)
			for (size_t i = 1; i < n; ++i)
			{
				const f32 coliR = ch.param.nodes[i - 1].coliR;
				const vec3 beforeExact = pos[i];
				// Keep child hair sub-locks coherently bundled BEFORE anti-fold + exact-length projection
				// so consecutive segments NEVER exceed the 60-deg smooth bend limit!
				if (parentHair)
					tetherToParentHair(i, pos[i], 0.85f);
				vec3 d = pos[i] - pos[i - 1];
				const float len = glm::length(d);
				const float length = ch.segLengths[i];
				vec3 dir = (len > 1e-6f) ? (d / len) : vec3(0, -1, 0);
				if (i > 1 && len > 1e-6f)
				{
					const vec3 prevSeg = pos[i - 1] - pos[i - 2];
					const float pl0 = glm::length(prevSeg);
					if (pl0 > 1e-6f)
					{
						const vec3 tangent = prevSeg / pl0;
						const float cosine = glm::clamp(glm::dot(dir, tangent), -1.0f, 1.0f);
						constexpr float kMinCos = 0.50f; // cos(60 deg)
						if (cosine < kMinCos)
						{
							vec3 perp = dir - tangent * cosine;
							const float pl = glm::length(perp);
							dir = (pl > 1e-6f)
								? (tangent * kMinCos + (perp / pl) * std::sqrt(1.0f - kMinCos * kMinCos))
								: tangent;
						}
					}
				}
				pos[i] = pos[i - 1] + dir * length;
				// Post-length stage/body collision guard
				const vec3 afterLen = pos[i];
				ResolveBoneCollisions(pos[i], coliR, ch, i, nullptr, false, &prev[i]);
				if (glm::distance(afterLen, pos[i]) > 1e-5f)
				{
					if (i < 64) nodeContacted[i] = true;
					vec3 cd = pos[i] - pos[i - 1];
					const float cl = glm::length(cd);
					if (cl > 1e-6f)
					{
						vec3 cdir = cd / cl;
						if (i > 1)
						{
							const vec3 prevSeg = pos[i - 1] - pos[i - 2];
							const float pl0 = glm::length(prevSeg);
							if (pl0 > 1e-6f)
							{
								const vec3 tangent = prevSeg / pl0;
								const float cosine = glm::clamp(glm::dot(cdir, tangent), -1.0f, 1.0f);
								constexpr float kMinPostCos = 0.50f; // cos(60 deg)
								if (cosine < kMinPostCos)
								{
									vec3 perp = cdir - tangent * cosine;
									const float pl = glm::length(perp);
									cdir = (pl > 1e-6f)
										? (tangent * kMinPostCos + (perp / pl) * std::sqrt(1.0f - kMinPostCos * kMinPostCos))
										: tangent;
								}
							}
						}
						pos[i] = pos[i - 1] + cdir * length;
						const vec3 beforeStg = pos[i];
						ResolveStageCollisions(pos[i], coliR, &prev[i]);
						if (glm::distance(beforeStg, pos[i]) > 1e-5f)
						{
							// Keep node on the floor/stage surface while preserving EXACT segment length!
							const float dy = std::clamp(pos[i].y - pos[i - 1].y, -length, length);
							const float rH = std::sqrt(std::max(0.0f, length * length - dy * dy));
							vec2 h(pos[i].x - pos[i - 1].x, pos[i].z - pos[i - 1].z);
							float hl = glm::length(h);
							if (i > 1)
							{
								const vec2 prevH(pos[i - 1].x - pos[i - 2].x, pos[i - 1].z - pos[i - 2].z);
								const float prevHl = glm::length(prevH);
								if (prevHl > 1e-5f && (hl < 1e-5f || glm::dot(h, prevH) < 0.0f))
								{
									h = prevH;
									hl = prevHl;
								}
							}
							const vec2 hDir = (hl > 1e-5f) ? (h / hl) : vec2(0.0f, -1.0f);
							pos[i] = vec3(pos[i - 1].x + hDir.x * rH, pos[i - 1].y + dy, pos[i - 1].z + hDir.y * rH);
						}
					}
				}
				prev[i] += (pos[i] - beforeExact);
				// Apply smooth sliding damping on contact and cap maximum per-tick velocity
				vec3 postV = pos[i] - prev[i];
				if (i < 64 && nodeContacted[i])
					postV *= std::clamp(ch.param.friction * 0.72f, 0.35f, 0.75f);
				const float postSpd = glm::length(postV);
				if (postSpd > 0.11f)
					postV *= (0.11f / postSpd);
				prev[i] = pos[i] - postV;
			}
		}

		void SimulateOsageChain(OsageChain& ch, bool jumped, bool advance)
		{
			const size_t n = ch.restBindWorld.size();
			if (n < 2) return;

			auto itP = boneWorld.find(ch.parentBone);
			mat4 parentDelta = itP != boneWorld.end() && objBones.count(ch.parentBone)
				? itP->second * objBones.at(ch.parentBone).invBind
				: GetBoneDelta(ch.parentBone);

			mat4 parent = itP != boneWorld.end() ? itP->second : parentDelta;
			for (const auto& helper : ch.helpers)
				parent = glm::translate(parent, helper.translation) * EulerZYX(helper.Rotation(thighRotation));
			if (ch.animatedHelper && itP != boneWorld.end() && objBones.count(ch.parentBone))
				parentDelta = parent * ch.helperBindInverse * objBones.at(ch.parentBone).invBind;

			// Compute kinematic target (rest-pose attached to parent bone) for every node (reusing scratch buffers)
			scratchKinWorld.resize(n);
			scratchKinPos.resize(n);
			auto& kinWorld = scratchKinWorld;
			auto& kinPos = scratchKinPos;
			for (size_t i = 0; i < n; ++i)
			{
				kinWorld[i] = parentDelta * ch.restBindWorld[i];
				kinPos[i] = vec3(kinWorld[i][3]);
			}

			const auto recording = ch.playback.find(currentMotion);
			const bool recorded = recording != ch.playback.end() && itP != boneWorld.end();
			if (recorded) {
				const auto& track = playbacks[recording->second];
				ch.curPos.resize(n);
				ch.curPos[0] = kinPos[0];
				for (size_t i=1; i<n; ++i) {
					const auto& point = track.nodes[ch.nodeStart+i-1];
					const vec3 local(point[0].Sample(playbackFrame), point[1].Sample(playbackFrame), point[2].Sample(playbackFrame));
					const vec3 delta = vec3(parent * vec4(local,1)) - ch.curPos[i-1];
					const float length = glm::length(delta);
					ch.curPos[i] = length > 1e-6f ? ch.curPos[i-1] + delta * (ch.segLengths[i]/length) : kinPos[i];
				}
				ch.prevPos = ch.curPos;
				ch.prevRootPos = kinPos[0];
				if (ch.skirt) ch.skirtRest = kinPos;
				ch.initialized = true;
				advance = false;
				jumped = false;
			} else if (ch.playing) jumped = true;
			ch.playing = recorded;

			if (jumped || !ch.initialized || ch.curPos.size() != n ||
				(advance && glm::distance(kinPos[0],ch.prevRootPos)>0.45f))
			{
				if (ch.skirt)
				{
					ch.previousPelvis = parentDelta;
					ch.skirtRest = kinPos;
				}
				ch.curPos = kinPos;
				const bool authoredStart=ch.hasSkinParam && !ch.upperGarment && itP!=boneWorld.end() &&
					(ch.param.initRotY!=0 || ch.param.initRotZ!=0);
				if (authoredStart) {
					const vec3 axis=vec3((parent*ch.initialFrame)[0]);
					if (glm::length(axis)>1e-6f)
						for (size_t i=1;i<n;i++) ch.curPos[i]=ch.curPos[i-1]+glm::normalize(axis)*ch.segLengths[i];
				}
				// Gentle outward radial initialization on skirts (~18 deg) + immediate collision projection
				// so pleats start cleanly outside seated/spread thighs without popping upward like a tutu!
				if (ch.skirt && !ch.upperGarment)
				{
					const vec3 pelvisCenter = (itP != boneWorld.end()) ? vec3(itP->second[3]) : kinPos[0];
					vec3 radial = kinPos[0] - pelvisCenter;
					radial.y = 0.0f;
					const f32 rl = glm::length(radial);
					if (rl > 1e-4f) radial /= rl;
					else radial = vec3(0.0f, 0.0f, 1.0f);

					vec3 curAnchor = kinPos[0];
					for (size_t i = 1; i < n; ++i)
					{
						vec3 seg = (kinPos[i] - kinPos[i - 1]) + radial * (ch.segLengths[i] * 0.25f);
						if (authoredStart) seg=glm::mix(seg,vec3((parent*ch.initialFrame)[0])*ch.segLengths[i],0.5f);
						const f32 sl = glm::length(seg);
						vec3 nextP = curAnchor + (sl > 1e-5f ? (seg / sl) * ch.segLengths[i] : vec3(0, -ch.segLengths[i], 0));
						const f32 coliR = (i - 1 < ch.param.nodes.size()) ? ch.param.nodes[i - 1].coliR : 0.01f;
						ResolveBoneCollisions(nextP, coliR, ch, i, &curAnchor, true);
						const vec3 d = nextP - curAnchor;
						const f32 dl = glm::length(d);
						if (dl > 1e-5f) nextP = curAnchor + (d / dl) * ch.segLengths[i];
						ch.curPos[i] = nextP;
						curAnchor = nextP;
					}
				}
				ch.prevPos = ch.curPos;
				ch.prevRootPos = kinPos[0];
				ch.initialized = true;
			}

			if (advance && ch.skirt) {
                const mat4 carry = parentDelta * glm::inverse(ch.previousPelvis);
                const float effSkirtMc = std::max(std::clamp(ch.param.moveCancel, 0.0f, 1.0f), moveCancelOverride);
                // Let the hem lag behind the waist while keeping both Verlet samples in the same frame,
                // and respect moveCancel / DSC OSAGE_MV_CCL during fast spins and cuts.
                for (size_t i=0; i<n; ++i) {
                    const float baseFollow = 1.f - 0.65f * float(i) / float(n-1);
                    const float follow = glm::mix(baseFollow, 1.f, effSkirtMc);
                    ch.curPos[i] = glm::mix(ch.curPos[i], vec3(carry*vec4(ch.curPos[i],1)), follow);
                    ch.prevPos[i] = glm::mix(ch.prevPos[i], vec3(carry*vec4(ch.prevPos[i],1)), follow);
                }
                ch.previousPelvis = parentDelta;
                ch.prevRootPos = kinPos[0];
                ch.skirtRest = kinPos;
            }

            // Single-node chains (e.g. short hair locks, collars) stay smoothly spring-damped to their kinematic target
			const f32 airDamp=ch.hasSkinParam ? std::clamp(ch.param.airRes,0.f,1.f) :
				std::clamp(1.0f-ch.param.airRes*0.35f,0.45f,0.96f);
			const f32 gravStep = std::clamp(ch.param.force, 0.0f, 0.06f) * 0.16f;
			const vec3 rootMove = kinPos[0] - ch.prevRootPos;
			if (advance) ch.prevRootPos = kinPos[0];

			const bool longHair = ch.isLongHair && itP != boneWorld.end();
			if (advance && longHair)
				StepLongHair(ch, kinPos, parent);
			else if (advance)
			{
				// Node 0 is anchored to parent bone's root position
				ch.curPos[0] = kinPos[0];
				ch.prevPos[0] = kinPos[0];
				float arcLength = 0.0f;
				const vec3 axis=vec3((parent*ch.forceFrame)[0]);
				// Authentic SEGA force scaling: ext_skp root.force (0.02..0.08) scaled to gravity-comparable m/frame^2
				constexpr float kForceScale = 0.085f;
				vec3 force=glm::length(axis)>1e-6f ? glm::normalize(axis)*(ch.param.force * kForceScale) : vec3(0);
				// Legacy skirts lacking an oriented helper use a gentler pelvis-space bias.
				if (ch.skirt && ch.helpers.empty()) force *= 0.35f;
				vec3 previousVelocity=rootMove;
				vec3 oldAnchor=kinPos[0];
				mat3 prevSimRot = mat3(kinWorld[0]);

				for (size_t i = 1; i < n; ++i)
				{
					const SkinParamNode nd = (i - 1 < ch.param.nodes.size()) ? ch.param.nodes[i - 1] : SkinParamNode {};
					const f32 cancel = std::clamp(nd.inertialCancel, 0.0f, 1.0f);

					// Verlet velocity with SEGA air_res retention
					const vec3 velocity=ch.curPos[i]-ch.prevPos[i];
					vec3 vel=velocity*airDamp;
					const vec3 oldPos=ch.curPos[i];
					const float weight=std::clamp(nd.weight,0.10f,4.0f);
					if (ch.hasSkinParam) {
						// Integrate from the same pre-constraint pose for both neighbours.
						vec3 g=GravityAt(oldPos-oldAnchor,weight);
						if (i+1<n) g=(g+GravityAt(oldPos-ch.curPos[i+1],weight))*0.5f;
						const float keep = ch.isHair
							? std::clamp(airDamp, 0.50f, 0.93f)
							: std::clamp(airDamp * 0.90f, 0.35f, 0.86f);
						vec3 dampedVel = velocity * keep;
						if (ch.param.stiffness > 0.0f)
							dampedVel = glm::mix(dampedVel, previousVelocity * keep, std::clamp(ch.param.stiffness * 0.35f, 0.0f, 0.45f));
						vel = dampedVel + g + force + windAcceleration * ch.param.windAfc;
						force*=ch.param.forceGain;
					}
					oldAnchor=oldPos;
					previousVelocity=velocity;
					// Move both Verlet samples with the parent to cancel inertia without injecting velocity.
					const float effMc = std::max(std::clamp(ch.param.moveCancel, 0.0f, 1.0f), moveCancelOverride);
					ch.curPos[i]+=rootMove*glm::mix(cancel,1.f,effMc);
					const f32 vLen = glm::length(vel);
					if (vLen > 0.06f) vel *= (0.06f / vLen);

					ch.prevPos[i] = ch.curPos[i];

					// Subtle rest guide keeps short locks and linked skirt panels stable without fighting physics.
					const float tChain=float(i)/float(n-1);
					const float baseStiff=ch.skirt?0.045f:(n<=3?0.22f:0.06f);
					const float restore=std::clamp(baseStiff*(1.2f-0.55f*tChain),0.02f,ch.skirt?0.18f:0.35f);
					vec3 nextP=ch.curPos[i]+vel;
					if (!ch.hasSkinParam) {
						nextP+=windAcceleration*ch.param.windAfc;
						nextP.y-=ch.skirt ? 0.0032f : gravStep*std::pow(ch.param.forceGain,float(i-1))*0.4f;
					}
					arcLength += ch.segLengths[i];
					vec3 target = kinPos[i];
					if (ch.skirt) {
						const float drape = glm::smoothstep(0.08f, 0.36f, arcLength);
						target = glm::mix(target, kinPos[0] - vec3(0,arcLength,0), 0.55f*drape);
					}
					if (ch.isHair && n >= 8)
					{
						const float hanging = 0.65f * glm::smoothstep(0.0f, 0.55f, tChain);
						target = glm::mix(target, kinPos[0] - vec3(0, arcLength, 0), hanging);
					}
					nextP = glm::mix(nextP, target, restore);
					if (ch.hasSkinParam && ch.param.stiffness>0) {
						const vec3 jointTarget=ch.curPos[i-1]+kinPos[i]-kinPos[i-1];
						nextP=glm::mix(nextP,jointTarget,std::clamp(ch.param.stiffness,0.f,0.85f));
					}

					// Authentic parent-relative hinge limit (around simulated parent joint frame, not rigid rest pose!)
					const vec3 anchor = ch.curPos[i - 1];
					const vec3 refDir = kinPos[i] - kinPos[i - 1];
					const f32 segLen = ch.segLengths[i];
					vec3 curDir = nextP - anchor;
					f32 curLen = glm::length(curDir);
					if (curLen < 1e-5f)
						curDir = (glm::length(refDir) > 1e-5f) ? glm::normalize(refDir) : vec3(0.0f, -1.0f, 0.0f);
					else
						curDir /= curLen;

					mat3 segRefBasis = prevSimRot;
					if (i > 1)
					{
						const mat3 relRest = glm::transpose(mat3(kinWorld[i - 2])) * mat3(kinWorld[i - 1]);
						segRefBasis = prevSimRot * relRest;
					}
					if (glm::length(refDir) > 1e-5f)
					{
						const vec3 expectedDir = (i == 1) ? glm::normalize(refDir) : glm::normalize(segRefBasis[0]);
						const mat3 basis = mat3(RotationFromTo(segRefBasis[0], expectedDir)) * segRefBasis;
						const vec3 local = glm::transpose(basis) * curDir;
						auto limit = [](float angle, float lo, float hi) {
							return std::clamp(angle, glm::radians(std::min(lo, hi)), glm::radians(std::max(lo, hi)));
						};
						const float y = limit(-std::atan2(local.z, std::hypot(local.x, local.y)), nd.hingeYMin, nd.hingeYMax);
						const float z = limit(std::atan2(local.y, local.x), nd.hingeZMin, nd.hingeZMax);
						curDir = glm::normalize(basis * vec3(std::cos(z) * std::cos(y), std::sin(z) * std::cos(y), -std::sin(y)));
					}

					nextP = anchor + curDir * segLen;

					// Resolve exact bone-attached capsules/spheres/planes + segment-vs-capsule (coli_type >= 1) + stage collisions!
					const bool useSeg = (ch.param.coliType == 2) || (ch.param.coliType == 1 && (ch.skirt || i > 1)) || (!ch.hasSkinParam && ch.skirt);
					const vec3* segPtr = useSeg ? &anchor : nullptr;
					const vec3 beforeContact=nextP;
					SeparateChains(ch,i,nextP);
					ResolveBoneCollisions(nextP, nd.coliR, ch, i, segPtr, ch.skirt && !ch.upperGarment, &ch.prevPos[i]);

					// Re-enforce exact segment length after collision push
					curDir = nextP - anchor;
					curLen = glm::length(curDir);
					if (curLen > 1e-5f) { curDir /= curLen; nextP = anchor + curDir * segLen; }
					else { curDir = vec3(0, -1, 0); nextP = anchor + curDir * segLen; }

					// Post-length stage collision pass so short hair/skirts also rest cleanly on chairs/floors
					{
						const vec3 afterLen = nextP;
						ResolveStageCollisions(nextP, nd.coliR, &ch.prevPos[i]);
						if (glm::distance(afterLen, nextP) > 1e-5f)
						{
							const vec3 cd = nextP - anchor;
							const f32 cl = glm::length(cd);
							if (cl > 1e-5f) { curDir = cd / cl; nextP = anchor + curDir * segLen; }
						}
					}

					// Short torso chains share skin weights with rigid chest bones.
					if (ch.chest && segLen > 1e-6f && glm::length(refDir) > 1e-6f) {
						const vec3 rest = glm::normalize(refDir);
						const vec3 candidate = (nextP - anchor) / segLen;
						const vec3 tangent = candidate - rest * glm::dot(candidate, rest);
						const float sway = std::min(1.f, .14f / std::max(glm::length(tangent), 1e-6f));
						const vec3 limited = anchor + segLen * glm::normalize(rest + tangent * sway);
						ch.prevPos[i] += limited - nextP;
						nextP = limited;
						curDir = (nextP - anchor) / segLen;
					}
					const vec3 contactPush = nextP - beforeContact;
					if (glm::dot(contactPush, contactPush) > 1e-10f)
					{
						ch.prevPos[i] += contactPush;
						if (ch.hasSkinParam)
							ch.prevPos[i] = glm::mix(nextP, ch.prevPos[i], std::clamp(ch.param.friction, 0.0f, 1.0f));
					}
					prevSimRot = mat3(RotationFromTo(segRefBasis[0], curDir)) * segRefBasis;
					ch.curPos[i] = nextP;
				}
			}

			if (advance && ch.skirt) LimitSkirt(ch);
            // Authentic parallel-transport bone orientation propagation down the chain (zero twist kinks!)
			const vec3 rootShift = kinPos[0] - ch.curPos[0];
			mat3 prevRot = mat3(kinWorld[0]);
			for (size_t i = 0; i + 1 < n; ++i)
			{
				const vec3 simDir = ch.curPos[i + 1] - ch.curPos[i];
				mat3 curRot;
				if (i == 0)
				{
					curRot = mat3(RotationFromTo(kinPos[1] - kinPos[0], simDir)) * mat3(kinWorld[0]);
				}
				else
				{
					const mat3 relRest = glm::transpose(mat3(kinWorld[i - 1])) * mat3(kinWorld[i]);
					const mat3 predicted = prevRot * relRest;
					curRot = mat3(RotationFromTo(predicted[0], simDir)) * predicted;
				}
				prevRot = curRot;
				const mat4 nodeWorld = glm::translate(mat4(1.0f), ch.curPos[i] + rootShift) * mat4(curRot);
				boneWorld[ch.boneNames[i]] = nodeWorld;
				auto itO = objBones.find(ch.boneNames[i]);
				if (itO != objBones.end())
					boneDelta[ch.boneNames[i]] = nodeWorld * itO->second.invBind;
			}
		}

		const BoneDataSkeleton* boneData = nullptr;
		vec3 windAcceleration=vec3(0);
		const SkinParamDatabase* skinParams = nullptr;
		const StageCollisionData* stageColi = nullptr;
		void SyncBoneDeltaVec()
		{
			std::fill(boneDeltaVec.begin(), boneDeltaVec.end(), mat4(1.0f));
			for (const auto& [name, m] : boneDelta)
			{
				auto [it, inserted] = boneNameToIdx.emplace(name, static_cast<u32>(boneDeltaVec.size()));
				if (inserted) boneDeltaVec.push_back(m);
				else boneDeltaVec[it->second] = m;
			}
		}

		vec3 eyeOffset[2] { vec3(0.0f), vec3(0.0f) };
		std::unordered_map<std::string, ObjBoneInfo> objBones;
		std::unordered_map<std::string, mat4> boneWorld;
		std::unordered_map<std::string, mat4> boneDelta;
		mutable std::unordered_map<std::string, u32> boneNameToIdx;
		mutable std::vector<mat4> boneDeltaVec;
		mutable std::unordered_map<const Comfy::Graphics::Obj*, std::vector<i32>> paletteIdxCache;
		mutable std::unordered_map<const Comfy::Graphics::Obj*, std::vector<std::string>> paletteNameCache;
		std::vector<mat4> scratchKinWorld;
		std::vector<vec3> scratchKinPos;
		vec3 fallbackHeadPos { 0.0f };
		vec3 fallbackChestPos { 0.0f };
		vec3 fallbackWaistPos { 0.0f };
		bool fallbackHeadValid = false;
		bool fallbackChestValid = false;
		bool fallbackWaistValid = false;
		std::vector<OsageChain> osageChains;
		std::vector<OsageDefinition> definitions;
		std::vector<ExNodeDefinition> exNodes;
		std::unordered_map<std::string, vec3> boneLocalTrans;
		std::unordered_map<std::string, vec3> boneLocalRotRad;
		std::vector<OsagePlayback> playbacks;
		int currentMotion = -1;
		int physicsMotion = -1;
		float playbackFrame = 0;
		vec3 thighRotation[2]{};
		struct CrossLink { size_t a, b, i, j; float width; };
		std::vector<CrossLink> links;
		vec3 previousOrigin = vec3(0);
		vec3 previousRootFwd = vec3(0, 0, 1);
		vec3 lastMotionOrigin = vec3(0);
		f32 moveCancelOverride = 0.0f;
		f32 lastEvalFrame = -1e9f;
		bool lastEvalHadMotion = false;
		bool diagLogged = false;
	};
}
