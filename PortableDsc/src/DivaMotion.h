#pragma once
#include "Types.h"
#include "Graphics/Auth3D/ObjSet.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace Comfy::Diva3D
{
	struct MotKeySet
	{
		u8 type = 0; // 0=none, 1=static, 2=linear, 3=hermite
		f32 staticVal = 0.0f;
		std::vector<u16> frames;
		std::vector<f32> values;
		std::vector<f32> tangents;

		f32 Sample(f32 frame) const
		{
			if (type == 0) return 0.0f;
			if (type == 1 || frames.empty()) return staticVal;
			if (frames.size() == 1 || frame <= static_cast<f32>(frames.front())) return values.front();
			if (frame >= static_cast<f32>(frames.back())) return values.back();

			auto it = std::upper_bound(frames.begin(), frames.end(), static_cast<u16>(frame));
			size_t idx1 = static_cast<size_t>(it - frames.begin());
			if (idx1 == 0) return values.front();
			if (idx1 >= frames.size()) return values.back();
			size_t idx0 = idx1 - 1;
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

		vec3 SampleVec3(const std::string& boneName, f32 frame, size_t subOffset = 0) const
		{
			auto it = boneTrackOffset.find(boneName);
			if (it == boneTrackOffset.end()) return vec3(0.0f);
			const size_t base = it->second + subOffset;
			if (base + 2 >= keySets.size()) return vec3(0.0f);
			return vec3(keySets[base].Sample(frame), keySets[base + 1].Sample(frame), keySets[base + 2].Sample(frame));
		}

		bool HasBone(const std::string& boneName) const
		{
			return boneTrackOffset.find(boneName) != boneTrackOffset.end();
		}
	};

	struct MotDatabase
	{
		std::vector<std::string> boneNames;

		bool ParseMotDb(const u8* data, size_t size)
		{
			if (!data || size < 0x18) return false;
			const u32 boneOff = MotClip::ReadU32(data + 0x10);
			const u32 boneCnt = MotClip::ReadU32(data + 0x14);
			if (boneOff == 0 || boneCnt == 0 || boneCnt > 4096 || boneOff + boneCnt * 4 > size)
				return false;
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

		bool ParseFirstMotion(const u8* data, size_t size, MotClip& out) const
		{
			if (!data || size < 16) return false;
			const u32 infoOff = MotClip::ReadU32(data + 0);
			const u32 typesOff = MotClip::ReadU32(data + 4);
			const u32 keysOff = MotClip::ReadU32(data + 8);
			const u32 bonesOff = MotClip::ReadU32(data + 12);
			if (infoOff == 0 || typesOff == 0 || keysOff == 0 || bonesOff == 0 || bonesOff >= size)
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

			out.keySets.resize(ksCount);
			for (u16 i = 0; i < ksCount; ++i)
			{
				const size_t wOff = typesOff + (i / 8) * 2;
				if (wOff + 2 > size) break;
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
					if (p + 4 > size) break;
					ks.staticVal = MotClip::ReadF32(data + p);
					p += 4;
				}
				else if (ks.type == 2 || ks.type == 3)
				{
					if (p + 2 > size) break;
					const u16 cnt = MotClip::ReadU16(data + p);
					p += 2;
					if (p + cnt * 2 > size) break;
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
						if (p + cnt * 4 > size) break;
						for (u16 k = 0; k < cnt; ++k)
						{
							ks.values[k] = MotClip::ReadF32(data + p);
							p += 4;
						}
					}
					else
					{
						if (p + cnt * 8 > size) break;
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

			// Map bone names to their keyset base offsets:
			// bone[0] (n_hara_cp) uses 6 tracks (pos XYZ + rot XYZ), every subsequent bone uses 3 tracks.
			out.boneTrackOffset.clear();
			size_t cursor = 0;
			for (size_t i = 0; i < out.boneIds.size(); ++i)
			{
				const u16 bid = out.boneIds[i];
				const std::string name = (bid < boneNames.size()) ? boneNames[bid] : ("bone_" + std::to_string(bid));
				out.boneTrackOffset[name] = cursor;
				cursor += (i == 0) ? 6 : 3;
			}
			return !out.keySets.empty();
		}
	};

	// Humanoid skeletal rig reconstructed directly from Obj::Skeleton inverse-bind-pose matrices,
	// driven by DIVA .mot animations (root hips + chest/head aim IK + 2-bone arm/leg IK + FK fingers + spring hair/skirt!).
	class DivaHumanoidRig
	{
	public:
		struct SpringChain
		{
			std::vector<std::string> boneNames;
			std::string parentBone;
			std::vector<vec3> restLocalOffsets;
			std::vector<vec3> tipPos;
			std::vector<vec3> tipVel;
			f32 stiffness = 24.0f;
			f32 damping = 6.5f;
			f32 gravity = 6.5f;
			bool initialized = false;
		};

		// Register all bones from loaded character module ObjSets (body + hands + head/hair)
		void RegisterObjSet(const Comfy::Graphics::ObjSet& objSet)
		{
			for (const auto& obj : objSet.Objects)
			{
				if (!obj.Skeleton.has_value()) continue;
				for (const auto& b : obj.Skeleton->Bones)
				{
					if (b.Name.empty()) continue;
					// Obj::Skeleton::Bone::Transform is the inverse bind pose matrix (column-major glm::mat4
					// or row-major transposed — let's check translation column/row cleanly!)
					mat4 invBind = b.Transform;
					// ComfyLib stores Bone::Transform as row-major 4x4 (translation in row 3 -> column 3 after transpose).
					// Check where the non-zero translation lives!
					const vec3 col3(invBind[3][0], invBind[3][1], invBind[3][2]);
					const vec3 row3(invBind[0][3], invBind[1][3], invBind[2][3]);
					if (glm::length(row3) > 1e-4f && glm::length(col3) < 1e-4f)
						invBind = glm::transpose(invBind);

					const mat4 bindWorld = glm::inverse(invBind);
					const vec3 restPos = vec3(bindWorld[3]);
					if (restWorldPos.find(b.Name) == restWorldPos.end())
					{
						restWorldPos[b.Name] = restPos;
						restBindWorld[b.Name] = bindWorld;
						restInvBind[b.Name] = invBind;
					}
				}
			}
		}

		void FinalizeRig()
		{
			// Extract canonical humanoid joint rest positions (with exact Miku XHD defaults as fallback)
			auto posOr = [&](const char* name, vec3 def) -> vec3 {
				auto it = restWorldPos.find(name);
				return it != restWorldPos.end() ? it->second : def;
			};

			pHips   = posOr("kl_kosi_etc_wj", vec3(0.0f, 0.93f, 0.0f));
			pChest  = posOr("kl_mune_b_wj", vec3(0.0f, 1.18f, 0.0f));
			pNeck   = posOr("n_kubi_wj_ex", vec3(0.0f, 1.29f, 0.0f));
			pHead   = posOr("j_kao_wj", vec3(0.0f, 1.35f, 0.0f));

			pShldrL = posOr("j_kata_l_wj_cu", vec3(0.115f, 1.245f, -0.01f));
			pElbowL = posOr("j_ude_l_wj",     vec3(0.32f,  1.245f, -0.02f));
			pWristL = posOr("kl_te_l_wj",     vec3(0.51f,  1.245f, -0.01f));

			pShldrR = posOr("j_kata_r_wj_cu", vec3(-0.115f, 1.245f, -0.01f));
			pElbowR = posOr("j_ude_r_wj",     vec3(-0.32f,  1.245f, -0.02f));
			pWristR = posOr("kl_te_r_wj",     vec3(-0.51f,  1.245f, -0.01f));

			pHipL   = posOr("j_momo_l_wj",    vec3(0.078f, 0.87f, 0.0f));
			pKneeL  = posOr("j_sune_l_wj",    vec3(0.078f, 0.48f, 0.01f));
			pAnkleL = posOr("kl_asi_l_wj_co", posOr("n_asi_l_wj_ex", vec3(0.078f, 0.09f, -0.02f)));
			pToeL   = posOr("kl_toe_l_wj",    posOr("n_toe_l_wj_ex", vec3(0.078f, 0.02f, 0.09f)));

			pHipR   = posOr("j_momo_r_wj",    vec3(-0.078f, 0.87f, 0.0f));
			pKneeR  = posOr("j_sune_r_wj",    vec3(-0.078f, 0.48f, 0.01f));
			pAnkleR = posOr("kl_asi_r_wj_co", posOr("n_asi_r_wj_ex", vec3(-0.078f, 0.09f, -0.02f)));
			pToeR   = posOr("kl_toe_r_wj",    posOr("n_toe_r_wj_ex", vec3(-0.078f, 0.02f, 0.09f)));

			// Auto-discover ALL OSAGE spring-pendulum chains (*_000_wj .. *_015_wj) across loaded module objsets!
			springs.clear();
			std::vector<std::string> chainPrefixes;
			for (const auto& [bname, _] : restWorldPos)
			{
				if (bname.size() > 7 && bname.compare(bname.size() - 7, 7, "_000_wj") == 0)
					chainPrefixes.push_back(bname.substr(0, bname.size() - 7));
			}
			std::sort(chainPrefixes.begin(), chainPrefixes.end());

			for (const std::string& prefix : chainPrefixes)
			{
				// Only simulate genuine cloth/hair/ribbon/accessory OSAGE chains (never rigid body/hand/leg bones)
				const bool isHair = (prefix.find("hair") != std::string::npos || prefix.find("kami") != std::string::npos ||
				    prefix.find("twin") != std::string::npos || prefix.find("atama") != std::string::npos ||
				    prefix.find("mimi") != std::string::npos || prefix.find("hat") != std::string::npos ||
				    prefix.find("poni") != std::string::npos || prefix.find("side") != std::string::npos);
				const bool isSkirt = (prefix.find("skirt") != std::string::npos || prefix.find("kosi") != std::string::npos ||
				    prefix.find("suso") != std::string::npos || prefix.find("coat") != std::string::npos ||
				    prefix.find("frill") != std::string::npos || prefix.find("cloth") != std::string::npos ||
				    prefix.find("ribbon") != std::string::npos || prefix.find("tail") != std::string::npos ||
				    prefix.find("tie") != std::string::npos || prefix.find("neck") != std::string::npos ||
				    prefix.find("muff") != std::string::npos || prefix.find("cape") != std::string::npos ||
				    prefix.find("belt") != std::string::npos || prefix.find("himo") != std::string::npos);
				if (!isHair && !isSkirt) continue;

				std::vector<std::string> nodes;
				for (int i = 0; i < 16; ++i)
				{
					char buf[96];
					std::snprintf(buf, sizeof(buf), "%s_%03d_wj", prefix.c_str(), i);
					if (restWorldPos.find(buf) == restWorldPos.end()) break;
					nodes.push_back(buf);
				}
				if (nodes.size() < 2) continue;

				std::string parent = "kl_mune_b_wj";
				f32 stiff = 34.0f, damp = 7.5f, grav = 6.0f;
				if (isHair)
				{
					parent = "j_kao_wj";
					const bool isFront = (prefix.find("front") != std::string::npos || nodes.size() <= 3);
					stiff = isFront ? 55.0f : 26.0f;
					damp = isFront ? 10.0f : 6.5f;
					grav = isFront ? 4.0f : 7.5f;
				}
				else
				{
					const f32 rootY = restWorldPos[nodes[0]].y;
					parent = (rootY > pHips.y + 0.12f) ? "kl_mune_b_wj" : "kl_kosi_etc_wj";
					stiff = 42.0f;
					damp = 9.0f;
					grav = 6.5f;
				}

				SpringChain sc;
				sc.parentBone = parent;
				sc.stiffness = stiff;
				sc.damping = damp;
				sc.gravity = grav;
				vec3 prevP = posOr(parent.c_str(), pHead);
				for (const auto& nb : nodes)
				{
					sc.boneNames.push_back(nb);
					sc.restLocalOffsets.push_back(restWorldPos[nb] - prevP);
					prevP = restWorldPos[nb];
				}
				springs.push_back(std::move(sc));
			}
			lastEvalFrame = -1e9f;
		}

		static mat4 EulerXYZ(vec3 r)
		{
			mat4 m(1.0f);
			m = glm::rotate(m, r.z, vec3(0.0f, 0.0f, 1.0f));
			m = glm::rotate(m, r.y, vec3(0.0f, 1.0f, 0.0f));
			m = glm::rotate(m, r.x, vec3(1.0f, 0.0f, 0.0f));
			return m;
		}

		static mat4 RotationFromTo(vec3 fromDir, vec3 toDir)
		{
			fromDir = glm::normalize(fromDir);
			toDir = glm::normalize(toDir);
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

		// Analytical 2-bone IK: returns world delta transforms for upper (A->B) and lower (B->C) segments
		static void Solve2BoneIK(
			vec3 restA, vec3 restB, vec3 restC,
			vec3 worldA, vec3 targetC, vec3 poleDir,
			mat4& outDeltaA, mat4& outDeltaB, vec3& outWorldB, vec3& outWorldC)
		{
			const f32 L1 = std::max(0.01f, glm::length(restB - restA));
			const f32 L2 = std::max(0.01f, glm::length(restC - restB));
			vec3 toT = targetC - worldA;
			f32 dist = glm::length(toT);
			if (dist < 1e-4f) { toT = vec3(0, -1, 0); dist = 0.01f; }
			const vec3 dir = toT / dist;
			dist = std::clamp(dist, std::abs(L1 - L2) + 0.005f, (L1 + L2) - 0.002f);

			const f32 cosA = std::clamp((L1 * L1 + dist * dist - L2 * L2) / (2.0f * L1 * dist), -1.0f, 1.0f);
			const f32 sinA = std::sqrt(std::max(0.0f, 1.0f - cosA * cosA));

			vec3 bendDir = poleDir - dir * glm::dot(poleDir, dir);
			if (glm::length(bendDir) < 1e-4f) bendDir = vec3(0.0f, 0.0f, 1.0f);
			else bendDir = glm::normalize(bendDir);

			outWorldB = worldA + dir * (L1 * cosA) + bendDir * (L1 * sinA);
			outWorldC = worldA + dir * dist;

			const mat4 rotA = RotationFromTo(restB - restA, outWorldB - worldA);
			outDeltaA = glm::translate(mat4(1.0f), worldA) * rotA * glm::translate(mat4(1.0f), -restA);

			const mat4 rotB = RotationFromTo(restC - restB, outWorldC - outWorldB);
			outDeltaB = glm::translate(mat4(1.0f), outWorldB) * rotB * glm::translate(mat4(1.0f), -restB);
		}

		// Evaluate full animated delta matrices (delta[name] * restWorldPos = animatedWorldPos)
		void Evaluate(const MotClip* mot, f32 frame, f32 dt)
		{
			boneDelta.clear();
			if (!mot || mot->frameCount == 0)
			{
				// Subtle breathing idle pose when no motion is loaded
				const f32 breath = std::sin(frame * 0.04f) * 0.012f;
				boneDelta["kl_mune_b_wj"] = glm::translate(mat4(1.0f), vec3(0.0f, breath, 0.0f));
				return;
			}

			const f32 f = std::fmod(std::max(0.0f, frame), static_cast<f32>(std::max<u16>(1, mot->frameCount)));

			// 1. Root hips (n_hara_cp position + kg_hara_y / kl_hara_xz / kl_hara_etc rotations)
			const vec3 haraPos = mot->SampleVec3("n_hara_cp", f, 0);
			const vec3 haraRotY = mot->SampleVec3("kg_hara_y", f);
			const vec3 haraRotXZ = mot->SampleVec3("kl_hara_xz", f);
			const vec3 haraRotEtc = mot->SampleVec3("kl_hara_etc", f);
			const mat4 haraRot = EulerXYZ(vec3(0.0f, haraRotY.y, 0.0f)) * EulerXYZ(haraRotXZ) * EulerXYZ(haraRotEtc);

			// Reference hip position in world space (n_hara_cp at frame 0 is ~1.02m, rest kl_kosi_etc_wj is ~0.93m)
			const vec3 rootOffset = haraPos - vec3(0.0f, pHips.y + 0.09f, 0.0f);
			const vec3 worldHips = pHips + rootOffset;
			const mat4 hipsDelta = glm::translate(mat4(1.0f), worldHips) * haraRot * glm::translate(mat4(1.0f), -pHips);

			// 2. Pelvis (kl_kosi)
			const vec3 kosiY = mot->SampleVec3("kl_kosi_y", f);
			const vec3 kosiXZ = mot->SampleVec3("kl_kosi_xz", f);
			const vec3 kosiEtc = mot->SampleVec3("kl_kosi_etc_wj", f);
			const mat4 pelvisRot = haraRot * EulerXYZ(vec3(0.0f, kosiY.y, 0.0f)) * EulerXYZ(kosiXZ) * EulerXYZ(kosiEtc);
			const mat4 pelvisDelta = glm::translate(mat4(1.0f), worldHips) * pelvisRot * glm::translate(mat4(1.0f), -pHips);
			boneDelta["kl_kosi_etc_wj"] = pelvisDelta;
			boneDelta["n_hara_b_wj_ex"] = hipsDelta;
			boneDelta["n_hara_c_wj_ex"] = hipsDelta;

			// 3. Chest / Upper torso (e_mune_cp target + kl_mune_b_wj rotation)
			const vec3 muneRot = mot->SampleVec3("kl_mune_b_wj", f);
			vec3 worldChest = vec3(hipsDelta * vec4(pChest, 1.0f));
			mat4 chestRot = haraRot * EulerXYZ(muneRot);
			if (mot->HasBone("e_mune_cp"))
			{
				const vec3 eMune = mot->SampleVec3("e_mune_cp", f);
				if (glm::length(eMune) > 0.2f)
				{
					vec3 spineAim = eMune - worldHips;
					if (glm::length(spineAim) > 0.05f)
					{
						const mat4 aimR = RotationFromTo(pChest - pHips, spineAim);
						worldChest = worldHips + glm::normalize(spineAim) * glm::length(pChest - pHips);
						chestRot = aimR * EulerXYZ(vec3(0.0f, haraRotY.y, 0.0f)) * EulerXYZ(muneRot);
					}
				}
			}
			const mat4 chestDelta = glm::translate(mat4(1.0f), worldChest) * chestRot * glm::translate(mat4(1.0f), -pChest);
			boneDelta["kl_mune_b_wj"] = chestDelta;
			boneDelta["j_mune_wj"] = chestDelta;
			boneDelta["j_breast_l_000_wj"] = chestDelta;
			boneDelta["j_breast_r_000_wj"] = chestDelta;

			// 4. Neck & Head (kl_kubi + cl_kao)
			const vec3 kubiRot = glm::clamp(mot->SampleVec3("kl_kubi", f), vec3(-0.35f, -0.55f, -0.35f), vec3(0.35f, 0.55f, 0.35f));
			const vec3 worldNeck = vec3(chestDelta * vec4(pNeck, 1.0f));
			const mat4 neckRot = chestRot * EulerXYZ(kubiRot);
			const mat4 neckDelta = glm::translate(mat4(1.0f), worldNeck) * neckRot * glm::translate(mat4(1.0f), -pNeck);
			boneDelta["n_kubi_wj_ex"] = neckDelta;

			const vec3 worldHead = vec3(neckDelta * vec4(pHead, 1.0f));
			const vec3 kaoRot = mot->HasBone("cl_kao") ? mot->SampleVec3("cl_kao", f) : vec3(0.0f);
			// Clamp extreme Euler angles to keep head upright and natural
			const vec3 clampedKao = glm::clamp(kaoRot, vec3(-0.6f), vec3(0.6f));
			const mat4 headRot = neckRot * EulerXYZ(clampedKao);
			const mat4 headDelta = glm::translate(mat4(1.0f), worldHead) * headRot * glm::translate(mat4(1.0f), -pHead);
			boneDelta["j_kao_wj"] = headDelta;

			// 5. Left & Right Arms (2-bone IK to e_ude_l_cp / e_ude_r_cp!)
			const vec3 worldShldrL = vec3(chestDelta * vec4(pShldrL, 1.0f));
			const vec3 worldShldrR = vec3(chestDelta * vec4(pShldrR, 1.0f));
			const vec3 backDir = vec3(chestRot * vec4(0.0f, -0.35f, -0.95f, 0.0f));

			vec3 targetWristL = mot->SampleVec3("e_ude_l_cp", f);
			if (glm::length(targetWristL) < 0.05f) targetWristL = vec3(chestDelta * vec4(pWristL, 1.0f));
			mat4 armLA, armLB;
			vec3 worldElbowL, worldWristL;
			Solve2BoneIK(pShldrL, pElbowL, pWristL, worldShldrL, targetWristL, backDir, armLA, armLB, worldElbowL, worldWristL);

			vec3 targetWristR = mot->SampleVec3("e_ude_r_cp", f);
			if (glm::length(targetWristR) < 0.05f) targetWristR = vec3(chestDelta * vec4(pWristR, 1.0f));
			mat4 armRA, armRB;
			vec3 worldElbowR, worldWristR;
			Solve2BoneIK(pShldrR, pElbowR, pWristR, worldShldrR, targetWristR, backDir, armRA, armRB, worldElbowR, worldWristR);

			const mat4 wristRotL = EulerXYZ(mot->SampleVec3("kl_te_l_wj", f));
			const mat4 wristDeltaL = glm::translate(mat4(1.0f), worldWristL) * mat4(mat3(armLB)) * wristRotL * glm::translate(mat4(1.0f), -pWristL);
			const mat4 wristRotR = EulerXYZ(mot->SampleVec3("kl_te_r_wj", f));
			const mat4 wristDeltaR = glm::translate(mat4(1.0f), worldWristR) * mat4(mat3(armRB)) * wristRotR * glm::translate(mat4(1.0f), -pWristR);

			boneDelta["j_kata_l_wj_cu"] = armLA;
			boneDelta["n_kata_wide_l_wj_ex"] = armLA;
			boneDelta["n_skata_l_wj_cd_ex"] = armLA;
			boneDelta["n_skata_b_l_wj_cd_cu_ex"] = armLA;
			boneDelta["n_skata_c_l_wj_cd_cu_ex"] = armLA;
			boneDelta["kl_waki_l_wj"] = chestDelta;
			boneDelta["j_ude_l_wj"] = armLB;
			boneDelta["n_hiji_l_wj_ex"] = armLB;
			boneDelta["n_sude_l_wj_ex"] = armLB;
			boneDelta["n_sude_b_l_wj_ex"] = armLB;
			boneDelta["n_sleeve_l_py_wj_ex"] = armLB;
			boneDelta["n_sleeve_l_my_wj_ex"] = armLB;
			boneDelta["n_sleeve_l_pz_wj_ex"] = armLB;
			boneDelta["n_sleeve_l_mz_wj_ex"] = armLB;
			boneDelta["n_ste_l_wj_ex"] = wristDeltaL;
			boneDelta["kl_te_l_wj"] = wristDeltaL;

			boneDelta["j_kata_r_wj_cu"] = armRA;
			boneDelta["n_kata_wide_r_wj_ex"] = armRA;
			boneDelta["n_skata_r_wj_cd_ex"] = armRA;
			boneDelta["n_skata_b_r_wj_cd_cu_ex"] = armRA;
			boneDelta["n_skata_c_r_wj_cd_cu_ex"] = armRA;
			boneDelta["kl_waki_r_wj"] = chestDelta;
			boneDelta["j_ude_r_wj"] = armRB;
			boneDelta["n_hiji_r_wj_ex"] = armRB;
			boneDelta["n_sude_r_wj_ex"] = armRB;
			boneDelta["n_sude_b_r_wj_ex"] = armRB;
			boneDelta["n_sleeve_r_py_wj_ex"] = armRB;
			boneDelta["n_sleeve_r_my_wj_ex"] = armRB;
			boneDelta["n_sleeve_r_pz_wj_ex"] = armRB;
			boneDelta["n_sleeve_r_mz_wj_ex"] = armRB;
			boneDelta["n_ste_r_wj_ex"] = wristDeltaR;
			boneDelta["kl_te_r_wj"] = wristDeltaR;

			// 6. Left & Right Legs (2-bone IK to e_sune_l_cp / e_sune_r_cp!)
			const vec3 worldHipL = vec3(pelvisDelta * vec4(pHipL, 1.0f));
			const vec3 worldHipR = vec3(pelvisDelta * vec4(pHipR, 1.0f));
			const vec3 kneePole = vec3(pelvisRot * vec4(0.0f, 0.0f, 1.0f, 0.0f));

			vec3 targetAnkleL = mot->SampleVec3("e_sune_l_cp", f);
			if (glm::length(targetAnkleL) < 0.05f) targetAnkleL = vec3(pelvisDelta * vec4(pAnkleL, 1.0f));
			mat4 legLA, legLB;
			vec3 worldKneeL, worldAnkleL;
			Solve2BoneIK(pHipL, pKneeL, pAnkleL, worldHipL, targetAnkleL, kneePole, legLA, legLB, worldKneeL, worldAnkleL);

			vec3 targetAnkleR = mot->SampleVec3("e_sune_r_cp", f);
			if (glm::length(targetAnkleR) < 0.05f) targetAnkleR = vec3(pelvisDelta * vec4(pAnkleR, 1.0f));
			mat4 legRA, legRB;
			vec3 worldKneeR, worldAnkleR;
			Solve2BoneIK(pHipR, pKneeR, pAnkleR, worldHipR, targetAnkleR, kneePole, legRA, legRB, worldKneeR, worldAnkleR);

			const mat4 ankleDeltaL = glm::translate(mat4(1.0f), worldAnkleL) * mat4(mat3(pelvisRot)) * EulerXYZ(mot->SampleVec3("kl_asi_l_wj_co", f)) * glm::translate(mat4(1.0f), -pAnkleL);
			const mat4 ankleDeltaR = glm::translate(mat4(1.0f), worldAnkleR) * mat4(mat3(pelvisRot)) * EulerXYZ(mot->SampleVec3("kl_asi_r_wj_co", f)) * glm::translate(mat4(1.0f), -pAnkleR);

			boneDelta["j_momo_l_wj"] = legLA;
			boneDelta["n_momo_a_l_wj_cd_ex"] = legLA;
			boneDelta["n_momo_b_l_wj_ex"] = legLA;
			boneDelta["n_momo_c_l_wj_ex"] = legLA;
			boneDelta["j_sune_l_wj"] = legLB;
			boneDelta["n_hiza_l_wj_ex"] = legLB;
			boneDelta["kl_asi_l_wj_co"] = ankleDeltaL;
			boneDelta["kl_toe_l_wj"] = ankleDeltaL;
			boneDelta["n_asi_l_wj_ex"] = ankleDeltaL;
			boneDelta["n_toe_l_wj_ex"] = ankleDeltaL;
			boneDelta["n_nude_asi_l_wj_ex"] = ankleDeltaL;

			boneDelta["j_momo_r_wj"] = legRA;
			boneDelta["n_momo_a_r_wj_cd_ex"] = legRA;
			boneDelta["n_momo_b_r_wj_ex"] = legRA;
			boneDelta["n_momo_c_r_wj_ex"] = legRA;
			boneDelta["j_sune_r_wj"] = legRB;
			boneDelta["n_hiza_r_wj_ex"] = legRB;
			boneDelta["kl_asi_r_wj_co"] = ankleDeltaR;
			boneDelta["kl_toe_r_wj"] = ankleDeltaR;
			boneDelta["n_asi_r_wj_ex"] = ankleDeltaR;
			boneDelta["n_toe_r_wj_ex"] = ankleDeltaR;
			boneDelta["n_nude_asi_r_wj_ex"] = ankleDeltaR;

			// Barefoot toes, fingers, and sleeve/wrist helper bones follow their anatomical parent cleanly
			for (const auto& [bname, bpos] : restWorldPos)
			{
				if (boneDelta.find(bname) != boneDelta.end()) continue;
				// Any lower-foot / barefoot toe bone near floor (y < 0.28) follows its side's ankle!
				if (bpos.y < 0.28f)
				{
					const bool isLeft = (bname.find("_l_") != std::string::npos) ? true
						: (bname.find("_r_") != std::string::npos) ? false : (bpos.x >= 0.0f);
					boneDelta[bname] = isLeft ? ankleDeltaL : ankleDeltaR;
					continue;
				}
				if (bname.rfind("nl_", 0) == 0)
				{
					if (bname.find("_l_") != std::string::npos) boneDelta[bname] = wristDeltaL;
					else if (bname.find("_r_") != std::string::npos) boneDelta[bname] = wristDeltaR;
				}
				else if (bname.find("sleeve") != std::string::npos || bname.find("sode") != std::string::npos)
				{
					if (bname.find("_l_") != std::string::npos) boneDelta[bname] = armLB;
					else if (bname.find("_r_") != std::string::npos) boneDelta[bname] = armRB;
				}
			}

			// 7. Stabilized OSAGE hair/cloth physics with body sphere collisions & seek-jump reset!
			const bool jumped = std::abs(f - lastEvalFrame) > 4.0f;
			lastEvalFrame = f;
			const f32 simDt = std::clamp(dt, 0.002f, 0.025f);

			// Body collision spheres (head, upper chest, waist, pelvis, upper thighs)
			struct ColiSphere { vec3 c; f32 r; };
			const ColiSphere bodyColi[] = {
				{ worldHead + vec3(headRot * vec4(0.0f, 0.06f, 0.01f, 0.0f)), 0.115f },
				{ worldChest + vec3(chestRot * vec4(0.0f, 0.02f, 0.01f, 0.0f)), 0.135f },
				{ glm::mix(worldHips, worldChest, 0.5f), 0.120f },
				{ worldHips, 0.135f },
				{ glm::mix(worldHipL, worldKneeL, 0.35f), 0.085f },
				{ glm::mix(worldHipR, worldKneeR, 0.35f), 0.085f },
			};

			auto restPosOf = [&](const std::string& bn) -> vec3 {
				auto it = restWorldPos.find(bn);
				return it != restWorldPos.end() ? it->second : pHead;
			};

			for (auto& sc : springs)
			{
				const mat4 parentD = GetBoneDelta(sc.parentBone);
				const mat3 parentR = mat3(parentD);
				if (jumped || !sc.initialized || sc.tipPos.size() != sc.boneNames.size())
				{
					sc.tipPos.resize(sc.boneNames.size());
					sc.tipVel.assign(sc.boneNames.size(), vec3(0.0f));
					for (size_t i = 0; i < sc.boneNames.size(); ++i)
						sc.tipPos[i] = vec3(parentD * vec4(restPosOf(sc.boneNames[i]), 1.0f));
					sc.initialized = true;
				}
				vec3 prevAnim = vec3(parentD * vec4(restPosOf(sc.parentBone), 1.0f));
				for (size_t i = 0; i < sc.boneNames.size(); ++i)
				{
					const vec3 restP = restPosOf(sc.boneNames[i]);
					const vec3 expectedDir = parentR * sc.restLocalOffsets[i];
					const vec3 targetP = prevAnim + expectedDir;
					const f32 segLen = std::max(0.008f, glm::length(sc.restLocalOffsets[i]));

					// Root node (i == 0) stays anchored cleanly to parent transform; lower segments simulate smoothly
					if (i == 0)
					{
						sc.tipPos[i] = targetP;
						sc.tipVel[i] = vec3(0.0f);
						boneDelta[sc.boneNames[i]] = parentD;
						prevAnim = sc.tipPos[i];
						continue;
					}

					vec3 force = (targetP - sc.tipPos[i]) * sc.stiffness + vec3(0.0f, -sc.gravity, 0.0f) * 0.18f;
					sc.tipVel[i] = (sc.tipVel[i] + force * simDt) * std::exp(-sc.damping * simDt);
					const f32 vLen = glm::length(sc.tipVel[i]);
					if (vLen > 4.0f) sc.tipVel[i] *= (4.0f / vLen);
					sc.tipPos[i] += sc.tipVel[i] * simDt;

					// Soft angle-cone pull toward expectedDir so hair/skirt never flips inside-out
					vec3 d = sc.tipPos[i] - prevAnim;
					f32 dl = glm::length(d);
					if (dl > 1e-4f)
					{
						vec3 dirN = d / dl;
						const vec3 expN = glm::normalize(expectedDir);
						if (glm::dot(dirN, expN) < 0.25f)
							dirN = glm::normalize(glm::mix(dirN, expN, 0.55f));
						sc.tipPos[i] = prevAnim + dirN * segLen;
					}
					else
					{
						sc.tipPos[i] = targetP;
					}

					// Push outside body collision spheres (skip head sphere for bangs/front hair)
					const bool skipHead = (sc.parentBone == "j_kao_wj" && i <= 1);
					for (size_t ci = skipHead ? 1 : 0; ci < 6; ++ci)
					{
						const vec3 diff = sc.tipPos[i] - bodyColi[ci].c;
						const f32 dist = glm::length(diff);
						if (dist > 1e-4f && dist < bodyColi[ci].r)
							sc.tipPos[i] = bodyColi[ci].c + (diff / dist) * bodyColi[ci].r;
					}
					// Re-enforce exact segment length after collision push
					d = sc.tipPos[i] - prevAnim;
					dl = glm::length(d);
					if (dl > 1e-4f) sc.tipPos[i] = prevAnim + (d / dl) * segLen;

					const mat4 segRot = RotationFromTo(expectedDir, sc.tipPos[i] - prevAnim);
					boneDelta[sc.boneNames[i]] = glm::translate(mat4(1.0f), sc.tipPos[i]) * segRot * mat4(parentR) * glm::translate(mat4(1.0f), -restP);
					prevAnim = sc.tipPos[i];
				}
			}
		}

		mat4 GetBoneDelta(const std::string& name) const
		{
			auto it = boneDelta.find(name);
			if (it != boneDelta.end()) return it->second;
			// Fallback to closest anatomical parent by Japanese/English bone naming conventions
			if (name.find("hair") != std::string::npos || name.find("kami") != std::string::npos ||
			    name.find("kao") != std::string::npos || name.find("eye") != std::string::npos ||
			    name.find("mabu") != std::string::npos || name.find("kuti") != std::string::npos ||
			    name.find("mayu") != std::string::npos || name.find("atama") != std::string::npos ||
			    name.find("mimi") != std::string::npos || name.find("tooth") != std::string::npos ||
			    name.find("shita") != std::string::npos || name.find("hoho") != std::string::npos ||
			    name.find("face") != std::string::npos || name.find("head") != std::string::npos ||
			    name.find("twin") != std::string::npos || name.find("hat") != std::string::npos)
			{
				auto h = boneDelta.find("j_kao_wj");
				if (h != boneDelta.end()) return h->second;
			}
			if (name.find("sode") != std::string::npos || name.find("sleeve") != std::string::npos || name.find("ude") != std::string::npos)
			{
				const char* side = (name.find("_l_") != std::string::npos || name.find("_l") == name.size() - 2) ? "j_ude_l_wj" : "j_ude_r_wj";
				auto a = boneDelta.find(side);
				if (a != boneDelta.end()) return a->second;
			}
			if (name.find("_te_") != std::string::npos || name.find("hand") != std::string::npos || name.rfind("nl_", 0) == 0)
			{
				const char* side = (name.find("_l_") != std::string::npos) ? "kl_te_l_wj" : "kl_te_r_wj";
				auto a = boneDelta.find(side);
				if (a != boneDelta.end()) return a->second;
			}
			if (name.find("asi") != std::string::npos || name.find("toe") != std::string::npos || name.find("foot") != std::string::npos)
			{
				const char* side = (name.find("_l_") != std::string::npos) ? "kl_asi_l_wj_co" : "kl_asi_r_wj_co";
				auto a = boneDelta.find(side);
				if (a != boneDelta.end()) return a->second;
			}
			if (name.find("skirt") != std::string::npos || name.find("kosi") != std::string::npos ||
			    name.find("suso") != std::string::npos || name.find("frill") != std::string::npos)
			{
				auto k = boneDelta.find("kl_kosi_etc_wj");
				if (k != boneDelta.end()) return k->second;
			}
			auto c = boneDelta.find("kl_mune_b_wj");
			return c != boneDelta.end() ? c->second : mat4(1.0f);
		}

		// Compute GPU skinning matrices for a specific Obj's Skeleton
		void ComputeSkinPalette(const Comfy::Graphics::Obj& obj, std::vector<mat4>& outPalette) const
		{
			if (!obj.Skeleton.has_value())
			{
				outPalette.clear();
				return;
			}
			const auto& bones = obj.Skeleton->Bones;
			outPalette.resize(bones.size(), mat4(1.0f));
			for (size_t i = 0; i < bones.size(); ++i)
			{
				// Since vertices in ObjSet are ALREADY in bind-pose world space,
				// multiplying by boneDelta (animatedWorld * invBindWorld) transforms
				// bind-pose vertices directly into animated world space!
				outPalette[i] = GetBoneDelta(bones[i].Name);
			}
		}

	private:
		std::unordered_map<std::string, vec3> restWorldPos;
		std::unordered_map<std::string, mat4> restBindWorld;
		std::unordered_map<std::string, mat4> restInvBind;
		std::unordered_map<std::string, mat4> boneDelta;
		std::vector<SpringChain> springs;
		f32 lastEvalFrame = -1e9f;

		vec3 pHips {}, pChest {}, pNeck {}, pHead {};
		vec3 pShldrL {}, pElbowL {}, pWristL {};
		vec3 pShldrR {}, pElbowR {}, pWristR {};
		vec3 pHipL {}, pKneeL {}, pAnkleL {}, pToeL {};
		vec3 pHipR {}, pKneeR {}, pAnkleR {}, pToeR {};
	};
}
