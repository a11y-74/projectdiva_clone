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

		bool HasData() const { return type != 0; }

		f32 Sample(f32 frame, f32 fallback = 0.0f) const
		{
			if (type == 0) return fallback;
			if (type == 1 || keys.empty()) return staticValue;
			if (keys.size() == 1 || frame <= keys.front().frame) return keys.front().value;
			if (frame >= keys.back().frame) return keys.back().value;

			auto it = std::upper_bound(keys.begin(), keys.end(), frame,
				[](f32 f, const A3DKey& k) { return f < k.frame; });
			if (it == keys.begin()) return keys.front().value;
			const A3DKey& k1 = *it;
			const A3DKey& k0 = *(it - 1);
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
			return visibility.Sample(frame, 1.0f) >= 0.5f;
		}
		mat4 SampleMatrix(f32 frame) const
		{
			const vec3 t = SampleTrans(frame);
			const vec3 r = SampleRot(frame);
			const vec3 s = SampleScale(frame);
			mat4 m(1.0f);
			m = glm::translate(m, t);
			// Maya/DIVA XYZ Euler order: Rz * Ry * Rx
			m = glm::rotate(m, r.z, vec3(0.0f, 0.0f, 1.0f));
			m = glm::rotate(m, r.y, vec3(0.0f, 1.0f, 0.0f));
			m = glm::rotate(m, r.x, vec3(1.0f, 0.0f, 0.0f));
			m = glm::scale(m, s);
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

	struct A3DAnimObject
	{
		std::string name;
		std::string uidName;
		std::string parentName;
		A3DModelTransform transform;
	};

	struct A3DCFile
	{
		std::string fileName;
		f32 beginFrame = 0.0f;
		f32 durationFrames = 0.0f;
		f32 fps = 60.0f;
		std::vector<A3DCameraData> cameras;
		std::vector<A3DAnimObject> objects;

		static A3DCurve ReadTextCurve(const std::unordered_map<std::string, std::string>& kv, const std::string& prefix)
		{
			A3DCurve c {};
			auto itType = kv.find(prefix + ".type");
			if (itType == kv.end()) return c;
			c.type = static_cast<u32>(std::strtoul(itType->second.c_str(), nullptr, 10));
			if (c.type == 0) return c;
			if (c.type == 1)
			{
				auto itVal = kv.find(prefix + ".value");
				c.staticValue = (itVal != kv.end()) ? static_cast<f32>(std::atof(itVal->second.c_str())) : 0.0f;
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

		static A3DModelTransform ReadTextTransform(const std::unordered_map<std::string, std::string>& kv, const std::string& prefix)
		{
			A3DModelTransform tr {};
			tr.scale[0] = ReadTextCurve(kv, prefix + "scale.x");
			tr.scale[1] = ReadTextCurve(kv, prefix + "scale.y");
			tr.scale[2] = ReadTextCurve(kv, prefix + "scale.z");
			tr.rot[0] = ReadTextCurve(kv, prefix + "rot.x");
			tr.rot[1] = ReadTextCurve(kv, prefix + "rot.y");
			tr.rot[2] = ReadTextCurve(kv, prefix + "rot.z");
			tr.trans[0] = ReadTextCurve(kv, prefix + "trans.x");
			tr.trans[1] = ReadTextCurve(kv, prefix + "trans.y");
			tr.trans[2] = ReadTextCurve(kv, prefix + "trans.z");
			tr.visibility = ReadTextCurve(kv, prefix + "visibility");
			tr.valid = tr.scale[0].HasData() || tr.scale[1].HasData() || tr.scale[2].HasData() ||
				tr.rot[0].HasData() || tr.rot[1].HasData() || tr.rot[2].HasData() ||
				tr.trans[0].HasData() || tr.trans[1].HasData() || tr.trans[2].HasData() ||
				tr.visibility.HasData();
			return tr;
		}

		mat4 SampleObjectWorldMatrix(size_t index, f32 frame, int depth = 0) const
		{
			if (index >= objects.size() || depth > 12) return mat4(1.0f);
			const auto& obj = objects[index];
			const mat4 local = obj.transform.valid ? obj.transform.SampleMatrix(frame) : mat4(1.0f);
			if (!obj.parentName.empty())
			{
				for (size_t i = 0; i < objects.size(); ++i)
				{
					if (i != index && (objects[i].name == obj.parentName || objects[i].uidName == obj.parentName))
						return SampleObjectWorldMatrix(i, frame, depth + 1) * local;
				}
			}
			return local;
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
			if (offset == 0 || static_cast<size_t>(offset) + 8 > binSize) return c;
			const u8* p = bin + offset;
			c.type = ReadU32LE(p + 0);
			if (c.type == 0) return c;
			if (c.type == 1)
			{
				c.staticValue = ReadF32LE(p + 4);
				return c;
			}
			if (static_cast<size_t>(offset) + 16 > binSize) return c;
			const u32 count = ReadU32LE(p + 12);
			if (count == 0 || count > 200000) return c;
			const size_t stride = (c.type == 3) ? 16 : 8;
			if (static_cast<size_t>(offset) + 16 + static_cast<size_t>(count) * stride > binSize) return c;
			c.keys.resize(count);
			const u8* kp = p + 16;
			for (u32 i = 0; i < count; ++i)
			{
				c.keys[i].frame = ReadF32LE(kp + 0);
				c.keys[i].value = ReadF32LE(kp + 4);
				if (c.type == 3)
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

			fileName = getStr("_.file_name");
			beginFrame = getF32("play_control.begin", 0.0f);
			durationFrames = getF32("play_control.size", 0.0f);
			fps = getF32("play_control.fps", 60.0f);
			if (fps <= 1.0f) fps = 60.0f;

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
					cam.root = ReadTextTransform(kv, p);
					cam.viewPoint = ReadTextTransform(kv, p + "view_point.");
					cam.interest = ReadTextTransform(kv, p + "interest.");
					cam.roll = ReadTextCurve(kv, p + "view_point.roll");
					cam.fov = ReadTextCurve(kv, p + "view_point.fov");
					cam.valid = cam.viewPoint.valid || cam.interest.valid;
				}
			}

			// Animated stage objects
			const u32 objCount = getU32("object.length", 0);
			objects.reserve(objCount);
			for (u32 i = 0; i < objCount; ++i)
			{
				const std::string p = "object." + std::to_string(i) + ".";
				A3DAnimObject obj {};
				obj.name = getStr(p + "name");
				obj.uidName = getStr(p + "uid_name");
				obj.parentName = getStr(p + "parent_name");
				if (binBase && kv.count(p + "model_transform.bin_offset"))
					obj.transform = ReadBinaryTransform(binBase, binSize, getU32(p + "model_transform.bin_offset", 0));
				else if (!binBase)
					obj.transform = ReadTextTransform(kv, p);
				if (!obj.uidName.empty() || !obj.name.empty())
					objects.push_back(std::move(obj));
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
			vec3 baseUp(0.0f, 1.0f, 0.0f);
			if (std::abs(glm::dot(fwd, baseUp)) > 0.999f) baseUp = vec3(0.0f, 0.0f, 1.0f);
			vec3 right = glm::normalize(glm::cross(fwd, baseUp));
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
