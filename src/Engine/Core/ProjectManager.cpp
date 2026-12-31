#include "Engine/Core/ProjectManager.h"

#include "Engine/Core/BootLog.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/FrontEndManager.h"
#include "Engine/UI/GameGUIManager.h"
#include "Engine/Core/FileSystem.h"
#include "Engine/Core/FileManager.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/ProjectStateSerializer.h"
#include "Engine/Core/SpawnManager.h"
#include "Engine/Core/FrameProfiler.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/InputManager.h"
#include "Engine/Core/PhysicsWorld.h"
#include "Engine/Core/Window.h"
#include <utility>
#include <algorithm>
#include <chrono>
#include <fstream>
#include <imgui.h>
#include <imgui_internal.h>
#include <sstream>
#include <unordered_set>
#include <unordered_map>
#include <map>
#include <vector>

namespace {
	bool EnsureProjectAudioDirectories(const std::filesystem::path& projectDirectory)
	{
		std::error_code error;
		for (const std::filesystem::path& directory : {
			std::filesystem::path("assets/audio/music"),
			std::filesystem::path("assets/audio/sfx") })
		{
			std::filesystem::create_directories(projectDirectory / directory, error);
			if (error)
				return false;
		}
		return true;
	}

	void SaveBuildProjectRootPreference(const std::filesystem::path& projectPath)
	{
#if defined(AQUANACT_PROJECT_ROOT_PREFERENCE_FILE) && !defined(AQUANACT_GAME)
		if (!Root::HasCurrent() || !Root::Current().State().IsEditorMode() || projectPath.empty())
		{
			return;
		}

		std::error_code error;
		const std::filesystem::path projectRoot =
			std::filesystem::absolute(projectPath, error).parent_path().lexically_normal();
		if (error)
		{
			return;
		}

		std::ofstream preferenceFile(AQUANACT_PROJECT_ROOT_PREFERENCE_FILE, std::ios::trunc);
		if (preferenceFile.is_open())
		{
			preferenceFile << projectRoot.string() << '\n';
			if (!preferenceFile)
			{
				Root::Current().Debugger().LogMessage(
					"Could not save the selected project root for the next CMake build.");
			}
		}
		else
		{
			Root::Current().Debugger().LogMessage(
				"Could not open the selected project root preference for the next CMake build.");
		}
#else
		(void)projectPath;
#endif
	}

	void AppendCurrentCameraState(std::string& contents)
	{
		const PathedCamera& gameCamera = Root::Current().Render().GetPathedCamera();
		const glm::vec3 gameCameraPosition = gameCamera.GetPosition();
		const glm::vec3 gameCameraFacing = gameCamera.GetFacing();
		contents += "gamecamera;";
		contents += std::to_string(gameCameraPosition.x) + ";" + std::to_string(gameCameraPosition.y) + ";" + std::to_string(gameCameraPosition.z) + ";";
		contents += std::to_string(gameCameraFacing.x) + ";" + std::to_string(gameCameraFacing.y) + ";" + std::to_string(gameCameraFacing.z) + ";";
		contents += "0;0;0;;0";
		contents += "\n";
	}

	void AppendImguiLayoutState(std::string& contents)
	{
		size_t imguiIniSize = 0;
		if (const char* imguiIniData = ImGui::SaveIniSettingsToMemory(&imguiIniSize))
		{
			contents += "imguilayout;";
			contents += ProjectStateSerializer::HexEncode(imguiIniData, imguiIniSize);
			contents += "\n";
		}
	}

	void AppendProjectStateSnapshot(std::string& contents, const std::filesystem::path& path,
		const SceneManager& SceneManager, bool includeGuiPreview = true)
	{
		ProjectStateSerializer::AppendLevelState(contents, path, SceneManager);
	Root::Current().Spawns().AppendProjectState(contents, path, SceneManager);
		for (const auto& [actionName, bindings] : Root::Current().InputActions().Bindings())
		{
			contents += "inputaction;";
			contents += ProjectStateSerializer::EscapeField(actionName);
			contents += ";";
			contents += std::to_string(bindings.size());
			for (const InputBinding& binding : bindings)
			{
				contents += ";";
				contents += std::to_string(static_cast<int>(binding.type)) + ";" +
					std::to_string(binding.code) + ";" +
					std::to_string(binding.joystick) + ";" +
					std::to_string(binding.scale) + ";" +
					std::to_string(binding.vector.x) + ";" +
					std::to_string(binding.vector.y) + ";" +
					std::to_string(static_cast<int>(binding.stick));
			}
			contents += "\n";
		}
		ProjectStateSerializer::AppendRenderState(contents, Root::Current().FrontEnd(), Root::Current().Render());
		SceneManager.AppendProjectState(contents);
		if (SceneManager.StartupLevelName().empty())
		{
			contents += "startuplevel;MainMenu\n";
		}
		Root::Current().FrontEnd().RuntimeGUI().AppendProjectState(contents, includeGuiPreview);
		AppendImguiLayoutState(contents);
	}

	std::string SavedProjectContent(const std::filesystem::path& path, const SceneManager& scenes)
	{
		std::string snapshot;
		AppendProjectStateSnapshot(snapshot, path, scenes, false);
		std::istringstream input(snapshot);
		std::string result, line;
		std::vector<std::string> unorderedRecords;
		while (std::getline(input, line))
		{
			// Compare authored state. The per-scene camera records already
			// contain the paths and parameters stored by the legacy records.
			if (line.starts_with("imguilayout;") || line.starts_with("editorview;")
				|| line.starts_with("debugwindows;") || line.starts_with("gameguiactive;")
				|| line.starts_with("gamecamera;") || line.starts_with("camerapath;")
				|| line.starts_with("camerapathsettings;"))
				continue;
			if (line.starts_with("inputaction;") || line.starts_with("gameguinewgame;"))
			{
				unorderedRecords.push_back(std::move(line));
				continue;
			}
			if (line.starts_with("Scene;") || line.starts_with("scenecamera;"))
			{
				auto fields = ProjectStateSerializer::SplitFields(line);
				if (fields.front() == "Scene")
					fields[2].clear(); // Switching the active editor scene is navigation.
				else
					// The camera can move while previewing the authored path.
					std::fill(fields.begin() + 2, fields.begin() + 8, std::string{});
				for (const auto& field : fields)
					result += ProjectStateSerializer::EscapeField(field) + ";";
				result += '\n';
			}
			else
				result += line + '\n';
		}
		std::sort(unorderedRecords.begin(), unorderedRecords.end());
		for (const auto& record : unorderedRecords)
			result += record + '\n';
		return result;
	}

	// Camera navigation and window layout describe the current view, not an edit.
	std::string EditableState(const std::string& snapshot)
	{
		std::istringstream input(snapshot);
		std::string state;
		std::string line;
		while (std::getline(input, line))
		{
			if (line.starts_with("enginecamera;") || line.starts_with("gamecamera;")
				|| line.starts_with("imguilayout;") || line.starts_with("debugwindows;")
				|| line.starts_with("editorview;"))
				continue;
			state += line;
			state += '\n';
		}
		return state;
	}

