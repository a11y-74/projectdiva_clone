#include "TextureDecode.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace Comfy::PortableDsc
{
	namespace
	{
		inline void DecodeBC4Block(const u8* __restrict block, u8 outValues[16])
		{
			const u32 a0 = block[0];
			const u32 a1 = block[1];
			u8 palette[8];
			palette[0] = static_cast<u8>(a0);
			palette[1] = static_cast<u8>(a1);
			if (a0 > a1)
			{
				palette[2] = static_cast<u8>((6 * a0 + 1 * a1 + 3) / 7);
				palette[3] = static_cast<u8>((5 * a0 + 2 * a1 + 3) / 7);
				palette[4] = static_cast<u8>((4 * a0 + 3 * a1 + 3) / 7);
				palette[5] = static_cast<u8>((3 * a0 + 4 * a1 + 3) / 7);
				palette[6] = static_cast<u8>((2 * a0 + 5 * a1 + 3) / 7);
				palette[7] = static_cast<u8>((1 * a0 + 6 * a1 + 3) / 7);
			}
			else
			{
				palette[2] = static_cast<u8>((4 * a0 + 1 * a1 + 2) / 5);
				palette[3] = static_cast<u8>((3 * a0 + 2 * a1 + 2) / 5);
				palette[4] = static_cast<u8>((2 * a0 + 3 * a1 + 2) / 5);
				palette[5] = static_cast<u8>((1 * a0 + 4 * a1 + 2) / 5);
				palette[6] = 0;
				palette[7] = 255;
			}
			u64 bits = 0;
			std::memcpy(&bits, block + 2, 6);
			for (int i = 0; i < 16; ++i)
			{
				outValues[i] = palette[bits & 0x7u];
				bits >>= 3;
			}
		}

		inline void UnpackRGB565(u16 c, u8& r, u8& g, u8& b)
		{
			const u32 r5 = (c >> 11) & 0x1Fu;
			const u32 g6 = (c >> 5) & 0x3Fu;
			const u32 b5 = c & 0x1Fu;
			r = static_cast<u8>((r5 << 3) | (r5 >> 2));
			g = static_cast<u8>((g6 << 2) | (g6 >> 4));
			b = static_cast<u8>((b5 << 3) | (b5 >> 2));
		}

		inline u32 PackRGBA(u8 r, u8 g, u8 b, u8 a)
		{
			return static_cast<u32>(r) | (static_cast<u32>(g) << 8) | (static_cast<u32>(b) << 16) | (static_cast<u32>(a) << 24);
		}

		template <bool HasPunchThroughAlpha>
		inline void DecodeBC1ColorBlock(const u8* __restrict block, u32 outRGBA[16])
		{
			u16 c0, c1;
			std::memcpy(&c0, block + 0, 2);
			std::memcpy(&c1, block + 2, 2);
			u8 r0, g0, b0, r1, g1, b1;
			UnpackRGB565(c0, r0, g0, b0);
			UnpackRGB565(c1, r1, g1, b1);

			u32 palette[4];
			palette[0] = PackRGBA(r0, g0, b0, 255);
			palette[1] = PackRGBA(r1, g1, b1, 255);

			if (!HasPunchThroughAlpha || c0 > c1)
			{
				palette[2] = PackRGBA(
					static_cast<u8>((2u * r0 + r1 + 1u) / 3u),
					static_cast<u8>((2u * g0 + g1 + 1u) / 3u),
					static_cast<u8>((2u * b0 + b1 + 1u) / 3u), 255);
				palette[3] = PackRGBA(
					static_cast<u8>((r0 + 2u * r1 + 1u) / 3u),
					static_cast<u8>((g0 + 2u * g1 + 1u) / 3u),
					static_cast<u8>((b0 + 2u * b1 + 1u) / 3u), 255);
			}
			else
			{
				palette[2] = PackRGBA(
					static_cast<u8>((r0 + r1) >> 1),
					static_cast<u8>((g0 + g1) >> 1),
					static_cast<u8>((b0 + b1) >> 1), 255);
				palette[3] = 0u;
			}

			u32 indices;
			std::memcpy(&indices, block + 4, 4);
			for (int i = 0; i < 16; ++i)
			{
				outRGBA[i] = palette[indices & 0x3u];
				indices >>= 2;
			}
		}

		inline float SampleBilinearChannel(const u8* rg, i32 w, i32 h, float u, float v, int channel)
		{
			const float x = std::clamp(u, 0.0f, 1.0f) * std::max(1, w) - 0.5f;
			const float y = std::clamp(v, 0.0f, 1.0f) * std::max(1, h) - 0.5f;
			const i32 x0 = std::clamp(static_cast<i32>(std::floor(x)), 0, w - 1);
			const i32 y0 = std::clamp(static_cast<i32>(std::floor(y)), 0, h - 1);
			const i32 x1 = std::min(x0 + 1, w - 1);
			const i32 y1 = std::min(y0 + 1, h - 1);
			const float fx = std::clamp(x - std::floor(x), 0.0f, 1.0f);
			const float fy = std::clamp(y - std::floor(y), 0.0f, 1.0f);

			const float v00 = rg[(y0 * w + x0) * 2 + channel] / 255.0f;
			const float v10 = rg[(y0 * w + x1) * 2 + channel] / 255.0f;
			const float v01 = rg[(y1 * w + x0) * 2 + channel] / 255.0f;
			const float v11 = rg[(y1 * w + x1) * 2 + channel] / 255.0f;
			const float top = v00 + (v10 - v00) * fx;
			const float bot = v01 + (v11 - v01) * fx;
			return top + (bot - top) * fy;
		}

		// Standard Khronos ARB_texture_compression_bptc / Direct3D 11 BC7 tables.
		constexpr u8 kBC7Part2[64][16] = {
			{0,0,1,1,0,0,1,1,0,0,1,1,0,0,1,1},{0,0,0,1,0,0,0,1,0,0,0,1,0,0,0,1},
			{0,1,1,1,0,1,1,1,0,1,1,1,0,1,1,1},{0,0,0,1,0,0,1,1,0,0,1,1,0,1,1,1},
			{0,0,0,0,0,0,0,1,0,0,0,1,0,0,1,1},{0,0,1,1,0,1,1,1,0,1,1,1,1,1,1,1},
			{0,0,0,1,0,0,1,1,0,1,1,1,1,1,1,1},{0,0,0,0,0,0,0,1,0,0,1,1,0,1,1,1},
			{0,0,0,0,0,0,0,0,0,0,0,1,0,0,1,1},{0,0,1,1,0,1,1,1,1,1,1,1,1,1,1,1},
			{0,0,0,0,0,0,0,1,0,1,1,1,1,1,1,1},{0,0,0,0,0,0,0,0,0,0,0,1,0,1,1,1},
			{0,0,0,1,0,1,1,1,1,1,1,1,1,1,1,1},{0,0,0,0,0,0,0,0,1,1,1,1,1,1,1,1},
			{0,0,0,0,1,1,1,1,1,1,1,1,1,1,1,1},{0,0,0,0,0,0,0,0,0,0,0,0,1,1,1,1},
			{0,0,0,0,1,0,0,0,1,1,1,0,1,1,1,1},{0,1,1,1,0,0,0,1,0,0,0,0,0,0,0,0},
			{0,0,0,0,0,0,0,0,1,0,0,0,1,1,1,0},{0,1,1,1,0,0,1,1,0,0,0,1,0,0,0,0},
			{0,0,1,1,0,0,0,1,0,0,0,0,0,0,0,0},{0,0,0,0,1,0,0,0,1,1,0,0,1,1,1,0},
			{0,0,0,0,0,0,0,0,1,0,0,0,1,1,0,0},{0,1,1,1,0,0,1,1,0,0,1,1,0,0,0,1},
			{0,0,1,1,0,0,0,1,0,0,0,1,0,0,0,0},{0,0,0,0,1,0,0,0,1,0,0,0,1,1,0,0},
			{0,1,1,0,0,1,1,0,0,1,1,0,0,1,1,0},{0,0,1,1,0,1,1,0,0,1,1,0,1,1,0,0},
			{0,0,0,1,0,1,1,1,1,1,1,0,1,0,0,0},{0,0,0,0,1,1,1,1,1,1,1,1,0,0,0,0},
			{0,1,1,1,0,0,0,1,1,0,0,0,1,1,1,0},{0,0,1,1,1,0,0,1,1,0,0,1,1,1,0,0},
			{0,1,0,1,0,1,0,1,0,1,0,1,0,1,0,1},{0,0,0,0,1,1,1,1,0,0,0,0,1,1,1,1},
			{0,1,0,1,1,0,1,0,0,1,0,1,1,0,1,0},{0,0,1,1,0,0,1,1,1,1,0,0,1,1,0,0},
			{0,0,1,1,1,1,0,0,0,0,1,1,1,1,0,0},{0,1,0,1,0,1,0,1,1,0,1,0,1,0,1,0},
			{0,1,1,0,1,0,0,1,0,1,1,0,1,0,0,1},{0,1,0,1,1,0,1,0,1,0,1,0,0,1,0,1},
			{0,1,1,1,0,0,1,1,1,1,0,0,1,1,1,0},{0,0,0,1,0,0,1,1,1,1,0,0,1,0,0,0},
			{0,0,1,1,0,0,1,0,0,1,0,0,1,1,0,0},{0,0,1,1,1,0,1,1,1,1,0,1,1,1,0,0},
			{0,1,1,0,1,0,0,1,1,0,0,1,0,1,1,0},{0,0,1,1,1,1,0,0,1,1,0,0,0,0,1,1},
			{0,1,1,0,0,1,1,0,1,0,0,1,1,0,0,1},{0,0,0,0,0,1,1,0,0,1,1,0,0,0,0,0},
			{0,1,0,0,1,1,1,0,0,1,0,0,0,0,0,0},{0,0,1,0,0,1,1,1,0,0,1,0,0,0,0,0},
			{0,0,0,0,0,0,1,0,0,1,1,1,0,0,1,0},{0,0,0,0,0,1,0,0,1,1,1,0,0,1,0,0},
			{0,1,1,0,1,1,0,0,1,0,0,1,0,0,1,1},{0,0,1,1,0,1,1,0,1,1,0,0,1,0,0,1},
			{0,1,1,0,0,0,1,1,1,0,0,1,1,1,0,0},{0,0,1,1,1,0,0,1,1,1,0,0,0,1,1,0},
			{0,1,1,0,1,1,0,0,1,1,0,0,1,0,0,1},{0,1,1,0,0,0,1,1,0,0,1,1,1,0,0,1},
			{0,1,1,1,1,1,1,0,1,0,0,0,0,0,0,1},{0,0,0,1,1,0,0,0,1,1,1,0,0,1,1,1},
			{0,0,0,0,1,1,1,1,0,0,1,1,0,0,1,1},{0,0,1,1,0,0,1,1,1,1,1,1,0,0,0,0},
			{0,0,1,0,0,0,1,0,1,1,1,0,1,1,1,0},{0,1,0,0,0,1,0,0,0,1,1,1,0,1,1,1}
		};

		constexpr u8 kBC7Part3[64][16] = {
			{0,0,1,1,0,0,1,1,0,2,2,1,2,2,2,2},{0,0,0,1,0,0,1,1,2,2,1,1,2,2,2,1},
			{0,0,0,0,2,0,0,1,2,2,1,1,2,2,1,1},{0,2,2,2,0,0,2,2,0,0,1,1,0,1,1,1},
			{0,0,0,0,0,0,0,0,1,1,2,2,1,1,2,2},{0,0,1,1,0,0,1,1,0,0,2,2,0,0,2,2},
			{0,0,2,2,0,0,2,2,1,1,1,1,1,1,1,1},{0,0,1,1,0,0,1,1,2,2,1,1,2,2,1,1},
			{0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2},{0,0,0,0,1,1,1,1,1,1,1,1,2,2,2,2},
			{0,0,0,0,1,1,1,1,2,2,2,2,2,2,2,2},{0,0,1,2,0,0,1,2,0,0,1,2,0,0,1,2},
			{0,1,1,2,0,1,1,2,0,1,1,2,0,1,1,2},{0,1,2,2,0,1,2,2,0,1,2,2,0,1,2,2},
			{0,0,1,1,0,1,1,2,1,1,2,2,1,2,2,2},{0,0,1,1,2,0,0,1,2,2,0,0,2,2,2,0},
			{0,0,0,1,0,0,1,1,0,1,1,2,1,1,2,2},{0,1,1,1,0,0,1,1,2,0,0,1,2,2,0,0},
			{0,0,0,0,1,1,2,2,1,1,2,2,1,1,2,2},{0,0,2,2,0,0,2,2,0,0,2,2,1,1,1,1},
			{0,1,1,1,0,1,1,1,0,2,2,2,0,2,2,2},{0,0,0,1,0,0,0,1,2,2,2,1,2,2,2,1},
			{0,0,0,0,0,0,1,1,0,1,2,2,0,1,2,2},{0,0,0,0,1,1,0,0,2,2,1,0,2,2,1,0},
			{0,1,2,2,0,1,2,2,0,0,1,1,0,0,0,0},{0,0,1,2,0,0,1,2,1,1,2,2,2,2,2,2},
			{0,1,1,0,1,2,2,1,1,2,2,1,0,1,1,0},{0,0,0,0,0,1,1,0,1,2,2,1,1,2,2,1},
			{0,0,2,2,1,1,0,2,1,1,0,2,0,0,2,2},{0,1,1,0,0,1,1,0,2,0,0,2,2,2,2,2},
			{0,0,1,1,0,1,2,2,0,1,2,2,0,0,1,1},{0,0,0,0,2,0,0,0,2,2,1,1,2,2,2,1},
			{0,0,0,0,0,0,0,2,1,1,2,2,1,2,2,2},{0,2,2,2,0,0,2,2,0,0,1,2,0,0,1,1},
			{0,0,1,1,0,0,1,2,0,0,2,2,0,2,2,2},{0,1,2,0,0,1,2,0,0,1,2,0,0,1,2,0},
			{0,0,0,0,1,1,1,1,2,2,2,2,0,0,0,0},{0,1,2,0,1,2,0,1,2,0,1,2,0,1,2,0},
			{0,1,2,0,2,0,1,2,1,2,0,1,0,1,2,0},{0,0,1,1,2,2,0,0,1,1,2,2,0,0,1,1},
			{0,0,1,1,1,1,2,2,2,2,0,0,0,0,1,1},{0,1,0,1,0,1,0,1,2,2,2,2,2,2,2,2},
			{0,0,0,0,0,0,0,0,2,1,2,1,2,1,2,1},{0,0,2,2,1,1,2,2,0,0,2,2,1,1,2,2},
			{0,0,2,2,0,0,1,1,0,0,2,2,0,0,1,1},{0,2,2,0,1,2,2,1,0,2,2,0,1,2,2,1},
			{0,1,0,1,2,2,2,2,2,2,2,2,0,1,0,1},{0,0,0,0,2,1,2,1,2,1,2,1,2,1,2,1},
			{0,1,0,1,0,1,0,1,0,1,0,1,2,2,2,2},{0,2,2,2,0,1,1,1,0,2,2,2,0,1,1,1},
			{0,0,0,2,1,1,1,2,0,0,0,2,1,1,1,2},{0,0,0,0,2,1,1,2,2,1,1,2,2,1,1,2},
			{0,2,2,2,0,1,1,1,0,1,1,1,0,2,2,2},{0,0,0,2,1,1,1,2,1,1,1,2,0,0,0,2},
			{0,1,1,0,0,1,1,0,0,1,1,0,2,2,2,2},{0,0,0,0,0,0,0,0,2,1,1,2,2,1,1,2},
			{0,1,1,0,0,1,1,0,2,2,2,2,2,2,2,2},{0,0,2,2,0,0,1,1,0,0,1,1,0,0,2,2},
			{0,0,2,2,1,1,2,2,1,1,2,2,0,0,2,2},{0,0,0,0,0,0,0,0,0,0,0,0,2,1,1,2},
			{0,0,0,2,0,0,0,1,0,0,0,2,0,0,0,1},{0,2,2,2,1,2,2,2,0,2,2,2,1,2,2,2},
			{0,1,0,1,2,2,2,2,2,2,2,2,2,2,2,2},{0,1,1,1,2,0,1,1,2,2,0,1,2,2,2,0}
		};

		constexpr u8 kBC7Anchor2[64] = {
			15,15,15,15,15,15,15,15,15,15,15,15,15,15,15,15,
			15, 2, 8, 2, 2, 8, 8,15, 2, 8, 2, 2, 8, 8, 2, 2,
			15,15, 6, 8, 2, 8,15,15, 2, 8, 2, 2, 2,15,15, 6,
			 6, 2, 6, 8,15,15, 2, 2,15,15,15,15,15, 2, 2,15
		};

		constexpr u8 kBC7Anchor3a[64] = {
			 3, 3,15,15, 8, 3,15,15, 8, 8, 6, 6, 6, 5, 3, 3,
			 3, 3, 8,15, 3, 3, 6,10, 5, 8, 8, 6, 8, 5,15,15,
			 8,15, 3, 5, 6,10, 8,15,15, 3,15, 5,15,15,15,15,
			 3,15, 5, 5, 5, 8, 5,10, 5,10, 8,13,15,12, 3, 3
		};

		constexpr u8 kBC7Anchor3b[64] = {
			15, 8, 8, 3,15,15, 3, 8,15,15,15,15,15,15,15, 8,
			15, 8,15, 3,15, 8,15, 8, 3,15, 6,10,15,15,10, 8,
			15, 3,15,10,10, 8, 9,10, 6,15, 8,15, 3, 6, 6, 8,
			15, 3,15,15,15,15,15,15,15,15,15,15, 3,15,15, 8
		};

		constexpr u8 kBC7Weights2[4]  = { 0, 21, 43, 64 };
		constexpr u8 kBC7Weights3[8]  = { 0, 9, 18, 27, 37, 46, 55, 64 };
		constexpr u8 kBC7Weights4[16] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 };

		struct BC7ModeInfo { u8 ns, pb, rb, isb, cb, ab, epb, spb, ib, ib2; };
		constexpr BC7ModeInfo kBC7Modes[8] = {
			{ 3, 4, 0, 0, 4, 0, 1, 0, 3, 0 }, // Mode 0
			{ 2, 6, 0, 0, 6, 0, 0, 1, 3, 0 }, // Mode 1
			{ 3, 6, 0, 0, 5, 0, 0, 0, 2, 0 }, // Mode 2
			{ 2, 6, 0, 0, 7, 0, 1, 0, 2, 0 }, // Mode 3
			{ 1, 0, 2, 1, 5, 6, 0, 0, 2, 3 }, // Mode 4
			{ 1, 0, 2, 0, 7, 8, 0, 0, 2, 2 }, // Mode 5
			{ 1, 0, 0, 0, 7, 7, 1, 0, 4, 0 }, // Mode 6
			{ 2, 6, 0, 0, 5, 5, 1, 0, 2, 0 }, // Mode 7
		};

		struct BC7BitReader
		{
			u64 lo, hi;
			int pos;

			explicit BC7BitReader(const u8* block, int startPos) : pos(startPos)
			{
				std::memcpy(&lo, block, 8);
				std::memcpy(&hi, block + 8, 8);
			}

			inline u32 Read(int count)
			{
				const u32 mask = (1u << count) - 1u;
				const int p = pos;
				pos = p + count;
				if (p < 64)
				{
					u64 v = lo >> p;
					if (p + count > 64)
						v |= hi << (64 - p);
					return static_cast<u32>(v) & mask;
				}
				return static_cast<u32>(hi >> (p - 64)) & mask;
			}
		};

		inline u8 BC7Unquantize(u32 v, int bits)
		{
			if (bits >= 8) return static_cast<u8>(v & 0xFFu);
			return static_cast<u8>((v << (8 - bits)) | (v >> (2 * bits - 8)));
		}

		inline u8 BC7InterpW(u8 e0, u8 e1, u32 w)
		{
			return static_cast<u8>(((64u - w) * e0 + w * e1 + 32u) >> 6);
		}

		void DecodeBC7Block(const u8* __restrict block, u32 outRGBA[16])
		{
			const u8 b0 = block[0];
			if (b0 == 0)
			{
				std::memset(outRGBA, 0, 16 * sizeof(u32));
				return;
			}
			int mode = 0;
			while (((b0 >> mode) & 1u) == 0)
				++mode;

			const auto& m = kBC7Modes[mode];
			BC7BitReader br(block, mode + 1);
			const u32 part = m.pb ? br.Read(m.pb) : 0u;
			const u32 rot = m.rb ? br.Read(m.rb) : 0u;
			const u32 indexSel = m.isb ? br.Read(m.isb) : 0u;

			const int numEp = m.ns * 2;
			u32 ep[6][4] {};
			for (int ch = 0; ch < 3; ++ch)
				for (int i = 0; i < numEp; ++i)
					ep[i][ch] = br.Read(m.cb);
			if (m.ab > 0)
			{
				for (int i = 0; i < numEp; ++i)
					ep[i][3] = br.Read(m.ab);
			}

			int cBits = m.cb;
			int aBits = m.ab;
			if (m.epb)
			{
				for (int i = 0; i < numEp; ++i)
				{
					const u32 p = br.Read(1);
					ep[i][0] = (ep[i][0] << 1) | p;
					ep[i][1] = (ep[i][1] << 1) | p;
					ep[i][2] = (ep[i][2] << 1) | p;
					if (m.ab > 0) ep[i][3] = (ep[i][3] << 1) | p;
				}
				++cBits;
				if (m.ab > 0) ++aBits;
			}
			else if (m.spb)
			{
				for (int s = 0; s < m.ns; ++s)
				{
					const u32 p = br.Read(1);
					for (int k = 0; k < 2; ++k)
					{
						const int idx = s * 2 + k;
						ep[idx][0] = (ep[idx][0] << 1) | p;
						ep[idx][1] = (ep[idx][1] << 1) | p;
						ep[idx][2] = (ep[idx][2] << 1) | p;
						if (m.ab > 0) ep[idx][3] = (ep[idx][3] << 1) | p;
					}
				}
				++cBits;
				if (m.ab > 0) ++aBits;
			}

			u8 qEp[6][4] {};
			for (int i = 0; i < numEp; ++i)
			{
				qEp[i][0] = BC7Unquantize(ep[i][0], cBits);
				qEp[i][1] = BC7Unquantize(ep[i][1], cBits);
				qEp[i][2] = BC7Unquantize(ep[i][2], cBits);
				qEp[i][3] = (m.ab > 0) ? BC7Unquantize(ep[i][3], aBits) : 255;
			}

			u32 idx1[16];
			u32 idx2[16];
			const u8 a1 = (m.ns == 2) ? kBC7Anchor2[part] : (m.ns == 3 ? kBC7Anchor3a[part] : 255);
			const u8 a2 = (m.ns == 3) ? kBC7Anchor3b[part] : 255;
			idx1[0] = br.Read(m.ib - 1);
			for (int i = 1; i < 16; ++i)
				idx1[i] = br.Read((i == a1 || i == a2) ? (m.ib - 1) : m.ib);
			if (m.ib2 > 0)
			{
				idx2[0] = br.Read(m.ib2 - 1);
				for (int i = 1; i < 16; ++i)
					idx2[i] = br.Read(m.ib2);
			}

			const u32* cIdxArr = (m.ib2 > 0 && indexSel != 0) ? idx2 : idx1;
			const u32* aIdxArr = (m.ib2 > 0 && indexSel == 0) ? idx2 : idx1;
			const int cIb = (m.ib2 > 0 && indexSel != 0) ? m.ib2 : m.ib;
			const int aIb = (m.ib2 > 0 && indexSel == 0) ? m.ib2 : m.ib;
			const u8* cWeights = (cIb == 2) ? kBC7Weights2 : (cIb == 3 ? kBC7Weights3 : kBC7Weights4);
			const u8* aWeights = (aIb == 2) ? kBC7Weights2 : (aIb == 3 ? kBC7Weights3 : kBC7Weights4);
			const u8* partRow = (m.ns == 2) ? kBC7Part2[part] : (m.ns == 3 ? kBC7Part3[part] : nullptr);
			const bool hasAlpha = (m.ab > 0);

			for (int i = 0; i < 16; ++i)
			{
				const int subset = partRow ? partRow[i] : 0;
				const u8* e0 = qEp[subset * 2 + 0];
				const u8* e1 = qEp[subset * 2 + 1];

				const u32 cw = cWeights[cIdxArr[i]];
				u8 r = BC7InterpW(e0[0], e1[0], cw);
				u8 g = BC7InterpW(e0[1], e1[1], cw);
				u8 b = BC7InterpW(e0[2], e1[2], cw);
				u8 a = hasAlpha ? BC7InterpW(e0[3], e1[3], aWeights[aIdxArr[i]]) : 255;

				if (rot == 1) std::swap(r, a);
				else if (rot == 2) std::swap(g, a);
				else if (rot == 3) std::swap(b, a);

				outRGBA[i] = PackRGBA(r, g, b, a);
			}
		}

		inline void StoreBlock4x4U32(u8* __restrict dstBase, i32 width, i32 height, i32 bx, i32 by, const u32 blockRGBA[16])
		{
			const i32 x0 = bx * 4;
			const i32 y0 = by * 4;
			if (x0 + 4 <= width && y0 + 4 <= height)
			{
				const size_t stride = static_cast<size_t>(width) * 4;
				u8* row = dstBase + (static_cast<size_t>(y0) * width + x0) * 4;
				std::memcpy(row + 0 * stride, blockRGBA + 0, 16);
				std::memcpy(row + 1 * stride, blockRGBA + 4, 16);
				std::memcpy(row + 2 * stride, blockRGBA + 8, 16);
				std::memcpy(row + 3 * stride, blockRGBA + 12, 16);
			}
			else
			{
				const i32 maxPy = std::min(4, height - y0);
				const i32 maxPx = std::min(4, width - x0);
				const size_t copyBytes = static_cast<size_t>(maxPx) * 4;
				for (int py = 0; py < maxPy; ++py)
				{
					u8* row = dstBase + (static_cast<size_t>(y0 + py) * width + x0) * 4;
					std::memcpy(row, blockRGBA + py * 4, copyBytes);
				}
			}
		}
	}

	bool DecodeBC5ToRG8(const u8* src, size_t srcSize, i32 width, i32 height, std::vector<u8>& outRG)
	{
		if (!src || width <= 0 || height <= 0) return false;
		const i32 bxCount = (width + 3) / 4;
		const i32 byCount = (height + 3) / 4;
		if (srcSize < static_cast<size_t>(bxCount) * static_cast<size_t>(byCount) * 16) return false;

		outRG.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 2);
		u8* dstBase = outRG.data();
		const size_t rowStride = static_cast<size_t>(width) * 2;
		for (i32 by = 0; by < byCount; ++by)
		{
			const i32 y0 = by * 4;
			const i32 maxPy = std::min(4, height - y0);
			for (i32 bx = 0; bx < bxCount; ++bx)
			{
				const u8* block = src + (static_cast<size_t>(by) * bxCount + bx) * 16;
				u8 rVals[16], gVals[16];
				DecodeBC4Block(block + 0, rVals);
				DecodeBC4Block(block + 8, gVals);
				const i32 x0 = bx * 4;
				const i32 maxPx = std::min(4, width - x0);
				for (int py = 0; py < maxPy; ++py)
				{
					u8* dst = dstBase + static_cast<size_t>(y0 + py) * rowStride + static_cast<size_t>(x0) * 2;
					const int rowOff = py * 4;
					for (int px = 0; px < maxPx; ++px)
					{
						dst[px * 2 + 0] = rVals[rowOff + px];
						dst[px * 2 + 1] = gVals[rowOff + px];
					}
				}
			}
		}
		return true;
	}

	bool DecodeBC4ToR8(const u8* src, size_t srcSize, i32 width, i32 height, std::vector<u8>& outR)
	{
		if (!src || width <= 0 || height <= 0) return false;
		const i32 bxCount = (width + 3) / 4;
		const i32 byCount = (height + 3) / 4;
		if (srcSize < static_cast<size_t>(bxCount) * static_cast<size_t>(byCount) * 8) return false;

		outR.resize(static_cast<size_t>(width) * static_cast<size_t>(height));
		u8* dstBase = outR.data();
		for (i32 by = 0; by < byCount; ++by)
		{
			const i32 y0 = by * 4;
			const i32 maxPy = std::min(4, height - y0);
			for (i32 bx = 0; bx < bxCount; ++bx)
			{
				const u8* block = src + (static_cast<size_t>(by) * bxCount + bx) * 8;
				u8 vals[16];
				DecodeBC4Block(block, vals);
				const i32 x0 = bx * 4;
				const i32 maxPx = std::min(4, width - x0);
				for (int py = 0; py < maxPy; ++py)
					std::memcpy(dstBase + static_cast<size_t>(y0 + py) * width + x0, vals + py * 4, static_cast<size_t>(maxPx));
			}
		}
		return true;
	}

	bool DecodeDXTToRGBA8(Graphics::TextureFormat format, const u8* src, size_t srcSize, i32 width, i32 height, std::vector<u8>& outRGBA)
	{
		using F = Graphics::TextureFormat;
		if (!src || width <= 0 || height <= 0) return false;
		const i32 bxCount = (width + 3) / 4;
		const i32 byCount = (height + 3) / 4;
		const size_t blockBytes = (format == F::DXT1 || format == F::DXT1a) ? 8 : 16;
		if (srcSize < static_cast<size_t>(bxCount) * static_cast<size_t>(byCount) * blockBytes) return false;

		outRGBA.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
		u8* dstBase = outRGBA.data();

		auto runLoop = [&](auto&& decodeBlock)
		{
			for (i32 by = 0; by < byCount; ++by)
			{
				for (i32 bx = 0; bx < bxCount; ++bx)
				{
					const u8* block = src + (static_cast<size_t>(by) * bxCount + bx) * blockBytes;
					u32 rgba[16];
					decodeBlock(block, rgba);
					StoreBlock4x4U32(dstBase, width, height, bx, by, rgba);
				}
			}
		};

		switch (format)
		{
		case F::DXT1:
			runLoop([](const u8* b, u32 out[16]) { DecodeBC1ColorBlock<false>(b, out); });
			return true;
		case F::DXT1a:
			runLoop([](const u8* b, u32 out[16]) { DecodeBC1ColorBlock<true>(b, out); });
			return true;
		case F::DXT3:
			runLoop([](const u8* b, u32 out[16])
			{
				DecodeBC1ColorBlock<false>(b + 8, out);
				for (int i = 0; i < 8; ++i)
				{
					const u32 aLo = static_cast<u32>((b[i] & 0x0Fu) * 17u) << 24;
					const u32 aHi = static_cast<u32>(((b[i] >> 4) & 0x0Fu) * 17u) << 24;
					out[i * 2 + 0] = (out[i * 2 + 0] & 0x00FFFFFFu) | aLo;
					out[i * 2 + 1] = (out[i * 2 + 1] & 0x00FFFFFFu) | aHi;
				}
			});
			return true;
		case F::DXT5:
			runLoop([](const u8* b, u32 out[16])
			{
				u8 alphas[16];
				DecodeBC4Block(b, alphas);
				DecodeBC1ColorBlock<false>(b + 8, out);
				for (int i = 0; i < 16; ++i)
					out[i] = (out[i] & 0x00FFFFFFu) | (static_cast<u32>(alphas[i]) << 24);
			});
			return true;
		default:
			return false;
		}
	}

	bool DecodeBC7ToRGBA8(const u8* src, size_t srcSize, i32 width, i32 height, std::vector<u8>& outRGBA)
	{
		if (!src || width <= 0 || height <= 0) return false;
		const i32 bxCount = (width + 3) / 4;
		const i32 byCount = (height + 3) / 4;
		if (srcSize < static_cast<size_t>(bxCount) * static_cast<size_t>(byCount) * 16) return false;

		outRGBA.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
		u8* dstBase = outRGBA.data();
		for (i32 by = 0; by < byCount; ++by)
		{
			for (i32 bx = 0; bx < bxCount; ++bx)
			{
				const u8* block = src + (static_cast<size_t>(by) * bxCount + bx) * 16;
				u32 rgba[16];
				DecodeBC7Block(block, rgba);
				StoreBlock4x4U32(dstBase, width, height, bx, by, rgba);
			}
		}
		return true;
	}

	bool DecodeRGTC2Planes(const Graphics::Tex& tex, DecodedRG8& outYA, DecodedRG8& outCbCr)
	{
		if (tex.MipMapsArray.empty() || tex.MipMapsArray[0].empty())
			return false;
		// Two layouts occur in the DIVA archives: both planes as consecutive mip levels of the
		// first surface (mip0 = Y+A, mip1 = Cb+Cr), or the chroma plane as a second surface.
		const Graphics::TexMipMap* mipYA = nullptr;
		const Graphics::TexMipMap* mipCbCr = nullptr;
		if (tex.MipMapsArray[0].size() >= 2)
		{
			mipYA = &tex.MipMapsArray[0][0];
			mipCbCr = &tex.MipMapsArray[0][1];
		}
		else if (tex.MipMapsArray.size() >= 2 && !tex.MipMapsArray[1].empty())
		{
			mipYA = &tex.MipMapsArray[0][0];
			mipCbCr = &tex.MipMapsArray[1][0];
		}
		else
		{
			return false;
		}
		if (mipYA->Format != Graphics::TextureFormat::RGTC2 || mipCbCr->Format != Graphics::TextureFormat::RGTC2)
			return false;
		if (!mipYA->Data || !mipCbCr->Data)
			return false;
		outYA.width = mipYA->Size.x;
		outYA.height = mipYA->Size.y;
		outCbCr.width = mipCbCr->Size.x;
		outCbCr.height = mipCbCr->Size.y;
		return DecodeBC5ToRG8(mipYA->Data.get(), mipYA->DataSize, outYA.width, outYA.height, outYA.rg) &&
			DecodeBC5ToRG8(mipCbCr->Data.get(), mipCbCr->DataSize, outCbCr.width, outCbCr.height, outCbCr.rg);
	}

	bool DecodeBC5ToRGBA8(const Graphics::Tex& tex, DecodedRGBA8& out)
	{
		if (tex.MipMapsArray.empty() || tex.MipMapsArray[0].empty())
			return false;
		const auto& mip0 = tex.MipMapsArray[0][0];
		if (mip0.Format != Graphics::TextureFormat::RGTC2 || !mip0.Data || mip0.Size.x <= 0 || mip0.Size.y <= 0)
			return false;

		const i32 width = mip0.Size.x;
		const i32 height = mip0.Size.y;
		const i32 bxCount = (width + 3) / 4;
		const i32 byCount = (height + 3) / 4;
		if (mip0.DataSize < static_cast<size_t>(bxCount) * static_cast<size_t>(byCount) * 16)
			return false;

		out.width = width;
		out.height = height;
		out.rgba.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
		u8* dstBase = out.rgba.data();
		const u8* src = mip0.Data.get();
		for (i32 by = 0; by < byCount; ++by)
		{
			for (i32 bx = 0; bx < bxCount; ++bx)
			{
				const u8* block = src + (static_cast<size_t>(by) * bxCount + bx) * 16;
				u8 rVals[16], gVals[16];
				DecodeBC4Block(block + 0, rVals);
				DecodeBC4Block(block + 8, gVals);
				u32 rgba[16];
				for (int i = 0; i < 16; ++i)
					rgba[i] = PackRGBA(rVals[i], gVals[i], 255, 255);
				StoreBlock4x4U32(dstBase, width, height, bx, by, rgba);
			}
		}
		return true;
	}

	bool DecodeTexToRGBA8(const Graphics::Tex& tex, DecodedRGBA8& out)
	{		using F = Graphics::TextureFormat;
		if (tex.MipMapsArray.empty() || tex.MipMapsArray[0].empty())
			return false;
		const auto& mip0 = tex.MipMapsArray[0][0];
		if (!mip0.Data || mip0.Size.x <= 0 || mip0.Size.y <= 0)
			return false;

		out.width = mip0.Size.x;
		out.height = mip0.Size.y;
		const size_t pixels = static_cast<size_t>(out.width) * static_cast<size_t>(out.height);

		switch (mip0.Format)
		{
		case F::RGBA8:
			if (mip0.DataSize < pixels * 4) return false;
			out.rgba.assign(mip0.Data.get(), mip0.Data.get() + pixels * 4);
			return true;

		case F::RGB8:
			if (mip0.DataSize < pixels * 3) return false;
			out.rgba.resize(pixels * 4);
			for (size_t i = 0; i < pixels; ++i)
			{
				out.rgba[i * 4 + 0] = mip0.Data[i * 3 + 0];
				out.rgba[i * 4 + 1] = mip0.Data[i * 3 + 1];
				out.rgba[i * 4 + 2] = mip0.Data[i * 3 + 2];
				out.rgba[i * 4 + 3] = 255;
			}
			return true;

		case F::A8:
			if (mip0.DataSize < pixels) return false;
			out.rgba.resize(pixels * 4);
			for (size_t i = 0; i < pixels; ++i)
			{
				out.rgba[i * 4 + 0] = 255;
				out.rgba[i * 4 + 1] = 255;
				out.rgba[i * 4 + 2] = 255;
				out.rgba[i * 4 + 3] = mip0.Data[i];
			}
			return true;

		case F::L8:
			if (mip0.DataSize < pixels) return false;
			out.rgba.resize(pixels * 4);
			for (size_t i = 0; i < pixels; ++i)
			{
				out.rgba[i * 4 + 0] = mip0.Data[i];
				out.rgba[i * 4 + 1] = mip0.Data[i];
				out.rgba[i * 4 + 2] = mip0.Data[i];
				out.rgba[i * 4 + 3] = 255;
			}
			return true;

		case F::L8A8:
			if (mip0.DataSize < pixels * 2) return false;
			out.rgba.resize(pixels * 4);
			for (size_t i = 0; i < pixels; ++i)
			{
				out.rgba[i * 4 + 0] = mip0.Data[i * 2 + 0];
				out.rgba[i * 4 + 1] = mip0.Data[i * 2 + 0];
				out.rgba[i * 4 + 2] = mip0.Data[i * 2 + 0];
				out.rgba[i * 4 + 3] = mip0.Data[i * 2 + 1];
			}
			return true;

		case F::DXT1:
		case F::DXT1a:
		case F::DXT3:
		case F::DXT5:
			return DecodeDXTToRGBA8(mip0.Format, mip0.Data.get(), mip0.DataSize, out.width, out.height, out.rgba);

		case F::BC7:
			return DecodeBC7ToRGBA8(mip0.Data.get(), mip0.DataSize, out.width, out.height, out.rgba);

		case F::RGTC2:
		{
			DecodedRG8 ya, cbcr;
			if (!DecodeRGTC2Planes(tex, ya, cbcr))
				return false;
			out.rgba.resize(pixels * 4);
			constexpr float kInv255 = 1.0f / 255.0f;
			constexpr float kOffset = 0.503929f;
			constexpr float kFactor = 1.003922f * kInv255;
			const float scaleX = static_cast<float>(std::max(1, cbcr.width)) / static_cast<float>(out.width);
			const float scaleY = static_cast<float>(std::max(1, cbcr.height)) / static_cast<float>(out.height);
			const i32 cw = cbcr.width;
			const i32 ch = cbcr.height;
			const u8* cbcrData = cbcr.rg.data();
			const u8* yaData = ya.rg.data();
			u8* dst = out.rgba.data();

			for (i32 y = 0; y < out.height; ++y)
			{
				const float sy = (y + 0.5f) * scaleY - 0.5f;
				const float fyFloor = std::floor(sy);
				const i32 y0 = std::clamp(static_cast<i32>(fyFloor), 0, ch - 1);
				const i32 y1 = std::min(y0 + 1, ch - 1);
				const float fy = std::clamp(sy - fyFloor, 0.0f, 1.0f);
				const u8* row0 = cbcrData + static_cast<size_t>(y0) * cw * 2;
				const u8* row1 = cbcrData + static_cast<size_t>(y1) * cw * 2;
				const u8* yaRow = yaData + static_cast<size_t>(y) * out.width * 2;
				u8* outRow = dst + static_cast<size_t>(y) * out.width * 4;

				for (i32 x = 0; x < out.width; ++x)
				{
					const float sx = (x + 0.5f) * scaleX - 0.5f;
					const float fxFloor = std::floor(sx);
					const i32 x0 = std::clamp(static_cast<i32>(fxFloor), 0, cw - 1);
					const i32 x1 = std::min(x0 + 1, cw - 1);
					const float fx = std::clamp(sx - fxFloor, 0.0f, 1.0f);

					const float cbTop = row0[x0 * 2 + 0] + (row0[x1 * 2 + 0] - row0[x0 * 2 + 0]) * fx;
					const float cbBot = row1[x0 * 2 + 0] + (row1[x1 * 2 + 0] - row1[x0 * 2 + 0]) * fx;
					const float crTop = row0[x0 * 2 + 1] + (row0[x1 * 2 + 1] - row0[x0 * 2 + 1]) * fx;
					const float crBot = row1[x0 * 2 + 1] + (row1[x1 * 2 + 1] - row1[x0 * 2 + 1]) * fx;

					const float cb = (cbTop + (cbBot - cbTop) * fy) * kFactor - kOffset;
					const float cr = (crTop + (crBot - crTop) * fy) * kFactor - kOffset;
					const float luma = yaRow[x * 2 + 0] * kInv255;

					const float r = luma + 1.5748f * cr;
					const float g = luma - 0.4681f * cr - 0.1873f * cb;
					const float b = luma + 1.8556f * cb;
					outRow[x * 4 + 0] = static_cast<u8>(std::clamp(r * 255.0f + 0.5f, 0.0f, 255.0f));
					outRow[x * 4 + 1] = static_cast<u8>(std::clamp(g * 255.0f + 0.5f, 0.0f, 255.0f));
					outRow[x * 4 + 2] = static_cast<u8>(std::clamp(b * 255.0f + 0.5f, 0.0f, 255.0f));
					outRow[x * 4 + 3] = yaRow[x * 2 + 1];
				}
			}
			return true;
		}

		default:
			return false;
		}
	}
}
