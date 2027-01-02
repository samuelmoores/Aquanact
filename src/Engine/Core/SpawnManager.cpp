#include "Engine/Core/SpawnManager.h"

#include "Engine/Core/BootLog.h"
#include "Engine/Core/ComponentState.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/ComponentFactory.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/ProjectStateSerializer.h"
#include "Engine/Core/ProjectStateFormat.h"
#include "Engine/Core/PhysicsWorld.h"
#include "Engine/Core/TriggerSphere.h"

#include <algorithm>
#include <cctype>
#include <istream>
#include <memory>
#include <stdexcept>
#include <unordered_set>

namespace
{
	std::string PortableModelPath(std::string path)
	{
		std::replace(path.begin(), path.end(), '\\', '/');
		std::transform(path.begin(), path.end(), path.begin(),
			[](unsigned char character) { return static_cast<char>(std::tolower(character)); });
		const std::size_t assetsPosition = path.find("assets/");
		return assetsPosition == std::string::npos
			? path : path.substr(assetsPosition + std::string("assets/").size());
	}

	void AppendOperand(std::string& contents, const EntityStateMachine::Operand& operand)
	{
		contents += ";" + std::to_string(static_cast<int>(operand.type)) + ";" + std::to_string(operand.SerializedValue());
		contents += ";" + ProjectStateSerializer::EscapeField(operand.componentName);
		contents += ";" + ProjectStateSerializer::EscapeField(operand.memberName);
	}

	void AppendCondition(std::string& contents, const EntityStateMachine::Condition& condition)
	{
		AppendOperand(contents, condition.left);
		contents += ";" + std::to_string(static_cast<int>(condition.comparator));
		AppendOperand(contents, condition.right);
	}

	bool ReadOperand(const std::vector<std::string>& fields, std::size_t& index, EntityStateMachine::Operand& operand)
	{
		if (index + 3 >= fields.size()) return false;
		operand.type = static_cast<EntityStateMachine::OperandType>(std::stoi(fields[index++]));
		operand.SetSerializedValue(std::stof(fields[index++]));
		operand.componentName = ProjectStateSerializer::UnescapeField(fields[index++]);
		operand.memberName = ProjectStateSerializer::UnescapeField(fields[index++]);
		return true;
	}

	bool ReadCondition(const std::vector<std::string>& fields, std::size_t& index, EntityStateMachine::Condition& condition)
	{
		if (!ReadOperand(fields, index, condition.left) || index >= fields.size()) return false;
		condition.comparator = static_cast<EntityStateMachine::Comparator>(std::stoi(fields[index++]));
		return ReadOperand(fields, index, condition.right);
	}

	void RecoverDefinitionFromEntity(InstanceDefinition& definition, Entity& entity)
	{
	definition.name = entity.Name();
	definition.modelPath = entity.SourcePath();
	definition.triggerVolume = entity.SourcePath().empty();
	definition.blocksCollision = entity.BlocksCollision();
	definition.ignoreCameraCollision = entity.IgnoreCameraCollision();
	definition.blocksCameraView = entity.BlocksCameraView();
	definition.showPhysicsBoundingBox = entity.ShowPhysicsBoundingBox();
	definition.rigidBody = entity.IsRigidBody();
	definition.rigidBodyPreset = static_cast<int>(entity.GetRigidBodyPreset());
	definition.rollingPreset = static_cast<int>(entity.GetRollingPreset());
	definition.physicsColliderShape = static_cast<int>(entity.GetPhysicsColliderShape());
	definition.useBaseMeshCollider = entity.UseBaseMeshCollider();
	definition.colliderDimensions = entity.DefaultColliderDimensions();
	definition.colliderPositionOffset = entity.ColliderPositionOffset();
	definition.submeshColliderSettings.clear();
	for (std::size_t index = 0; index < entity.GetSubmeshColliderSettings().size(); ++index)
	{
		const SubmeshColliderSettings& setting = entity.GetSubmeshColliderSettings()[index];
		const std::string name = entity.GetMesh() ? entity.GetMesh()->SubMeshName(static_cast<int>(index)) : std::string{};
		definition.submeshColliderSettings.push_back({
			setting.enabled, static_cast<int>(setting.shape), setting.useEntityDefaultShape, name,
			setting.dimensions, setting.positionOffset });
	}
	if (entity.Parent())
		definition.attachToEntityName = entity.Parent()->Name();
		definition.componentRecords = entity.unresolvedComponents;
		for (const Component* component : entity.Components())
		{
			if (!component) continue;
			definition.componentTypes.push_back(component->Name());
			auto record = ComponentState::Capture(*component);
			if (!record.empty() && std::none_of(definition.componentRecords.begin(), definition.componentRecords.end(),
				[&](const auto& pending) { return pending.front() == record.front(); }))
				definition.componentRecords.push_back(std::move(record));
			if (const auto* trigger = dynamic_cast<const TriggerSphere*>(component))
			{
				definition.triggerRadius = trigger->Radius();
				definition.triggerPositionOffset = trigger->PositionOffset();
			}
			if (const auto* sounds = dynamic_cast<const Sounds*>(component))
				definition.soundEvents = sounds->Events();
			if (const auto* machine = dynamic_cast<const EntityStateMachine*>(component))
			{
				definition.hasEntityStateMachineConfiguration = true;
				definition.entityStateMachineInitialState = machine->InitialState();
				definition.entityStateMachineStates = machine->States();
				definition.entityStateMachineTransitions = machine->Transitions();
			}
		}
	}
}

