#pragma once

#include <glm/vec3.hpp>
#include <cmath>

struct ColliderDimensions
{
	// World units. Zero falls back to the model's defaults or to mesh bounds.
	glm::vec3 boxSize{0.0f};
	float sphereRadius = 0.0f;
	float capsuleRadius = 0.0f;
	float capsuleHeight = 0.0f;

	bool operator==(const ColliderDimensions&) const = default;

	ColliderDimensions Sanitized() const
	{
		const auto dimension = [](float value) { return std::isfinite(value) && value > 0.0f ? value : 0.0f; };
		return {{dimension(boxSize.x), dimension(boxSize.y), dimension(boxSize.z)},
			dimension(sphereRadius), dimension(capsuleRadius), dimension(capsuleHeight)};
	}

	ColliderDimensions WithFallback(const ColliderDimensions& defaults) const
	{
		return {{
			boxSize.x > 0.0f ? boxSize.x : defaults.boxSize.x,
			boxSize.y > 0.0f ? boxSize.y : defaults.boxSize.y,
			boxSize.z > 0.0f ? boxSize.z : defaults.boxSize.z},
			sphereRadius > 0.0f ? sphereRadius : defaults.sphereRadius,
			capsuleRadius > 0.0f ? capsuleRadius : defaults.capsuleRadius,
			capsuleHeight > 0.0f ? capsuleHeight : defaults.capsuleHeight};
	}
};
