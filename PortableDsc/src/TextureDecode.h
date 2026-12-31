#pragma once
#include "Graphics/TexSet.h"
#include <vector>

namespace Comfy::PortableDsc
{
	struct DecodedRG8
	{
		i32 width = 0;
		i32 height = 0;
		std::vector<u8> rg; // 2 bytes per pixel (R, G)
	};

	struct DecodedRGBA8
	{
		i32 width = 0;
		i32 height = 0;
		std::vector<u8> rgba; // 4 bytes per pixel (R, G, B, A)
	};

	// Decodes a BC5 (RGTC2) mipmap into 2-channel RG8 (width * height * 2 bytes).
	bool DecodeBC5ToRG8(const u8* src, size_t srcSize, i32 width, i32 height, std::vector<u8>& outRG);

	// Decodes a single-plane BC5 (RGTC2) texture into RGBA8 (R, G, 255, 255).
	// Used for RGTC2 surfaces that are plain two-channel artwork instead of a Y + CbCr pair.
	bool DecodeBC5ToRGBA8(const Graphics::Tex& tex, DecodedRGBA8& out);

	// Decodes a BC4 (RGTC1) mipmap into 1-channel R8 (width * height bytes).
	bool DecodeBC4ToR8(const u8* src, size_t srcSize, i32 width, i32 height, std::vector<u8>& outR);

	// Decodes DXT1/DXT1a/DXT3/DXT5 into RGBA8.
	bool DecodeDXTToRGBA8(Graphics::TextureFormat format, const u8* src, size_t srcSize, i32 width, i32 height, std::vector<u8>& outRGBA);

	// Decodes BC7 (BPTC UNORM, TXP format 15) into RGBA8.
	bool DecodeBC7ToRGBA8(const u8* src, size_t srcSize, i32 width, i32 height, std::vector<u8>& outRGBA);

	// Decodes any supported Comfy::Graphics::Tex mipmap 0 (+ mipmap 1 for RGTC2) into RGBA8.
	// Note: row 0 in output corresponds to row 0 of mipMap.Data (bottom-up TXP layout, matching D3D11Texture upload).
	bool DecodeTexToRGBA8(const Graphics::Tex& tex, DecodedRGBA8& out);

	// Decodes RGTC2 mip 0 (Y,A) and mip 1 (Cb,Cr) into RG8 planes for exact GPU shader YCbCr sampling.
	bool DecodeRGTC2Planes(const Graphics::Tex& tex, DecodedRG8& outYA, DecodedRG8& outCbCr);
}
