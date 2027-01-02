#include "Engine/Core/SceneManager.h"
#include "Engine/Core/ComponentState.h"
#include "Engine/Core/Debug.h"

#include "Engine/Core/BootLog.h"
#include "Engine/Core/EntityStateMachine.h"
#include "Engine/Core/Hitbox.h"
#include "Engine/Core/CutsceneAnimator.h"
#include "Engine/Core/ComponentFactory.h"
#include "Engine/Core/Controller.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/EntityMedia.h"
#include "Engine/Core/ProjectStateData.h"
#include "Engine/Core/PhysicsWorld.h"
#include "Engine/Core/ParticleSystem.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/FrontEndManager.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/PathedCamera.h"
#include "Engine/Core/TriggerSphere.h"
#include "Engine/Core/Pickup.h"
#include "Engine/Core/SpawnManager.h"

#include <fstream>
#include <algorithm>
#include <cctype>
#include <iostream>
#include <memory>
#include <filesystem>

namespace
{
	void RestorePositionClips(Animations& animations, const std::vector<std::string>& data)
	{
		for (std::size_t cursor = 1; cursor + 1 < data.size(); ++cursor)
			if (data[cursor] == "positionclips1" || data[cursor] == "transformclips2")
			{
				const bool transformClips = data[cursor] == "transformclips2";
				try
				{
					const std::size_t count = static_cast<std::size_t>(std::stoul(data[cursor + 1]));
					std::size_t item = cursor + 2;
					for (std::size_t clipIndex = 0; clipIndex < count && item + 2 < data.size(); ++clipIndex)
					{
						const std::string name = ProjectStateFormat::UnescapeField(data[item++]);
						const float length = std::stof(data[item++]);
						const bool hasRotation = transformClips && data.at(item++) == "1";
						const bool hasScale = transformClips && data.at(item++) == "1";
						const std::size_t keyCount = static_cast<std::size_t>(std::stoul(data[item++]));
						if (!animations.AddPositionClip(name, length, hasRotation, hasScale)) break;
						for (std::size_t key = 0; key < keyCount && item + 3 < data.size(); ++key)
						{
							const float time = std::stof(data[item++]);
							const float x = std::stof(data.at(item++));
							const float y = std::stof(data.at(item++));
							const float z = std::stof(data.at(item++));
							const glm::vec3 position(x, y, z);
							if (transformClips)
							{
								const float rx = std::stof(data.at(item++));
								const float ry = std::stof(data.at(item++));
								const float rz = std::stof(data.at(item++));
								const float sx = std::stof(data.at(item++));
								const float sy = std::stof(data.at(item++));
								const float sz = std::stof(data.at(item++));
								animations.AddTransformKeyframe(name, time, position,
									glm::vec3(rx, ry, rz), glm::vec3(sx, sy, sz));
							}
							else animations.AddPositionKeyframe(name, time, position);
						}
						animations.SetTransformClipChannels(name, hasRotation, hasScale);
					}
				}
				catch (const std::exception&) {}
				return;
			}
	}
}

struct NewClassConfiguration
{
	std::string className;
	bool attachToExistingEntity = false;
	bool createNewEntity = false;
	std::string targetEntityName;
	unsigned int targetEntityId = 0;
	bool attachToExistingInstance = false;
	std::string targetInstanceName;
};

// Helper function to trim spaces and remove the prefix (e.g., "ClassName: ")
std::string extractValue(const std::string& line, const std::string& prefix)
{
	if (line.rfind(prefix, 0) == 0) // Checks if line starts with prefix
	{
		return line.substr(prefix.length());
	}
	return "";
}

NewClassConfiguration loadConfiguration(const std::string& filename)
{
	std::ifstream inFile(filename);
	NewClassConfiguration config;

	if (!inFile)
	{
		return config;
	}

	std::string line;

	// Local variables corresponding to each line in the text file
	std::string localClassName = "";
	std::string localAttachStr = "";
	std::string localCreateStr = "";
	std::string localTargetName = "";
	std::string localTargetId = "";
	std::string localAttachInstanceStr = "";
	std::string localTargetInstanceName = "";

	// Read the file line by line
	while (std::getline(inFile, line))
	{
		if (line.rfind("ClassName: ", 0) == 0)
		{
			localClassName = extractValue(line, "ClassName: ");
		}
		else if (line.rfind("AttachToExistingEntity: ", 0) == 0)
		{
			localAttachStr = extractValue(line, "AttachToExistingEntity: ");
		}
		else if (line.rfind("CreateNewEntity: ", 0) == 0)
		{
			localCreateStr = extractValue(line, "CreateNewEntity: ");
		}
		else if (line.rfind("TargetEntityName: ", 0) == 0)
		{
			localTargetName = extractValue(line, "TargetEntityName: ");
		}
		else if (line.rfind("TargetEntityId: ", 0) == 0)
		{
			localTargetId = extractValue(line, "TargetEntityId: ");
		}
		else if (line.rfind("AttachToExistingInstance: ", 0) == 0)
		{
			localAttachInstanceStr = extractValue(line, "AttachToExistingInstance: ");
		}
		else if (line.rfind("TargetInstanceName: ", 0) == 0)
		{
			localTargetInstanceName = extractValue(line, "TargetInstanceName: ");
		}
	}

	// Convert local text variables to the final struct types
	config.className = localClassName;
	config.attachToExistingEntity = (localAttachStr == "true");
	config.createNewEntity = (localCreateStr == "true");
	config.targetEntityName = localTargetName;
	try { config.targetEntityId = static_cast<unsigned int>(std::stoul(localTargetId)); }
	catch (...) { config.targetEntityId = 0; }
	config.attachToExistingInstance = (localAttachInstanceStr == "true");
	config.targetInstanceName = localTargetInstanceName;

	return config;
}

