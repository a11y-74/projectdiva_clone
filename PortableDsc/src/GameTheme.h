#pragma once
#include "Editor/Chart/RenderWindow/TargetRenderHelper.h"

namespace Comfy::Studio::Editor
{
	enum class GameTheme : u8
	{
		PS4FutureTone,
		PS4FutureSound,
		PS4ColorfulTone,
		Count
	};

	bool WaitTargetRenderHelperLoaded(TargetRenderHelper& helper, Render::Renderer2D& renderer);
}
