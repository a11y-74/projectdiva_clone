#pragma once
#include "Types.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace Comfy::Diva3D
{
	struct A3DKey
	{
		f32 frame = 0.0f;
		f32 value = 0.0f;
		f32 inTan = 0.0f;
		f32 outTan = 0.0f;
	};

	struct A3DCurve
	{
		u32 type = 0; // 0=none, 1=static, 2=linear, 3=hermite, 4=hold
		f32 staticValue = 0.0f;
		std::vector<A3DKey> keys;
		u8 pre = 0, post = 0;
		mutable size_t lastKeyIdx = 0;

		bool HasData() const { return type != 0; }

		f32 Sample(f32 frame, f32 fallback = 0.0f) const
		{
			if (type == 0) return fallback;
			if (type == 1 || keys.empty()) return staticValue;
			if (keys.size()==1 || !std::isfinite(frame)) return keys.front().value;
            const auto& first = keys.front();
            const auto& last = keys.back();
            const float span = last.frame-first.frame;
            const bool before = frame<first.frame;
            if (span>0 && (before || frame>=last.frame)) {
                const int mode = before ? pre : post;
                const float delta = before ? first.frame-frame : frame-last.frame;
                if (mode==1) return before ? first.value+delta*first.inTan : last.value-delta*last.outTan;
                if (mode==2 || mode==3) {
                    const float local = before ? last.frame-std::fmod(delta,span) : first.frame+std::fmod(delta,span);
                    const float offset = mode==3 ? (std::floor(delta/span)+1)*(last.value-first.value) : 0;
                    return SampleInside(local)+offset;
                }
            }
            return SampleInside(frame);
        }

        f32 SampleInside(f32 frame) const
        {
            const size_t n = keys.size();
            if (frame <= keys.front().frame) { lastKeyIdx = 0; return keys.front().value; }
			if (frame >= keys.back().frame) { lastKeyIdx = n - 2; return keys.back().value; }

			size_t idx0 = lastKeyIdx;
			if (idx0 + 1 < n && keys[idx0].frame <= frame && frame < keys[idx0 + 1].frame)
			{
				// O(1) cache hit on monotonic playback
			}
			else if (idx0 + 2 < n && keys[idx0 + 1].frame <= frame && frame < keys[idx0 + 2].frame)
			{
				++idx0;
				lastKeyIdx = idx0;
			}
			else
			{
				auto it = std::upper_bound(keys.begin(), keys.end(), frame,
					[](f32 f, const A3DKey& k) { return f < k.frame; });
				if (it == keys.begin()) { lastKeyIdx = 0; return keys.front().value; }
				idx0 = static_cast<size_t>((it - keys.begin()) - 1);
				lastKeyIdx = idx0;
			}
			const A3DKey& k0 = keys[idx0];
			const A3DKey& k1 = keys[idx0 + 1];
			const f32 df = k1.frame - k0.frame;
			if (df <= 1e-6f) return k1.value;
			const f32 t = std::clamp((frame - k0.frame) / df, 0.0f, 1.0f);
			if (type == 4) return k0.value; // hold
			if (type == 2) return k0.value + (k1.value - k0.value) * t; // linear
			// Cubic Hermite interpolation
			const f32 t2 = t * t;
			const f32 t3 = t2 * t;
			const f32 h00 = 2.0f * t3 - 3.0f * t2 + 1.0f;
			const f32 h10 = t3 - 2.0f * t2 + t;
			const f32 h01 = -2.0f * t3 + 3.0f * t2;
			const f32 h11 = t3 - t2;
			return h00 * k0.value + h10 * (k0.outTan * df) + h01 * k1.value + h11 * (k1.inTan * df);
		}
	};

	struct A3DModelTransform
	{
		A3DCurve scale[3];
		A3DCurve rot[3];
		A3DCurve trans[3];
		A3DCurve visibility;
		bool valid = false;

		vec3 SampleScale(f32 frame) const
		{
			return vec3(scale[0].Sample(frame, 1.0f), scale[1].Sample(frame, 1.0f), scale[2].Sample(frame, 1.0f));
		}
		vec3 SampleRot(f32 frame) const
		{
			return vec3(rot[0].Sample(frame, 0.0f), rot[1].Sample(frame, 0.0f), rot[2].Sample(frame, 0.0f));
		}
		vec3 SampleTrans(f32 frame) const
		{
			return vec3(trans[0].Sample(frame, 0.0f), trans[1].Sample(frame, 0.0f), trans[2].Sample(frame, 0.0f));
		}
		bool SampleVisible(f32 frame) const
		{
			// A hold track extends the first authored value backwards like the other curves.
			return visibility.Sample(frame, 1.0f) >= 0.5f;
		}
		mat4 SampleMatrix(f32 frame) const
		{
			const vec3 t = SampleTrans(frame);
			const vec3 r = SampleRot(frame);
			const vec3 s = SampleScale(frame);
			// Direct Maya/DIVA XYZ Euler order: T * Rz * Ry * Rx * S (avoids 5 mat4 multiplies)
			const f32 cx = std::cos(r.x), sx = std::sin(r.x);
			const f32 cy = std::cos(r.y), sy = std::sin(r.y);
			const f32 cz = std::cos(r.z), sz = std::sin(r.z);
			mat4 m(1.0f);
			m[0][0] = (cz * cy) * s.x;
			m[0][1] = (sz * cy) * s.x;
			m[0][2] = (-sy) * s.x;
			m[1][0] = (cz * sy * sx - sz * cx) * s.y;
			m[1][1] = (sz * sy * sx + cz * cx) * s.y;
			m[1][2] = (cy * sx) * s.y;
			m[2][0] = (cz * sy * cx + sz * sx) * s.z;
			m[2][1] = (sz * sy * cx - cz * sx) * s.z;
			m[2][2] = (cy * cx) * s.z;
			m[3][0] = t.x;
			m[3][1] = t.y;
			m[3][2] = t.z;
			return m;
		}
	};

	struct A3DCameraData
	{
		A3DModelTransform root;
		A3DModelTransform viewPoint;
		A3DModelTransform interest;
		A3DCurve roll;
		A3DCurve fov;
		f32 aspect = 16.0f / 9.0f;
		bool fovIsHorizontal = true;
		bool valid = false;
	};

	struct A3DTexTransform
	{
		std::string name; // texture name
		A3DCurve coverageU, coverageV, rotateFrame;
		A3DCurve translateFrameU;
		A3DCurve translateFrameV;
		A3DCurve offsetU;
		A3DCurve offsetV;
		A3DCurve repeatU;
		A3DCurve repeatV;
		A3DCurve rotate;

		mat4 SampleUvMatrix(f32 frame) const
		{
			// A3DA moves the texture frame opposite to its sampling coordinates.
			auto factor = [frame](const A3DCurve& curve) {
				const f32 f = curve.Sample(frame, 1.0f);
				return std::abs(f) > 1e-6f ? f : 1.0f;
			};
			const vec3 repeat(factor(repeatU),factor(repeatV),1.0f);
			const vec3 offset(offsetU.Sample(frame)-translateFrameU.Sample(frame),
				offsetV.Sample(frame)-translateFrameV.Sample(frame),0.0f);
			const f32 angle = rotateFrame.Sample(frame) + rotate.Sample(frame);
			mat4 m = glm::translate(mat4(1),offset*repeat);
			m = glm::scale(m,vec3(1.0f/factor(coverageU),1.0f/factor(coverageV),1));
			m = glm::translate(m,vec3(1,1,0));
			m = glm::scale(m,repeat);
			m = glm::translate(m,vec3(-0.5f,-0.5f,0));
			m = glm::rotate(m,angle,vec3(0,0,1));
			m = glm::translate(m,vec3(-0.5f,-0.5f,0));
			return m;
		}
	};

	struct A3DTexPat
	{
		std::string name;     // base texture name (e.g. F_DIVA_STGD2PV629_MH_PZ_000)
		std::string pat;      // named curve (e.g. PZ)
		A3DCurve patOffset;   // time offset into the named curve
	};

	struct A3DLightAnim
	{
		u32 id = 0;
		std::string name;     // e.g. Char, Stage, Sun
		std::string type;     // Parallel, Point, etc.
		A3DCurve ambient[3];
		A3DCurve diffuse[3];
		A3DCurve specular[3], charColorWeight;
		A3DCurve pos[3];
		bool hasAmbient = false;
		bool hasDiffuse = false;
		bool hasSpecular = false;
		bool hasPos = false;
	};

	struct A3DAnimObject
	{
		std::string name;
		std::string uidName, morph;
		A3DCurve morphOffset;
		std::string parentName;
		i32 parentIndex = -1;
		A3DModelTransform transform;
		std::vector<A3DTexTransform> texTransforms;
		std::vector<A3DTexPat> texPats;
	};

	struct A3DCFile
	{
		std::string fileName;
		f32 beginFrame = 0.0f;
		f32 durationFrames = 0.0f;
		f32 fps = 60.0f;
		std::vector<A3DCameraData> cameras;
		std::vector<A3DAnimObject> objects;
		struct ItemNode { std::string name; int parent; A3DModelTransform transform; };
		struct StageInstance { std::string uid; A3DModelTransform transform; };
		struct ItemHierarchy {
			std::string uid;
			std::vector<ItemNode> nodes;
			A3DModelTransform root;
			std::vector<StageInstance> instances;
		};
		std::vector<ItemHierarchy> hierarchies;
		std::vector<A3DLightAnim> lights;
		A3DCurve exposure, autoExposure, saturation, gamma;
		struct DofAnim
		{
			A3DCurve trans[3], rot[3], scale[3], visibility;
			bool HasData() const {
				return trans[0].HasData() || trans[1].HasData() || trans[2].HasData() ||
					rot[0].HasData() || rot[1].HasData() || scale[0].HasData();
			}
		} dof;
		struct DepthFog
		{
			A3DCurve density, start, end, color[3];
			bool HasData() const {
				return density.HasData() || start.HasData() || end.HasData() ||
					color[0].HasData() || color[1].HasData() || color[2].HasData();
			}
		} depthFog, heightFog, bumpFog;
		std::unordered_map<std::string, A3DCurve> namedCurves;

		static A3DCurve ReadTextCurve(const std::unordered_map<std::string, std::string>& kv, const std::string& prefix, const u8* raw = nullptr, size_t rawSize = 0)
		{
			A3DCurve c {};
			auto itType = kv.find(prefix + ".type");
			if (itType != kv.end())
			{
				c.type = static_cast<u32>(std::strtoul(itType->second.c_str(), nullptr, 10));
				if (c.type == 0) return c;
			}
			else if (kv.count(prefix + ".key.length") || kv.count(prefix+".raw_data_key_type"))
			{
				c.type = 3; // Implicit Hermite/linear curve
			}
			else if (kv.count(prefix + ".value"))
			{
				c.type = 1;
			}
			else
			{
				auto itDirect = kv.find(prefix);
				if (itDirect != kv.end() && itDirect->second != "true" && itDirect->second != "false")
				{
					c.type = 1;
					c.staticValue = static_cast<f32>(std::atof(itDirect->second.c_str()));
					return c;
				}
				return c;
			}
			if (c.type == 1)
			{
				auto itVal = kv.find(prefix + ".value");
				c.staticValue = (itVal != kv.end()) ? static_cast<f32>(std::atof(itVal->second.c_str())) : 0.0f;
				return c;
			}
			auto number = [&](const char* suffix) -> size_t {
                auto k=kv.find(prefix+suffix);
                return k==kv.end() ? 0 : std::strtoul(k->second.c_str(),nullptr,10);
            };
            c.pre = static_cast<u8>(number(".ep_type_pre"));
            c.post = static_cast<u8>(number(".ep_type_post"));
            if (kv.count(prefix+".raw_data_key_type")) {
                const size_t kind=number(".raw_data_key_type"), count=number(".raw_data.value_list_size");
                if (kind>3 || !count || count%(kind+1) || count/(kind+1)>200000) return {};
                const bool binary=kv.count(prefix+".raw_data.value_list_offset")!=0;
                const size_t off=number(".raw_data.value_list_offset");
                const auto list=kv.find(prefix+".raw_data.value_list");
                if (binary && (!raw || kind!=3 || off>rawSize || count>(rawSize-off)/4)) return {};
                if (!binary && list==kv.end()) return {};
                const char* text=binary ? nullptr : list->second.c_str();
                for (size_t i=0;i<count;i+=kind+1) {
                    float v[4]={};
                    for (size_t j=0;j<=kind;++j) {
                        if (binary) v[j]=ReadF32LE(raw+off+4*(i+j));
                        else {
                            char* end=nullptr;
                            v[j]=std::strtof(text,&end);
                            if (end==text) return {};
                            while (*end==' ' || *end=='\t') ++end;
                            if (i+j+1<count && *end!=',') return {};
                            text=end+(*end==',');
                        }
                        if (!std::isfinite(v[j])) return {};
                    }
                    if (!c.keys.empty() && v[0]<c.keys.back().frame) return {};
                    c.keys.push_back({v[0],v[1],v[2],kind==2?v[2]:v[3]});
                }
                return c;
            }
            auto itLen = kv.find(prefix + ".key.length");
			if (itLen == kv.end())
			{
				auto itVal = kv.find(prefix + ".value");
				if (itVal != kv.end())
				{
					c.type = 1;
					c.staticValue = static_cast<f32>(std::atof(itVal->second.c_str()));
				}
				return c;
			}
			const u32 count = static_cast<u32>(std::strtoul(itLen->second.c_str(), nullptr, 10));
			if (count == 0 || count > 200000) return c;
			c.keys.reserve(count);
			for (u32 i = 0; i < count; ++i)
			{
				const std::string kp = prefix + ".key." + std::to_string(i);
				auto itD = kv.find(kp + ".data");
				if (itD == kv.end()) continue;
				const std::string& ds = itD->second;
				auto itKT = kv.find(kp + ".type");
				const u32 kt = (itKT != kv.end()) ? static_cast<u32>(std::strtoul(itKT->second.c_str(), nullptr, 10)) : 1;

				A3DKey key {};
				const char* s = ds.c_str();
				while (*s == ' ' || *s == '(') ++s;
				if (kt == 0)
				{
					key.frame = static_cast<f32>(std::atof(s));
				}
				else
				{
					f32 v0 = 0.0f, v1 = 0.0f, v2 = 0.0f, v3 = 0.0f;
					const int n = std::sscanf(s, "%f,%f,%f,%f", &v0, &v1, &v2, &v3);
					if (n >= 1) key.frame = v0;
					if (n >= 2) key.value = v1;
					if (kt == 2 && n >= 3) { key.inTan = v2; key.outTan = v2; }
					else if (kt >= 3 && n >= 4) { key.inTan = v2; key.outTan = v3; }
					else if (n >= 3) { key.inTan = v2; key.outTan = v2; }
				}
				c.keys.push_back(key);
			}
			if (c.keys.size() > 1)
			{
				std::stable_sort(c.keys.begin(), c.keys.end(),
					[](const A3DKey& a, const A3DKey& b) { return a.frame < b.frame; });
			}
			return c;
		}

		static A3DModelTransform ReadTextTransform(const std::unordered_map<std::string, std::string>& kv, const std::string& prefix, const u8* raw = nullptr, size_t rawSize = 0)
		{
			A3DModelTransform tr {};
			tr.scale[0] = ReadTextCurve(kv, prefix + "scale.x",raw,rawSize);
			tr.scale[1] = ReadTextCurve(kv, prefix + "scale.y",raw,rawSize);
			tr.scale[2] = ReadTextCurve(kv, prefix + "scale.z",raw,rawSize);
			tr.rot[0] = ReadTextCurve(kv, prefix + "rot.x",raw,rawSize);
			tr.rot[1] = ReadTextCurve(kv, prefix + "rot.y",raw,rawSize);
			tr.rot[2] = ReadTextCurve(kv, prefix + "rot.z",raw,rawSize);
			tr.trans[0] = ReadTextCurve(kv, prefix + "trans.x",raw,rawSize);
			tr.trans[1] = ReadTextCurve(kv, prefix + "trans.y",raw,rawSize);
			tr.trans[2] = ReadTextCurve(kv, prefix + "trans.z",raw,rawSize);
			tr.visibility = ReadTextCurve(kv, prefix + "visibility",raw,rawSize);
			tr.valid = tr.scale[0].HasData() || tr.scale[1].HasData() || tr.scale[2].HasData() ||
				tr.rot[0].HasData() || tr.rot[1].HasData() || tr.rot[2].HasData() ||
				tr.trans[0].HasData() || tr.trans[1].HasData() || tr.trans[2].HasData() ||
				tr.visibility.HasData();
			return tr;
		}

		// Walk the complete parent chain without recursion. A valid hierarchy
		// cannot visit more nodes than there are objects in the archive.
		mat4 SampleObjectWorldMatrix(size_t index, f32 frame) const
		{
			mat4 world(1.0f);
			for (size_t n = 0; index < objects.size() && n < objects.size(); ++n)
			{
				const auto& obj = objects[index];
				if (obj.transform.valid) world = obj.transform.SampleMatrix(frame) * world;
				if (obj.parentIndex < 0 || size_t(obj.parentIndex) == index) break;
				index = size_t(obj.parentIndex);
			}
			return world;
		}

		bool SampleObjectWorldVisible(size_t index, f32 frame) const
		{
			for (size_t n = 0; index < objects.size() && n < objects.size(); ++n)
			{
				const auto& obj = objects[index];
				if (obj.transform.valid && !obj.transform.SampleVisible(frame)) return false;
				if (obj.parentIndex < 0 || size_t(obj.parentIndex) == index) break;
				index = size_t(obj.parentIndex);
			}
			return true;
		}

		static u32 ReadU32BE(const u8* p)
		{
			return (u32(p[0]) << 24) | (u32(p[1]) << 16) | (u32(p[2]) << 8) | u32(p[3]);
		}
		static u32 ReadU32LE(const u8* p)
		{
			return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24);
		}
		static f32 ReadF32LE(const u8* p)
		{
			u32 u = ReadU32LE(p);
			f32 f = 0.0f;
			std::memcpy(&f, &u, sizeof(f));
			return f;
		}

		static A3DCurve ReadBinaryCurve(const u8* bin, size_t binSize, u32 offset)
		{
			A3DCurve c {};
			if (static_cast<size_t>(offset) + 8 > binSize) return c;
			const u8* p = bin + offset;
			c.type = p[0];
            c.pre = p[1]&15;
            c.post = p[1]>>4;
			if (c.type > 4) return {};
			if (c.type == 0) return c;
			if (c.type == 1)
			{
				c.staticValue = ReadF32LE(p + 4);
				return c;
			}
			if (static_cast<size_t>(offset) + 16 > binSize) return c;
			const u32 count = ReadU32LE(p + 12);
			if (count == 0 || count > 200000) return c;
			constexpr size_t stride = 16; // uncompressed frame, value, incoming/outgoing tangent
			if (static_cast<size_t>(offset) + 16 + static_cast<size_t>(count) * stride > binSize) return c;
			c.keys.resize(count);
			const u8* kp = p + 16;
			for (u32 i = 0; i < count; ++i)
			{
				c.keys[i].frame = ReadF32LE(kp + 0);
				c.keys[i].value = ReadF32LE(kp + 4);
				if (c.type == 3 || c.pre==1 || c.post==1)
				{
					c.keys[i].inTan = ReadF32LE(kp + 8);
					c.keys[i].outTan = ReadF32LE(kp + 12);
				}
				kp += stride;
			}
			return c;
		}

		static A3DModelTransform ReadBinaryTransform(const u8* bin, size_t binSize, u32 offset)
		{
			A3DModelTransform tr {};
			if (static_cast<size_t>(offset) + 40 > binSize) return tr;
			const u8* p = bin + offset;
			u32 offs[10];
			for (int i = 0; i < 10; ++i) offs[i] = ReadU32LE(p + i * 4);
			tr.scale[0] = ReadBinaryCurve(bin, binSize, offs[0]);
			tr.scale[1] = ReadBinaryCurve(bin, binSize, offs[1]);
			tr.scale[2] = ReadBinaryCurve(bin, binSize, offs[2]);
			tr.rot[0] = ReadBinaryCurve(bin, binSize, offs[3]);
			tr.rot[1] = ReadBinaryCurve(bin, binSize, offs[4]);
			tr.rot[2] = ReadBinaryCurve(bin, binSize, offs[5]);
			tr.trans[0] = ReadBinaryCurve(bin, binSize, offs[6]);
			tr.trans[1] = ReadBinaryCurve(bin, binSize, offs[7]);
			tr.trans[2] = ReadBinaryCurve(bin, binSize, offs[8]);
			tr.visibility = ReadBinaryCurve(bin, binSize, offs[9]);
			tr.valid = true;
			return tr;
		}

		bool Parse(const u8* data, size_t size)
		{
			if (!data || size < 64) return false;
			*this = A3DCFile{};
			const bool isA3DC = (std::memcmp(data, "#A3DC", 5) == 0);
			const bool isA3DA = (std::memcmp(data, "#A3DA", 5) == 0);
			if (!isA3DC && !isA3DA) return false;

			const char* textBegin = reinterpret_cast<const char*>(data);
			const char* textEnd = textBegin + size;
			const u8* binBase = nullptr;
			size_t binSize = 0;

			if (isA3DC)
			{
				// Header at 0x10..0x40 (big-endian u32s):
				// +0x24 = str_off (0x40), +0x28 = str_len, +0x34 = bin_off, +0x38 = bin_len
				const u32 strOff = ReadU32BE(data + 0x24);
				const u32 strLen = ReadU32BE(data + 0x28);
				const u32 binOff = ReadU32BE(data + 0x34);
				const u32 binLen = ReadU32BE(data + 0x38);
				if (strOff >= size || binOff >= size) return false;
				textBegin = reinterpret_cast<const char*>(data + strOff);
				textEnd = reinterpret_cast<const char*>(data + std::min<size_t>(size, static_cast<size_t>(strOff) + strLen));
				binBase = data + binOff;
				binSize = std::min<size_t>(size - binOff, static_cast<size_t>(binLen));
			}

			std::unordered_map<std::string, std::string> kv;
			const char* cur = textBegin;
			while (cur < textEnd)
			{
				const char* nl = cur;
				while (nl < textEnd && *nl != '\n' && *nl != '\r') ++nl;
				if (nl > cur && *cur != '#')
				{
					const char* eq = cur;
					while (eq < nl && *eq != '=') ++eq;
					if (eq < nl)
						kv.emplace(std::string(cur, eq), std::string(eq + 1, nl));
				}
				cur = nl;
				while (cur < textEnd && (*cur == '\n' || *cur == '\r')) ++cur;
			}

			auto getStr = [&](const std::string& k) -> std::string {
				auto it = kv.find(k);
				return it != kv.end() ? it->second : std::string();
			};
			auto getF32 = [&](const std::string& k, f32 def) -> f32 {
				auto it = kv.find(k);
				return it != kv.end() ? static_cast<f32>(std::atof(it->second.c_str())) : def;
			};
			auto getU32 = [&](const std::string& k, u32 def) -> u32 {
				auto it = kv.find(k);
				return it != kv.end() ? static_cast<u32>(std::strtoul(it->second.c_str(), nullptr, 10)) : def;
			};

			auto hierarchyTransform=[&](const std::string& path) {
				auto key=path+"model_transform.bin_offset";
				return binBase && kv.count(key) ? ReadBinaryTransform(binBase,binSize,getU32(key,0)) :
					ReadTextTransform(kv,path,binBase,binSize);
			};
			for (std::string prefix:{"objhrc.","m_objhrc."}) {
				for (u32 h=0;h<std::min(256u,getU32(prefix+"length",0));++h) {
					auto base=prefix+std::to_string(h)+".";
					ItemHierarchy tree;
					tree.uid=getStr(base+"uid_name");
					tree.root=hierarchyTransform(base);
					for (u32 j=0;j<std::min(1024u,getU32(base+"node.length",0));++j) {
						auto path=base+"node."+std::to_string(j)+".";
						tree.nodes.push_back({getStr(path+"name"),int(getU32(path+"parent",~0u)),hierarchyTransform(path)});
					}
					for (u32 j=0;j<std::min(4096u,getU32(base+"instance.length",0));++j) {
						auto path=base+"instance."+std::to_string(j)+".";
						tree.instances.push_back({getStr(path+"uid_name"),hierarchyTransform(path)});
					}
					hierarchies.push_back(std::move(tree));
				}
			}
			fileName = getStr("_.file_name");
			beginFrame = getF32("play_control.begin", 0.0f);
			durationFrames = getF32("play_control.size", 0.0f);
			fps = getF32("play_control.fps", 60.0f);
			if (fps <= 1.0f) fps = 60.0f;

			auto readCurve = [&](const std::string& path) {
				if (binBase && kv.count(path + ".bin_offset"))
					return ReadBinaryCurve(binBase, binSize, getU32(path + ".bin_offset", 0));
				return ReadTextCurve(kv, path,binBase,binSize);
			};
			const u32 curveCount = getU32("curve.length", 0);
			if (curveCount > kv.size()) return false;
			for (u32 i = 0; i < curveCount; ++i)
			{
				const std::string p = "curve." + std::to_string(i) + ".";
				const std::string name = getStr(p + "name");
				if (!name.empty()) namedCurves[name] = readCurve(p + "cv");
			}

			// Cameras
			const u32 camCount = getU32("camera_root.length", 0);
			cameras.resize(camCount);
			for (u32 i = 0; i < camCount; ++i)
			{
				auto& cam = cameras[i];
				const std::string p = "camera_root." + std::to_string(i) + ".";
				cam.aspect = getF32(p + "view_point.aspect", 16.0f / 9.0f);
				cam.fovIsHorizontal = getU32(p + "view_point.fov_is_horizontal", 1) != 0;
				if (binBase)
				{
					if (kv.count(p + "model_transform.bin_offset"))
						cam.root = ReadBinaryTransform(binBase, binSize, getU32(p + "model_transform.bin_offset", 0));
					if (kv.count(p + "view_point.model_transform.bin_offset"))
						cam.viewPoint = ReadBinaryTransform(binBase, binSize, getU32(p + "view_point.model_transform.bin_offset", 0));
					if (kv.count(p + "interest.model_transform.bin_offset"))
						cam.interest = ReadBinaryTransform(binBase, binSize, getU32(p + "interest.model_transform.bin_offset", 0));
					if (kv.count(p + "view_point.roll.bin_offset"))
						cam.roll = ReadBinaryCurve(binBase, binSize, getU32(p + "view_point.roll.bin_offset", 0));
					if (kv.count(p + "view_point.fov.bin_offset"))
						cam.fov = ReadBinaryCurve(binBase, binSize, getU32(p + "view_point.fov.bin_offset", 0));
					cam.valid = cam.viewPoint.valid || cam.interest.valid;
				}
				else
				{
					cam.root = ReadTextTransform(kv, p,binBase,binSize);
					cam.viewPoint = ReadTextTransform(kv, p + "view_point.",binBase,binSize);
					cam.interest = ReadTextTransform(kv, p + "interest.",binBase,binSize);
					cam.roll = readCurve(p + "view_point.roll");
					cam.fov = readCurve(p + "view_point.fov");
					cam.valid = cam.viewPoint.valid || cam.interest.valid;
				}
			}

			// Animated stage objects (transforms + tex_transform + tex_pat)
			const u32 objCount = getU32("object.length", 0);
			objects.reserve(objCount);
			for (u32 i = 0; i < objCount; ++i)
			{
				const std::string p = "object." + std::to_string(i) + ".";
				A3DAnimObject obj {};
				obj.name = getStr(p + "name");
				obj.uidName = getStr(p + "uid_name");
				obj.morph = getStr(p+"morph");
				obj.morphOffset=readCurve(p+"morph_offset");
				obj.parentName = getStr(p + "parent_name");
				if (binBase && kv.count(p + "model_transform.bin_offset"))
					obj.transform = ReadBinaryTransform(binBase, binSize, getU32(p + "model_transform.bin_offset", 0));
				else
					obj.transform = ReadTextTransform(kv, p,binBase,binSize);

				// Parse tex_transform (UV scroll/scale/rotate)
				const u32 ttCnt = getU32(p + "tex_transform.length", 0);
				for (u32 j = 0; j < ttCnt; ++j)
				{
					const std::string tp = p + "tex_transform." + std::to_string(j) + ".";
					A3DTexTransform tt {};
					tt.name = getStr(tp + "name");
					tt.translateFrameU = readCurve(tp + "translateFrameU");
					tt.translateFrameV = readCurve(tp + "translateFrameV");
					tt.offsetU = readCurve(tp + "offsetU");
					tt.offsetV = readCurve(tp + "offsetV");
					tt.repeatU = readCurve(tp + "repeatU");
					tt.repeatV = readCurve(tp + "repeatV");
					tt.rotate = readCurve(tp + "rotate");
					tt.rotateFrame = readCurve(tp + "rotateFrame");
					tt.coverageU = readCurve(tp + "coverageU");
					tt.coverageV = readCurve(tp + "coverageV");
					if (!tt.name.empty())
						obj.texTransforms.push_back(std::move(tt));
				}

				// Parse tex_pat (animated texture pattern swaps)
				const u32 tpCnt = getU32(p + "tex_pat.length", 0);
				for (u32 j = 0; j < tpCnt; ++j)
				{
					const std::string pp = p + "tex_pat." + std::to_string(j) + ".";
					A3DTexPat tp {};
					tp.name = getStr(pp + "name");
					tp.pat = getStr(pp + "pat");
					tp.patOffset = readCurve(pp + "pat_offset");
					if (!tp.name.empty())
						obj.texPats.push_back(std::move(tp));
				}

				if (!obj.uidName.empty() || !obj.name.empty())
					objects.push_back(std::move(obj));
			}

			// Resolve parentIndex once at parse time for O(1) hierarchy traversal
			if (!objects.empty())
			{
				std::unordered_map<std::string, i32> objNameIdx;
				objNameIdx.reserve(objects.size() * 2);
				for (size_t i = 0; i < objects.size(); ++i)
				{
					if (!objects[i].name.empty()) objNameIdx.emplace(objects[i].name, static_cast<i32>(i));
					if (!objects[i].uidName.empty()) objNameIdx.emplace(objects[i].uidName, static_cast<i32>(i));
				}
				for (size_t i = 0; i < objects.size(); ++i)
				{
					if (objects[i].parentName.empty()) continue;
					auto it = objNameIdx.find(objects[i].parentName);
					if (it != objNameIdx.end() && it->second != static_cast<i32>(i))
						objects[i].parentIndex = it->second;
				}
			}

			// Depth and height can have separate, sparse animation channels.
			const auto fogCount = std::min<u32>(getU32("fog.length", 0), 16);
			for (u32 i = 0; i < fogCount; ++i)
			{
				const auto p = "fog." + std::to_string(i) + ".";
				const auto name=getStr(p+"name");
				const auto id=name=="Z" ? 0u : name=="Height" ? 1u : getU32(p+"id",getU32(p+"type",i));
				if (id>2) continue;
				auto& fog=id==0 ? depthFog : id==1 ? heightFog : bumpFog;
				// An enabled fog channel with a NONE key explicitly sets zero.
				// Only missing channels inherit the stage preset.
				auto fogChannel = [&](const std::string& key) {
					auto curve = readCurve(p + key);
					if (!curve.HasData() && getStr(p + key) == "true" &&
						getU32(p + key + ".type", 1) == 0)
						curve.type = 1;
					return curve;
				};
				auto colorChannel = [&](const std::string& group, const char* ch) {
					const std::string key = group + "." + ch;
					auto curve = readCurve(key);
					if (!curve.HasData() && getStr(group) == "true" &&
						getU32(key + ".type", 1) == 0)
						curve.type = 1;
					return curve;
				};
				fog.density = fogChannel("density");
				fog.start = fogChannel("start");
				fog.end = fogChannel("end");
				fog.color[0] = colorChannel(p + "Diffuse", "r");
				fog.color[1] = colorChannel(p + "Diffuse", "g");
				fog.color[2] = colorChannel(p + "Diffuse", "b");
			}

			exposure = readCurve("camera_auxiliary.exposure");
			autoExposure = readCurve("camera_auxiliary.auto_exposure");
			saturation = readCurve("camera_auxiliary.saturate");
			gamma = readCurve("camera_auxiliary.gamma");
			// A present switch with a zero curve explicitly disables adaptation.
			if (!autoExposure.HasData() && getStr("camera_auxiliary.auto_exposure") == "true")
				autoExposure.type = 1;

			// Camera Depth-of-Field (Project DIVA FT / X / Mega Mix+ CAMPV*.a3da dof.*)
			if (kv.count("dof.name") || kv.count("dof.rot.x.type") || kv.count("dof.trans.x.type") || kv.count("dof.model_transform.bin_offset"))
			{
				if (binBase && kv.count("dof.model_transform.bin_offset"))
				{
					A3DModelTransform xf = ReadBinaryTransform(binBase, binSize, getU32("dof.model_transform.bin_offset", 0));
					for (int k = 0; k < 3; ++k) { dof.trans[k] = xf.trans[k]; dof.rot[k] = xf.rot[k]; dof.scale[k] = xf.scale[k]; }
					dof.visibility = xf.visibility;
				}
				else
				{
					dof.trans[0] = readCurve("dof.trans.x");
					dof.trans[1] = readCurve("dof.trans.y");
					dof.trans[2] = readCurve("dof.trans.z");
					dof.rot[0] = readCurve("dof.rot.x");
					dof.rot[1] = readCurve("dof.rot.y");
					dof.rot[2] = readCurve("dof.rot.z");
					dof.scale[0] = readCurve("dof.scale.x");
					dof.scale[1] = readCurve("dof.scale.y");
					dof.scale[2] = readCurve("dof.scale.z");
					dof.visibility = readCurve("dof.visibility");
				}
			}

			const u32 ltCount = getU32("light.length", 0);
			lights.reserve(ltCount);
			for (u32 i = 0; i < ltCount; ++i)
			{
				const std::string lp = "light." + std::to_string(i) + ".";
				A3DLightAnim lt {};
				lt.id = getU32(lp + "id", i);
				lt.name = getStr(lp + "name");
				lt.type = getStr(lp + "type");
				if (lt.id == 5 || lt.name == "CharColor")
					lt.charColorWeight = readCurve(lp + "Specular.a");
				auto lightColorChannel = [&](const std::string& group, const char* ch) {
					const std::string key = lp + group + "." + ch;
					auto curve = readCurve(key);
					if (!curve.HasData() && getStr(lp + group) == "true" &&
						getU32(key + ".type", 1) == 0)
						curve.type = 1;
					return curve;
				};
				lt.ambient[0] = lightColorChannel("Ambient", "r");
				lt.ambient[1] = lightColorChannel("Ambient", "g");
				lt.ambient[2] = lightColorChannel("Ambient", "b");
				lt.hasAmbient = lt.ambient[0].HasData() || lt.ambient[1].HasData() || lt.ambient[2].HasData();
				lt.diffuse[0] = lightColorChannel("Diffuse", "r");
				lt.diffuse[1] = lightColorChannel("Diffuse", "g");
				lt.diffuse[2] = lightColorChannel("Diffuse", "b");
				lt.hasDiffuse = lt.diffuse[0].HasData() || lt.diffuse[1].HasData() || lt.diffuse[2].HasData();
				lt.specular[0] = lightColorChannel("Specular", "r");
				lt.specular[1] = lightColorChannel("Specular", "g");
				lt.specular[2] = lightColorChannel("Specular", "b");
				lt.hasSpecular = lt.specular[0].HasData() || lt.specular[1].HasData() || lt.specular[2].HasData();
				lt.pos[0] = readCurve(lp + "position.trans.x");
				lt.pos[1] = readCurve(lp + "position.trans.y");
				lt.pos[2] = readCurve(lp + "position.trans.z");
				lt.hasPos = lt.pos[0].HasData() || lt.pos[1].HasData() || lt.pos[2].HasData();
				if (!lt.hasPos && binBase && kv.count(lp + "position.model_transform.bin_offset"))
				{
					A3DModelTransform xf = ReadBinaryTransform(binBase, binSize, getU32(lp + "position.model_transform.bin_offset", 0));
					for (int k = 0; k < 3; ++k) lt.pos[k] = xf.trans[k];
					lt.hasPos = lt.pos[0].HasData() || lt.pos[1].HasData() || lt.pos[2].HasData();
				}
				lights.push_back(std::move(lt));
			}

			return true;
		}

		struct SampledCamera
		{
			vec3 eye = vec3(0.0f, 1.4f, 3.5f);
			vec3 target = vec3(0.0f, 1.1f, 0.0f);
			vec3 up = vec3(0.0f, 1.0f, 0.0f);
			f32 verticalFovRad = glm::radians(38.0f);
		};

		bool SampleCamera(f32 frame, f32 viewportAspect, SampledCamera& out) const
		{
			if (cameras.empty() || !cameras[0].valid) return false;
			const auto& cam = cameras[0];
			const mat4 rootMat = cam.root.valid ? cam.root.SampleMatrix(frame) : mat4(1.0f);
			const vec3 localEye = cam.viewPoint.SampleTrans(frame);
			const vec3 localTarget = cam.interest.SampleTrans(frame);
			out.eye = vec3(rootMat * vec4(localEye, 1.0f));
			out.target = vec3(rootMat * vec4(localTarget, 1.0f));

			vec3 fwd = out.target - out.eye;
			if (glm::length(fwd) < 1e-5f) fwd = vec3(0.0f, 0.0f, -1.0f);
			else fwd = glm::normalize(fwd);

			const f32 rollRad = cam.roll.Sample(frame, 0.0f);
			// Even a tiny horizontal component carries the authored azimuth in
			// overhead shots. A dot threshold discards it for whole camera moves.
			vec3 right(-fwd.z, 0.0f, fwd.x);
			if (glm::dot(right, right) < 1e-14f)
				right = glm::cross(fwd, vec3(0,0,1));
			right = glm::normalize(right);
			vec3 up = glm::normalize(glm::cross(right, fwd));
			if (std::abs(rollRad) > 1e-5f)
			{
				const f32 c = std::cos(rollRad);
				const f32 s = std::sin(rollRad);
				out.up = glm::normalize(up * c + right * s);
			}
			else
			{
				out.up = up;
			}

			f32 fovRad = cam.fov.Sample(frame, glm::radians(50.0f));
			if (fovRad < 0.05f || fovRad > 2.8f) fovRad = glm::radians(50.0f);
			if (cam.fovIsHorizontal)
			{
				const f32 asp = (viewportAspect > 0.1f) ? viewportAspect : cam.aspect;
				out.verticalFovRad = 2.0f * std::atan(std::tan(fovRad * 0.5f) / asp);
			}
			else
			{
				out.verticalFovRad = fovRad;
			}
			out.verticalFovRad = std::clamp(out.verticalFovRad, glm::radians(8.0f), glm::radians(110.0f));
			return true;
		}
	};
}