namespace
{
	// Match a serialized component target either by stable entity id or by source path
	// when older project data does not yet have ids.
	bool MatchesComponentOwner(const Entity& object, unsigned int entityId, const std::filesystem::path& sourcePath)
	{
		return entityId != 0
			? object.Id() == entityId
			: object.SourcePath() == sourcePath.string();
	}

	std::string WithoutPathSeparators(const std::string& value)
	{
		std::string compact;
		compact.reserve(value.size());
		for (const char character : value)
		{
			if (character != '/' && character != '\\')
			{
				compact.push_back(character);
			}
		}
		return compact;
	}

	std::string PortableAnimationPathKey(const std::string& value)
	{
		std::string normalized = value;
		std::replace(normalized.begin(), normalized.end(), '\\', '/');
		std::transform(normalized.begin(), normalized.end(), normalized.begin(),
			[](unsigned char character) { return static_cast<char>(std::tolower(character)); });
		const std::string assetsMarker = "assets/";
		const std::size_t assetsPosition = normalized.find(assetsMarker);
		if (assetsPosition != std::string::npos)
		{
			return normalized.substr(assetsPosition + assetsMarker.size());
		}
		return normalized;
	}

	std::string ResolveSavedAnimationSource(Entity& entity, const std::string& savedAnimationSource)
	{
		const Animations* animations = entity.GetComponent<Animations>();
		if (!animations || savedAnimationSource.empty())
		{
			return savedAnimationSource;
		}

		const std::string portableSavedSource = PortableAnimationPathKey(savedAnimationSource);
		for (const std::string& animationSource : animations->Names())
		{
			if (animationSource == savedAnimationSource ||
				PortableAnimationPathKey(animationSource) == portableSavedSource ||
				WithoutPathSeparators(animationSource) == WithoutPathSeparators(savedAnimationSource))
			{
				return animationSource;
			}
		}
		return savedAnimationSource;
	}

	void ApplyCutsceneFirstFrame(Scene& scene)
	{
		if (scene.Cutscene().animationTracks.empty())
		{
			return;
		}

		for (const std::unique_ptr<Entity>& object : scene.Objects())
		{
			if (object && object->GetMesh() && object->GetMesh()->Skinned())
			{
				object->RemoveComponent<EntityStateMachine>();
				object->RemoveComponent<Animations>();
				if (!object->GetCutsceneAnimator())
					object->AddComponent<CutsceneAnimator>(object->GetMesh());
			}
		}

		for (CutsceneAnimationTrack& track : scene.Cutscene().animationTracks)
		{
			if (track.startTime > 0.0f)
			{
				continue;
			}

			Entity* entity = nullptr;
			for (const std::unique_ptr<Entity>& object : scene.Objects())
			{
				if (object && object->Id() == track.entityId)
				{
					entity = object.get();
					break;
				}
			}
			CutsceneAnimator* cutsceneAnimator = entity ? entity->GetCutsceneAnimator() : nullptr;
			Animator* animator = cutsceneAnimator ? cutsceneAnimator->GetAnimator() : nullptr;
			if (!cutsceneAnimator || !animator)
			{
				continue;
			}
			const int clipIndex = cutsceneAnimator->FindAnimationIndex(track.animationName);
			if (clipIndex >= 0)
			{
				track.animationName = cutsceneAnimator->AnimationNames()[static_cast<std::size_t>(clipIndex)];
				animator->EvaluateClipAt(clipIndex, 0.0f, track.loop);
			}
		}
	}
}

SceneManager::~SceneManager() = default;