	// Apply transform and order edits to existing entities so their assets and
	// components stay live. Other edits use the full project restore path.
	bool RestoreEntityTransformsAndOrder(SceneManager& scenes,
		const std::string& current, const std::string& target)
	{
		struct ObjectState
		{
			std::vector<std::string> fields;
			std::size_t sceneIndex;
			unsigned int parentId = 0;
		};
		const auto readObjects = [](const std::string& snapshot, auto& objects)
		{
			std::istringstream input(EditableState(snapshot));
			std::string other, line;
			std::map<std::string, std::string> componentsByEntity;
			std::size_t sceneIndex = 0;
			while (std::getline(input, line))
			{
				if (line.starts_with("Scene;"))
					++sceneIndex;
				if (line.starts_with("object;"))
				{
					ObjectState object{ProjectStateSerializer::SplitFields(line), sceneIndex};
					// Current object records place parent directly after basecollider.
					auto& fields = object.fields;
					const std::size_t parentField = fields.at(19) == "gamemanager" ? 27 : 25;
					const bool explicitParent = fields.size() > parentField + 1 && fields[parentField - 2] == "basecollider"
						&& fields[parentField] == "parent";
					if (explicitParent)
					{
						object.parentId = static_cast<unsigned int>(std::stoul(fields[parentField + 1]));
						fields.erase(fields.begin() + parentField, fields.begin() + parentField + 2);
					}
					// A component record starts with its mesh owner and index.
					// Its optional localtransform marker reflects the transform,
					// so adding or removing it does not require a project reload.
					if (fields[1].empty())
					{
						const auto component = std::find(fields.begin() + parentField, fields.end(), "submeshcomponent");
						if (component != fields.end() && fields.end() - component >= 3)
						{
							if (!explicitParent)
								object.parentId = static_cast<unsigned int>(std::stoul(component[1]));
							if (fields.end() - component > 3 && component[3] == "localtransform")
								fields.erase(component + 3);
						}
					}
					objects.push_back(std::move(object));
				}
				else if (line.starts_with("component;"))
				{
					const auto fields = ProjectStateSerializer::SplitFields(line);
					componentsByEntity[fields.at(2)] += line + '\n';
				}
				else
					other += line + '\n';
			}
			// Entity reordering also changes the order of component records.
			// Keep component order within each entity, where it matters.
			for (const auto& entry : componentsByEntity)
				other += entry.second;
			return other;
		};
		std::vector<ObjectState> before, after;
		if (readObjects(current, before) != readObjects(target, after) || before.size() != after.size())
			return false;

		std::unordered_map<std::string, const ObjectState*> currentObjects;
		for (const auto& object : before)
			currentObjects.emplace(object.fields.at(11), &object);

		struct Change
		{
			Scene* scene;
			Entity* entity;
			Entity* parent;
			glm::vec3 position, rotation, scale;
			bool parentChanged;
			bool transformChanged;
		};
		std::vector<Change> changes;
		for (const auto& object : after)
		{
			const auto& fields = object.fields;
			const auto old = currentObjects.find(fields.at(11));
			if (old == currentObjects.end() || old->second->sceneIndex != object.sceneIndex
				|| fields[1] != old->second->fields[1]
				|| !std::equal(fields.begin() + 11, fields.end(),
					old->second->fields.begin() + 11, old->second->fields.end()))
				return false;
			Scene* scene = scenes.Levels().at(object.sceneIndex - 1).get();
			const auto id = std::stoul(fields[11]);
			const auto entity = std::find_if(scene->Objects().begin(), scene->Objects().end(),
				[id](const auto& entry) { return entry && entry->Id() == id; });
			if (entity == scene->Objects().end())
				return false;
			const auto vectorAt = [&fields](std::size_t index) {
				return glm::vec3(std::stof(fields[index]), std::stof(fields[index + 1]), std::stof(fields[index + 2]));
			};
			Entity* parent = nullptr;
			if (object.parentId != 0)
			{
				const auto foundParent = std::find_if(scene->Objects().begin(), scene->Objects().end(),
					[&object](const auto& entry) { return entry && entry->Id() == object.parentId; });
				if (foundParent == scene->Objects().end())
					return false;
				parent = foundParent->get();
			}
			const bool parentChanged = object.parentId != old->second->parentId;
			if (parentChanged && !(*entity)->ParentSocketName().empty())
				return false;
			changes.push_back({scene, entity->get(), parent, vectorAt(2), vectorAt(5), vectorAt(8), parentChanged,
				!std::equal(fields.begin() + 2, fields.begin() + 11, old->second->fields.begin() + 2)});
		}

		Scene* previousScene = nullptr;
		std::size_t index = 0;
		std::unordered_set<Entity*> physicsUpdates;
		// Detach changing links first so reversing multiple links cannot create
		// a temporary cycle while rebuilding the previously valid hierarchy.
		for (const Change& change : changes)
			if (change.parentChanged)
				change.entity->Detach(false);
		for (const Change& change : changes)
		{
			if (change.scene != previousScene)
				index = 0;
			Entity& entity = *change.entity;
			auto& objects = change.scene->Objects();
			if (objects[index].get() != &entity)
				change.scene->ReorderObject(entity, *objects[index], false);
			if (change.parentChanged && change.parent)
				entity.AttachTo(*change.parent, change.position, change.rotation);
			if (change.transformChanged || change.parentChanged)
			{
				entity.Translate(change.position - entity.Position());
				entity.SetRotation(change.rotation);
				entity.SetScale(change.scale);
				entity.SetDefaultPosition(change.position);
				entity.SetDefaultRotation(change.rotation);
				if (change.scene == scenes.ActiveLevel())
				{
					physicsUpdates.insert(&entity);
				}
			}
			previousScene = change.scene;
			++index;
		}
		for (Entity* entity : physicsUpdates)
			PhysicsWorld::Instance().Update(*entity);
		return true;
	}

