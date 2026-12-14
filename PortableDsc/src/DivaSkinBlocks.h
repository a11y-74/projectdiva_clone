#pragma once
#include "Types.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace Comfy::Diva3D
{
	struct OsageDefinition
	{
		size_t objectIndex=0;
		std::string name, parent;
		float rotation[3] = {};
		std::vector<std::string> joints;
		std::vector<float> lengths;
	};

	// Classic OBJ skin extensions. All pointers here are absolute file offsets.
	inline std::vector<OsageDefinition> ReadOsageDefinitions(const u8* data, size_t size)
	{
		std::vector<OsageDefinition> result;
		auto valid = [&](size_t p, size_t n) { return p && p <= size && n <= size - p; };
		auto word = [&](size_t p) -> u32 {
			u32 v = 0;
			if (p <= size && size - p >= 4) std::memcpy(&v, data + p, 4);
			return v;
		};
		auto str = [&](size_t p) -> std::string {
			if (!valid(p, 1)) return {};
			const char* start = reinterpret_cast<const char*>(data + p);
			const char* end = static_cast<const char*>(std::memchr(start, 0, std::min<size_t>(size - p, 256)));
			return end ? std::string(start, end) : std::string{};
		};
		if (!data || size < 24 || word(0) != 0x05062500) return result;
		const size_t count = word(4), skins = word(16);
		if (count > 4096 || !valid(skins, count * 4)) return result;
		for (size_t i = 0; i < count; ++i)
		{
			const size_t skin = word(skins + 4 * i);
			if (!valid(skin, 24)) continue;
			const size_t ex = word(skin + 12);
			if (!valid(ex, 32)) continue;
			const size_t total = word(ex + 4), nodes = word(ex + 12), blocks = word(ex + 20);
			const size_t nameCount = word(ex + 24), names = word(ex + 28);
			if (!blocks || total > 8192 || !valid(nodes, total * 12) ||
				nameCount > 65536 || !valid(names, nameCount * 4)) continue;
			auto name = [&](u32 id) {
				const size_t idx = id & 0x7fff;
				return idx < nameCount ? str(word(names + 4 * idx)) : std::string{};
			};
			for (size_t j = 0; j < 4096 && valid(blocks + 8 * j, 8); ++j)
			{
				const size_t entry = blocks + 8 * j;
				if (!word(entry)) break;
				const size_t b = word(entry + 4);
				if (str(word(entry)) != "OSG" || !valid(b, 56)) continue;
				const size_t start = word(b + 40), n = word(b + 44);
				if (!n || n > 256 || start + n > total) continue;
				OsageDefinition def;
				def.objectIndex=i;
				def.parent = str(word(b));
				std::memcpy(def.rotation, data+b+16, sizeof(def.rotation));
				for (float& angle : def.rotation)
					if (!std::isfinite(angle)) angle = 0.0f;
				def.name = name(word(b + 48));
				for (size_t k = 0; k < n; ++k)
				{
					const size_t p = nodes + 12 * (start + k);
					float length;
					std::memcpy(&length, data + p + 4, 4);
					auto joint = name(word(p));
					if (joint.empty() || !std::isfinite(length) || length <= 0) break;
					def.joints.push_back(joint);
					def.lengths.push_back(length);
				}
				if (def.joints.size() == n) result.push_back(std::move(def));
			}
		}
		return result;
	}
}