// Lifecycle and state reset
Scene* SceneManager::startUp()
{
	m_appliedNewClassConfigurationOnStartup = false;

	// check for new game code
	// load congiguration
	std::filesystem::path pendingConfigurationPath = Root::Current().Projects().PendingClassConfigurationPath();
	BootLog::WriteProfiler("Project boot profiler: reading pending class configuration");
	NewClassConfiguration configuration = loadConfiguration(pendingConfigurationPath.string());
	BootLog::WriteProfiler("Project boot profiler: pending class configuration read");

	Scene* activeLevel = m_activeLevel;
	if (!activeLevel)
	{
		return m_activeLevel;
	}

	auto attachComponent = [&](Entity& entity) -> bool
	{
		if (Component* existing = entity.GetComponentByName(configuration.className))
		{
			(void)existing;
			return true;
		}

		std::unique_ptr<Component> component = ComponentFactory::Instance().Create(configuration.className, entity);
		if (!component)
		{
			std::cerr << "Error: Unknown component type '" << configuration.className << "'.\n";
			return false;
		}

		TriggerSphere* baseTrigger = nullptr;
		for (Component* candidate : entity.Components())
		{
			if (candidate && std::string(candidate->Name()) == "TriggerSphere")
			{
				baseTrigger = dynamic_cast<TriggerSphere*>(candidate);
				break;
			}
		}
		if (baseTrigger)
		{
			if (auto* specializedTrigger = dynamic_cast<TriggerSphere*>(component.get()))
			{
				specializedTrigger->SetRadius(baseTrigger->Radius());
				specializedTrigger->SetPositionOffset(baseTrigger->PositionOffset());
				specializedTrigger->SetEnabled(baseTrigger->Enabled());
			}
		}
		Component* attached = entity.AddComponent(std::move(component));
		if (!attached)
			return false;
		if (baseTrigger)
			entity.RemoveComponent(baseTrigger);
		return true;
	};

	// add new entity or update existing
	if (configuration.createNewEntity)
	{
		// Create entity
		auto newEntity = std::make_unique<Entity>();
		newEntity.get()->SetName(configuration.className);
		Entity* entity = activeLevel->AddObject(std::move(newEntity));

		if (entity)
		{
			m_appliedNewClassConfigurationOnStartup = attachComponent(*entity);
		}
	}
	else if (configuration.attachToExistingEntity
		&& (configuration.targetEntityId != 0 || !configuration.targetEntityName.empty()))
	{
		for (const std::unique_ptr<Entity>& entity : activeLevel->Objects())
		{
			const bool matchesTarget = entity && (configuration.targetEntityId != 0
				? entity->Id() == configuration.targetEntityId
				: entity->Name() == configuration.targetEntityName
					|| (configuration.targetEntityName == "GameManager"
						&& activeLevel->IsGameManagerEntity(*entity)));
			if (!matchesTarget)
			{
				continue;
			}

			m_appliedNewClassConfigurationOnStartup = attachComponent(*entity);
			break;
		}
	}
	else if (configuration.attachToExistingInstance && !configuration.targetInstanceName.empty())
	{
		if (InstanceDefinition* definition = Root::Current().Spawns().FindDefinition(configuration.targetInstanceName))
		{
			const bool alreadyAttached = std::find(definition->componentTypes.begin(),
				definition->componentTypes.end(), configuration.className) != definition->componentTypes.end();
			const std::vector<std::string> registeredNames = ComponentFactory::Instance().Names();
			const bool registered = std::find(registeredNames.begin(), registeredNames.end(),
				configuration.className) != registeredNames.end();
			if (!alreadyAttached && !registered)
			{
				std::cerr << "Error: Unknown component type '" << configuration.className << "'.\n";
			}
			else
			{
				if (!alreadyAttached) definition->componentTypes.push_back(configuration.className);
				m_appliedNewClassConfigurationOnStartup = true;
			}
		}
	}

	// ************ start up the active scene *************

	// Choose the active scene from startup config first, then fall back to the first
	// created scene if the configured one does not exist.
	if (!m_activeLevel)
	{
		if (!m_startupLevelName.empty())
		{
			m_activeLevel = FindLevel(m_startupLevelName);
		}
		if (!m_activeLevel && !m_levels.empty())
		{
			m_activeLevel = m_levels.front().get();
		}
	}

	if (m_activeLevel)
	{
		// Scene startup is delegated to the currently active scene.
		BootLog::WriteProfiler("Project boot profiler: starting active scene '" + m_activeLevel->Name() + "'");
		m_activeLevel->startUp();
		BootLog::WriteProfiler("Project boot profiler: active scene started");

		// Build the collision-world representation only after the active scene's
		// entities have initialized their meshes and transforms.
		BootLog::WriteProfiler("Project boot profiler: registering scene with physics world");
		PhysicsWorld::Instance().RegisterScene(*m_activeLevel);
		BootLog::WriteProfiler("Project boot profiler: scene registered with physics world");
	}

	// Persist a successful handoff in both the editor and game runtime. Keep the
	// configuration file if saving fails so the attachment can be retried.
	if (m_appliedNewClassConfigurationOnStartup)
	{
		const std::filesystem::path projectPath = Root::Current().Projects().CurrentProjectPath();
		if (!projectPath.empty() && Root::Current().Projects().SaveProject(projectPath, *this))
		{
			std::error_code removeEc;
			std::filesystem::remove(pendingConfigurationPath, removeEc);
		}
	}

	return m_activeLevel;
}

void SceneManager::Clear()
{
	if (Root::HasCurrent())
	{
		// PathedCamera stores a non-owning target pointer. Invalidate it before
		// clearing levels destroys the entity and its Mesh.
		Root::Current().Render().ClearPathedCameraTarget();
	}
	// PhysicsWorld stores non-owning entity pointers, so clear its scene-bound
	// representation before destroying the scene entities below.
	PhysicsWorld::Instance().Clear();

	// Reset all scene-manager state to a fresh startup baseline.
	m_levels.clear();
	m_sceneKinds.clear();
	m_activeLevel = nullptr;
	m_editorTransformSnapshots.clear();
	m_startupLevelName.clear();
}