	void MaterializePendingLevels(SceneManager& SceneManager, const std::vector<ProjectStateData::PendingLevel>& pendingLevels)
	{
		BootLog::WriteProfiler("Project boot profiler: clearing previous scene state");
		SceneManager.Clear();
		unsigned int highestSavedId = 0;
		for (const auto& level : pendingLevels)
			for (const auto& object : level.objects)
				highestSavedId = std::max(highestSavedId, object.id);
		Entity::ReserveIdsThrough(highestSavedId);

		std::unordered_set<unsigned int> restoredIds;
		const auto restoreId = [&restoredIds](Entity& entity, unsigned int savedId)
		{
			if (savedId == 0)
				return;
			if (restoredIds.insert(savedId).second)
				entity.SetId(savedId);
			else
				Root::Current().Debugger().LogMessage(
					"Duplicate saved entity ID for '" + entity.Name() + "'. Assigned a new ID.");
		};

		for (const auto& pendingLevel : pendingLevels)
		{
			BootLog::PumpDisplay();
			Root::Current().Debugger().LogProjectLoadStatus("Creating scene '" + pendingLevel.name + "'");
			BootLog::WriteProfiler("Project boot profiler: creating scene '" + pendingLevel.name + "'");
			const auto sceneMaterializationStart = std::chrono::steady_clock::now();
			Root::Current().Debugger().LogTagged("ProjectLoad", "Materializing scene: " + pendingLevel.name);
			Scene* Scene = pendingLevel.isCutscene
				? SceneManager.CreateCutscene(pendingLevel.name)
				: SceneManager.CreateLevel(pendingLevel.name);
			if (!Scene)
			{
				continue;
			}
			SceneManager.SetSceneKind(pendingLevel.name, pendingLevel.isCutscene ? SceneManager::SceneKind::Cutscene : SceneManager::SceneKind::Level);
			Scene->Cutscene() = pendingLevel.cutscene;
			LightingManager& lighting = Scene->Lights();
			if (pendingLevel.hasSunLight)
			{
				if (!pendingLevel.sunLight.name.empty())
					lighting.SunLight().name = pendingLevel.sunLight.name;
				lighting.SunLight().direction = pendingLevel.sunLight.direction;
				lighting.SunLight().color = pendingLevel.sunLight.color;
				lighting.SunLight().intensity = pendingLevel.sunLight.intensity;
				lighting.SunLight().ambient = pendingLevel.sunLight.ambient;
				lighting.SunLight().castsShadows = pendingLevel.sunLight.castsShadows;
				lighting.SetShadowsEnabled(pendingLevel.sunLight.shadowsEnabled);
			}
			lighting.PointLights().clear();
			for (const ProjectStateData::PointLightData& pointLightData : pendingLevel.pointLights)
			{
				BootLog::PumpDisplay();
				PointLight& pointLight = lighting.AddPointLight();
				if (!pointLightData.name.empty())
					pointLight.name = pointLightData.name;
				pointLight.position = pointLightData.position;
				pointLight.color = pointLightData.color;
				pointLight.intensity = pointLightData.intensity;
				pointLight.ambient = pointLightData.ambient;
				pointLight.SetRadius(pointLightData.radius);
				pointLight.radiusFade = pointLightData.radiusFade;
				pointLight.constant = pointLightData.constant;
				pointLight.linear = pointLightData.linear;
				pointLight.quadratic = pointLightData.quadratic;
				pointLight.castsShadows = pointLightData.castsShadows;
			}
			lighting.SpotLights().clear();
			for (const ProjectStateData::SpotLightData& spotLightData : pendingLevel.spotLights)
			{
				BootLog::PumpDisplay();
				SpotLight& spotLight = lighting.AddSpotLight();
				if (!spotLightData.name.empty())
					spotLight.name = spotLightData.name;
				spotLight.position = spotLightData.position;
				spotLight.direction = glm::length(spotLightData.direction) > 0.001f
					? glm::normalize(spotLightData.direction) : glm::vec3(0.0f, -1.0f, 0.0f);
				spotLight.color = spotLightData.color;
				spotLight.intensity = spotLightData.intensity;
				spotLight.ambient = spotLightData.ambient;
				spotLight.SetRadius(spotLightData.radius);
				spotLight.radiusFade = spotLightData.radiusFade;
				spotLight.SetAngles(spotLightData.innerAngle, spotLightData.outerAngle);
				spotLight.constant = spotLightData.constant;
				spotLight.linear = spotLightData.linear;
				spotLight.quadratic = spotLightData.quadratic;
				spotLight.castsShadows = spotLightData.castsShadows;
			}
			if (pendingLevel.isMainMenu)
			{
				SceneManager.SetSceneKind(pendingLevel.name, SceneManager::SceneKind::Cutscene);
			}

			const bool hasExplicitManager = std::any_of(pendingLevel.objects.begin(), pendingLevel.objects.end(),
				[](const auto& object) { return object.isGameManager; });
			bool loadedGameManager = false;
			for (const auto& pendingObject : pendingLevel.objects)
			{
				BootLog::PumpDisplay();
				// Older scenes identify their manager by its generated name.
				const bool legacyManager = !hasExplicitManager && pendingObject.sourcePath.empty() &&
					(pendingObject.name == "GameManager" || pendingObject.name == Scene->GameManagerEntityName());
				if (pendingObject.isGameManager || legacyManager)
				{
					if (loadedGameManager)
						continue;
					loadedGameManager = true;
					if (Entity* gameManager = Scene->GameManagerEntity())
					{
						restoreId(*gameManager, pendingObject.id);
						if (pendingObject.isGameManager)
							gameManager->SetName(pendingObject.name);
						continue;
					}
				}

				const std::string objectLabel = pendingObject.name.empty()
					? pendingObject.sourcePath.filename().string() : pendingObject.name;
				Root::Current().Debugger().LogProjectLoadStatus(
					"Creating entity '" + objectLabel + "' in scene '" + pendingLevel.name + "'");
				BootLog::WriteProfiler("Project boot profiler: constructing entity '" + objectLabel + "'");
				const auto entityConstructionStart = std::chrono::steady_clock::now();
				Root::Current().Debugger().LogTagged("ProjectLoad", "Creating object from source: " + pendingObject.sourcePath.string() + " in scene: " + pendingLevel.name);
				// Project component records are authoritative. Imported models still receive
				// their default components through Entity's default constructor behavior.
				std::unique_ptr<Entity> newObject;
				if (pendingObject.sourcePath.empty())
				{
					newObject = std::make_unique<Entity>(
						pendingObject.name.empty() ? std::string("Entity") : pendingObject.name,
						false);
				}
				else
				{
					newObject = std::make_unique<Entity>(pendingObject.sourcePath.string().c_str(), false);
				}
				const double entityConstructionMs = std::chrono::duration<double, std::milli>(
					std::chrono::steady_clock::now() - entityConstructionStart).count();
				BootLog::WriteProfiler("Project boot profiler: entity construction finished for '" + objectLabel
					+ "' durationMs=" + std::to_string(entityConstructionMs));
				Entity* object = newObject.get();
				if (!pendingObject.name.empty() && !pendingObject.sourcePath.empty())
				{
					object->SetName(pendingObject.name);
				}
				restoreId(*object, pendingObject.id);
				object->Translate(pendingObject.position);
				object->SetRotation(pendingObject.rotation);
				object->SetScale(pendingObject.scale);
				object->SetBlocksCollision(pendingObject.blocksCollision);
				object->SetIgnoreCameraCollision(pendingObject.ignoreCameraCollision);
				object->SetBlocksCameraView(pendingObject.blocksCameraView);
				object->SetShowPhysicsBoundingBox(pendingObject.showPhysicsBoundingBox);
				object->SetRigidBody(pendingObject.rigidBody);
				object->SetRigidBodyPreset(static_cast<RigidBodyPreset>(pendingObject.rigidBodyPreset));
				object->SetRollingPreset(static_cast<RollingPreset>(pendingObject.rollingPreset));
				object->SetPhysicsColliderShape(static_cast<PhysicsColliderShape>(
					std::clamp(pendingObject.physicsColliderShape, 0, 3)));
				object->SetUseBaseMeshCollider(pendingObject.useBaseMeshCollider);
				object->SetDefaultColliderDimensions(pendingObject.colliderDimensions);
				object->SetColliderPositionOffset(pendingObject.colliderPositionOffset);
				for (const auto& savedSocket : pendingObject.skeletalSockets)
				{
					SkeletalMeshSocket socket;
					socket.name = savedSocket.name;
					socket.boneName = savedSocket.boneName;
					socket.localPosition = savedSocket.localPosition;
					socket.localRotation = savedSocket.localRotation;
					socket.worldPosition = savedSocket.worldPosition;
					socket.worldRotation = savedSocket.worldRotation;
					socket.previewAssetPath = savedSocket.previewAssetPath;
					socket.previewPickupEntityId = savedSocket.previewPickupEntityId;
					socket.gizmoEnabled = savedSocket.gizmoEnabled;
					socket.rotationGizmoEnabled = savedSocket.rotationGizmoEnabled;
					socket.worldSpace = savedSocket.worldSpace;
					object->SkeletalSockets().push_back(std::move(socket));
				}
				for (std::size_t savedIndex = 0; savedIndex < pendingObject.submeshColliderSettings.size(); ++savedIndex)
				{
					const auto& saved = pendingObject.submeshColliderSettings[savedIndex];
					std::size_t submeshIndex = savedIndex;
					if (!saved.name.empty() && object->GetMesh())
						for (int meshIndex = 0; meshIndex < object->GetMesh()->NumBuffers(); ++meshIndex)
							if (object->GetMesh()->SubMeshName(meshIndex) == saved.name) { submeshIndex = static_cast<std::size_t>(meshIndex); break; }
					object->SetSubmeshColliderSettings(submeshIndex,
						{ saved.enabled, static_cast<PhysicsColliderShape>(saved.shape), saved.useEntityDefaultShape,
							saved.dimensions, saved.positionOffset });
				}
				if (Mesh* mesh = object->GetMesh())
				{
					BootLog::WriteProfiler("Project boot profiler: applying saved material settings for '" + objectLabel + "'");
					for (std::size_t savedIndex = 0; savedIndex < pendingObject.submeshMaterialSettings.size(); ++savedIndex)
					{
						if ((savedIndex & 31U) == 0) BootLog::PumpDisplay();
						const auto& saved = pendingObject.submeshMaterialSettings[savedIndex];
						std::size_t submeshIndex = savedIndex;
						if (!saved.name.empty())
							for (int meshIndex = 0; meshIndex < mesh->NumBuffers(); ++meshIndex)
								if (mesh->SubMeshName(meshIndex) == saved.name) { submeshIndex = static_cast<std::size_t>(meshIndex); break; }
						if (submeshIndex >= static_cast<std::size_t>(mesh->NumBuffers())) continue;
						const int index = static_cast<int>(submeshIndex);
						if (saved.hasBaseColor &&
							(saved.hasBaseColorOverride || !mesh->HasColorTexture(index)))
							mesh->SetBaseColor(index, saved.baseColor);
						mesh->SetEmissiveEnabled(index, saved.emissiveEnabled);
						mesh->SetEmissiveColor(index, saved.emissiveColor);
						mesh->SetEmissiveBlendFactor(index, saved.emissiveBlendFactor);
						mesh->SetCastsShadow(index, saved.castsShadow);
						mesh->SetColorTextureEnabled(index, saved.colorTextureEnabled);
						mesh->SetSpecularTextureEnabled(index, saved.specularTextureEnabled);
						mesh->SetNormalTextureEnabled(index, saved.normalTextureEnabled);
						mesh->SetRoughnessTextureEnabled(index, saved.roughnessTextureEnabled);
						mesh->SetHeightTextureEnabled(index, saved.heightTextureEnabled);
						if (!saved.baseColorTexturePath.empty())
							mesh->SetColorTextureFile(index, saved.baseColorTexturePath);
						if (!saved.roughnessTexturePath.empty())
							mesh->SetRoughnessTextureFile(index, saved.roughnessTexturePath);
						if (saved.roughnessValue >= 0.0f)
							mesh->SetRoughnessValue(index, saved.roughnessValue);
					}
					mesh->StaticDrawBatches();
				}
				BootLog::WriteProfiler("Project boot profiler: saved material settings finished for '" + objectLabel + "'");
				object->SetDefaultPosition(object->Position());
				object->SetDefaultRotation(object->Rotation());
				if (newObject)
					Scene->AddObject(std::move(newObject));
			}
			BootLog::WriteProfiler("Project boot profiler: linking entity hierarchy in scene '" + pendingLevel.name + "'");
			std::unordered_map<unsigned int, Entity*> entitiesById;
			for (const auto& candidate : Scene->Objects())
				if (candidate)
					entitiesById.emplace(candidate->Id(), candidate.get());
			const auto findEntity = [&entitiesById](unsigned int id) -> Entity*
			{
				const auto found = entitiesById.find(id);
				return found != entitiesById.end() ? found->second : nullptr;
			};
			for (const auto& pendingObject : pendingLevel.objects)
			{
				BootLog::PumpDisplay();
				if (!pendingObject.isSubmeshComponentEntity)
					continue;
				Entity* child = findEntity(pendingObject.id);
				Entity* meshOwner = findEntity(pendingObject.submeshComponentParentId);
				const Mesh* mesh = meshOwner ? meshOwner->GetMesh() : nullptr;
				const int index = pendingObject.submeshComponentIndex;
				if (!child || child == meshOwner || !mesh || index < 0 || index >= mesh->NumBuffers())
					continue;
				child->SetSubmeshComponentOwner(meshOwner, index);
				if (!pendingObject.hasSubmeshTransform && !pendingObject.hasExplicitParent)
				{
					// Legacy records rebuild their default pivot from the imported mesh.
					child->Translate(mesh->SubMeshCenter(index) - child->Position());
					child->SetRotation(glm::vec3(0.0f));
					child->SetScale(glm::vec3(1.0f));
				}
				child->SetDefaultPosition(child->Position());
				child->SetDefaultRotation(child->Rotation());
			}
			for (const auto& pendingObject : pendingLevel.objects)
			{
				BootLog::PumpDisplay();
				Entity* child = findEntity(pendingObject.id);
				if (!child)
					continue;
				Entity* parent = pendingObject.hasExplicitParent
					? findEntity(pendingObject.parentEntityId) : child->SubmeshMeshOwner();
				if (parent)
					child->AttachTo(*parent, child->Position(), child->Rotation());
			}
			BootLog::WriteProfiler("Project boot profiler: creating level colliders in scene '" + pendingLevel.name + "'");
			for (const auto& pendingCollider : pendingLevel.levelColliders)
			{
				BootLog::PumpDisplay();
				auto collider = std::make_unique<LevelCollider>(pendingCollider.name);
				collider->SetShape(static_cast<LevelColliderShape>(std::clamp(pendingCollider.shape, 0, 1)));
				collider->SetPosition(pendingCollider.position);
				collider->SetRotation(pendingCollider.rotation);
				collider->SetScale(pendingCollider.scale);
				collider->SetRadius(pendingCollider.radius);
				collider->SetHeight(pendingCollider.height);
				collider->SetLayer(pendingCollider.layer);
				collider->SetMask(pendingCollider.mask);
				collider->SetTrigger(pendingCollider.trigger);
				collider->SetDebugVisible(pendingCollider.debugVisible);
				Scene->AddLevelCollider(std::move(collider));
			}
			const double sceneMaterializationMs = std::chrono::duration<double, std::milli>(
				std::chrono::steady_clock::now() - sceneMaterializationStart).count();
			BootLog::WriteProfiler("Project boot profiler: scene materialization finished for '" + pendingLevel.name
				+ "' durationMs=" + std::to_string(sceneMaterializationMs));
		}

	}

