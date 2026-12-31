#pragma once
// Runtime retargeting for modules rigged to Source/TF2 style skeletons (bip_*, hlp_*, prp_*).
// Each foreign bone follows a DIVA bone, after first reshaping its bind pose onto DIVA's joints.
#include <string>
#include <cmath>
#include <unordered_map>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

namespace DivaRetarget
{
	struct Binding { std::string target; glm::mat4 fit; };

	inline bool IsForeign(const std::string& n)
	{
		return n.rfind("bip_", 0) == 0 || n.rfind("hlp_", 0) == 0 || n.rfind("prp_", 0) == 0;
	}

	// DIVA inverse bind matrices (row major), taken from the KAITO / MEIKO item 001 models
	inline const std::unordered_map<std::string, glm::mat4>& InverseBinds()
	{
		struct Row { const char* name; float m[16]; };
		static const Row rows[] = {
			{"j_kata_l_wj_cu", {0.882813f, -0.469472f, -0.015410f, 0.511055f, -0.017452f, 0.000000f, -0.999848f, -0.051194f, 0.469400f, 0.882948f, -0.008193f, -1.182490f, 0.000000f, -0.000000f, 0.000000f, 1.000000f}},
			{"j_ude_l_wj", {0.882813f, -0.469472f, -0.015410f, 0.303055f, -0.017452f, 0.000000f, -0.999848f, -0.051194f, 0.469400f, 0.882948f, -0.008193f, -1.182490f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"kl_te_l_wj", {0.882813f, -0.469472f, -0.015410f, 0.093055f, -0.017452f, 0.000000f, -0.999848f, -0.051194f, 0.469400f, 0.882948f, -0.008193f, -1.182490f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"j_momo_l_wj", {0.000000f, -1.000000f, -0.000000f, 0.905000f, 0.000000f, 0.000000f, -1.000000f, -0.046000f, 1.000000f, 0.000000f, 0.000000f, -0.065000f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"j_sune_l_wj", {0.000000f, -1.000000f, -0.000000f, 0.515000f, 0.000000f, 0.000000f, -1.000000f, -0.046000f, 1.000000f, 0.000000f, 0.000000f, -0.065000f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"kl_asi_l_wj_co", {-0.000000f, -1.000000f, -0.000000f, 0.102000f, -0.000000f, 0.000000f, -1.000000f, -0.046000f, 1.000000f, -0.000000f, -0.000000f, -0.065000f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"kl_toe_l_wj", {-0.000000f, -1.000000f, -0.000000f, 0.052000f, -0.000000f, 0.000000f, -1.000000f, 0.054002f, 1.000000f, -0.000000f, -0.000000f, -0.054000f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"kl_waki_l_wj", {0.000000f, 1.000000f, -0.000000f, -1.294000f, -0.000000f, 0.000000f, 1.000000f, 0.053000f, 1.000000f, -0.000000f, 0.000000f, -0.020000f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"j_kata_r_wj_cu", {-0.882813f, -0.469472f, -0.015410f, 0.511055f, 0.017452f, -0.000000f, -0.999848f, -0.051194f, 0.469400f, -0.882948f, 0.008193f, 1.182490f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"j_ude_r_wj", {-0.882813f, -0.469472f, -0.015410f, 0.303055f, 0.017452f, -0.000000f, -0.999848f, -0.051194f, 0.469400f, -0.882948f, 0.008193f, 1.182490f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"kl_te_r_wj", {-0.882813f, -0.469472f, -0.015410f, 0.093055f, 0.017452f, -0.000000f, -0.999848f, -0.051194f, 0.469400f, -0.882948f, 0.008193f, 1.182490f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"j_momo_r_wj", {0.000000f, -1.000000f, -0.000000f, 0.905000f, -0.000000f, 0.000000f, -1.000000f, -0.046000f, 1.000000f, 0.000000f, -0.000000f, 0.065000f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"j_sune_r_wj", {0.000000f, -1.000000f, -0.000000f, 0.515000f, -0.000000f, 0.000000f, -1.000000f, -0.046000f, 1.000000f, 0.000000f, -0.000000f, 0.065000f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"kl_asi_r_wj_co", {0.000000f, -1.000000f, 0.000000f, 0.102000f, -0.000000f, -0.000000f, -1.000000f, -0.046000f, 1.000000f, 0.000000f, -0.000000f, 0.065000f, -0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"kl_toe_r_wj", {0.000000f, -1.000000f, 0.000000f, 0.052000f, -0.000000f, -0.000000f, -1.000000f, 0.054000f, 1.000000f, 0.000000f, -0.000000f, 0.054000f, -0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"kl_waki_r_wj", {0.000000f, 1.000000f, -0.000000f, -1.294000f, -0.000000f, 0.000000f, 1.000000f, 0.053000f, 1.000000f, -0.000000f, 0.000000f, 0.020000f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"j_kao_wj", {-0.000000f, 0.000000f, 1.000000f, 0.040000f, 1.000000f, -0.000000f, 0.000000f, 0.000000f, 0.000000f, 1.000000f, -0.000000f, -1.389000f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"kl_mune_b_wj", {1.000000f, -0.000000f, 0.000000f, 0.000000f, 0.000000f, 1.000000f, -0.000000f, -1.165000f, -0.000000f, 0.000000f, 1.000000f, -0.000000f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
			{"kl_kosi_etc_wj", {0.000000f, 0.000000f, -1.000000f, -0.000000f, -0.000000f, 1.000000f, 0.000000f, -1.055000f, 1.000000f, 0.000000f, 0.000000f, -0.000000f, 0.000000f, 0.000000f, 0.000000f, 1.000000f}},
		};
		static const auto table = [] {
			std::unordered_map<std::string, glm::mat4> t;
			for (const auto& r : rows) t[r.name] = glm::transpose(glm::make_mat4(r.m));
			return t;
		}();
		return table;
	}

	inline glm::vec3 Joint(const std::string& n) { return glm::vec3(glm::inverse(InverseBinds().at(n))[3]); }

	inline glm::mat3 Rotation(glm::vec3 a, glm::vec3 b)
	{
		a = glm::normalize(a); b = glm::normalize(b);
		const glm::vec3 v = glm::cross(a, b);
		const float c = glm::dot(a, b);
		if (glm::length(v) < 1e-6f) return glm::mat3(1.0f);
		return glm::mat3(glm::rotate(glm::mat4(1.0f), std::acos(glm::clamp(c, -1.0f, 1.0f)), glm::normalize(v)));
	}

	inline glm::mat4 Affine(const glm::mat3& m, const glm::vec3& t)
	{
		glm::mat4 r(m); r[3] = glm::vec4(t, 1.0f); return r;
	}
	inline glm::mat4 Move(float x, float y, float z) { return Affine(glm::mat3(1.0f), {x, y, z}); }

	// Maps source segment a-b onto DIVA segment A-B, stretching only along its length
	inline glm::mat4 Segment(glm::vec3 a, glm::vec3 b, glm::vec3 A, glm::vec3 B)
	{
		const glm::vec3 u = glm::normalize(b - a);
		const float s = glm::length(B - A) / glm::length(b - a);
		const glm::mat3 m = Rotation(b - a, B - A) * (glm::mat3(1.0f) + glm::outerProduct(u, u) * (s - 1.0f));
		return Affine(m, A - m * a);
	}

	inline Binding Resolve(const std::string& name, const glm::vec3& pos)
	{
		const auto has = [&](const char* k) { return name.find(k) != std::string::npos; };
		const std::string tail = name.size() > 2 ? name.substr(name.size() - 2) : "";
		const bool left = tail == "_L" || (tail != "_R" && pos.x >= 0.0f);
		const std::string l = left ? "l" : "r";
		const float s = left ? 1.0f : -1.0f;

		const glm::vec3 sh(.18f * s, 1.25f, -.05f), el(.38f * s, 1.07f, -.07f), wr(.53f * s, .91f, -.03f);
		const glm::vec3 hip(.11f * s, .8f, .04f), kn(.13f * s, .49f, .05f), ft(.12f * s, .1f, -.08f);
		const std::string kata = "j_kata_" + l + "_wj_cu", ude = "j_ude_" + l + "_wj", te = "kl_te_" + l + "_wj";
		const std::string momo = "j_momo_" + l + "_wj", sune = "j_sune_" + l + "_wj";
		const std::string asi = "kl_asi_" + l + "_wj_co", toe = "kl_toe_" + l + "_wj";
		const glm::vec3 wide(.04f * s, 0.0f, 0.0f); // DIVA legs are thin; keep bulky thighs apart
		const glm::vec3 Sh = Joint(kata), El = Joint(ude), Wr = Joint(te);
		const glm::vec3 Hip = Joint(momo) + wide, Kn = Joint(sune) + wide, Ft = Joint(asi) + wide;

		if (has("upperArm") || has("suitArm")) return { kata, Segment(sh, el, Sh, El) };
		if (has("lowerArm") || has("forearm") || has("wrist")) return { ude, Segment(el, wr, El, Wr) };
		if (has("hand") || has("thumb") || has("index") || has("middle_") || has("ring") || has("pinky"))
		{
			const glm::mat3 r = Rotation(wr - el, Wr - El);
			return { te, Affine(r, Wr - r * wr) };
		}
		if (has("bip_hip_") || has("thigh")) return { momo, Segment(hip, kn, Hip, Kn) };
		if (has("knee")) return { sune, Segment(kn, ft, Kn, Ft) };
		if (has("foot")) return { asi, Affine(glm::mat3(1.0f), Ft - ft) };
		if (has("toe")) return { toe, Affine(glm::mat3(1.0f), Ft - ft) };
		if (name.rfind("bip_collar_", 0) == 0) return { "kl_waki_" + l + "_wj", Move(-.02f * s, -.01f, -.02f) };
		if (has("head") || has("helmet") || name == "prp_hat" || has("glasses") || has("cig"))
			return { "j_kao_wj", Move(0.0f, -.01f, -.08f) };
		if (name == "bip_neck") return { "kl_mune_b_wj", Move(0.0f, -.02f, -.05f) };
		if (pos.y > 1.08f) return { "kl_mune_b_wj", Move(0.0f, 0.0f, -.03f) };
		if (pos.y > .8f || std::abs(pos.x) < .02f) return { "kl_kosi_etc_wj", Move(0.0f, .02f, -.04f) };
		return { momo, Segment(hip, kn, Hip, Kn) };
	}
}