//Scene creation and lookup
Scene* SceneManager::CreateLevel(std::string name)
{
	// Levels and cutscenes share the same storage; only the recorded kind differs.
	std::unique_ptr<Scene> level = std::make_unique<Scene>(std::move(name));
	Scene* rawLevel = level.get();
	m_levels.push_back(std::move(level));
	m_sceneKinds[rawLevel->Name()] = SceneKind::Level;
	if (!m_activeLevel)
	{
		m_activeLevel = rawLevel;
	}
	return rawLevel;
}

Scene* SceneManager::CreateCutscene(std::string name)
{
	std::unique_ptr<Scene> level = std::make_unique<Scene>(std::move(name));
	Scene* rawLevel = level.get();
	m_levels.push_back(std::move(level));
	m_sceneKinds[rawLevel->Name()] = SceneKind::Cutscene;
	if (!m_activeLevel)
	{
		m_activeLevel = rawLevel;
	}
	return rawLevel;
}

bool SceneManager::RenameLevel(const std::string& name, const std::string& newName)
{
	Scene* scene = FindLevel(name);
	if (!scene || IsMainMenuScene(name) || newName.empty() || IsMainMenuScene(newName) || FindLevel(newName))
		return false;
	if (newName.find_first_not_of(" ") == std::string::npos ||
		!std::all_of(newName.begin(), newName.end(), [](unsigned char c)
			{ return std::isalnum(c) || c == ' ' || c == '-' || c == '_'; }))
		return false;

	const SceneKind kind = SceneKindFor(name);
	m_sceneKinds.insert_or_assign(newName, kind);
	m_sceneKinds.erase(name);
	if (m_startupLevelName == name)
		m_startupLevelName = newName;
	scene->SetName(newName);
	return true;
}

bool SceneManager::RemoveLevel(const std::string& name)
{
	if (IsMainMenuScene(name))
		return false;
	const auto entry = std::find_if(m_levels.begin(), m_levels.end(), [&name](const auto& scene)
		{ return scene && scene->Name() == name; });
	if (entry == m_levels.end())
		return false;

	Scene& removed = **entry;
	Scene* fallback = FindLevel(m_startupLevelName);
	if (fallback == &removed || !fallback || IsMainMenuScene(fallback->Name()))
	{
		fallback = nullptr;
		for (const auto& scene : m_levels)
		{
			if (!scene || scene.get() == &removed)
				continue;
			if (!fallback)
				fallback = scene.get();
			if (SceneKindFor(scene->Name()) == SceneKind::Level && !IsMainMenuScene(scene->Name()))
			{
				fallback = scene.get();
				break;
			}
		}
	}

	const bool wasActive = m_activeLevel == &removed;
	if (Root::HasCurrent())
	{
		Root& root = Root::Current();
		if (wasActive)
		{
			root.Render().ClearPathedCameraTarget();
			root.SetCutscenePreviewCamera(false);
			root.Render().SetEditorMode();
		}
		root.Spawns().DespawnRuntimeInstances(removed);
	}
	for (const auto& entity : removed.Objects())
		m_editorTransformSnapshots.erase(entity.get());

	if (m_startupLevelName == name)
		m_startupLevelName = fallback ? fallback->Name() : std::string{};
	if (wasActive)
	{
		if (fallback)
		{
			SetActiveLevel(fallback->Name());
			PhysicsWorld::Instance().RegisterScene(*fallback);
		}
		else
		{
			PhysicsWorld::Instance().Clear();
			m_activeLevel = nullptr;
			if (Root::HasCurrent())
				Root::Current().FrontEnd().EditorGUI().CameraPath().Clear();
		}
	}
	m_sceneKinds.erase(removed.Name());
	m_levels.erase(entry);
	return true;
}

Scene* SceneManager::FindLevel(const std::string& name) const
{
	for (const std::unique_ptr<Scene>& level : m_levels)
	{
		if (level && level->Name() == name)
		{
			return level.get();
		}
	}
	return nullptr;
}

bool SceneManager::SetActiveLevel(const std::string& name)
{
	Scene* level = FindLevel(name);
	if (!level)
	{
		return false;
	}

	Scene* previousLevel = m_activeLevel;
	if (previousLevel != level)
	{
		// The current PhysicsWorld represents one active scene at a time. Its
		// colliders will be repopulated when the new scene is registered.
		PhysicsWorld::Instance().Clear();
	}
	if (previousLevel && previousLevel != level && Root::HasCurrent())
	{
		previousLevel->CameraSystem().SetPath(
			Root::Current().FrontEnd().EditorGUI().CameraPath().Data());
	}

	m_activeLevel = level;
	m_activeLevel->EnsureCameraSystemStarted();
	if (Root::HasCurrent())
	{
		// The path editor is a view onto the active scene's camera points.
		Root::Current().FrontEnd().EditorGUI().CameraPath().Data() =
			m_activeLevel->CameraSystem().Path();
	}
	if (SceneKindFor(m_activeLevel->Name()) == SceneKind::Cutscene)
	{
		ApplyCutsceneFirstFrame(*m_activeLevel);
	}
	return true;
}