bool SpawnManager::CreateInstance(InstanceDefinition definition)
{
	if (definition.name.empty() || (definition.modelPath.empty() && !definition.triggerVolume)) return false;
	m_definitions[definition.name] = std::move(definition);
	return true;
}

InstanceDefinition* SpawnManager::FindDefinition(const std::string& name)
{
	const auto found = m_definitions.find(name);
	return found == m_definitions.end() ? nullptr : &found->second;
}

const InstanceDefinition* SpawnManager::FindDefinition(const std::string& name) const
{
	const auto found = m_definitions.find(name);
	return found == m_definitions.end() ? nullptr : &found->second;
}

Entity* SpawnManager::FindActiveInstance(const Scene& scene, const std::string& definitionName) const
{
	if (definitionName.empty()) return nullptr;
	for (Entity* entity : m_instances)
	{
		if (!entity || entity->Name() != definitionName)
			continue;
		for (const auto& object : scene.Objects())
			if (object.get() == entity)
				return entity;
	}

	// A scene can contain an instance loaded from project data before the
	// runtime registry has seen it, or a restored replacement may have been
	// created by another scene path. The name is the serialized instance
	// identity, so accept a live scene object when it matches a known
	// definition as well.
	const InstanceDefinition* definition = FindDefinition(definitionName);
	if (!definition) return nullptr;
	for (const auto& object : scene.Objects())
		if (object && (object->Name() == definitionName
			|| PortableModelPath(object->SourcePath()) == PortableModelPath(definition->modelPath)))
			return object.get();
	return nullptr;
}

bool SpawnManager::DeleteInstance(const std::string& definitionName)
{
	return m_definitions.erase(definitionName) != 0;
}

void SpawnManager::ResetForProject()
{
	m_definitions.clear();
	m_instances.clear();
}

