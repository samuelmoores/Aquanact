#include "Engine/UI/InstanceManager.h"

#include "Engine/Core/Entity.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/SpawnManager.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/Component.h"
#include "Engine/Core/ComponentState.h"
#include "Engine/Core/ComponentFactory.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/TriggerSphere.h"
#include "Engine/UI/EngineGuiWidgets.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>

namespace
{
	bool SamePath(const std::filesystem::path& left, const std::filesystem::path& right)
	{
		std::error_code leftError;
		std::error_code rightError;
		const auto leftCanonical = std::filesystem::weakly_canonical(left, leftError);
		const auto rightCanonical = std::filesystem::weakly_canonical(right, rightError);
		return (!leftError && !rightError ? leftCanonical : left).generic_string()
			== (!leftError && !rightError ? rightCanonical : right).generic_string();
	}

	bool IsModelFile(const std::filesystem::path& path)
	{
		std::string extension = path.extension().string();
		std::transform(extension.begin(), extension.end(), extension.begin(),
			[](unsigned char character) { return static_cast<char>(std::tolower(character)); });
		return extension == ".fbx" || extension == ".obj" || extension == ".gltf"
			|| extension == ".glb" || extension == ".dae";
	}
}

InstanceManager::~InstanceManager() = default;

void InstanceManager::SyncComponentPreview()
{
	const auto restore = [&](Entity& preview, const Entity* previousPreview)
	{
		if (previousPreview)
		{
			for (const Component* previous : previousPreview->Components())
			{
				auto record = ComponentState::Capture(*previous);
				if (Component* component = preview.GetComponentByName(previous->Name());
					component && !record.empty())
					ComponentState::Restore(*component, record);
			}
			preview.unresolvedComponents = previousPreview->unresolvedComponents;
			return;
		}
		const auto* definition = Root::Current().Spawns().FindDefinition(m_editingDefinitionName);
		if (!definition)
			return;
		for (const auto& record : definition->componentRecords)
			if (Component* component = preview.GetComponentByName(record.front());
				component && !ComponentState::Restore(*component, record))
				preview.unresolvedComponents.push_back(record);
	};
	if (m_triggerVolume)
	{
		bool rebuild = !m_componentPreview || m_componentPreview->GetMesh() != nullptr;
		if (!rebuild)
		{
			std::vector<std::string> previewTypes;
			for (Component* component : m_componentPreview->Components())
				if (component) previewTypes.push_back(component->Name());
			rebuild = previewTypes != m_componentTypes;
		}
		if (rebuild)
		{
			auto previous = std::move(m_componentPreview);
			m_componentPreview = std::make_unique<Entity>(std::string(m_entityName), false);
			for (const std::string& componentType : m_componentTypes)
				if (std::unique_ptr<Component> component = ComponentFactory::Instance().Create(componentType, *m_componentPreview))
					m_componentPreview->AddComponent(std::move(component));
			restore(*m_componentPreview, previous.get());
		}
		m_componentPreview->SetName(m_entityName);
		if (TriggerSphere* trigger = m_componentPreview->GetComponent<TriggerSphere>())
		{
			trigger->SetRadius(m_triggerRadius);
			trigger->SetPositionOffset(m_triggerPositionOffset);
		}
		return;
	}
	if (m_selectedModel < 0 || m_selectedModel >= static_cast<int>(m_models.size()))
	{
		m_componentPreview.reset();
		return;
	}

	const std::filesystem::path& modelPath = m_models[static_cast<std::size_t>(m_selectedModel)];
	// SourcePath is set directly from modelPath when the preview entity is built.
	// Avoid filesystem canonicalization on every UI frame; it can be expensive on
	// large or network-backed asset trees.
	bool rebuild = !m_componentPreview || m_componentPreview->SourcePath() != modelPath.string();
	if (!rebuild)
	{
		std::vector<std::string> previewTypes;
		for (Component* component : m_componentPreview->Components())
			if (component) previewTypes.push_back(component->Name());
		std::vector<std::string> requestedTypes;
		for (const std::string& componentType : m_componentTypes)
			requestedTypes.push_back(componentType);
		rebuild = previewTypes != requestedTypes;
	}
	if (!rebuild)
	{
		m_componentPreview->SetBlocksCollision(m_blocksCollision);
		m_componentPreview->SetIgnoreCameraCollision(m_ignoreCameraCollision);
		m_componentPreview->SetBlocksCameraView(m_blocksCameraView);
		m_componentPreview->SetShowPhysicsBoundingBox(m_showPhysicsBoundingBox);
		m_componentPreview->SetRigidBody(m_rigidBody);
		m_componentPreview->SetRigidBodyPreset(static_cast<RigidBodyPreset>(std::clamp(m_rigidBodyPreset, 0, 4)));
		m_componentPreview->SetRollingPreset(static_cast<RollingPreset>(std::clamp(m_rollingPreset, 0, 3)));
		m_componentPreview->SetPhysicsColliderShape(static_cast<PhysicsColliderShape>(
			std::clamp(m_physicsColliderShape, 0, 3)));
		if (TriggerSphere* trigger = m_componentPreview->GetComponent<TriggerSphere>())
		{
			trigger->SetRadius(m_triggerRadius);
			trigger->SetPositionOffset(m_triggerPositionOffset);
		}
		return;
	}

	// Component controls only need mesh/material data. Avoid importing every
	// sibling animation FBX while the user is browsing the Instance Manager.
	auto previous = std::move(m_componentPreview);
	m_componentPreview = std::make_unique<Entity>(modelPath.string().c_str(), false, false);
	if (!m_componentPreview->GetMesh())
	{
		m_componentPreview.reset();
		return;
	}
	m_componentPreview->SetName(m_entityName);
	for (const std::string& componentType : m_componentTypes)
	{
		if (m_componentPreview->GetComponentByName(componentType)) continue;
		if (std::unique_ptr<Component> component = ComponentFactory::Instance().Create(componentType, *m_componentPreview))
			m_componentPreview->AddComponent(std::move(component));
	}
	restore(*m_componentPreview, previous.get());
	m_componentPreview->SetBlocksCollision(m_blocksCollision);
	m_componentPreview->SetIgnoreCameraCollision(m_ignoreCameraCollision);
	m_componentPreview->SetBlocksCameraView(m_blocksCameraView);
	m_componentPreview->SetShowPhysicsBoundingBox(m_showPhysicsBoundingBox);
	m_componentPreview->SetRigidBody(m_rigidBody);
	m_componentPreview->SetRigidBodyPreset(static_cast<RigidBodyPreset>(std::clamp(m_rigidBodyPreset, 0, 4)));
	m_componentPreview->SetRollingPreset(static_cast<RollingPreset>(std::clamp(m_rollingPreset, 0, 3)));
	m_componentPreview->SetPhysicsColliderShape(static_cast<PhysicsColliderShape>(
		std::clamp(m_physicsColliderShape, 0, 3)));
	if (TriggerSphere* trigger = m_componentPreview->GetComponent<TriggerSphere>())
	{
		trigger->SetRadius(m_triggerRadius);
		trigger->SetPositionOffset(m_triggerPositionOffset);
	}
}