	void ApplyStartupLevel(SceneManager& SceneManager, const std::string& startupLevelName, const std::vector<ProjectStateData::PendingLevel>& pendingLevels)
	{
		if (!pendingLevels.empty())
		{
			const Scene* activeLevel = nullptr;
			for (const auto& pendingLevel : pendingLevels)
			{
				if (pendingLevel.active)
				{
					activeLevel = SceneManager.FindLevel(pendingLevel.name);
					break;
				}
			}
			if (!activeLevel)
			{
				activeLevel = SceneManager.Levels().front().get();
			}
			SceneManager.SetActiveLevel(activeLevel->Name());
		}

		if (!startupLevelName.empty())
		{
			SceneManager.ApplyProjectState(startupLevelName);
		}
		else
		{
			SceneManager.SetStartupLevelName("MainMenu");
		}
	}

	void RestorePathedCameraTarget(SceneManager& SceneManager, const ProjectStateData::RenderStateData& renderState)
	{
		PathedCamera& gameCamera = Root::Current().Render().GetPathedCamera();
		Root::Current().Debugger().LogTagged(
			"ProjectLoad",
			"Restoring camera target id=" + std::to_string(renderState.gameCameraTargetId) + " hasTarget=" + std::string(renderState.gameCameraHasTarget ? "true" : "false"));
		if (!renderState.gameCameraHasTarget || renderState.gameCameraTargetId == 0)
		{
			return;
		}

		Scene* activeLevel = SceneManager.ActiveLevel();
		if (!activeLevel)
		{
			return;
		}

		for (const auto& object : activeLevel->Objects())
		{
			if (!object)
			{
				continue;
			}
			Root::Current().Debugger().LogTagged("ProjectLoad", "Checking camera target candidate id=" + std::to_string(object->Id()) + " name=" + object->Name());
			if (object->Id() != renderState.gameCameraTargetId)
			{
				continue;
			}

			Root::Current().Debugger().LogTagged("ProjectLoad", "Camera target restored to id=" + std::to_string(object->Id()));
			return;
		}
		Root::Current().Debugger().LogTagged(Debug::Severity::Warning, "ProjectLoad", "Camera target id not found in active scene: " + std::to_string(renderState.gameCameraTargetId));
	}