void SpawnManager::AppendProjectState(std::string& contents, const std::filesystem::path& projectPath, const SceneManager& scenes)
{
	std::unordered_set<Entity*> liveEntities;
	for (const auto& scene : scenes.Levels())
	{
		if (!scene) continue;
		for (const auto& entity : scene->Objects())
			if (entity) liveEntities.insert(entity.get());
	}
	m_instances.erase(std::remove_if(m_instances.begin(), m_instances.end(),
		[&liveEntities](Entity* entity)
		{
			return !entity || !liveEntities.contains(entity);
		}), m_instances.end());

	for (Entity* entity : m_instances)
	{
		if (!entity || m_definitions.find(entity->Name()) != m_definitions.end()) continue;
		InstanceDefinition recovered;
		RecoverDefinitionFromEntity(recovered, *entity);
		if (!recovered.name.empty() && (!recovered.modelPath.empty() || recovered.triggerVolume))
			m_definitions[recovered.name] = std::move(recovered);
	}
	for (const auto& entry : m_definitions)
	{
		const InstanceDefinition& definition = entry.second;
	contents += "instance;" + ProjectStateSerializer::EscapeField(definition.name);
		contents += ";" + ProjectStateSerializer::EscapeField(definition.modelPath.empty() ? std::string{}
			: ProjectStateSerializer::MakePortableSourcePath(projectPath, definition.modelPath).string());
		contents += ";attach;" + ProjectStateSerializer::EscapeField(definition.attachToEntityName);
		contents += ";" + std::to_string(definition.componentTypes.size());
		for (const std::string& type : definition.componentTypes)
			contents += ";" + ProjectStateSerializer::EscapeField(type);
		contents += ";" + std::to_string(definition.hasEntityStateMachineConfiguration ? 1 : 0);
		contents += ";" + ProjectStateSerializer::EscapeField(definition.entityStateMachineInitialState);
		contents += ";" + std::to_string(definition.entityStateMachineStates.size());
		for (const auto& state : definition.entityStateMachineStates)
		{
			contents += ";" + ProjectStateSerializer::EscapeField(state.name);
			contents += ";" + ProjectStateSerializer::EscapeField(
				ProjectStateSerializer::MakePortableSourcePath(projectPath, state.animationName).string());
			contents += ";" + std::to_string(state.blocksMovement ? 1 : 0);
			contents += ";" + std::to_string(state.blocksInput ? 1 : 0);
			contents += ";sequence2;" + std::to_string(state.useAnimationSequence ? state.animationSequence.size() : 0);
			if (state.useAnimationSequence)
				for (const std::string& animation : state.animationSequence)
					contents += ";" + ProjectStateSerializer::MakePortableSourcePath(projectPath, animation).string();
			contents += ";waitforcompletion;" + std::to_string(state.waitForCompletion ? 1 : 0);
			contents += ";loop;" + std::to_string(state.loop ? 1 : 0);
			contents += ";transform2;" + std::to_string(state.useTransformAnimation ? 1 : 0);
			for (const glm::vec3& value : { state.transformStartPosition, state.transformEndPosition, state.transformStartRotation, state.transformEndRotation, state.transformStartScale, state.transformEndScale })
				contents += ";" + std::to_string(value.x) + ";" + std::to_string(value.y) + ";" + std::to_string(value.z);
		contents += ";" + std::to_string(state.transformDuration);
		contents += ";transformclip;" + ProjectStateSerializer::EscapeField(
			ProjectStateSerializer::MakePortableSourcePath(projectPath, state.transformAnimationName).string());
			contents += ";partition1;" + std::to_string(state.useAnimationPartition ? 1 : 0)
				+ ";" + ProjectStateSerializer::EscapeField(state.partitionBoneName)
				+ ";" + std::to_string(state.partitionBelow ? 1 : 0);
			contents += ";statevolume;" + std::to_string(state.soundVolume);
			if (state.startTransformAtEnd)
				contents += ";starttransformatend";
			contents += ";0"; // Legacy per-state sound count.
			contents += ";category1;" + ProjectStateSerializer::EscapeField(state.category)
				+ ";" + std::to_string(state.categoryOrder);
		}
		contents += ";" + std::to_string(definition.entityStateMachineTransitions.size());
		for (const auto& transition : definition.entityStateMachineTransitions)
		{
			contents += ";" + ProjectStateSerializer::EscapeField(transition.from);
			contents += ";" + ProjectStateSerializer::EscapeField(transition.to);
			contents += ";" + std::to_string(transition.blendSeconds);
		contents += ";0";
			const auto& conditions = transition.conditions.empty()
				? std::vector<EntityStateMachine::Condition>{ transition.condition } : transition.conditions;
			contents += ";" + std::to_string(conditions.size());
			for (const auto& condition : conditions) AppendCondition(contents, condition);
		}
		contents += ";physics;" + std::to_string(definition.blocksCollision ? 1 : 0);
		contents += ";" + std::to_string(definition.ignoreCameraCollision ? 1 : 0);
		contents += ";" + std::to_string(definition.blocksCameraView ? 1 : 0);
		contents += ";" + std::to_string(definition.showPhysicsBoundingBox ? 1 : 0);
		contents += ";" + std::to_string(definition.physicsColliderShape);
		contents += ";" + std::to_string(definition.rigidBody ? 1 : 0);
		contents += ";rigidbodypreset;" + std::to_string(definition.rigidBodyPreset);
		contents += ";rollingpreset;" + std::to_string(definition.rollingPreset);
		if (definition.triggerVolume)
		{
			contents += ";volume;sphere;" + std::to_string(definition.triggerRadius);
			contents += ";offset;" + std::to_string(definition.triggerPositionOffset.x);
			contents += ";" + std::to_string(definition.triggerPositionOffset.y);
			contents += ";" + std::to_string(definition.triggerPositionOffset.z);
		}
		if (std::find(definition.componentTypes.begin(), definition.componentTypes.end(), "TriggerSphere")
			!= definition.componentTypes.end())
		{
			contents += ";triggerconfig;" + std::to_string(definition.triggerRadius);
			contents += ";" + std::to_string(definition.triggerPositionOffset.x);
			contents += ";" + std::to_string(definition.triggerPositionOffset.y);
			contents += ";" + std::to_string(definition.triggerPositionOffset.z);
		}
		const auto& submeshes = definition.submeshColliderSettings;
		const bool saveOffsets = std::any_of(submeshes.begin(), submeshes.end(),
			[](const auto& setting) { return setting.positionOffset != glm::vec3(0.0f); });
		const bool saveDimensions = saveOffsets || std::any_of(submeshes.begin(), submeshes.end(),
			[](const auto& setting) { return setting.dimensions != ColliderDimensions{}; });
		contents += (saveOffsets ? ";submeshcolliders3;" : saveDimensions ? ";submeshcolliders2;" : ";submeshcolliders;")
			+ std::to_string(submeshes.size());
		for (const auto& setting : definition.submeshColliderSettings)
		{
			contents += ";" + std::to_string(setting.enabled ? 1 : 0) + ";" + std::to_string(setting.shape)
				+ ";" + std::to_string(setting.useEntityDefaultShape ? 1 : 0)
				+ ";" + ProjectStateSerializer::EscapeField(setting.name);
			if (saveDimensions)
				ProjectStateFormat::AppendColliderDimensions(contents, setting.dimensions);
			if (saveOffsets)
				ProjectStateFormat::AppendColliderOffset(contents, setting.positionOffset);
		}
		contents += ";basecollider;" + std::to_string(definition.useBaseMeshCollider ? 1 : 0);
		contents += ";capsuleradius;" + std::to_string(definition.colliderDimensions.capsuleRadius);
		contents += ";sphereradius;" + std::to_string(definition.colliderDimensions.sphereRadius);
		if (definition.colliderDimensions != ColliderDimensions{})
		{
			contents += ";colliderdimensions";
			ProjectStateFormat::AppendColliderDimensions(contents, definition.colliderDimensions);
		}
		if (definition.colliderPositionOffset != glm::vec3(0.0f))
		{
			contents += ";collideroffset";
			ProjectStateFormat::AppendColliderOffset(contents, definition.colliderPositionOffset);
		}
		contents += ";separatemedia;" + std::to_string(definition.soundEvents.size());
		for (const auto& [state, events] : definition.soundEvents)
		{
			contents += ";" + ProjectStateSerializer::EscapeField(state) + ";" + std::to_string(events.size());
			for (const auto& event : events)
			{
				contents += ";" + ProjectStateSerializer::EscapeField(event.soundName)
					+ ";" + std::to_string(event.frame) + ";" + std::to_string(event.volume)
					+ ";" + std::to_string(event.randomSample ? 1 : 0);
			}
		}
		contents += ";componentrecords;" + std::to_string(definition.componentRecords.size());
		for (const auto& record : definition.componentRecords)
		{
			contents += ";" + std::to_string(record.size());
			ComponentState::Append(contents, record);
		}
		contents += "\n";
	}
}