void InstanceManager::DrawComponentPreview()
{
	if (!m_componentPreview)
	{
		ImGui::TextDisabled("Select a model to configure components.");
		return;
	}

	const std::vector<Component*> components = m_componentPreview->Components();
	for (std::size_t index = 0; index < components.size(); ++index)
	{
		Component* component = components[index];
		if (!component) continue;
		if (index > 0) ImGui::Separator();
		ImGui::PushID(component);
		const std::string popupId = "Remove Instance Component##Confirm_"
			+ std::to_string(reinterpret_cast<std::uintptr_t>(component));
		const EntityComponentHeaderResult header = m_entityWindow.DrawComponentHeader(*component);
		if (header.removeRequested) ImGui::OpenPopup(popupId.c_str());
		if (header.expanded) m_entityWindow.DrawComponentControls(*component);
		if (m_entityWindow.DrawRemoveComponentPopup(*m_componentPreview, *component, popupId.c_str()))
		{
			m_componentPreview->RemoveComponent(component);
			m_componentTypes.clear();
			for (Component* remaining : m_componentPreview->Components())
				if (remaining) m_componentTypes.push_back(remaining->Name());
			ImGui::PopID();
			break;
		}
		ImGui::PopID();
	}
}

namespace
{
	void ApplyStateMachineConfiguration(EntityStateMachine& machine, const InstanceDefinition& definition)
	{
		for (const EntityStateMachine::State& state : definition.entityStateMachineStates)
		{
			const bool waitForCompletion = state.waitForCompletion || std::any_of(
				definition.entityStateMachineTransitions.begin(), definition.entityStateMachineTransitions.end(),
				[&state](const auto& transition)
				{
					return transition.from == state.name && transition.waitForCurrentStateComplete;
				});
			std::string animationName = state.animationName;
			int animationIndex = machine.FindAnimationIndex(animationName);
			if (animationIndex < 0)
				animationIndex = machine.FindAnimationIndex(state.name);
			if (animationIndex >= 0)
				animationName = machine.AnimationNames()[static_cast<std::size_t>(animationIndex)];
			std::vector<std::string> animationSequence;
			for (const std::string& animation : state.animationSequence)
			{
				const int sequenceIndex = machine.FindAnimationIndex(animation);
				animationSequence.push_back(sequenceIndex >= 0
					? machine.AnimationNames()[static_cast<std::size_t>(sequenceIndex)] : animation);
			}
			if (!machine.AddState(state.name, std::move(animationName), state.blocksMovement, state.blocksInput,
				state.useAnimationSequence, std::move(animationSequence), waitForCompletion, state.loop))
				continue;
			machine.SetStateCategory(machine.States().size() - 1, state.category, state.categoryOrder);
			machine.SetStateStartTransformAtEnd(machine.States().size() - 1, state.startTransformAtEnd);
			if (!state.transformAnimationName.empty())
				machine.SetStateTransform(machine.States().size() - 1, state.transformAnimationName);
			else
				machine.SetStateTransform(machine.States().size() - 1, state.useTransformAnimation,
					state.transformStartPosition, state.transformEndPosition, state.transformStartRotation,
					state.transformEndRotation, state.transformStartScale, state.transformEndScale,
					state.transformDuration);
		}
		machine.SetInitialState(definition.entityStateMachineInitialState);
		for (const EntityStateMachine::Transition& transition : definition.entityStateMachineTransitions)
		{
			const std::vector<EntityStateMachine::Condition> conditions = transition.conditions.empty()
				? std::vector<EntityStateMachine::Condition>{ transition.condition } : transition.conditions;
			machine.AddTransition(transition.from, transition.to, transition.blendSeconds,
				transition.waitForCurrentStateComplete, conditions);
		}
	}
}