	void EnsureMainMenuLevel(SceneManager& SceneManager)
	{
		if (!SceneManager.FindLevel("MainMenu"))
		{
			SceneManager.CreateCutscene("MainMenu");
		}
		SceneManager.SetSceneKind("MainMenu", SceneManager::SceneKind::Cutscene);
	}

}

ProjectManager::ProjectManager(FileSystem& fileSystem)
	: m_fileSystem(&fileSystem)
{
}

const std::filesystem::path& ProjectManager::CurrentProjectPath() const
{
	return m_currentProjectPath;
}

std::filesystem::path ProjectManager::PendingClassConfigurationPath() const
{
	if (!m_currentProjectPath.empty())
		return m_currentProjectPath.parent_path() / "NewClassConfiguration";
	return std::filesystem::current_path() / "NewClassConfiguration";
}

std::filesystem::path ProjectManager::ProjectDirectory() const
{
	if (!m_currentProjectPath.empty())
	{
		return m_currentProjectPath.parent_path();
	}
	return ProjectsRoot();
}

std::filesystem::path ProjectManager::ProjectsRoot() const
{
#ifdef AQUANACT_SOURCE_ROOT
	return std::filesystem::path(AQUANACT_SOURCE_ROOT) / "projects";
#else
	return m_fileSystem ? m_fileSystem->ExecutableDirectory() / "projects" : std::filesystem::current_path() / "projects";
#endif
}

std::filesystem::path ProjectManager::ProjectAssetsDirectory() const
{
	return ProjectDirectory() / "assets";
}

bool ProjectManager::SaveProject(const std::filesystem::path& path, const SceneManager& SceneManager, bool includeGuiPreview)
{
	if (!m_fileSystem)
	{
		return false;
	}

	std::string contents = "AquanactProject\n";
	AppendProjectStateSnapshot(contents, path, SceneManager, includeGuiPreview);

	const bool written = m_fileSystem->WriteTextFile(path, contents);
	if (written)
	{
		m_currentProjectPath = path;
		CaptureSavedState(SceneManager);
		SaveBuildProjectRootPreference(m_currentProjectPath);
		if (!EnsureProjectAudioDirectories(ProjectDirectory()))
			Root::Current().Debugger().LogMessage("Could not create the project's audio asset folders.");
		Root::Current().Files().SetRootDirectory(ProjectAssetsDirectory() / "models");
	}
	return written;
}

void ProjectManager::CaptureSavedState(const SceneManager& scenes)
{
	m_savedEditorState = m_currentProjectPath.empty()
		? std::string{} : SavedProjectContent(m_currentProjectPath, scenes);
}

bool ProjectManager::HasUnsavedChanges(const SceneManager& scenes) const
{
	return !m_currentProjectPath.empty()
		&& SavedProjectContent(m_currentProjectPath, scenes) != m_savedEditorState;
}

void ProjectManager::ResetUndoHistory()
{
	m_undoHistoryProjectPath = m_currentProjectPath;
	m_editorUndoHistory.clear();
	m_lastObservedEditorState.clear();
	m_lastEditorActionTime = {};
	m_transformGestureEntityId = 0;
	m_rebaseAfterTransform = false;
}

