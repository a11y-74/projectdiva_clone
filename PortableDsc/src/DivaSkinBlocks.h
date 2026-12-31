#pragma once
#include "Types.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <unordered_map>
#include <sstream>

namespace Comfy::Diva3D
{
	struct OsageParent
	{
		struct Op { char kind; float value; };
		struct Driver { int axis; std::vector<Op> ops; };
		std::string parent;
		vec3 translation{0}, rotation{0};
		std::vector<Driver> drivers;

		// The skirt helpers are driven by RPN expressions on the thigh controls.
		// Accept only understood rotation expressions, otherwise retain bind values.
		void AddDriver(const std::string& text)
		{
			std::istringstream in(text);
			std::string token, arg;
			Driver driver{};
			if (!(in >> token >> driver.axis) || token != "=" || driver.axis < 3 || driver.axis > 5) return;
			int depth = 0;
			while (in >> token >> arg) {
				if (token == "n") {
					char* end = nullptr;
					float x = std::strtof(arg.c_str(), &end);
					if (*end || !std::isfinite(x)) return;
					driver.ops.push_back({'n',x});
					++depth;
				} else if (token == "v" && arg.size()>2 && arg[0]>='3' && arg[0]<='5' && arg[1]=='.') {
					const auto name = arg.substr(2);
					if (name!="n_momo_a_l_wj_cd_ex" && name!="n_momo_a_r_wj_cd_ex") return;
					driver.ops.push_back({name=="n_momo_a_l_wj_cd_ex" ? 'l' : 'r',float(arg[0]-'3')});
					++depth;
				} else if (token == "g" && depth >= 2) {
					if (arg!="min" && arg!="max" && arg!="*" && arg!="+" && arg!="-") return;
					driver.ops.push_back({arg=="min" ? '<' : arg=="max" ? '>' : arg[0],0});
					--depth;
				} else return;
				if (depth > 16) return;
			}
			if (depth == 1) drivers.push_back(std::move(driver));
		}

		vec3 Rotation(const vec3* thigh) const {
			vec3 angles = rotation;
			for (const auto& driver : drivers) {
				float stack[16];
				int n = 0;
				for (const auto& op : driver.ops) {
					if (op.kind=='n') stack[n++] = op.value;
					else if (op.kind=='l' || op.kind=='r') stack[n++] = thigh[op.kind=='r'][int(op.value)];
					else {
						const float b = stack[--n];
						auto& a = stack[n-1];
						switch (op.kind) {
						case '+': a+=b; break;
						case '-': a-=b; break;
						case '*': a*=b; break;
						case '<': a=std::min(a,b); break;
						case '>': a=std::max(a,b); break;
						}
					}
				}
				if (std::isfinite(stack[0])) angles[driver.axis-3] = stack[0];
			}
			return angles;
		}
	};

	struct OsageDefinition
	{
		size_t objectIndex=0, nodeStart=0, nodeTotal=0;
		std::string name, parent;
		float rotation[3] = {};
		std::vector<OsageParent> helpers;
		std::vector<std::string> joints;
		std::vector<float> lengths;
	};

	struct ExNodeDefinition
	{
		enum class Kind : u8 { Exp = 0, Cns = 1 };
		enum class OpKind : u8 { Num = 0, VarSelf, VarBone, Add, Sub, Mul, Div, Min, Max, Neg, Abs, Sin, Cos, Rad, Deg };
		struct CompiledOp
		{
			OpKind kind = OpKind::Num;
			f32 num = 0.0f;
			u8 varAxis = 0;
			std::string varBone;
		};
		struct CompiledExpr
		{
			int axis = -1;
			std::vector<CompiledOp> ops;
		};

		size_t objectIndex = 0;
		Kind kind = Kind::Exp;
		std::string name;
		std::string parent;
		vec3 translation { 0.0f };
		vec3 rotation { 0.0f };
		vec3 scale { 1.0f };
		// EXP RPN expressions (up to 9 axes: 0..2=pos, 3..5=rot deg, 6..8=scale), pre-compiled once at load time
		std::vector<std::string> exprs;
		std::vector<CompiledExpr> compiledExprs;
		// CNS fields ("Orientation", "Direction", "Position", "Distance")
		std::string cnsType;
		std::string cnsSource;
		u32 cnsCoupling = 0;
		vec3 cnsVec { 0.0f };

