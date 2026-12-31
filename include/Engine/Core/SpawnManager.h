#pragma once

#include <iosfwd>

#include <glm/glm.hpp>

#include <cstddef>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "Engine/Core/EntityStateMachine.h"
#include "Engine/Core/ColliderDimensions.h"

class Entity;
class Scene;
class SceneManager;

struct InstanceDefinition
{
	struct SubmeshColliderSetting
	{
		bool enabled = true;
		int shape = 0;
		bool useEntityDefaultShape = true;
		std::string name;
		ColliderDimensions dimensions;
		glm::vec3 positionOffset{0.0f};
	};
	std::string name;
	std::string modelPath;
	bool triggerVolume = false;
	float triggerRadius = 90.0f;
	glm::vec3 triggerPositionOffset{0.0f};
	// Resolved against the destination scene when an instance is spawned.
	// Names are used instead of pointers because definitions outlive scenes.
	std::string attachToEntityName;
	std::vector<std::string> componentTypes;
	std::vector<std::vector<std::string>> componentRecords;
	bool blocksCollision = true;
	bool ignoreCameraCollision = false;
	bool blocksCameraView = true;
	bool showPhysicsBoundingBox = false;
	bool rigidBody = false;
	int rigidBodyPreset = 0;
	int rollingPreset = 0;
	int physicsColliderShape = 0;
	ColliderDimensions colliderDimensions;
	glm::vec3 colliderPositionOffset{0.0f};
	bool useBaseMeshCollider = false;
	std::vector<SubmeshColliderSetting> submeshColliderSettings;
	Sounds::EventMap soundEvents;
	bool hasEntityStateMachineConfiguration = false;
	std::string entityStateMachineInitialState;
	std::vector<EntityStateMachine::State> entityStateMachineStates;
	std::vector<EntityStateMachine::Transition> entityStateMachineTransitions;
};

// Runtime factory and lifetime registry for entities created from instance
// definitions. Scene owns the actual Entity objects; this system tracks the
// instances it created and provides the common construction path.
class SpawnManager final
{
public:
	bool CreateInstance(InstanceDefinition definition);
	bool DeleteInstance(const std::string& definitionName);
	Entity* SpawnInstance(Scene& scene, const std::string& definitionName,
		const glm::vec3& position, const glm::vec3& rotation,
		Entity* parent = nullptr);
	bool Despawn(Scene& scene, Entity* entity);
	void DespawnRuntimeInstances(Scene& scene);
	void AppendProjectState(std::string& contents, const std::filesystem::path& projectPath, const SceneManager& scenes);
	void LoadProjectState(const std::filesystem::path& projectPath, std::istream& file);
	void ResetForProject();
	const std::unordered_map<std::string, InstanceDefinition>& Definitions() const { return m_definitions; }
	InstanceDefinition* FindDefinition(const std::string& name);
	const InstanceDefinition* FindDefinition(const std::string& name) const;
	Entity* FindActiveInstance(const Scene& scene, const std::string& definitionName) const;
	std::size_t ActiveInstanceCount() const { return m_instances.size(); }

private:
	std::unordered_map<std::string, InstanceDefinition> m_definitions;
	std::vector<Entity*> m_instances;
};