void InstanceManager::RefreshModels()
{
	const std::filesystem::path previouslySelectedModel =
		m_selectedModel >= 0 && m_selectedModel < static_cast<int>(m_models.size())
		? m_models[static_cast<std::size_t>(m_selectedModel)] : std::filesystem::path{};
	m_modelsLoaded = true;
	m_models.clear();
	m_modelLabels.clear();
	m_selectedModel = -1;
	const std::filesystem::path modelRoot = Root::Current().Projects().ProjectAssetsDirectory() / "models";
	std::error_code error;
	if (!std::filesystem::is_directory(modelRoot, error))
		return;

	for (const auto& entry : std::filesystem::recursive_directory_iterator(modelRoot, error))
	{
		if (!error && entry.is_regular_file(error) && IsModelFile(entry.path()))
			m_models.push_back(entry.path());
	}
	std::sort(m_models.begin(), m_models.end());
	const std::filesystem::path relativeRoot = Root::Current().Projects().ProjectAssetsDirectory() / "models";
	m_modelLabels.reserve(m_models.size());
	for (const std::filesystem::path& model : m_models)
		m_modelLabels.push_back(model.lexically_relative(relativeRoot).generic_string());
	const auto previousSelection = std::find(m_models.begin(), m_models.end(), previouslySelectedModel);
	if (!previouslySelectedModel.empty() && previousSelection != m_models.end())
		m_selectedModel = static_cast<int>(std::distance(m_models.begin(), previousSelection));
	else if (!m_models.empty())
		m_selectedModel = 0;
}

