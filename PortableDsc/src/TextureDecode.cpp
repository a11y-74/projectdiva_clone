#include "TextureDecode.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace Comfy::PortableDsc
{
	namespace
	{
		void DecodeBC4Block(const u8* block, u8 outValues[16])
		{
			const u8 a0 = block[0];
			const u8 a1 = block[1];
			u8 palette[8];
			palette[0] = a0;
			palette[1] = a1;
			if (a0 > a1)
			{
				for (int i = 1; i <= 6; ++i)
					palette[i + 1] = static_cast<u8>(((7 - i) * a0 + i * a1 + 3) / 7);
			}
			else
			{
				for (int i = 1; i <= 4; ++i)
					palette[i + 1] = static_cast<u8>(((5 - i) * a0 + i * a1 + 2) / 5);
				palette[6] = 0;
				palette[7] = 255;
			}
			u64 bits = 0;
			for (int i = 0; i < 6; ++i)
				bits |= static_cast<u64>(block[2 + i]) << (i * 8);
			for (int i = 0; i < 16; ++i)
				outValues[i] = palette[(bits >> (i * 3)) & 0x7];
		}

		void UnpackRGB565(u16 c, u8& r, u8& g, u8& b)
		{
			const u32 r5 = (c >> 11) & 0x1F;
			const u32 g6 = (c >> 5) & 0x3F;
			const u32 b5 = c & 0x1F;
			r = static_cast<u8>((r5 << 3) | (r5 >> 2));
			g = static_cast<u8>((g6 << 2) | (g6 >> 4));
			b = static_cast<u8>((b5 << 3) | (b5 >> 2));
		}

		void DecodeBC1ColorBlock(const u8* block, bool hasPunchThroughAlpha, u8 outRGBA[16][4])
		{
			const u16 c0 = static_cast<u16>(block[0]) | (static_cast<u16>(block[1]) << 8);
			const u16 c1 = static_cast<u16>(block[2]) | (static_cast<u16>(block[3]) << 8);
			u8 palette[4][4];
			UnpackRGB565(c0, palette[0][0], palette[0][1], palette[0][2]);
			palette[0][3] = 255;
			UnpackRGB565(c1, palette[1][0], palette[1][1], palette[1][2]);
			palette[1][3] = 255;

			if (c0 > c1 || !hasPunchThroughAlpha)
			{
				for (int ch = 0; ch < 3; ++ch)
				{
					palette[2][ch] = static_cast<u8>((2 * palette[0][ch] + palette[1][ch] + 1) / 3);
					palette[3][ch] = static_cast<u8>((palette[0][ch] + 2 * palette[1][ch] + 1) / 3);
				}
				palette[2][3] = 255;
				palette[3][3] = 255;
			}
			else
			{
				for (int ch = 0; ch < 3; ++ch)
				{
					palette[2][ch] = static_cast<u8>((palette[0][ch] + palette[1][ch]) / 2);
					palette[3][ch] = 0;
				}
				palette[2][3] = 255;
				palette[3][3] = 0;
			}

			const u32 indices = static_cast<u32>(block[4]) |
				(static_cast<u32>(block[5]) << 8) |
				(static_cast<u32>(block[6]) << 16) |
				(static_cast<u32>(block[7]) << 24);
			for (int i = 0; i < 16; ++i)
			{
				const u32 idx = (indices >> (i * 2)) & 0x3;
				std::memcpy(outRGBA[i], palette[idx], 4);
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
	}

	bool DecodeBC5ToRG8(const u8* src, size_t srcSize, i32 width, i32 height, std::vector<u8>& outRG)
	{
		if (!src || width <= 0 || height <= 0) return false;
		const i32 bxCount = (width + 3) / 4;
		const i32 byCount = (height + 3) / 4;
		if (srcSize < static_cast<size_t>(bxCount) * static_cast<size_t>(byCount) * 16) return false;

		outRG.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 2, 0);
		for (i32 by = 0; by < byCount; ++by)
		{
			for (i32 bx = 0; bx < bxCount; ++bx)
			{
				const u8* block = src + (static_cast<size_t>(by) * bxCount + bx) * 16;
				u8 rVals[16], gVals[16];
				DecodeBC4Block(block + 0, rVals);
				DecodeBC4Block(block + 8, gVals);
				for (int py = 0; py < 4; ++py)
				{
					const i32 y = by * 4 + py;
					if (y >= height) continue;
					for (int px = 0; px < 4; ++px)
					{
						const i32 x = bx * 4 + px;
						if (x >= width) continue;
						const size_t dstIdx = (static_cast<size_t>(y) * width + x) * 2;
						outRG[dstIdx + 0] = rVals[py * 4 + px];
						outRG[dstIdx + 1] = gVals[py * 4 + px];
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

		outR.assign(static_cast<size_t>(width) * static_cast<size_t>(height), 0);
		for (i32 by = 0; by < byCount; ++by)
		{
			for (i32 bx = 0; bx < bxCount; ++bx)
			{
				const u8* block = src + (static_cast<size_t>(by) * bxCount + bx) * 8;
				u8 vals[16];
				DecodeBC4Block(block, vals);
				for (int py = 0; py < 4; ++py)
				{
					const i32 y = by * 4 + py;
					if (y >= height) continue;
					for (int px = 0; px < 4; ++px)
					{
						const i32 x = bx * 4 + px;
						if (x >= width) continue;
						outR[static_cast<size_t>(y) * width + x] = vals[py * 4 + px];
					}
				}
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

		outRGBA.assign(static_cast<size_t>(width) * static_cast<size_t>(height) * 4, 0);
		for (i32 by = 0; by < byCount; ++by)
		{
			for (i32 bx = 0; bx < bxCount; ++bx)
			{
				const u8* block = src + (static_cast<size_t>(by) * bxCount + bx) * blockBytes;
				u8 rgba[16][4];
				if (format == F::DXT1 || format == F::DXT1a)
				{
					DecodeBC1ColorBlock(block, format == F::DXT1a, rgba);
				}
				else if (format == F::DXT3)
				{
					DecodeBC1ColorBlock(block + 8, false, rgba);
					for (int i = 0; i < 8; ++i)
					{
						const u8 aLo = (block[i] & 0x0F) * 17;
						const u8 aHi = ((block[i] >> 4) & 0x0F) * 17;
						rgba[i * 2 + 0][3] = aLo;
						rgba[i * 2 + 1][3] = aHi;
					}
				}
				else if (format == F::DXT5)
				{
					u8 alphas[16];
					DecodeBC4Block(block, alphas);
					DecodeBC1ColorBlock(block + 8, false, rgba);
					for (int i = 0; i < 16; ++i)
						rgba[i][3] = alphas[i];
				}
				else
				{
					return false;
				}

				for (int py = 0; py < 4; ++py)
				{
					const i32 y = by * 4 + py;
					if (y >= height) continue;
					for (int px = 0; px < 4; ++px)
					{
						const i32 x = bx * 4 + px;
						if (x >= width) continue;
						const size_t dstIdx = (static_cast<size_t>(y) * width + x) * 4;
						std::memcpy(&outRGBA[dstIdx], rgba[py * 4 + px], 4);
					}
				}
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

		std::vector<u8> rg;
		if (!DecodeBC5ToRG8(mip0.Data.get(), mip0.DataSize, mip0.Size.x, mip0.Size.y, rg))
			return false;

		out.width = mip0.Size.x;
		out.height = mip0.Size.y;
		const size_t pixels = static_cast<size_t>(out.width) * static_cast<size_t>(out.height);
		out.rgba.resize(pixels * 4);
		for (size_t k = 0; k < pixels; ++k)
		{
			out.rgba[k * 4 + 0] = rg[k * 2 + 0];
			out.rgba[k * 4 + 1] = rg[k * 2 + 1];
			out.rgba[k * 4 + 2] = 255;
			out.rgba[k * 4 + 3] = 255;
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

		case F::RGTC2:
		{
			DecodedRG8 ya, cbcr;
			if (!DecodeRGTC2Planes(tex, ya, cbcr))
				return false;
			out.rgba.resize(pixels * 4);
			constexpr float kOffset = 0.503929f;
			constexpr float kFactor = 1.003922f;
			for (i32 y = 0; y < out.height; ++y)
			{
				const float v = (y + 0.5f) / static_cast<float>(out.height);
				for (i32 x = 0; x < out.width; ++x)
				{
					const float u = (x + 0.5f) / static_cast<float>(out.width);
					const size_t idx = static_cast<size_t>(y) * out.width + x;
					const float luma = ya.rg[idx * 2 + 0] / 255.0f;
					const float alpha = ya.rg[idx * 2 + 1] / 255.0f;
					const float cb = SampleBilinearChannel(cbcr.rg.data(), cbcr.width, cbcr.height, u, v, 0) * kFactor - kOffset;
					const float cr = SampleBilinearChannel(cbcr.rg.data(), cbcr.width, cbcr.height, u, v, 1) * kFactor - kOffset;
					const float r = luma + 1.5748f * cr;
					const float g = luma - 0.4681f * cr - 0.1873f * cb;
					const float b = luma + 1.8556f * cb;
					out.rgba[idx * 4 + 0] = static_cast<u8>(std::clamp(r * 255.0f + 0.5f, 0.0f, 255.0f));
					out.rgba[idx * 4 + 1] = static_cast<u8>(std::clamp(g * 255.0f + 0.5f, 0.0f, 255.0f));
					out.rgba[idx * 4 + 2] = static_cast<u8>(std::clamp(b * 255.0f + 0.5f, 0.0f, 255.0f));
					out.rgba[idx * 4 + 3] = static_cast<u8>(std::clamp(alpha * 255.0f + 0.5f, 0.0f, 255.0f));
				}
			}
			return true;
		}

		default:
			return false;
		}
	}
}