void SceneManager::SetSceneKind(const std::string& name, SceneKind kind)
{
	m_sceneKinds[name] = kind;
}

SceneManager::SceneKind SceneManager::SceneKindFor(const std::string& name) const
{
	const std::unordered_map<std::string, SceneKind>::const_iterator it = m_sceneKinds.find(name);
	if (it != m_sceneKinds.end())
	{
		return it->second;
	}
	return SceneKind::Level;
}

bool SceneManager::IsMainMenuScene(const std::string& name) const
{
	return name == "MainMenu";
}

std::vector<std::string> SceneManager::SceneNames(SceneKind kind) const
{
	std::vector<std::string> names;
	for (const std::unique_ptr<Scene>& level : m_levels)
	{
		if (level && SceneKindFor(level->Name()) == kind)
		{
			names.push_back(level->Name());
		}
	}
	return names;
}

// Project state serialization
void SceneManager::AppendProjectState(std::string& contents) const
{
	// Only persist startup state when it has been configured.
	if (m_startupLevelName.empty())
	{
		return;
	}

	contents += "startuplevel;";
	contents += m_startupLevelName;
	contents += "\n";
}

void SceneManager::ApplyProjectState(const std::string& startupLevelName)
{
	m_startupLevelName = startupLevelName;
}

void SceneManager::ApplyProjectState(
	const std::vector<ProjectStateData::PendingLevel>& pendingLevels,
	const std::vector<ProjectStateData::PendingController>& pendingControllers,
	const std::vector<ProjectStateData::PendingComponent>& pendingComponents)
{
	// Project restore needs to resolve level references before applying component data.
	const std::function<Scene*(const std::string&)> findOrCreateLevel = [this](const std::string& levelName) -> Scene*
	{
		if (Scene* level = FindLevel(levelName))
		{
			return level;
		}
		return CreateLevel(levelName);
	};

	BootLog::WriteProfiler("Project boot profiler: restoring saved controllers");
	for (const ProjectStateData::PendingController& pendingController : pendingControllers)
	{
		BootLog::PumpDisplay();
		Scene* level = findOrCreateLevel(pendingController.levelName);
		if (!level)
		{
			continue;
		}

		for (const std::unique_ptr<Entity>& object : level->Objects())
		{
			BootLog::PumpDisplay();
			if (!object || !MatchesComponentOwner(*object, pendingController.entityId, pendingController.sourcePath))
			{
				continue;
			}
			if (SceneKindFor(level->Name()) == SceneKind::Cutscene)
			{
				continue;
			}

			if (pendingController.playerControlled)
			{
				const ComponentState::Record legacy{ "PlayerController",
					std::to_string(pendingController.moveSpeed), std::to_string(pendingController.turnSpeed) };
				auto component = ComponentFactory::Instance().Create(legacy.front(), *object);
				if (component && component->RestoreLegacyProperties(legacy))
					object->AddComponent(std::move(component));
				else
					object->unresolvedComponents.push_back(legacy);
			}
			else
			{
				if (!object->GetController())
				{
					object->AddComponent<Controller>();
				}
					if (Controller* controller = object->GetController())
					{
						controller->SetMoveSpeed(pendingController.moveSpeed);
					}
				}
		}
	}

	BootLog::WriteProfiler("Project boot profiler: saved controllers restored");
	// Cutscene animation is deliberately separate from gameplay state. Attach
	// the animation-only component to skinned cutscene entities as part of
	// scene restoration; it does not need gameplay component serialization.
	BootLog::WriteProfiler("Project boot profiler: attaching cutscene animators");
	for (const std::unique_ptr<Scene>& scene : m_levels)
	{
		BootLog::PumpDisplay();
		if (!scene || SceneKindFor(scene->Name()) != SceneKind::Cutscene)
		{
			continue;
		}
		for (const std::unique_ptr<Entity>& object : scene->Objects())
		{
			BootLog::PumpDisplay();
			if (object && object->GetMesh() && object->GetMesh()->Skinned())
			{
				object->RemoveComponent<EntityStateMachine>();
				object->RemoveComponent<Animations>();
				if (!object->GetCutsceneAnimator())
					object->AddComponent<CutsceneAnimator>(object->GetMesh());
			}
		}
	}

	BootLog::WriteProfiler("Project boot profiler: cutscene animators attached");
	// Graphs resolve their clip references against the independently saved component.
	for (const auto& pending : pendingComponents)
	{
		if (pending.type != "gamecomponent" || pending.componentClassName != "Animations")
			continue;
		Scene* level = findOrCreateLevel(pending.levelName);
		if (!level || SceneKindFor(level->Name()) == SceneKind::Cutscene)
			continue;
		for (const auto& object : level->Objects())
		{
			if (!object || !MatchesComponentOwner(*object, pending.entityId, pending.sourcePath))
				continue;
			Animations* animations = object->GetComponent<Animations>();
			if (!animations)
				animations = object->AddComponent<Animations>(object->GetMesh());
			RestorePositionClips(*animations, pending.componentRecord);
		}
	}
	for (const ProjectStateData::PendingComponent& pendingComponent : pendingComponents)
	{
		BootLog::PumpDisplay();
		Scene* level = findOrCreateLevel(pendingComponent.levelName);
		if (!level)
		{
			continue;
		}

		for (const std::unique_ptr<Entity>& object : level->Objects())
		{
			BootLog::PumpDisplay();
			if (!object || !MatchesComponentOwner(*object, pendingComponent.entityId, pendingComponent.sourcePath))
			{
				continue;
			}
			if (SceneKindFor(level->Name()) == SceneKind::Cutscene)
			{
				const auto& record = pendingComponent.componentRecord;
				if (!record.empty() && !object->GetComponentByName(record.front()))
					object->unresolvedComponents.push_back(record);
				continue;
			}

			if (pendingComponent.type == "gamecomponent")
			{
				const auto& record = pendingComponent.componentRecord;
				if (record.size() > 1 && record[1] == ComponentState::Marker)
				{
					Component* existing = object->GetComponentByName(record.front());
					auto created = existing ? nullptr : ComponentFactory::Instance().Create(record.front(), *object);
					Component* target = existing ? existing : created.get();
					if (target && ComponentState::Restore(*target, record))
					{
						if (created)
							object->AddComponent(std::move(created));
					}
					else
					{
						object->unresolvedComponents.push_back(record);
						Root::Current().Debugger().LogMessage("Could not restore " + object->Name() + " / " + record.front());
					}
					continue;
				}
				if (!object->GetComponentByName(pendingComponent.componentClassName))
				{
					std::unique_ptr<Component> component = ComponentFactory::Instance().Create(pendingComponent.componentClassName, *object);
					if (component)
					{
						if (auto* sounds = dynamic_cast<Sounds*>(component.get()))
						{
							for (const auto& [state, event] : pendingComponent.soundEvents)
								sounds->Add(state, { event.soundName, event.frame, event.volume, event.randomSample });
						}
						if (auto* trigger = dynamic_cast<TriggerSphere*>(component.get()))
						{
							if (pendingComponent.triggerRadius >= 0.0f) trigger->SetRadius(pendingComponent.triggerRadius);
							trigger->SetEnabled(pendingComponent.triggerEnabled);
							trigger->SetDebugDrawEnabled(pendingComponent.triggerDebugDraw);
							trigger->SetPositionOffset(pendingComponent.triggerPositionOffset);
							trigger->SetModes(pendingComponent.triggerModes);
							trigger->SetActorComponentFilter(pendingComponent.triggerActorComponentFilter);
						}
						if (auto* hitbox = dynamic_cast<Hitbox*>(component.get()))
						{
							hitbox->SetShape(static_cast<PhysicsColliderShape>(pendingComponent.hitboxShape));
							hitbox->SetRadius(pendingComponent.hitboxRadius);
							hitbox->SetBoneName(pendingComponent.hitboxBoneName);
							hitbox->SetDrawEnabled(pendingComponent.hitboxDrawEnabled);
							hitbox->SetDamage(pendingComponent.hitboxDamage);
							hitbox->SetActiveStart(pendingComponent.hitboxActiveStart);
							hitbox->SetActiveEnd(pendingComponent.hitboxActiveEnd);
						}
						if (auto* pickup = dynamic_cast<Pickup*>(component.get()))
						{
							pickup->SetEnabled(pendingComponent.pickupEnabled);
							pickup->SetAttachmentSocketName(pendingComponent.pickupSocketName);
							pickup->SetAttachmentPositionOffset(pendingComponent.pickupPositionOffset);
							pickup->SetAttachmentRotationOffset(pendingComponent.pickupRotationOffset);
						}
						if (auto* particles = dynamic_cast<ParticleSystem*>(component.get()))
						{
							particles->SetEmissionRate(pendingComponent.particleEmissionRate);
							particles->SetMaxParticles(pendingComponent.particleMaxParticles);
							particles->SetLifetime(pendingComponent.particleLifetime);
							particles->SetParticleSize(pendingComponent.particleSize);
							particles->SetInitialVelocity(pendingComponent.particleInitialVelocity);
							particles->SetGravity(pendingComponent.particleGravity);
							particles->SetStartColor(pendingComponent.particleStartColor);
							particles->SetEndColor(pendingComponent.particleEndColor);
							particles->SetLooping(pendingComponent.particleLooping);
							particles->SetEndParticleSize(pendingComponent.particleEndSize);
							particles->SetVelocitySpread(pendingComponent.particleVelocitySpread);
							particles->SetRadialSpeed(pendingComponent.particleRadialSpeed);
							particles->SetEmissionShape(static_cast<ParticleEmissionShape>(pendingComponent.particleEmissionShape));
							particles->SetEmissionRadius(pendingComponent.particleEmissionRadius);
							particles->SetEmissionBoxExtents(pendingComponent.particleEmissionBoxExtents);
							particles->SetBlendMode(static_cast<ParticleBlendMode>(pendingComponent.particleBlendMode));
							particles->SetSimulationSpace(static_cast<ParticleSimulationSpace>(pendingComponent.particleSimulationSpace));
							particles->RestorePreset(static_cast<ParticlePreset>(pendingComponent.particlePreset));
						}
						if (component->RestoreLegacyProperties(record))
							object->AddComponent(std::move(component));
						else if (!record.empty())
							object->unresolvedComponents.push_back(record);
					}
					else if (!record.empty())
					{
						object->unresolvedComponents.push_back(record);
						Root::Current().Debugger().LogMessage("Unregistered component " + object->Name() + " / " + record.front());
					}
				}
			}
			else if (pendingComponent.type == "entitystate")
			{
				const Mesh* mesh = object->GetMesh();
				// Older projects saved empty state machines that were added automatically.
				if (!pendingComponent.hasSeparateMedia && mesh && !mesh->HasSkeleton() && !pendingComponent.keepEmptyEntityStateMachine
					&& pendingComponent.initialState.empty() && pendingComponent.entityStateStates.empty()
					&& pendingComponent.entityStateTransitions.empty())
					continue;

				if (!pendingComponent.hasSeparateMedia && mesh && !object->GetComponent<Animations>())
					object->AddComponent<Animations>(object->GetMesh());
				if (!object->GetComponent<EntityStateMachine>())
				{
					object->AddComponent<EntityStateMachine>();
				}

				if (EntityStateMachine* entityStateMachine = object->GetComponent<EntityStateMachine>())
				{
					for (const ProjectStateData::PendingComponent::EntityStateData& state : pendingComponent.entityStateStates)
					{
						BootLog::PumpDisplay();
						const bool waitForCompletion = state.waitForCompletion || std::any_of(
							pendingComponent.entityStateTransitions.begin(), pendingComponent.entityStateTransitions.end(),
							[&state](const auto& transition)
							{
								return transition.from == state.name && transition.waitForCurrentStateComplete;
							});
						const bool added = entityStateMachine->AddState(
							state.name,
							ResolveSavedAnimationSource(*object, state.animationName),
							state.blocksMovement,
							state.blocksInput,
							state.useAnimationSequence,
							[&object, &state]()
							{
								std::vector<std::string> sequence;
								for (const std::string& animation : state.animationSequence)
									sequence.push_back(ResolveSavedAnimationSource(*object, animation));
								return sequence;
							}(),
							waitForCompletion,
							state.loop);
						if (added)
						{
							entityStateMachine->SetStateStartTransformAtEnd(
								entityStateMachine->States().size() - 1, state.startTransformAtEnd);
			entityStateMachine->SetStateSoundVolume(state.name, state.soundVolume);
			entityStateMachine->SetStateAnimationPartition(
				entityStateMachine->States().size() - 1,
				state.useAnimationPartition, state.partitionBoneName, state.partitionBelow);
							if (!state.transformAnimationName.empty())
								entityStateMachine->SetStateTransform(entityStateMachine->States().size() - 1, state.transformAnimationName);
							else
								entityStateMachine->SetStateTransform(entityStateMachine->States().size() - 1, state.useTransformAnimation,
									state.transformStartPosition, state.transformEndPosition, state.transformStartRotation,
									state.transformEndRotation, state.transformStartScale, state.transformEndScale,
									state.transformDuration);
						}
						for (const auto& event : state.soundEvents)
						{
							Sounds* sounds = object->GetComponent<Sounds>();
							if (!sounds)
								sounds = object->AddComponent<Sounds>();
							sounds->Add(state.name, { event.soundName, event.frame, event.volume, event.randomSample });
						}
					}
					entityStateMachine->SetInitialState(pendingComponent.initialState);

					for (const ProjectStateData::PendingComponent::EntityStateTransitionData& transition : pendingComponent.entityStateTransitions)
					{
						std::vector<EntityStateMachine::Condition> conditions;
						if (!transition.conditions.empty())
						{
							// Convert serialized state conditions back into live EntityStateMachine conditions.
							for (const ProjectStateData::PendingComponent::EntityStateConditionData& conditionData : transition.conditions)
							{
								EntityStateMachine::Condition condition;
								condition.left.type = static_cast<EntityStateMachine::OperandType>(conditionData.left.type);
								condition.left.SetSerializedValue(conditionData.left.constantValue);
								condition.left.componentName = conditionData.left.componentName;
								condition.left.memberName = conditionData.left.memberName;
								condition.comparator = static_cast<EntityStateMachine::Comparator>(conditionData.comparator);
								condition.right.type = static_cast<EntityStateMachine::OperandType>(conditionData.right.type);
								condition.right.SetSerializedValue(conditionData.right.constantValue);
								condition.right.componentName = conditionData.right.componentName;
								condition.right.memberName = conditionData.right.memberName;
								conditions.push_back(std::move(condition));
							}
						}
						else
						{
							EntityStateMachine::Condition condition;
							condition.left.type = static_cast<EntityStateMachine::OperandType>(transition.left.type);
							condition.left.SetSerializedValue(transition.left.constantValue);
							condition.left.componentName = transition.left.componentName;
							condition.left.memberName = transition.left.memberName;
							condition.comparator = static_cast<EntityStateMachine::Comparator>(transition.comparator);
							condition.right.type = static_cast<EntityStateMachine::OperandType>(transition.right.type);
							condition.right.SetSerializedValue(transition.right.constantValue);
							condition.right.componentName = transition.right.componentName;
							condition.right.memberName = transition.right.memberName;
							conditions.push_back(std::move(condition));
						}

						entityStateMachine->AddTransition(transition.from, transition.to, transition.blendSeconds, transition.waitForCurrentStateComplete, std::move(conditions));
					}
				}
			}
		}
	}

	BootLog::WriteProfiler("Project boot profiler: restoring default entity state machines");
	for (const std::unique_ptr<Scene>& scene : m_levels)
	{
		BootLog::PumpDisplay();
		if (!scene)
		{
			continue;
		}
		const bool pendingCutscene = std::any_of(
			pendingLevels.begin(), pendingLevels.end(),
			[&scene](const ProjectStateData::PendingLevel& pendingLevel)
			{
				return pendingLevel.name == scene->Name() && pendingLevel.isCutscene;
			});
		if (SceneKindFor(scene->Name()) == SceneKind::Cutscene || pendingCutscene)
		{
			continue;
		}
		for (const std::unique_ptr<Entity>& object : scene->Objects())
		{
			BootLog::PumpDisplay();
			Mesh* mesh = object ? object->GetMesh() : nullptr;
			if (mesh && mesh->HasSkeleton() && !object->GetComponent<Animations>()
				&& !object->GetComponent<EntityStateMachine>())
			{
				object->AddComponent<Animations>(mesh);
				object->AddComponent<EntityStateMachine>();
			}
		}
	}
	BootLog::WriteProfiler("Project boot profiler: default entity state machines restored");

	if (!pendingLevels.empty())
	{
		BootLog::WriteProfiler("Project boot profiler: applying saved active scene and weather");
		const Scene* activeLevel = nullptr;
		// Rebuild the scene kind map first, then re-activate the saved scene.
		for (const ProjectStateData::PendingLevel& pendingLevel : pendingLevels)
		{
			BootLog::PumpDisplay();
			if (pendingLevel.active)
			{
				activeLevel = FindLevel(pendingLevel.name);
				break;
			}
		}
		if (!activeLevel)
		{
			activeLevel = m_levels.front().get();
		}
		for (const ProjectStateData::PendingLevel& pendingLevel : pendingLevels)
		{
			BootLog::PumpDisplay();
			if (Scene* level = FindLevel(pendingLevel.name))
			{
				level->SetMusicPath(pendingLevel.musicPath);
				level->SetMusicVolume(pendingLevel.musicVolume);
				level->Weather().SetSettings(pendingLevel.weather);
			}
			SetSceneKind(pendingLevel.name, pendingLevel.isCutscene ? SceneKind::Cutscene : SceneKind::Level);
		}
		SetActiveLevel(activeLevel->Name());
	}
	BootLog::WriteProfiler("Project boot profiler: saved active scene and weather applied");
}