void ProjectManager::PushUndoEntry(UndoEntry entry)
{
	constexpr std::size_t maxUndoActions = 100;
	if (m_editorUndoHistory.size() == maxUndoActions)
		m_editorUndoHistory.erase(m_editorUndoHistory.begin());
	m_editorUndoHistory.push_back(std::move(entry));
}

void ProjectManager::RecordEntityTransform(const Entity& entity, const EntityTransform& before,
	std::uint32_t controlId, bool continuous)
{
	if (m_currentProjectPath.empty() || (entity.Position() == before.position
		&& entity.Rotation() == before.rotation && entity.Scale() == before.scale))
		return;
	if (m_undoHistoryProjectPath != m_currentProjectPath)
		ResetUndoHistory();

	const bool sameGesture = continuous && !ImGui::IsMouseClicked(ImGuiMouseButton_Left)
		&& m_transformGestureEntityId == entity.Id() && m_transformGestureControlId == controlId
		&& !m_editorUndoHistory.empty() && m_editorUndoHistory.back().transform.has_value();
	if (!sameGesture)
		PushUndoEntry({{}, TransformUndo{entity.Id(), before}});
	m_transformGestureEntityId = continuous ? entity.Id() : 0;
	m_transformGestureControlId = controlId;
	m_rebaseAfterTransform = true;
}

void ProjectManager::ObserveEditorState(const SceneManager& SceneManager)
{
	if (m_undoHistoryProjectPath != m_currentProjectPath)
		ResetUndoHistory();
	if (m_currentProjectPath.empty())
		return;

	if (m_transformGestureControlId == 0 ? !ImGui::IsMouseDown(ImGuiMouseButton_Left)
		: ImGui::GetActiveID() != m_transformGestureControlId)
		m_transformGestureEntityId = 0;

	if (m_rebaseAfterTransform)
	{
		if (m_transformGestureEntityId != 0)
			return;

		// The transform already has an undo entry. Only serialize after the
		// gesture ends so a drag cannot also become a project restore.
		m_rebaseAfterTransform = false;
		m_lastObservedEditorState = "AquanactProject\n";
		AppendProjectStateSnapshot(m_lastObservedEditorState, m_currentProjectPath, SceneManager);
		m_lastEditorActionTime = {};
		return;
	}
	if (m_lastObservedEditorState.empty())
	{
		std::string currentState = "AquanactProject\n";
		AppendProjectStateSnapshot(currentState, m_currentProjectPath, SceneManager);
		m_lastObservedEditorState = std::move(currentState);
		return;
	}
	const ImGuiIO& io = ImGui::GetIO();
	const bool editorInteraction = ImGui::IsAnyItemActive()
		|| io.MouseDown[0] || io.MouseClicked[0] || io.MouseReleased[0];
	if (!editorInteraction)
	{
		m_lastEditorActionTime = {};
		return;
	}
	if (io.MouseClicked[0] || io.MouseClicked[1])
		m_lastEditorActionTime = {};
	std::string currentState = "AquanactProject\n";
	AppendProjectStateSnapshot(currentState, m_currentProjectPath, SceneManager);
	if (EditableState(currentState) != EditableState(m_lastObservedEditorState))
	{
		const auto now = std::chrono::steady_clock::now();
		if (m_lastEditorActionTime == std::chrono::steady_clock::time_point{}
			|| now - m_lastEditorActionTime > std::chrono::milliseconds(350))
		{
			PushUndoEntry({m_lastObservedEditorState, std::nullopt});
		}
		m_lastEditorActionTime = now;
	}
	m_lastObservedEditorState = std::move(currentState);
}

void ProjectManager::ProcessEditorUndo(SceneManager& scenes)
{
	if (!std::exchange(m_editorUndoRequested, false))
		return;
	if (m_editorUndoHistory.empty() || m_undoHistoryProjectPath != m_currentProjectPath)
	{
		Root::Current().Debugger().LogMessage("There is no project edit to undo.");
		return;
	}
	const UndoEntry& entry = m_editorUndoHistory.back();
	const bool restored = entry.transform ? RestoreEntityTransform(scenes, *entry.transform)
		: RestoreEditorSnapshot(scenes, entry.snapshot);
	if (restored)
	{
		m_editorUndoHistory.pop_back();
		m_lastObservedEditorState = "AquanactProject\n";
		AppendProjectStateSnapshot(m_lastObservedEditorState, m_currentProjectPath, scenes);
		m_lastEditorActionTime = {};
		m_transformGestureEntityId = 0;
		m_rebaseAfterTransform = false;
	}
	Root::Current().Debugger().LogMessage(restored
		? "Undid the last project edit." : "Could not restore the previous project state.");
}

bool ProjectManager::RestoreEntityTransform(SceneManager& scenes, const TransformUndo& edit)
{
	for (const auto& scene : scenes.Levels())
	{
		for (const auto& object : scene->Objects())
		{
			if (!object || object->Id() != edit.entityId)
				continue;

			object->Translate(edit.before.position - object->Position());
			object->SetRotation(edit.before.rotation);
			object->SetScale(edit.before.scale);
			if (scene.get() == scenes.ActiveLevel())
			{
				PhysicsWorld::Instance().Update(*object);
			}
			return true;
		}
	}
	return false;
}

bool ProjectManager::RestoreEditorSnapshot(SceneManager& SceneManager, const std::string& snapshot)
{
	std::string current = "AquanactProject\n";
	AppendProjectStateSnapshot(current, m_currentProjectPath, SceneManager);
	if (!RestoreEntityTransformsAndOrder(SceneManager, current, snapshot))
	{
		Root& root = Root::Current();
		root.FrontEnd().EditorGUI().PrepareForSceneRestore();
		const auto displayProgress = [&root]()
		{
			root.WindowRef().PollEvents();
			root.Render().BeginFrame();
			root.FrontEnd().BeginFrame();
			root.FrontEnd().EditorGUI().DrawBootImage();
			root.FrontEnd().EndFrame();
			root.Render().PresentFrame(root.WindowRef());
		};
		BootLog::StartProjectTimer();
		BootLog::SetDisplayCallback(displayProgress);
		struct ClearProgressCallback
		{
			~ClearProgressCallback() { BootLog::SetDisplayCallback({}); }
		} clearProgressCallback;
		root.Debugger().BeginProjectLoadLog(m_currentProjectPath);
		displayProgress();
		if (!ApplyProjectContents(m_currentProjectPath, snapshot, SceneManager, true))
			return false;
		if (Scene* scene = SceneManager.ActiveLevel())
		{
			scene->startUp();
			PhysicsWorld::Instance().RegisterScene(*scene);
		}
	}

	return true;
}