		void CompileExpressions()
		{
			compiledExprs.clear();
			compiledExprs.reserve(exprs.size());
			for (const auto& exprText : exprs)
			{
				std::istringstream in(exprText);
				std::string tok, arg;
				CompiledExpr ce;
				if (!(in >> tok >> ce.axis) || tok != "=" || ce.axis < 0 || ce.axis > 8) continue;
				int sp = 0;
				bool ok = true;
				while (in >> tok >> arg)
				{
					CompiledOp op;
					if (tok == "n")
					{
						char* end = nullptr;
						const f32 v = std::strtof(arg.c_str(), &end);
						if (!end || *end != '\0' || !std::isfinite(v) || sp >= 32) { ok = false; break; }
						op.kind = OpKind::Num;
						op.num = v;
						++sp;
					}
					else if (tok == "v")
					{
						if (arg.size() < 3 || arg[1] != '.' || arg[0] < '0' || arg[0] > '8' || sp >= 32) { ok = false; break; }
						op.varAxis = static_cast<u8>(arg[0] - '0');
						const std::string bname = arg.substr(2);
						if (bname == name) op.kind = OpKind::VarSelf;
						else { op.kind = OpKind::VarBone; op.varBone = bname; }
						++sp;
					}
					else if (tok == "g" && sp >= 2)
					{
						if (arg == "+") op.kind = OpKind::Add;
						else if (arg == "-") op.kind = OpKind::Sub;
						else if (arg == "*") op.kind = OpKind::Mul;
						else if (arg == "/") op.kind = OpKind::Div;
						else if (arg == "min") op.kind = OpKind::Min;
						else if (arg == "max") op.kind = OpKind::Max;
						else { ok = false; break; }
						--sp;
					}
					else if (tok == "f" && sp >= 1)
					{
						if (arg == "neg") op.kind = OpKind::Neg;
						else if (arg == "abs") op.kind = OpKind::Abs;
						else if (arg == "sin") op.kind = OpKind::Sin;
						else if (arg == "cos") op.kind = OpKind::Cos;
						else if (arg == "rad") op.kind = OpKind::Rad;
						else if (arg == "deg") op.kind = OpKind::Deg;
						else { ok = false; break; }
					}
					else { ok = false; break; }
					ce.ops.push_back(std::move(op));
				}
				if (ok && sp == 1 && !ce.ops.empty())
					compiledExprs.push_back(std::move(ce));
			}
		}
	};

	inline std::vector<ExNodeDefinition> ReadExNodeDefinitions(const u8* data, size_t size)
	{
		std::vector<ExNodeDefinition> result;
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
		auto readVec3 = [&](size_t p, vec3 fallback) -> vec3 {
			if (!valid(p, 12)) return fallback;
			vec3 v;
			std::memcpy(&v.x, data + p, 12);
			return (std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z)) ? v : fallback;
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
			const size_t blocks = word(ex + 20);
			if (!blocks) continue;
			for (size_t j = 0; j < 4096 && valid(blocks + 8 * j, 8); ++j)
			{
				const size_t entry = blocks + 8 * j;
				if (!word(entry)) break;
				const std::string tag = str(word(entry));
				const size_t b = word(entry + 4);
				if (tag == "EXP" && valid(b, 48))
				{
					ExNodeDefinition node;
					node.objectIndex = i;
					node.kind = ExNodeDefinition::Kind::Exp;
					node.parent = str(word(b));
					node.translation = readVec3(b + 4, vec3(0.0f));
					node.rotation = readVec3(b + 16, vec3(0.0f));
					node.scale = readVec3(b + 28, vec3(1.0f));
					if (glm::length(node.scale) < 1e-4f) node.scale = vec3(1.0f);
					node.name = str(word(b + 40));
					const u32 cnt = word(b + 44);
					if (cnt <= 9 && valid(b + 48, cnt * 4))
					{
						for (u32 k = 0; k < cnt; ++k)
						{
							std::string expr = str(word(b + 48 + 4 * k));
							if (!expr.empty()) node.exprs.push_back(std::move(expr));
						}
					}
					if (!node.name.empty())
					{
						node.CompileExpressions();
						result.push_back(std::move(node));
					}
				}
				else if (tag == "CNS" && valid(b, 56))
				{
					ExNodeDefinition node;
					node.objectIndex = i;
					node.kind = ExNodeDefinition::Kind::Cns;
					node.parent = str(word(b));
					node.translation = readVec3(b + 4, vec3(0.0f));
					node.rotation = readVec3(b + 16, vec3(0.0f));
					node.scale = readVec3(b + 28, vec3(1.0f));
					if (glm::length(node.scale) < 1e-4f) node.scale = vec3(1.0f);
					node.cnsType = str(word(b + 40));
					node.name = str(word(b + 44));
					node.cnsCoupling = word(b + 48);
					node.cnsSource = str(word(b + 52));
					if (valid(b + 56, 12))
						node.cnsVec = readVec3(b + 56, vec3(0.0f));
					if (!node.name.empty())
					{
						node.CompileExpressions();
						result.push_back(std::move(node));
					}
				}
			}
		}
		return result;
	}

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
			// EXP parents are frequently unweighted, so they have no palette entry.
			std::unordered_map<std::string,OsageParent> helpers;
			for (size_t j=0; j<4096 && valid(blocks+8*j,8); ++j) {
				const size_t entry=blocks+8*j;
				if (!word(entry)) break;
				const size_t b=word(entry+4);
				if (str(word(entry))!="EXP" || !valid(b,48)) continue;
				OsageParent helper;
				helper.parent=str(word(b));
				std::memcpy(&helper.translation.x,data+b+4,12);
				std::memcpy(&helper.rotation.x,data+b+16,12);
				if (!std::isfinite(glm::length(helper.translation)) || !std::isfinite(glm::length(helper.rotation))) continue;
				const auto count=word(b+44);
				if (count<=9 && valid(b+48,count*4))
					for (u32 k=0;k<count;++k) helper.AddDriver(str(word(b+48+4*k)));
				helpers.emplace(str(word(b+40)),std::move(helper));
			}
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
				def.nodeStart=start;
				def.nodeTotal=total;
				def.parent = str(word(b));
				for (size_t depth=0; depth<16 && !def.parent.empty(); ++depth) {
					const auto helper=helpers.find(def.parent);
					if (helper==helpers.end()) break;
					def.helpers.push_back(helper->second);
					def.parent=helper->second.parent;
				}
				std::reverse(def.helpers.begin(),def.helpers.end());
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
