#pragma once
#include <glm/glm.hpp>
#include "Engine/Core/Mesh.h"
#include "Engine/Core/ShaderProgram.h"
#include "Engine/Core/ParticleSystem.h"

struct RenderCommand {
	Mesh* mesh;
	const ShaderProgram* shader;
	glm::mat4 modelMatrix;
	bool isSkinned;
	unsigned int entityId = 0;
	glm::vec3 worldBoundsMin{ 0.0f };
	glm::vec3 worldBoundsMax{ 0.0f };
	bool hasWorldBounds = false;
	// -1 draws every imported submesh; otherwise only this buffer is submitted.
	int subMeshIndex = -1;
	const Skeleton* skinningPose = nullptr;
};

struct ParticleRenderCommand
{
	const std::vector<ParticleInstance>* particles = nullptr;
	glm::mat4 modelMatrix{1.0f};
	glm::vec3 worldBoundsMin{0.0f};
	glm::vec3 worldBoundsMax{0.0f};
	bool hasWorldBounds = false;
	ParticleBlendMode blendMode = ParticleBlendMode::Additive;
	ParticleVisualShape visualShape = ParticleVisualShape::SoftCircle;
	float splashBrightness = 1.0f;
	float splashOpacity = 1.0f;
};