bool ProjectManager::LoadProject(const std::filesystem::path& path, SceneManager& SceneManager)
{
	BootLog::StartProjectTimer();
	Root::Current().Debugger().BeginProjectLoadLog(path);
	if (!m_fileSystem)
	{
		Root::Current().Debugger().LogProjectLoadStatus("File system is unavailable");
		Root::Current().Debugger().EndProjectLoadLog(false);
		return false;
	}

	Root::Current().Debugger().LogProjectLoadStatus("Reading project file");
	BootLog::SetStage("project file read");
	const auto projectFileReadStart = std::chrono::steady_clock::now();
	std::string fileContents = m_fileSystem->ReadTextFile(path);
	const double projectFileReadMs = std::chrono::duration<double, std::milli>(
		std::chrono::steady_clock::now() - projectFileReadStart).count();
	BootLog::WriteProfiler("Project boot profiler: project file read finished durationMs="
		+ std::to_string(projectFileReadMs) + " bytes=" + std::to_string(fileContents.size()));
	if (fileContents.empty())
	{
		Root::Current().Debugger().LogProjectLoadStatus("Project file is empty or could not be read");
		Root::Current().Debugger().EndProjectLoadLog(false);
		return false;
	}
	// Windows-authored project files use CRLF. Normalize line endings before
	// parsing so header and final field comparisons behave identically on macOS.
	fileContents.erase(std::remove(fileContents.begin(), fileContents.end(), '\r'), fileContents.end());

	const bool loaded = ApplyProjectContents(path, std::move(fileContents), SceneManager, false);
	if (loaded)
		ResetUndoHistory();
	return loaded;
}

bool ProjectManager::ApplyProjectContents(const std::filesystem::path& path, std::string fileContents,
	SceneManager& SceneManager, bool undo)
{
	std::istringstream file(fileContents);
	std::string header;
	std::getline(file, header);
	if (header != "AquanactProject")
	{
		Root::Current().Debugger().LogProjectLoadStatus("Invalid project header");
		Root::Current().Debugger().EndProjectLoadLog(false);
		return false;
	}
	Root::Current().Debugger().LogProjectLoadStatus("Parsing project state");
	BootLog::SetStage("project state parsing");
	const auto projectStateParseStart = std::chrono::steady_clock::now();
	std::vector<ProjectStateData::PendingLevel> pendingLevels;
	std::vector<ProjectStateData::PendingController> pendingControllers;
	std::vector<ProjectStateData::PendingComponent> pendingComponents;
	std::vector<ProjectStateData::PendingInputAction> pendingInputActions;
	std::vector<std::string> pendingGameGUIAssets;
	std::vector<ProjectStateData::PendingGameGUIAction> pendingGameGUIActions;
	std::string pendingActiveGameGUIAsset;
	std::string pendingGameGUINavigationMode;
	ProjectStateData::RenderStateData renderState;
	std::string startupLevelName;
	const bool loaded = ProjectStateSerializer::LoadLevelState(path, file, pendingLevels, pendingControllers, pendingComponents, pendingInputActions, pendingGameGUIAssets, pendingGameGUIActions, pendingActiveGameGUIAsset, pendingGameGUINavigationMode, renderState, startupLevelName);
	const double projectStateParseMs = std::chrono::duration<double, std::milli>(
		std::chrono::steady_clock::now() - projectStateParseStart).count();
	BootLog::WriteProfiler("Project boot profiler: project state parsing finished durationMs="
		+ std::to_string(projectStateParseMs) + " levels=" + std::to_string(pendingLevels.size())
		+ " controllers=" + std::to_string(pendingControllers.size())
		+ " components=" + std::to_string(pendingComponents.size()));
	if (loaded) // broken boundary, no longer just I/O
	{
		Root::Current().Debugger().LogProjectLoadStatus("Project state parsed; preparing project assets");
		BootLog::SetStage("project assets loading");
		// Legacy projects stored one global light rig. Give every materialized scene
		// its own initial copy so subsequent edits and scene switches are isolated.
		if (renderState.hasLegacyLighting && !renderState.hasSceneLighting)
		{
			for (ProjectStateData::PendingLevel& pendingLevel : pendingLevels)
			{
				pendingLevel.hasSunLight = true;
				pendingLevel.sunLight = renderState.sunLight;
				pendingLevel.pointLights = renderState.pointLights;
				pendingLevel.spotLights = renderState.spotLights;
			}
		}

		// Establish the project context before materializing assets and applying
		// GUI/render state so every resolver points at this project's assets.
		if (!undo)
		{
			m_currentProjectPath = path;
			SaveBuildProjectRootPreference(m_currentProjectPath);
			if (!EnsureProjectAudioDirectories(ProjectDirectory()))
				Root::Current().Debugger().LogMessage("Could not create the project's audio asset folders.");
			Root::Current().Files().SetRootDirectory(ProjectAssetsDirectory() / "models");
		}
		Root::Current().Spawns().ResetForProject();
		Root::Current().Debugger().LogProjectLoadStatus("Loading spawn data");
		BootLog::WriteProfiler("Project boot profiler: loading spawn data");
		const auto spawnLoadStart = std::chrono::steady_clock::now();
		std::istringstream spawnState(fileContents);
		Root::Current().Spawns().LoadProjectState(path, spawnState);
		const double spawnLoadMs = std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now() - spawnLoadStart).count();
		BootLog::WriteProfiler("Project boot profiler: spawn data loaded durationMs="
			+ std::to_string(spawnLoadMs));
		Root::Current().Debugger().LogProjectLoadStatus("Creating scenes and entities");
		BootLog::SetStage("scene materialization");
		MaterializePendingLevels(SceneManager, pendingLevels);
		Root::Current().Debugger().LogProjectLoadStatus("Applying scene components");
		BootLog::SetStage("scene components");
		BootLog::WriteProfiler("Project boot profiler: restoring controllers and components");
		const auto componentRestoreStart = std::chrono::steady_clock::now();
		SceneManager.ApplyProjectState(pendingLevels, pendingControllers, pendingComponents);
		const double componentRestoreMs = std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now() - componentRestoreStart).count();
		BootLog::WriteProfiler("Project boot profiler: controllers and components restored durationMs="
			+ std::to_string(componentRestoreMs));
		EnsureMainMenuLevel(SceneManager);
		ApplyStartupLevel(SceneManager, startupLevelName, pendingLevels);
		if (!undo && Root::Current().State().IsEditorMode())
		{
			// Open the primary gameplay level directly in the editor so level and
			// gameplay previews are immediately available. Keep MainMenu as a
			// fallback for projects that do not have a Level1 scene.
			if (SceneManager.FindLevel("Level1"))
			{
				SceneManager.SetActiveLevel("Level1");
				SceneManager.SetStartupLevelName("Level1");
			}
			else
			{
				SceneManager.SetActiveLevel("MainMenu");
				SceneManager.SetStartupLevelName("MainMenu");
			}
		}
		if (SceneManager.StartupLevelName().empty())
		{
			SceneManager.SetStartupLevelName("MainMenu");
		}
		Root::Current().Debugger().LogTagged("ProjectLoad", "Applying render state and camera settings");
		// SetTarget establishes the default orbit distance. Apply the saved camera
		// pose and radius afterward so loading cannot replace that saved radius.
		BootLog::WriteProfiler("Project boot profiler: applying render and camera state");
		const auto renderStateStart = std::chrono::steady_clock::now();
		Root::Current().Render().ApplyProjectState(renderState, !undo);
		const double renderStateMs = std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now() - renderStateStart).count();
		BootLog::WriteProfiler("Project boot profiler: render and camera state applied durationMs="
			+ std::to_string(renderStateMs));
		Root::Current().Debugger().LogProjectLoadStatus("Applying editor and GUI state");
		BootLog::SetStage("project UI state");
		BootLog::WriteProfiler("Project boot profiler: applying editor and GUI state");
		const auto guiStateStart = std::chrono::steady_clock::now();
		Root::Current().FrontEnd().ApplyProjectState(renderState.editorShowAxis, renderState.editorShowGrid, pendingGameGUIAssets, pendingGameGUIActions, pendingActiveGameGUIAsset, pendingGameGUINavigationMode, undo ? std::string{} : renderState.imguiLayout, !undo);
		// New project files store camera points per scene. The legacy render-state
		// application above still restores old files, so replace the editor view
		// with the active scene's authored path when the per-scene data exists.
		if (!renderState.sceneCameras.empty())
		{
			if (const Scene* activeScene = SceneManager.ActiveLevel())
			{
				Root::Current().FrontEnd().EditorGUI().CameraPath().Data() = activeScene->CameraSystem().Path();
			}
		}
		Root::Current().Debugger().SetShowLogWindow(renderState.debugShowLogWindow);
		Root::Current().Debugger().SetShowStatsWindow(renderState.debugShowStatsWindow);
		Root::Current().FrontEnd().EditorGUI().SetShowFileExplorer(renderState.showFileExplorer);
		Root::Current().FrontEnd().EditorGUI().SetShowLevelWindow(renderState.showLevelWindow);
		Root::Current().FrontEnd().EditorGUI().SetShowEntityWindow(renderState.showEntityWindow);
		Root::Current().FrontEnd().EditorGUI().SetShowInputMapWindow(renderState.showInputMapWindow);
		Root::Current().FrontEnd().EditorGUI().SetShowCameraWindow(renderState.showCameraWindow);
		Root::Current().Debugger().SetShowGameInputWindow(renderState.showGameInputWindow);
		Root::Current().Debugger().SetShowGameplayDiagnosticsWindow(renderState.showGameplayDiagnosticsWindow);
		Root::Current().Debugger().SetShowAnimationDiagnosticsWindow(renderState.showAnimationDiagnosticsWindow);
		Root::Current().Debugger().SetShowCameraCollisionDebug(renderState.showCameraCollisionDebug);
		Root::Current().Debugger().SetShowPhysicsDiagnosticsWindow(renderState.showPhysicsDiagnosticsWindow);
		Root::Current().FrontEnd().RuntimeGUI().SetShowDiagnosticsWindow(renderState.showGameGUIDiagnosticsWindow);
		Root::Current().Profiler().SetEnabled(renderState.profilerEnabled);
		BootLog::WriteProfiler("Project boot profiler: restoring input bindings");
		for (const auto& pendingAction : pendingInputActions)
		{
			std::vector<InputBinding> bindings;
			bindings.reserve(pendingAction.bindings.size());
			for (const auto& bindingData : pendingAction.bindings)
			{
				InputBinding binding;
				binding.type = static_cast<InputBindingType>(bindingData.type);
				binding.code = bindingData.code;
				binding.joystick = bindingData.joystick;
				binding.scale = bindingData.scale;
				binding.vector = bindingData.vector;
				binding.stick = static_cast<InputStick>(bindingData.stick);
				bindings.push_back(binding);
			}
			Root::Current().InputActions().SetBindings(pendingAction.name, std::move(bindings));
		}
		BootLog::WriteProfiler("Project boot profiler: input bindings restored");
		const double guiStateMs = std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now() - guiStateStart).count();
		BootLog::WriteProfiler("Project boot profiler: editor and GUI state applied durationMs="
			+ std::to_string(guiStateMs));
		Root::Current().Debugger().EndProjectLoadLog(true);
	}
	else
	{
		Root::Current().Debugger().LogProjectLoadStatus("Project state parser rejected the file");
		Root::Current().Debugger().EndProjectLoadLog(false);
	}
	return loaded;
}

