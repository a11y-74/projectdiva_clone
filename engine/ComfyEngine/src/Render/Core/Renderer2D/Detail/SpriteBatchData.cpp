#include "SpriteBatchData.h"

namespace Comfy::Render::Detail
{
	namespace
	{
		constexpr void RotateVec2(vec2& point, float sin, float cos)
		{
			point = vec2(point.x * cos - point.y * sin, point.x * sin + point.y * cos);
		}
	}

	void SpriteQuadVertices::SetTextureIndices(u32 textureIndex)
	{
		TopLeft.TextureIndex = textureIndex;
		TopRight.TextureIndex = textureIndex;
		BottomLeft.TextureIndex = textureIndex;
		BottomRight.TextureIndex = textureIndex;
	}

	void SpriteQuadVertices::SetValues(vec2 position, const vec4& sourceRegion, vec2 size, vec2 origin, float rotation, vec2 scale, const vec4 colors[4], bool setTexCoords, bool flipTexY)
	{
		SetPositions(position, vec2(sourceRegion.z, sourceRegion.w) * scale, origin * scale, rotation);

		if (setTexCoords)
		{
			const vec2 topLeft = vec2(sourceRegion.x / size.x, sourceRegion.y / size.y);
			const vec2 bottomRight = vec2((sourceRegion.x + sourceRegion.z) / size.x, (sourceRegion.y + sourceRegion.w) / size.y);
			SetTexCoords(topLeft, bottomRight, flipTexY);
		}
		else
		{
			// TODO: Avoid this by binding texture samplers ~~for each texture~~ and render the WhiteTexture using D3D11_TEXTURE_ADDRESS_WRAP
			//		 because different texture addresses are so rare it might be better to handle them the same way as BlendMode (what about masks(?))
			//		 but then the white texture still requires null tex coords
			SetCenterTexCoords();
		}

		SetColorArray(colors);
	}

	void SpriteQuadVertices::SetPositionsNoRotation(vec2 position, vec2 size)
	{
		TopLeft.Position.x = position.x;
		TopLeft.Position.y = position.y;

		TopRight.Position.x = position.x + size.x;
		TopRight.Position.y = position.y;

		BottomLeft.Position.x = position.x;
		BottomLeft.Position.y = position.y + size.y;

		BottomRight.Position.x = position.x + size.x;
		BottomRight.Position.y = position.y + size.y;
	}

	void SpriteQuadVertices::SetPositions(vec2 position, vec2 size, vec2 origin, float rotation)
	{
		if (rotation == 0.0f)
		{
			SetPositionsNoRotation(position + origin, size);
		}
		else
		{
			const float radians = glm::radians(rotation);
			const float sin = glm::sin(radians);
			const float cos = glm::cos(radians);

			TopLeft.Position.x = position.x + origin.x * cos - origin.y * sin;
			TopLeft.Position.y = position.y + origin.x * sin + origin.y * cos;

			TopRight.Position.x = position.x + (origin.x + size.x) * cos - origin.y * sin;
			TopRight.Position.y = position.y + (origin.x + size.x) * sin + origin.y * cos;

			BottomLeft.Position.x = position.x + origin.x * cos - (origin.y + size.y) * sin;
			BottomLeft.Position.y = position.y + origin.x * sin + (origin.y + size.y) * cos;

			BottomRight.Position.x = position.x + (origin.x + size.x) * cos - (origin.y + size.y) * sin;
			BottomRight.Position.y = position.y + (origin.x + size.x) * sin + (origin.y + size.y) * cos;
		}
	}

	void SpriteQuadVertices::SetTexCoords(vec2 topLeft, vec2 bottomRight, bool flipY)
	{
		if (flipY)
			std::swap(topLeft.y, bottomRight.y);

		TopLeft.TextureCoordinates.x = topLeft.x;
		TopLeft.TextureCoordinates.y = topLeft.y;

		TopRight.TextureCoordinates.x = bottomRight.x;
		TopRight.TextureCoordinates.y = topLeft.y;

		BottomLeft.TextureCoordinates.x = topLeft.x;
		BottomLeft.TextureCoordinates.y = bottomRight.y;

		BottomRight.TextureCoordinates.x = bottomRight.x;
		BottomRight.TextureCoordinates.y = bottomRight.y;
	}

	void SpriteQuadVertices::SetCenterTexCoords()
	{
		constexpr vec2 center = { 0.5f, 0.5f };

		TopLeft.TextureCoordinates = center;
		TopRight.TextureCoordinates = center;
		BottomLeft.TextureCoordinates = center;
		BottomRight.TextureCoordinates = center;
	}

	void SpriteQuadVertices::SetTexMaskCoords(
		TexSamplerView texView, vec2 position, vec2 scale, vec2 origin, float rotation,
		vec2 maskPosition, vec2 maskScale, vec2 maskOrigin, float maskRotation, const vec4& maskSourceRegion)
	{
		(void)maskPosition;
		(void)maskScale;
		(void)maskOrigin;
		(void)maskRotation;
		(void)maskSourceRegion;

		// Map each already-transformed world-space mask quad vertex inversely into the masked sprite's texture UV space.
		// This handles arbitrary maskRotation, sprite rotation, non-uniform scale, and offset pivots (e.g. arrow HOLD labels).
		const vec2 texSize = texView ? vec2(texView.Texture->GetSize()) : vec2(1.0f);
		const vec2 invScale(
			(glm::abs(scale.x) > 1e-6f) ? (1.0f / scale.x) : 0.0f,
			(glm::abs(scale.y) > 1e-6f) ? (1.0f / scale.y) : 0.0f);
		const float invRad = glm::radians(-rotation);
		const float sinR = (rotation != 0.0f) ? glm::sin(invRad) : 0.0f;
		const float cosR = (rotation != 0.0f) ? glm::cos(invRad) : 1.0f;

		auto computeMaskUV = [&](const vec2& worldPos) -> vec2
		{
			vec2 local = worldPos - position;
			if (rotation != 0.0f)
				RotateVec2(local, sinR, cosR);
			local *= invScale;
			local += origin;
			return local / texSize;
		};

		TopLeft.TextureMaskCoordinates = computeMaskUV(TopLeft.Position);
		TopRight.TextureMaskCoordinates = computeMaskUV(TopRight.Position);
		BottomLeft.TextureMaskCoordinates = computeMaskUV(BottomLeft.Position);
		BottomRight.TextureMaskCoordinates = computeMaskUV(BottomRight.Position);
	}

	void SpriteQuadVertices::SetColors(const vec4& color)
	{
		const u32 packedColor = ColorVec4ToU32(color);
		TopLeft.Color = packedColor;
		TopRight.Color = packedColor;
		BottomLeft.Color = packedColor;
		BottomRight.Color = packedColor;
	}

	void SpriteQuadVertices::SetColorArray(const vec4 colors[4])
	{
		TopLeft.Color = ColorVec4ToU32(colors[0]);
		TopRight.Color = ColorVec4ToU32(colors[1]);
		BottomLeft.Color = ColorVec4ToU32(colors[2]);
		BottomRight.Color = ColorVec4ToU32(colors[3]);
	}
}
