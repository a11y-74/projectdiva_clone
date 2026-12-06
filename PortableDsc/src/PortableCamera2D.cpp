#include "Render/Core/Camera.h"

namespace Comfy::Render
{
	void Camera2D::UpdateMatrices()
	{
		constexpr float projectionLeft = 0.0f;
		constexpr float projectionTop = 0.0f;
		view = glm::translate(mat4(1.0f), vec3(-Position.x, -Position.y, 0.0f)) * glm::scale(mat4(1.0f), vec3(Zoom, Zoom, 1.0f));
		projection = glm::ortho(projectionLeft, ProjectionSize.x, ProjectionSize.y, projectionTop, NearPlane, FarPlane);
		viewProjection = projection * view;
	}

	const mat4& Camera2D::GetView() const { return view; }
	const mat4& Camera2D::GetProjection() const { return projection; }
	const mat4& Camera2D::GetViewProjection() const { return viewProjection; }

	vec2 Camera2D::GetProjectionCenter() const { return ProjectionSize * 0.5f; }

	std::pair<vec2, vec2> Camera2D::GetFullScreenCoveringQuad() const
	{
		return std::make_pair(Position / Zoom, ProjectionSize / Zoom);
	}

	vec2 Camera2D::ScreenToWorldSpace(const vec2& screenSpace) const
	{
		return Camera2D::ScreenToWorldSpace(view, screenSpace);
	}

	vec2 Camera2D::WorldToScreenSpace(const vec2& worldSpace) const
	{
		return Camera2D::WorldToScreenSpace(view, worldSpace);
	}

	void Camera2D::CenterAndZoomToFit(vec2 targetSize)
	{
		const float targetAspectRatio = (targetSize.x / targetSize.y);
		const float projectionAspectRatio = (ProjectionSize.x / ProjectionSize.y);
		if (targetAspectRatio < projectionAspectRatio)
		{
			Zoom = (ProjectionSize.y / targetSize.y);
			Position = vec2((targetSize.x * Zoom - ProjectionSize.x) / 2.0f, 0.0f);
		}
		else
		{
			Zoom = (ProjectionSize.x / targetSize.x);
			Position = vec2(0.0f, (targetSize.y * Zoom - ProjectionSize.y) / 2.0f);
		}
	}

	vec2 Camera2D::ScreenToWorldSpace(const mat4& matrix, const vec2& screenSpace)
	{
		const vec4 v = glm::inverse(matrix) * vec4(screenSpace, 0.0f, 1.0f);
		return vec2(v.x, v.y);
	}

	vec2 Camera2D::WorldToScreenSpace(const mat4& matrix, const vec2& worldSpace)
	{
		const vec4 v = matrix * vec4(worldSpace, 0.0f, 1.0f);
		return vec2(v.x, v.y);
	}
}