// Active scene access and other editor helpers
Scene* SceneManager::ActiveLevel()
{
	return m_activeLevel;
}

const Scene* SceneManager::ActiveLevel() const
{
	return m_activeLevel;
}

void SceneManager::ResetActiveLevelEntitiesToDefaultPosition()
{
	if (!m_activeLevel)
	{
		return;
	}

	for (const std::unique_ptr<Entity>& object : m_activeLevel->Objects())
	{
		if (object)
		{
			object->ResetToDefaultPosition();
		}
	}
}

void SceneManager::CaptureActiveLevelEditorTransforms()
{
	// Snapshot the current editor transform state so it can be restored after
	// gameplay/runtime edits are applied.
	m_editorTransformSnapshots.clear();
	if (!m_activeLevel)
	{
		return;
	}

	for (const std::unique_ptr<Entity>& object : m_activeLevel->Objects())
	{
		if (object)
		{
			m_editorTransformSnapshots[object.get()] = {
				object->Position(),
				object->Rotation(),
				object->Scale(),
			};
		}
	}
}

void SceneManager::RestoreActiveLevelEditorTransforms()
{
	if (!m_activeLevel)
	{
		return;
	}

	for (const std::unique_ptr<Entity>& object : m_activeLevel->Objects())
	{
		if (!object)
		{
			continue;
		}

		const std::unordered_map<Entity*, EditorTransformSnapshot>::const_iterator it = m_editorTransformSnapshots.find(object.get());
		if (it == m_editorTransformSnapshots.end())
		{
			continue;
		}

		object->SetRotation(it->second.rotation);
		object->SetScale(it->second.scale);
		object->Translate(it->second.position - object->Position());
	}

	m_editorTransformSnapshots.clear();
}

// Startupconfigurations
void SceneManager::SetStartupLevelName(std::string name)
{
	m_startupLevelName = std::move(name);
}

const std::string& SceneManager::StartupLevelName() const
{
	return m_startupLevelName;
}

bool SceneManager::AppliedNewClassConfigurationOnStartup() const
{
	return m_appliedNewClassConfigurationOnStartup;
}