void SpawnManager::LoadProjectState(const std::filesystem::path& projectPath, std::istream& file)
{
	std::string line;
	while (std::getline(file, line))
	{
		BootLog::PumpDisplay();
		const std::vector<std::string> fields = ProjectStateSerializer::SplitFields(line);
		if (fields.empty() || fields[0] != "instance") continue;
		try
		{
			std::size_t index = 1;
			InstanceDefinition definition;
			definition.name = ProjectStateSerializer::UnescapeField(fields.at(index++));
			const std::string serializedModelPath = ProjectStateSerializer::UnescapeField(fields.at(index++));
			definition.modelPath = serializedModelPath.empty() ? std::string{}
				: ProjectStateSerializer::ResolveSourcePath(projectPath, serializedModelPath).string();
			// The attach field is optional so projects written before attachment
			// support remain loadable.
			if (index < fields.size() && fields[index] == "attach")
			{
				++index;
				definition.attachToEntityName = ProjectStateSerializer::UnescapeField(fields.at(index++));
			}
			const int componentCount = std::stoi(fields.at(index++));
			for (int i = 0; i < componentCount; ++i)
				definition.componentTypes.push_back(ProjectStateSerializer::UnescapeField(fields.at(index++)));
			definition.hasEntityStateMachineConfiguration = std::stoi(fields.at(index++)) != 0;
			definition.entityStateMachineInitialState = ProjectStateSerializer::UnescapeField(fields.at(index++));
			const int stateCount = std::stoi(fields.at(index++));
			for (int i = 0; i < stateCount; ++i)
			{
				EntityStateMachine::State state;
				state.name = ProjectStateSerializer::UnescapeField(fields.at(index++));
				state.animationName = ProjectStateSerializer::ResolveSourcePath(
					projectPath, ProjectStateSerializer::UnescapeField(fields.at(index++))).string();
				state.blocksMovement = std::stoi(fields.at(index++)) != 0;
				state.blocksInput = std::stoi(fields.at(index++)) != 0;
				if (index < fields.size() && fields[index] == "sequence2")
				{
					++index;
					const int sequenceCount = std::stoi(fields.at(index++));
					state.useAnimationSequence = sequenceCount > 0;
					for (int sequenceIndex = 0; sequenceIndex < sequenceCount; ++sequenceIndex)
						state.animationSequence.push_back(ProjectStateSerializer::ResolveSourcePath(
							projectPath, fields.at(index++)).string());
				}
				if (index < fields.size() && fields[index] == "waitforcompletion")
				{
					++index;
					state.waitForCompletion = std::stoi(fields.at(index++)) != 0;
				}
				if (index < fields.size() && fields[index] == "loop")
				{
					++index;
					state.loop = std::stoi(fields.at(index++)) != 0;
				}
				if (index < fields.size() && fields[index] == "transform2")
				{
					++index;
					state.useTransformAnimation = std::stoi(fields.at(index++)) != 0;
					glm::vec3* values[] = { &state.transformStartPosition, &state.transformEndPosition, &state.transformStartRotation, &state.transformEndRotation, &state.transformStartScale, &state.transformEndScale };
					for (glm::vec3* value : values) { value->x = std::stof(fields.at(index++)); value->y = std::stof(fields.at(index++)); value->z = std::stof(fields.at(index++)); }
					state.transformDuration = std::stof(fields.at(index++));
					if (index < fields.size() && fields[index] == "transformclip")
					{
						++index;
						state.transformAnimationName = fields.at(index++);
					}
				}
				if (index < fields.size() && fields[index] == "partition1")
				{
					++index;
					state.useAnimationPartition = std::stoi(fields.at(index++)) != 0;
					state.partitionBoneName = ProjectStateSerializer::UnescapeField(fields.at(index++));
					state.partitionBelow = std::stoi(fields.at(index++)) != 0;
				}
				if (index < fields.size() && fields[index] == "statevolume")
				{
					++index;
					state.soundVolume = std::clamp(std::stof(fields.at(index++)), 0.0f, 100.0f);
				}
				if (index < fields.size() && fields[index] == "starttransformatend")
				{
					++index;
					state.startTransformAtEnd = true;
				}
				const int soundCount = std::stoi(fields.at(index++));
				for (int soundIndex = 0; soundIndex < soundCount; ++soundIndex)
				{
					Sounds::Event event;
					event.soundName = ProjectStateSerializer::UnescapeField(fields.at(index++));
					event.frame = std::stof(fields.at(index++));
					event.volume = std::stof(fields.at(index++));
					event.randomSample = std::stoi(fields.at(index++)) != 0;
					definition.soundEvents[state.name].push_back(std::move(event));
				}
				if (index < fields.size() && fields[index] == "category1")
				{
					++index;
					state.category = ProjectStateSerializer::UnescapeField(fields.at(index++));
					state.categoryOrder = std::max(0, std::stoi(fields.at(index++)));
				}
				definition.entityStateMachineStates.push_back(std::move(state));
			}
			const int transitionCount = std::stoi(fields.at(index++));
			for (int i = 0; i < transitionCount; ++i)
			{
				EntityStateMachine::Transition transition;
				transition.from = ProjectStateSerializer::UnescapeField(fields.at(index++));
				transition.to = ProjectStateSerializer::UnescapeField(fields.at(index++));
				transition.blendSeconds = std::stof(fields.at(index++));
				transition.waitForCurrentStateComplete = std::stoi(fields.at(index++)) != 0;
				const int conditionCount = std::stoi(fields.at(index++));
				for (int conditionIndex = 0; conditionIndex < conditionCount; ++conditionIndex)
				{
					EntityStateMachine::Condition condition;
					if (!ReadCondition(fields, index, condition)) throw std::runtime_error("invalid instance condition");
					transition.conditions.push_back(std::move(condition));
				}
				if (!transition.conditions.empty()) transition.condition = transition.conditions.front();
				definition.entityStateMachineTransitions.push_back(std::move(transition));
			}
			if (index < fields.size() && fields[index] == "physics")
			{
				++index;
				definition.blocksCollision = std::stoi(fields.at(index++)) != 0;
				definition.ignoreCameraCollision = std::stoi(fields.at(index++)) != 0;
				definition.blocksCameraView = std::stoi(fields.at(index++)) != 0;
				definition.showPhysicsBoundingBox = std::stoi(fields.at(index++)) != 0;
				definition.physicsColliderShape = std::stoi(fields.at(index++));
				if (index < fields.size())
					definition.rigidBody = std::stoi(fields.at(index++)) != 0;
			}
			if (index + 1 < fields.size() && fields[index] == "rigidbodypreset")
			{
				++index;
				definition.rigidBodyPreset = std::clamp(std::stoi(fields.at(index++)), 0, 4);
			}
			if (index + 1 < fields.size() && fields[index] == "rollingpreset")
			{
				++index;
				definition.rollingPreset = std::clamp(std::stoi(fields.at(index++)), 0, 3);
			}
			if (index < fields.size() && fields[index] == "volume")
			{
				++index;
				definition.triggerVolume = true;
				if (index < fields.size() && fields[index] == "sphere") ++index;
				if (index < fields.size()) definition.triggerRadius = std::stof(fields.at(index++));
				if (index < fields.size() && fields[index] == "offset")
				{
					++index;
					definition.triggerPositionOffset.x = std::stof(fields.at(index++));
					definition.triggerPositionOffset.y = std::stof(fields.at(index++));
					definition.triggerPositionOffset.z = std::stof(fields.at(index++));
				}
			}
			if (index < fields.size() && fields[index] == "triggerconfig")
			{
				++index;
				definition.triggerRadius = std::stof(fields.at(index++));
				definition.triggerPositionOffset.x = std::stof(fields.at(index++));
				definition.triggerPositionOffset.y = std::stof(fields.at(index++));
				definition.triggerPositionOffset.z = std::stof(fields.at(index++));
			}
			if (index < fields.size() && (fields[index] == "submeshcolliders" ||
				fields[index] == "submeshcolliders2" || fields[index] == "submeshcolliders3"))
			{
				const bool hasOffsets = fields[index] == "submeshcolliders3";
				const bool hasDimensions = hasOffsets || fields[index] == "submeshcolliders2";
				++index;
				const std::size_t requestedCount = std::stoul(fields.at(index++));
				std::size_t settingsEnd = fields.size();
				for (std::size_t marker = index; marker < fields.size(); ++marker)
					if (fields[marker] == "basecollider" || fields[marker] == "capsuleradius")
					{
						settingsEnd = marker;
						break;
					}
				const std::size_t stride = 4 + (hasDimensions ? ProjectStateFormat::ColliderDimensionFieldCount : 0) +
					(hasOffsets ? ProjectStateFormat::ColliderOffsetFieldCount : 0);
				const std::size_t count = std::min<std::size_t>(requestedCount, (settingsEnd - index) / stride);
				for (std::size_t i = 0; i < count; ++i)
				{
					InstanceDefinition::SubmeshColliderSetting setting;
					setting.enabled = std::stoi(fields.at(index++)) != 0;
					const int shape = std::stoi(fields.at(index++));
					setting.shape = shape >= 0 && shape <= 3 ? shape : 0;
					setting.useEntityDefaultShape = std::stoi(fields.at(index++)) != 0;
					setting.name = ProjectStateSerializer::UnescapeField(fields.at(index++));
					if (hasDimensions)
					{
						setting.dimensions = ProjectStateFormat::ReadColliderDimensions(fields, index);
						index += ProjectStateFormat::ColliderDimensionFieldCount;
					}
					if (hasOffsets)
					{
						setting.positionOffset = ProjectStateFormat::ReadColliderOffset(fields, index);
						index += ProjectStateFormat::ColliderOffsetFieldCount;
					}
					definition.submeshColliderSettings.push_back(setting);
				}
			}
			if (index + 1 < fields.size() && fields[index] == "basecollider")
			{
				++index;
				definition.useBaseMeshCollider = std::stoi(fields.at(index++)) != 0;
			}
			if (index + 1 < fields.size() && fields[index] == "capsuleradius")
			{
				++index;
				definition.colliderDimensions.capsuleRadius = std::max(0.0f, std::stof(fields.at(index++)));
			}
			if (index + 1 < fields.size() && fields[index] == "sphereradius")
			{
				++index;
				definition.colliderDimensions.sphereRadius = std::max(0.0f, std::stof(fields.at(index++)));
			}
			if (index + ProjectStateFormat::ColliderDimensionFieldCount < fields.size() && fields[index] == "colliderdimensions")
			{
				definition.colliderDimensions = ProjectStateFormat::ReadColliderDimensions(fields, index + 1);
				index += 1 + ProjectStateFormat::ColliderDimensionFieldCount;
			}
			if (index + ProjectStateFormat::ColliderOffsetFieldCount < fields.size() && fields[index] == "collideroffset")
			{
				definition.colliderPositionOffset = ProjectStateFormat::ReadColliderOffset(fields, index + 1);
				index += 1 + ProjectStateFormat::ColliderOffsetFieldCount;
			}
			const auto addComponentType = [&definition](const std::string& type)
			{
				if (std::find(definition.componentTypes.begin(), definition.componentTypes.end(), type)
					== definition.componentTypes.end())
					definition.componentTypes.push_back(type);
			};
			if (index < fields.size() && fields[index] == "separatemedia")
			{
				++index;
				const auto stateCount = std::stoul(fields.at(index++));
				for (std::size_t i = 0; i < stateCount; ++i)
				{
					const std::string state = ProjectStateSerializer::UnescapeField(fields.at(index++));
					const auto eventCount = std::stoul(fields.at(index++));
					for (std::size_t j = 0; j < eventCount; ++j)
					{
						Sounds::Event event;
						event.soundName = ProjectStateSerializer::UnescapeField(fields.at(index++));
						event.frame = std::stof(fields.at(index++));
						event.volume = std::stof(fields.at(index++));
						event.randomSample = fields.at(index++) == "1";
						definition.soundEvents[state].push_back(std::move(event));
					}
				}
			}
			else
			{
				if (!definition.modelPath.empty() && std::find(definition.componentTypes.begin(),
					definition.componentTypes.end(), "EntityStateMachine") != definition.componentTypes.end())
					addComponentType("Animations");
				if (!definition.soundEvents.empty())
					addComponentType("Sounds");
			}
			if (index < fields.size() && fields[index] == "componentrecords")
			{
				++index;
				const auto count = std::stoul(fields.at(index++));
				for (std::size_t i = 0; i < count; ++i)
				{
					const auto size = std::stoul(fields.at(index++));
					if (!size || size > fields.size() - index)
						throw std::runtime_error("Invalid instance component record");
					definition.componentRecords.emplace_back(fields.begin() + index, fields.begin() + index + size);
					index += size;
				}
			}
			if (!definition.name.empty() && (!definition.modelPath.empty() || definition.triggerVolume))
				m_definitions[definition.name] = std::move(definition);
		}
		catch (...)
		{
			// Optional instance records must not make an otherwise valid project unloadable.
		}
	}
}