bool ProjectManager::CreateNewProject(const std::filesystem::path& path, SceneManager& SceneManager)
{
	if (!m_fileSystem || path.empty())
	{
		return false;
	}
	std::error_code directoryError;
	for (const char* assetDirectory : { "audio/music", "audio/sfx", "gameGUI", "models", "textures" })
	{
		std::filesystem::create_directories(path.parent_path() / "assets" / assetDirectory, directoryError);
		if (directoryError)
		{
			return false;
		}
	}
	for (const std::filesystem::path& projectDirectory : {
		path.parent_path() / "src" / "Game",
		path.parent_path() / "include" / "Game",
		path.parent_path() / "generated" })
	{
		std::filesystem::create_directories(projectDirectory, directoryError);
		if (directoryError)
		{
			return false;
		}
	}

	// Switch the asset context before resetting project-owned UI. Otherwise a
	// project created from the startup selector can inherit GUI data discovered
	// before any project was selected.
	const std::filesystem::path previousProjectPath = m_currentProjectPath;
	m_currentProjectPath = path;
	GameGUIManager& runtimeGUI = Root::Current().FrontEnd().RuntimeGUI();
	runtimeGUI.ClearUI();
	runtimeGUI.ReloadAssetsFromDisk();
	runtimeGUI.SetSceneAssets({});
	runtimeGUI.SetMenuNavigationMode(GameGUIMenuNavigationMode::Pointer);
	if (Root::Current().State().IsEditorMode())
	{
		Root::Current().FrontEnd().Creator().ReloadAssetsFromDisk();
	}

	SceneManager.Clear();
	Root::Current().Spawns().ResetForProject();
	EnsureMainMenuLevel(SceneManager);
	SceneManager.SetStartupLevelName("MainMenu");
	Root::Current().InputActions().ResetToDefaults();
	Root::Current().Render().ResetForNewProject();
	Root::Current().FrontEnd().EditorGUI().CameraPath().Clear();
	Root::Current().FrontEnd().EditorGUI().SetShowCameraPath(false);

	const bool saved = SaveProject(path, SceneManager);
	if (saved)
	{
		Root::Current().Files().SetRootDirectory(ProjectAssetsDirectory() / "models");
	}
	else
	{
		m_currentProjectPath = previousProjectPath;
	}
	return saved;
}