void BeginInstanceEdit(
	const InstanceDefinition& definition,
	std::vector<std::filesystem::path>& models,
	int& selectedModel,
	char* entityName,
	std::size_t entityNameSize,
	std::string& attachToEntityName,
	std::vector<std::string>& componentTypes,
	bool& blocksCollision,
	bool& ignoreCameraCollision,
	bool& blocksCameraView,
	bool& showPhysicsBoundingBox,
	bool& rigidBody,
	int& rigidBodyPreset,
	int& rollingPreset,
	int& physicsColliderShape,
	bool& triggerVolume,
	float& triggerRadius,
	glm::vec3& triggerPositionOffset,
	std::string& editingName)
{
	std::strncpy(entityName, definition.name.c_str(), entityNameSize - 1);
	entityName[entityNameSize - 1] = '\0';
	attachToEntityName = definition.attachToEntityName;
	componentTypes = definition.componentTypes;
	blocksCollision = definition.blocksCollision;
	ignoreCameraCollision = definition.ignoreCameraCollision;
	blocksCameraView = definition.blocksCameraView;
	showPhysicsBoundingBox = definition.showPhysicsBoundingBox;
	rigidBody = definition.rigidBody;
	rigidBodyPreset = definition.rigidBodyPreset;
	rollingPreset = definition.rollingPreset;
	physicsColliderShape = definition.physicsColliderShape;
	triggerVolume = definition.triggerVolume;
	triggerRadius = definition.triggerRadius;
	triggerPositionOffset = definition.triggerPositionOffset;
	editingName = definition.name;
	selectedModel = -1;
	for (int index = 0; index < static_cast<int>(models.size()); ++index)
	{
		if (SamePath(models[static_cast<std::size_t>(index)], definition.modelPath))
		{
			selectedModel = index;
			break;
		}
	}
	if (triggerVolume)
		selectedModel = -1;
}

bool InstanceManager::OpenStateMachinePreview(const InstanceDefinition& definition)
{
	const bool loadAnimations = std::find(definition.componentTypes.begin(),
		definition.componentTypes.end(), "Animations") != definition.componentTypes.end();
	auto preview = definition.modelPath.empty()
		? std::make_unique<Entity>(definition.name, false)
		: std::make_unique<Entity>(definition.modelPath.c_str(), false, loadAnimations);
	if (!preview->GetMesh() && !definition.modelPath.empty())
		return false;
	preview->SetName(definition.name + " State Machine Preview");
	for (const std::string& componentType : definition.componentTypes)
	{
		if (preview->GetComponentByName(componentType))
			continue;
		if (std::unique_ptr<Component> component = ComponentFactory::Instance().Create(
			componentType, *preview))
			preview->AddComponent(std::move(component));
	}
	if (Sounds* sounds = preview->GetComponent<Sounds>())
		for (const auto& [state, events] : definition.soundEvents)
			for (const auto& event : events)
				sounds->Add(state, event);
	if (auto* machine = preview->GetEntityState())
		ApplyStateMachineConfiguration(*machine, definition);
	m_stateMachinePreview = std::move(preview);
	m_stateMachinePreviewName = definition.name;
	return true;
}

void InstanceManager::SyncStateMachineConfiguration()
{
	if (!m_stateMachinePreview || m_stateMachinePreviewName.empty())
		return;
	InstanceDefinition* definition = Root::Current().Spawns().FindDefinition(m_stateMachinePreviewName);
	if (!definition)
		return;
	if (const Sounds* sounds = m_stateMachinePreview->GetComponent<Sounds>())
		definition->soundEvents = sounds->Events();
	if (const EntityStateMachine* machine = m_stateMachinePreview->GetEntityState())
	{
		definition->hasEntityStateMachineConfiguration = true;
		definition->entityStateMachineInitialState = machine->InitialState();
		definition->entityStateMachineStates = machine->States();
		definition->entityStateMachineTransitions = machine->Transitions();
	}
}

EntityStateMachine* InstanceManager::StateMachinePreview() const
{
	return m_stateMachinePreview ? m_stateMachinePreview->GetEntityState() : nullptr;
}