Entity* SpawnManager::SpawnInstance(Scene& scene, const std::string& definitionName,
	const glm::vec3& position, const glm::vec3& rotation, Entity* parent)
{
	const auto definition = m_definitions.find(definitionName);
	if (definition == m_definitions.end()) return nullptr;
	if (!parent && !definition->second.attachToEntityName.empty())
		parent = scene.FindObjectByName(definition->second.attachToEntityName);

	auto instance = definition->second.modelPath.empty()
		? std::make_unique<Entity>(definition->second.name, false)
		: std::make_unique<Entity>(definition->second.modelPath.c_str(), false);
	if (!definition->second.modelPath.empty() && !instance->GetMesh())
		return nullptr;

	instance->SetName(definition->second.name);
	instance->SetBlocksCollision(definition->second.blocksCollision);
	instance->SetIgnoreCameraCollision(definition->second.ignoreCameraCollision);
	instance->SetBlocksCameraView(definition->second.blocksCameraView);
	instance->SetShowPhysicsBoundingBox(definition->second.showPhysicsBoundingBox);
	instance->SetRigidBody(definition->second.rigidBody);
	instance->SetRigidBodyPreset(static_cast<RigidBodyPreset>(
		std::clamp(definition->second.rigidBodyPreset, 0, 4)));
	instance->SetRollingPreset(static_cast<RollingPreset>(
		std::clamp(definition->second.rollingPreset, 0, 3)));
	instance->SetPhysicsColliderShape(static_cast<PhysicsColliderShape>(
		std::clamp(definition->second.physicsColliderShape, 0, 3)));
	instance->SetUseBaseMeshCollider(definition->second.useBaseMeshCollider);
	instance->SetDefaultColliderDimensions(definition->second.colliderDimensions);
	instance->SetColliderPositionOffset(definition->second.colliderPositionOffset);
	for (std::size_t savedIndex = 0; savedIndex < definition->second.submeshColliderSettings.size(); ++savedIndex)
	{
		const auto& saved = definition->second.submeshColliderSettings[savedIndex];
		std::size_t submeshIndex = savedIndex;
		if (!saved.name.empty() && instance->GetMesh())
			for (int meshIndex = 0; meshIndex < instance->GetMesh()->NumBuffers(); ++meshIndex)
				if (instance->GetMesh()->SubMeshName(meshIndex) == saved.name) { submeshIndex = static_cast<std::size_t>(meshIndex); break; }
		instance->SetSubmeshColliderSettings(submeshIndex,
			{ saved.enabled, static_cast<PhysicsColliderShape>(saved.shape), saved.useEntityDefaultShape,
				saved.dimensions, saved.positionOffset });
	}
	if (parent)
	{
		// When a parent is supplied, the spawn transform is local to that parent.
		// Attach before physics registration so the initial collider uses the
		// child's inherited world transform.
		if (!instance->AttachTo(*parent, position, rotation))
			return nullptr;
	}
	else
	{
		instance->Translate(position);
		instance->SetRotation(rotation);
	}
	for (const std::string& componentType : definition->second.componentTypes)
	{
		if (instance->GetComponentByName(componentType))
			continue;
		if (std::unique_ptr<Component> component = ComponentFactory::Instance().Create(componentType, *instance))
			instance->AddComponent(std::move(component));
	}
	for (const auto& record : definition->second.componentRecords)
	{
		if (Component* component = instance->GetComponentByName(record.front());
			!component || !ComponentState::Restore(*component, record))
			instance->unresolvedComponents.push_back(record);
	}
	if (definition->second.triggerVolume && !instance->GetComponent<TriggerSphere>())
		instance->AddComponent<TriggerSphere>();
	if (TriggerSphere* trigger = instance->GetComponent<TriggerSphere>())
	{
		trigger->SetRadius(definition->second.triggerRadius);
		trigger->SetPositionOffset(definition->second.triggerPositionOffset);
	}
	if (Sounds* sounds = instance->GetComponent<Sounds>())
	{
		for (const auto& [state, events] : definition->second.soundEvents)
			for (const auto& event : events)
				sounds->Add(state, event);
	}
	if (EntityStateMachine* stateMachine = instance->GetEntityState())
	{
		const InstanceDefinition& source = definition->second;
		if (source.hasEntityStateMachineConfiguration)
		{
			for (const EntityStateMachine::State& state : source.entityStateMachineStates)
			{
				const bool waitForCompletion = state.waitForCompletion || std::any_of(
					source.entityStateMachineTransitions.begin(), source.entityStateMachineTransitions.end(),
					[&state](const auto& transition)
					{
						return transition.from == state.name && transition.waitForCurrentStateComplete;
					});
				std::string animationName = state.animationName;
				int animationIndex = stateMachine->FindAnimationIndex(animationName);
				if (animationIndex < 0)
					animationIndex = stateMachine->FindAnimationIndex(state.name);
				if (animationIndex >= 0)
					animationName = stateMachine->AnimationNames()[static_cast<std::size_t>(animationIndex)];
				std::vector<std::string> animationSequence;
				for (const std::string& animation : state.animationSequence)
				{
					const int sequenceIndex = stateMachine->FindAnimationIndex(animation);
					animationSequence.push_back(sequenceIndex >= 0
						? stateMachine->AnimationNames()[static_cast<std::size_t>(sequenceIndex)] : animation);
				}
				if (!stateMachine->AddState(state.name, std::move(animationName), state.blocksMovement, state.blocksInput,
					state.useAnimationSequence, std::move(animationSequence), waitForCompletion, state.loop))
					continue;
				stateMachine->SetStateCategory(stateMachine->States().size() - 1,
					state.category, state.categoryOrder);
				stateMachine->SetStateStartTransformAtEnd(stateMachine->States().size() - 1, state.startTransformAtEnd);
				stateMachine->SetStateAnimationPartition(stateMachine->States().size() - 1,
					state.useAnimationPartition, state.partitionBoneName, state.partitionBelow);
				if (!state.transformAnimationName.empty())
					stateMachine->SetStateTransform(stateMachine->States().size() - 1, state.transformAnimationName);
				else
					stateMachine->SetStateTransform(stateMachine->States().size() - 1, state.useTransformAnimation,
						state.transformStartPosition, state.transformEndPosition, state.transformStartRotation,
						state.transformEndRotation, state.transformStartScale, state.transformEndScale,
						state.transformDuration);
			}
			stateMachine->SetInitialState(source.entityStateMachineInitialState);
			for (const EntityStateMachine::Transition& transition : source.entityStateMachineTransitions)
			{
				const std::vector<EntityStateMachine::Condition> conditions = transition.conditions.empty()
					? std::vector<EntityStateMachine::Condition>{ transition.condition } : transition.conditions;
				stateMachine->AddTransition(transition.from, transition.to, transition.blendSeconds,
					transition.waitForCurrentStateComplete, conditions);
			}
		}
	}
	Entity* result = scene.AddObject(std::move(instance));
	if (!result)
		return nullptr;

	// Runtime-spawned entities are added after the scene-wide physics
	// registration pass, so register their ordinary hurt/collision volume here.
	PhysicsWorld::Instance().Add(*result);
	result->startUp();
	result->FirstFrameComponents();
	m_instances.push_back(result);
	return result;
}

bool SpawnManager::Despawn(Scene& scene, Entity* entity)
{
	if (!entity)
		return false;
	const auto found = std::find(m_instances.begin(), m_instances.end(), entity);
	if (found == m_instances.end())
		return false;
	if (!scene.RemoveObject(entity))
		return false;
	m_instances.erase(found);
	return true;
}

void SpawnManager::DespawnRuntimeInstances(Scene& scene)
{
	for (auto iterator = m_instances.begin(); iterator != m_instances.end();)
	{
		Entity* entity = *iterator;
		if (!entity || scene.RemoveObject(entity))
		{
			iterator = m_instances.erase(iterator);
		}
		else
		{
			++iterator;
		}
	}
}