InstanceManagerResult InstanceManager::Draw(SceneManager& scenes, bool& open)
{
	InstanceManagerResult result;
	if (!open)
	{
		m_wasOpen = false;
		result.stateMachineToDraw = StateMachinePreview();
		return result;
	}
	if (!m_wasOpen)
	{
		RefreshModels();
		m_wasOpen = true;
	}

	if (!ImGui::Begin("Instance Manager", &open))
	{
		ImGui::End();
		result.stateMachineToDraw = StateMachinePreview();
		return result;
	}
	if (!m_modelsLoaded)
		RefreshModels();
	SyncComponentPreview();

	ImGui::TextUnformatted("Create Entity Instance");
	const char* instanceTypes[] = { "Model", "Trigger Volume" };
	int instanceType = m_triggerVolume ? 1 : 0;
	if (ImGui::Combo("Instance Type", &instanceType, instanceTypes, IM_ARRAYSIZE(instanceTypes)))
	{
		m_triggerVolume = instanceType == 1;
		if (m_triggerVolume)
		{
			m_componentTypes = { "TriggerSphere" };
			m_physicsColliderShape = 0;
			m_rigidBody = false;
			m_rigidBodyPreset = 0;
			m_rollingPreset = 0;
		}
	}
	ImGui::TextDisabled(m_triggerVolume
		? "Creates an invisible sphere volume that fires gameplay trigger callbacks."
		: "Choose a model and configure the components on the instance.");
	if (ImGui::SmallButton("Refresh Models"))
		RefreshModels();
	if (!m_triggerVolume && ImGui::BeginCombo("Model", m_selectedModel >= 0 ? m_models[m_selectedModel].filename().string().c_str() : "Select model"))
	{
		ImGuiListClipper clipper;
		clipper.Begin(static_cast<int>(m_models.size()));
		while (clipper.Step())
		{
			for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index)
			{
				const bool selected = index == m_selectedModel;
				if (ImGui::Selectable(m_modelLabels[static_cast<std::size_t>(index)].c_str(), selected))
					m_selectedModel = index;
				if (selected) ImGui::SetItemDefaultFocus();
			}
		}
		ImGui::EndCombo();
	}
	if (m_triggerVolume)
	{
		ImGui::Text("Trigger Radius: %.1f", m_triggerRadius);
	}
	ImGui::InputText("Entity Name", m_entityName, sizeof(m_entityName));
	Scene* activeScene = scenes.ActiveLevel();
	if (activeScene)
	{
		std::string attachLabel = m_attachToEntityName.empty()
			? "None" : m_attachToEntityName;
		if (ImGui::BeginCombo("Attach To", attachLabel.c_str()))
		{
			if (ImGui::Selectable("None", m_attachToEntityName.empty()))
				m_attachToEntityName.clear();
			const auto& objects = activeScene->Objects();
			ImGuiListClipper clipper;
			clipper.Begin(static_cast<int>(objects.size()));
			while (clipper.Step())
			{
				for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index)
				{
					const auto& entity = objects[static_cast<std::size_t>(index)];
					if (!entity) continue;
					const bool selected = m_attachToEntityName == entity->Name();
					if (ImGui::Selectable(entity->Name().c_str(), selected))
						m_attachToEntityName = entity->Name();
					if (selected) ImGui::SetItemDefaultFocus();
				}
			}
			ImGui::EndCombo();
		}
		ImGui::TextDisabled("Resolved by entity name when this definition spawns.");
	}
	if (!m_editingDefinitionName.empty())
	{
		ImGui::TextDisabled("Editing: %s", m_editingDefinitionName.c_str());
		ImGui::SameLine();
		if (ImGui::SmallButton("Cancel Edit"))
		{
			m_editingDefinitionName.clear();
			m_componentTypes.clear();
			m_componentPreview.reset();
		}
	}

	ImGui::Separator();
	ImGui::TextUnformatted("Components");
	ImGui::SetNextItemWidth(160.0f);
	if (ImGui::BeginCombo("##AddInstanceComponent", "Add Component"))
	{
		const std::vector<std::string> names = ComponentFactory::Instance().Names();
		for (const std::string& name : names)
		{
			const bool alreadyAttached = std::find(m_componentTypes.begin(), m_componentTypes.end(), name) != m_componentTypes.end();
			ImGui::BeginDisabled(alreadyAttached);
			if (ImGui::Selectable(name.c_str(), false) && !alreadyAttached)
			{
				m_componentTypes.push_back(name);
				if (m_componentPreview && !m_componentPreview->GetComponentByName(name))
				{
					if (std::unique_ptr<Component> component = ComponentFactory::Instance().Create(name, *m_componentPreview))
						m_componentPreview->AddComponent(std::move(component));
				}
			}
			ImGui::EndDisabled();
		}
		if (names.empty())
		{
			ImGui::Separator();
			ImGui::TextDisabled("No component types are registered.");
		}
		ImGui::EndCombo();
	}
	DrawComponentPreview();
	if (m_componentPreview)
		if (const TriggerSphere* trigger = m_componentPreview->GetComponent<TriggerSphere>())
		{
			m_triggerRadius = trigger->Radius();
			m_triggerPositionOffset = trigger->PositionOffset();
		}
	ImGui::Separator();
	ImGui::TextUnformatted("Physics");
	if (m_componentPreview)
	{
		m_entityWindow.DrawPhysics(*m_componentPreview, *m_componentPreview);
		m_blocksCollision = m_componentPreview->BlocksCollision();
		m_ignoreCameraCollision = m_componentPreview->IgnoreCameraCollision();
		m_blocksCameraView = m_componentPreview->BlocksCameraView();
		m_showPhysicsBoundingBox = m_componentPreview->ShowPhysicsBoundingBox();
		m_rigidBody = m_componentPreview->IsRigidBody();
		m_rigidBodyPreset = static_cast<int>(m_componentPreview->GetRigidBodyPreset());
		m_rollingPreset = static_cast<int>(m_componentPreview->GetRollingPreset());
		m_physicsColliderShape = static_cast<int>(m_componentPreview->GetPhysicsColliderShape());
	}
	else
	{
		ImGui::TextDisabled("Select a model to configure physics.");
	}
	if (ImGui::Button(m_editingDefinitionName.empty() ? "Create Instance" : "Update Instance"))
	{
		if (!m_triggerVolume && (m_selectedModel < 0 || m_selectedModel >= static_cast<int>(m_models.size())))
			std::snprintf(m_statusMessage, sizeof(m_statusMessage), "Select a model.");
		else if (!std::string(m_entityName).size())
			std::snprintf(m_statusMessage, sizeof(m_statusMessage), "Enter an entity name.");
		else
		{
			InstanceDefinition definition;
			definition.name = m_entityName;
			definition.triggerVolume = m_triggerVolume;
			definition.triggerRadius = m_triggerRadius;
			definition.triggerPositionOffset = m_triggerPositionOffset;
			if (!m_triggerVolume)
				definition.modelPath = m_models[m_selectedModel].string();
			definition.attachToEntityName = m_attachToEntityName;
			definition.componentTypes = m_componentTypes;
			if (m_componentPreview)
			{
				for (const Component* component : m_componentPreview->Components())
				{
					auto record = ComponentState::Capture(*component);
					if (!record.empty() && std::none_of(m_componentPreview->unresolvedComponents.begin(),
						m_componentPreview->unresolvedComponents.end(), [&](const auto& pending)
						{ return pending.front() == record.front(); }))
						definition.componentRecords.push_back(std::move(record));
				}
			}
			definition.blocksCollision = m_blocksCollision;
			definition.ignoreCameraCollision = m_ignoreCameraCollision;
			definition.blocksCameraView = m_blocksCameraView;
			definition.showPhysicsBoundingBox = m_showPhysicsBoundingBox;
			definition.rigidBody = m_rigidBody;
			definition.rigidBodyPreset = m_rigidBodyPreset;
			definition.rollingPreset = m_rollingPreset;
			definition.physicsColliderShape = m_physicsColliderShape;
			if (!m_editingDefinitionName.empty())
			{
				if (const InstanceDefinition* previous = Root::Current().Spawns().FindDefinition(m_editingDefinitionName))
				{
					for (const auto& record : previous->componentRecords)
					{
						const auto containsType = [&](const auto& candidate) { return candidate.front() == record.front(); };
						if (std::find(definition.componentTypes.begin(), definition.componentTypes.end(), record.front()) != definition.componentTypes.end()
							&& std::none_of(definition.componentRecords.begin(), definition.componentRecords.end(), containsType))
							definition.componentRecords.push_back(record);
					}
					definition.hasEntityStateMachineConfiguration = previous->hasEntityStateMachineConfiguration;
					definition.entityStateMachineInitialState = previous->entityStateMachineInitialState;
					definition.entityStateMachineStates = previous->entityStateMachineStates;
					if (std::find(definition.componentTypes.begin(), definition.componentTypes.end(), "Sounds") != definition.componentTypes.end())
						definition.soundEvents = previous->soundEvents;
					definition.entityStateMachineTransitions = previous->entityStateMachineTransitions;
					definition.triggerRadius = m_triggerRadius;
					definition.triggerPositionOffset = m_triggerPositionOffset;
				}
			}
			const std::string previousName = m_editingDefinitionName;
			if (!Root::Current().Spawns().CreateInstance(std::move(definition)))
			{
				std::snprintf(m_statusMessage, sizeof(m_statusMessage), "Could not create instance definition.");
			}
			else
			{
				if (!previousName.empty() && previousName != m_entityName)
					Root::Current().Spawns().DeleteInstance(previousName);
				if (m_stateMachinePreview
					&& (m_stateMachinePreviewName == previousName || m_stateMachinePreviewName == m_entityName))
				{
					m_stateMachinePreview.reset();
					m_stateMachinePreviewName.clear();
					result.closeStateMachine = true;
				}
				m_editingDefinitionName.clear();
				std::snprintf(m_statusMessage, sizeof(m_statusMessage), "Created %s.", m_entityName);
			}
		}
	}
	EngineGuiWidgets::StatusMessage(m_statusMessage);
	ImGui::Separator();
	ImGui::Text("Instances: %zu | Active in scene: %zu",
		Root::Current().Spawns().Definitions().size(),
		Root::Current().Spawns().ActiveInstanceCount());
	for (const auto& entry : Root::Current().Spawns().Definitions())
	{
		ImGui::PushID(entry.first.c_str());
		ImGui::Text("%s  (%s, %zu components)", entry.first.c_str(),
			entry.second.triggerVolume ? "trigger volume" : "model", entry.second.componentTypes.size());
		ImGui::SameLine();
		if (std::find(entry.second.componentTypes.begin(), entry.second.componentTypes.end(), "EntityStateMachine") != entry.second.componentTypes.end())
		{
			if (ImGui::SmallButton("Open State Machine") && OpenStateMachinePreview(entry.second))
				result.openStateMachine = true;
			ImGui::SameLine();
		}
		if (std::find(entry.second.componentTypes.begin(), entry.second.componentTypes.end(), "Animations") != entry.second.componentTypes.end()
			|| std::find(entry.second.componentTypes.begin(), entry.second.componentTypes.end(), "Sounds") != entry.second.componentTypes.end())
		{
			if (ImGui::SmallButton("Media") && m_stateMachinePreviewName != entry.first)
				OpenStateMachinePreview(entry.second);
			ImGui::SameLine();
		}
		if (ImGui::SmallButton("Edit"))
		{
			m_componentPreview.reset();
			BeginInstanceEdit(entry.second, m_models, m_selectedModel, m_entityName, sizeof(m_entityName),
				m_attachToEntityName, m_componentTypes, m_blocksCollision, m_ignoreCameraCollision,
				m_blocksCameraView, m_showPhysicsBoundingBox, m_rigidBody,
				m_rigidBodyPreset, m_rollingPreset,
				m_physicsColliderShape, m_triggerVolume, m_triggerRadius,
				m_triggerPositionOffset, m_editingDefinitionName);
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Delete"))
		{
			if (m_stateMachinePreviewName == entry.first)
			{
				m_stateMachinePreview.reset();
				m_stateMachinePreviewName.clear();
				result.closeStateMachine = true;
			}
			Root::Current().Spawns().DeleteInstance(entry.first);
			ImGui::PopID();
			break;
		}
		if (m_stateMachinePreviewName == entry.first)
		{
			if (m_stateMachinePreview)
			{
				if (auto* animations = m_stateMachinePreview->GetComponent<Animations>())
				{
					auto* machine = m_stateMachinePreview->GetEntityState();
					Animator* animator = machine ? machine->GetEditorPreviewAnimator() : animations->PreviewAnimator();
					if (animator)
						animator->Update(ImGui::GetIO().DeltaTime);
				}
				ImGui::Indent();
				const bool changed = m_entityWindow.DrawEntityMedia(*m_stateMachinePreview);
				ImGui::Unindent();
				if (changed)
				{
					SyncStateMachineConfiguration();
					ProjectManager& projects = Root::Current().Projects();
					const auto projectPath = projects.CurrentProjectPath();
					if (!projectPath.empty())
						projects.SaveProject(projectPath, scenes);
				}
			}
		}
		ImGui::PopID();
	}
	ImGui::End();
	result.stateMachineToDraw = StateMachinePreview();
	return result;
}
