#include "Engine/UI/SceneWindow.h"
#include "Engine/UI/CameraPathCreator.h"

#include "Engine/Core/Entity.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/LevelCollider.h"
#include "Engine/Core/PhysicsWorld.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/FrontEndManager.h"
#include "Engine/UI/EngineGuiWidgets.h"

#include <imgui.h>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/matrix_decompose.hpp>
#include <glm/gtx/euler_angles.hpp>
#include <glm/gtx/quaternion.hpp>
#undef GLM_ENABLE_EXPERIMENTAL

#include <memory>
#include <string>
#include <vector>
#include <cctype>
#include <cmath>
#include <algorithm>
#include <functional>

namespace
{
	struct EntityRow
	{
		unsigned int entityId = 0;
		unsigned int meshOwnerId = 0;
		int submeshIndex = -1;
	};

	enum class EntityDrop { Parent, Before, After };

	std::string ObjectDisplayName(const std::string& name)
	{
		if (name.size() >= 4)
		{
			const std::string extension = name.substr(name.size() - 4);
			if (extension[0] == '.'
				&& std::tolower(static_cast<unsigned char>(extension[1])) == 'f'
				&& std::tolower(static_cast<unsigned char>(extension[2])) == 'b'
				&& std::tolower(static_cast<unsigned char>(extension[3])) == 'x')
				return name.substr(0, name.size() - 4);
		}
		return name;
	}

	bool ReparentPreservingWorldTransform(Entity& entity, Entity* parent)
	{
		if (parent == &entity || (parent && parent->IsTransformDescendantOf(entity)))
			return false;
		if (entity.Parent() == parent)
			return true;

		const glm::mat4 worldTransform = entity.BuildModelMatrix();
		glm::vec3 localScale(1.0f), localPosition(0.0f), skew(0.0f);
		glm::vec4 perspective(0.0f);
		glm::quat localOrientation;
		const glm::mat4 parentTransform = parent ? parent->BuildModelMatrix() : glm::mat4(1.0f);
		const float determinant = glm::determinant(glm::mat3(parentTransform));
		if (!std::isfinite(determinant) || std::abs(determinant) < 1e-8f)
			return false;
		const glm::mat4 localTransform = glm::inverse(parentTransform) * worldTransform;
		if (!glm::decompose(localTransform, localScale, localOrientation, localPosition, skew, perspective))
			return false;

		glm::vec3 localRotation;
		glm::extractEulerAngleYXZ(glm::mat4_cast(localOrientation), localRotation.y, localRotation.x, localRotation.z);
		if (parent)
		{
			if (!entity.AttachTo(*parent, localPosition, localRotation))
				return false;
		}
		else
		{
			entity.Detach(false);
			entity.Translate(localPosition - entity.Position());
			entity.SetRotation(localRotation);
		}
		entity.SetScale(localScale);
		return true;
	}

	std::string NormalizeSceneName(const std::string& input)
	{
		std::string output;
		output.reserve(input.size());
		bool capitalizeNext = true;
		for (unsigned char ch : input)
		{
			if (std::isalnum(ch))
			{
				output.push_back(capitalizeNext ? static_cast<char>(std::toupper(ch)) : static_cast<char>(ch));
				capitalizeNext = false;
			}
			else
			{
				capitalizeNext = true;
			}
		}
		return output;
	}
}

void SceneWindow::DrawNewLevelPopup(SceneManager& sceneManager, bool& requested)
{
	if (requested)
	{
		m_newLevelStatusMessage.clear();
	}
	EngineGuiWidgets::ConsumePopupRequest("New Scene##AquanactNewLevel", requested);

	EngineGuiWidgets::ModalScope popup("New Scene##AquanactNewLevel");
	if (!popup)
		return;

	ImGui::TextUnformatted("Create a new scene:");
	const char* sceneKinds[] = { "Level", "Cutscene" };
	ImGui::Combo("Type", &m_newSceneKind, sceneKinds, 2);
	ImGui::InputText("Name", m_newLevelName, sizeof(m_newLevelName));
	if (ImGui::Button("Create"))
	{
		const std::string levelName = NormalizeSceneName(m_newLevelName);
		if (levelName.empty())
			m_newLevelStatusMessage = "Enter a valid scene name.";
		else if (sceneManager.FindLevel(levelName))
			m_newLevelStatusMessage = "Scene already exists.";
		else if ((m_newSceneKind == 0 ? sceneManager.CreateLevel(levelName) : sceneManager.CreateCutscene(levelName)))
		{
			sceneManager.SetActiveLevel(levelName);
			m_newLevelStatusMessage = "Created " + std::string(sceneKinds[m_newSceneKind]) + " " + levelName + ".";
		}
		else
			m_newLevelStatusMessage = "Failed to create scene.";
	}
	ImGui::SameLine();
	EngineGuiWidgets::CloseButton();
	EngineGuiWidgets::StatusMessage(m_newLevelStatusMessage);
}

void SceneWindow::Draw(
	const EngineGuiFrameContext& context,
	bool& open,
	bool& entityWindowOpen) const
{
	if (!context.sceneManager || !context.selection)
		return;
	SceneManager& sceneManager = *context.sceneManager;
	unsigned int& selectedEntityId = context.selection->entityId;
	Scene* activeScene = sceneManager.ActiveLevel();
	const std::string title = activeScene ? activeScene->Name() : "Scene";
	if (ImGui::Begin(title.c_str(), &open, ImGuiWindowFlags_NoFocusOnAppearing))
	{
		if (activeScene)
		{
			const std::vector<std::unique_ptr<Entity>>& objects = activeScene->Objects();
			Entity* gameManager = activeScene->GameManagerEntity();
			if (gameManager && ImGui::Selectable((gameManager->Name() + "##SceneWindow").c_str(),
				selectedEntityId == gameManager->Id() && context.selection->submeshIndex < 0))
			{
				selectedEntityId = gameManager->Id();
				context.selection->submeshIndex = -1;
				context.selection->submeshComponentEntityId = 0;
				context.selection->levelColliderIndex = -1;
				context.selection->pointLightIndex = -1;
				context.selection->spotLightIndex = -1;
				context.selection->directionalLightSelected = false;
				entityWindowOpen = true;
			}
			ImGui::Separator();
			ImGui::SetNextItemOpen(false, ImGuiCond_FirstUseEver);
			if (ImGui::CollapsingHeader("Entities"))
			{
				ImGui::Indent();
				ImGui::PushStyleVar(ImGuiStyleVar_IndentSpacing, 12.0f);
				const auto findEntity = [&objects](unsigned int id) -> Entity*
				{
					if (!id)
						return nullptr;
					for (const auto& object : objects)
						if (object && object->Id() == id)
							return object.get();
					return nullptr;
				};
				const auto resolveRow = [&findEntity, activeScene](const EntityRow& row) -> Entity*
				{
					if (row.entityId)
						return findEntity(row.entityId);
					if (Entity* owner = findEntity(row.meshOwnerId))
						return activeScene->EnsureSubmeshComponentEntity(*owner, row.submeshIndex);
					return nullptr;
				};
				const auto selectObject = [&](Entity& object)
				{
					Entity* owner = object.SubmeshMeshOwner();
					if (owner && context.cameraPath)
					{
						context.cameraPath->SelectPoint(-1);
						context.cameraPath->SetMoveEntirePathGizmo(false);
					}
					selectedEntityId = owner ? owner->Id() : object.Id();
					context.selection->submeshIndex = owner ? object.SubmeshComponentIndex() : -1;
					context.selection->submeshComponentEntityId = owner ? object.Id() : 0;
					context.selection->skeletalSocketIndex = -1;
					context.selection->levelColliderIndex = -1;
					context.selection->pointLightIndex = -1;
					context.selection->spotLightIndex = -1;
					context.selection->directionalLightSelected = false;
					entityWindowOpen = true;
				};

				EntityRow pendingSelection, pendingSource, pendingTarget;
				EntityDrop pendingOperation = EntityDrop::Parent;
				std::function<void(Entity*, Entity*, int)> drawRow;
				drawRow = [&](Entity* entity, Entity* meshOwner, int submeshIndex)
				{
					const EntityRow row{entity ? entity->Id() : 0, meshOwner ? meshOwner->Id() : 0, submeshIndex};
					const Mesh* mesh = entity ? entity->GetMesh() : nullptr;
					const bool hasSubmeshes = mesh && mesh->NumBuffers() > 1;
					const bool hasChildren = entity && (!entity->Children().empty() || hasSubmeshes);
					const std::string name = entity ? std::string(entity->DisplayName())
						: meshOwner->GetMesh()->SubMeshName(submeshIndex);
					const std::string label = name.empty()
						? (meshOwner ? "Mesh " + std::to_string(submeshIndex + 1) : "<unnamed>")
						: ObjectDisplayName(name);
					const bool selected = meshOwner
						? selectedEntityId == meshOwner->Id() && context.selection->submeshIndex == submeshIndex
						: selectedEntityId == entity->Id() && context.selection->submeshIndex < 0;

					// Placeholders and their materialized parts keep the same ImGui ID.
					ImGui::PushID(static_cast<int>(meshOwner ? meshOwner->Id() : entity->Id()));
					ImGui::PushID(submeshIndex);
					ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_OpenOnArrow;
					if (selected)
						flags |= ImGuiTreeNodeFlags_Selected;
					if (!hasChildren)
						flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
					const bool expanded = ImGui::TreeNodeEx("Entity", flags, "%s", label.c_str());
					if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
						pendingSelection = row;
					if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers))
					{
						ImGui::SetDragDropPayload("AQUANACT_ENTITY_ROW", &row, sizeof(row));
						ImGui::TextUnformatted(label.c_str());
						ImGui::EndDragDropSource();
					}
					if (ImGui::BeginDragDropTarget())
					{
						const ImVec2 itemMin = ImGui::GetItemRectMin();
						const ImVec2 itemMax = ImGui::GetItemRectMax();
						const float relativeY = (ImGui::GetMousePos().y - itemMin.y) / (itemMax.y - itemMin.y);
						const EntityDrop operation = relativeY < 0.25f ? EntityDrop::Before
							: relativeY > 0.75f ? EntityDrop::After : EntityDrop::Parent;
						const ImGuiPayload* payload = ImGui::GetDragDropPayload();
						if (payload && payload->IsDataType("AQUANACT_ENTITY_ROW"))
						{
							const auto& source = *static_cast<const EntityRow*>(payload->Data);
							Entity* dragged = findEntity(source.entityId);
							const bool samePlaceholder = source.meshOwnerId != 0
								&& source.meshOwnerId == row.meshOwnerId && source.submeshIndex == row.submeshIndex;
							Entity* destination = entity && operation != EntityDrop::Parent ? entity->Parent()
								: entity ? entity : meshOwner;
							if (!samePlaceholder && (!dragged || (dragged != entity && dragged != destination
								&& (!destination || !destination->IsTransformDescendantOf(*dragged)))))
							{
								ImGuiDragDropFlags accept = ImGuiDragDropFlags_AcceptBeforeDelivery;
								if (operation != EntityDrop::Parent)
									accept |= ImGuiDragDropFlags_AcceptNoDrawDefaultRect;
								if (const ImGuiPayload* drop = ImGui::AcceptDragDropPayload("AQUANACT_ENTITY_ROW", accept))
								{
									if (operation != EntityDrop::Parent)
									{
										const float y = operation == EntityDrop::Before ? itemMin.y : itemMax.y;
										ImGui::GetWindowDrawList()->AddLine(ImVec2(itemMin.x, y), ImVec2(itemMax.x, y),
											ImGui::GetColorU32(ImGuiCol_DragDropTarget), 2.0f);
									}
									if (drop->IsDelivery())
									{
										pendingSource = source;
										pendingTarget = row;
										pendingOperation = operation;
									}
								}
							}
						}
						ImGui::EndDragDropTarget();
					}

					if (expanded && hasChildren)
					{
						for (const auto& child : objects)
							if (child && child->Parent() == entity && child.get() != gameManager)
								drawRow(child.get(), child->SubmeshMeshOwner(), child->SubmeshComponentIndex());
						if (hasSubmeshes)
							for (int index = 0; index < mesh->NumBuffers(); ++index)
								if (!entity->FindSubmeshChild(index))
									drawRow(nullptr, entity, index);
						ImGui::TreePop();
					}
					ImGui::PopID();
					ImGui::PopID();
				};

				bool hasSceneObject = false;
				for (const auto& object : objects)
				{
					if (!object || object.get() == gameManager || (object->Parent() && object->Parent() != gameManager))
						continue;
					hasSceneObject = true;
					drawRow(object.get(), object->SubmeshMeshOwner(), object->SubmeshComponentIndex());
				}
				if (!hasSceneObject)
					ImGui::TextUnformatted("No scene objects.");

				// Resolve lazily represented parts after drawing so insertion cannot
				// invalidate the scene vector while the hierarchy is traversed.
				if (Entity* selected = resolveRow(pendingSelection))
					selectObject(*selected);
				if (Entity* dragged = resolveRow(pendingSource))
				{
					if (Entity* target = resolveRow(pendingTarget); target && target != dragged)
					{
						Entity* parent = pendingOperation == EntityDrop::Parent ? target : target->Parent();
						if (ReparentPreservingWorldTransform(*dragged, parent))
						{
							if (pendingOperation != EntityDrop::Parent)
								activeScene->ReorderObject(*dragged, *target, pendingOperation == EntityDrop::After);
							PhysicsWorld::Instance().Update(*dragged);
							selectObject(*dragged);
						}
					}
				}
				ImGui::PopStyleVar();
				ImGui::Unindent();
			}

			LightingManager& lighting = activeScene->Lights();
			ImGui::SetNextItemOpen(false, ImGuiCond_FirstUseEver);
			if (ImGui::CollapsingHeader("Lights"))
			{
			ImGui::Indent();
			const bool sunSelected = context.selection->directionalLightSelected;
			const std::string sunLabel = lighting.SunLight().name.empty()
				? "Directional Light" : lighting.SunLight().name;
			if (ImGui::Selectable((sunLabel + "##DirectionalLight").c_str(), sunSelected))
			{
				context.selection->entityId = 0;
				context.selection->submeshIndex = -1;
				context.selection->submeshComponentEntityId = 0;
				context.selection->pointLightIndex = -1;
				context.selection->spotLightIndex = -1;
				context.selection->levelColliderIndex = -1;
				context.selection->directionalLightSelected = true;
				entityWindowOpen = true;
			}

			for (int lightIndex = 0; lightIndex < static_cast<int>(lighting.PointLights().size()); ++lightIndex)
			{
				const PointLight& light = lighting.PointLights()[static_cast<std::size_t>(lightIndex)];
				const std::string label = light.name.empty()
					? "Point Light " + std::to_string(lightIndex + 1) : light.name;
				if (ImGui::Selectable((label + "##PointLight" + std::to_string(lightIndex)).c_str(),
					context.selection->pointLightIndex == lightIndex))
				{
					context.selection->entityId = 0;
					context.selection->submeshIndex = -1;
					context.selection->submeshComponentEntityId = 0;
					context.selection->pointLightIndex = lightIndex;
					context.selection->spotLightIndex = -1;
					context.selection->levelColliderIndex = -1;
					context.selection->directionalLightSelected = false;
					entityWindowOpen = true;
				}
			}

			for (int lightIndex = 0; lightIndex < static_cast<int>(lighting.SpotLights().size()); ++lightIndex)
			{
				const SpotLight& light = lighting.SpotLights()[static_cast<std::size_t>(lightIndex)];
				const std::string label = light.name.empty()
					? "Spot Light " + std::to_string(lightIndex + 1) : light.name;
				if (ImGui::Selectable((label + "##SpotLight" + std::to_string(lightIndex)).c_str(),
					context.selection->spotLightIndex == lightIndex))
				{
					context.selection->entityId = 0;
					context.selection->submeshIndex = -1;
					context.selection->submeshComponentEntityId = 0;
					context.selection->pointLightIndex = -1;
					context.selection->spotLightIndex = lightIndex;
					context.selection->levelColliderIndex = -1;
					context.selection->directionalLightSelected = false;
					entityWindowOpen = true;
				}
			}
			ImGui::Unindent();
			}

		}
		else
		{
			ImGui::TextUnformatted("No active Scene selected.");
		}
	}
	ImGui::End();
}

void SceneWindow::DrawLevelColliderWindow(const EngineGuiFrameContext& context, bool& open) const
{
	if (!context.sceneManager || !context.selection) return;
	Scene* scene = context.sceneManager->ActiveLevel();
	if (!scene) return;
	if (!ImGui::Begin("Level Colliders", &open)) { ImGui::End(); return; }

	if (ImGui::Button("Add Level Collider"))
	{
		auto collider = std::make_unique<LevelCollider>("LevelCollider" + std::to_string(scene->LevelColliders().size() + 1));
		LevelCollider* added = scene->AddLevelCollider(std::move(collider));
		context.selection->levelColliderIndex = static_cast<int>(scene->LevelColliders().size() - 1);
		context.selection->entityId = 0;
		context.selection->submeshIndex = -1;
		context.selection->submeshComponentEntityId = 0;
		context.selection->pointLightIndex = -1;
		context.selection->spotLightIndex = -1;
		context.selection->directionalLightSelected = false;
		if (added) PhysicsWorld::Instance().Add(*added);
	}
	ImGui::TextUnformatted("Gizmo Operations");
	if (context.gizmoTranslate)
	{
		ImGui::Checkbox("Translate", context.gizmoTranslate);
		ImGui::SetItemTooltip("Shortcut: W");
	}
	if (context.gizmoRotate)
	{
		ImGui::SameLine();
		ImGui::Checkbox("Rotate", context.gizmoRotate);
		ImGui::SetItemTooltip("Shortcut: E");
	}
	if (context.gizmoScale) { ImGui::SameLine(); ImGui::Checkbox("Scale", context.gizmoScale); }
	if (context.boxFaceDragMode) ImGui::Checkbox("Box Face Drag Mode", context.boxFaceDragMode);
	ImGui::SameLine();
	const int selected = context.selection->levelColliderIndex;
	if (ImGui::Button("Delete Selected") && selected >= 0 && selected < static_cast<int>(scene->LevelColliders().size()))
	{
		LevelCollider* removed = scene->LevelColliders()[static_cast<std::size_t>(selected)].get();
		PhysicsWorld::Instance().Remove(*removed);
		scene->RemoveLevelCollider(removed);
		context.selection->levelColliderIndex = -1;
	}

	ImGui::Separator();
	for (std::size_t i = 0; i < scene->LevelColliders().size(); ++i)
	{
		LevelCollider* collider = scene->LevelColliders()[i].get();
		if (collider && ImGui::Selectable((collider->Name() + "##ColliderWindow" + std::to_string(i)).c_str(), selected == static_cast<int>(i)))
		{
			context.selection->levelColliderIndex = static_cast<int>(i);
			context.selection->entityId = 0;
			context.selection->submeshIndex = -1;
			context.selection->submeshComponentEntityId = 0;
			context.selection->pointLightIndex = -1;
			context.selection->spotLightIndex = -1;
			context.selection->directionalLightSelected = false;
		}
	}
	if (selected >= 0 && selected < static_cast<int>(scene->LevelColliders().size()))
	{
		LevelCollider& collider = *scene->LevelColliders()[static_cast<std::size_t>(selected)];
		ImGui::Separator();
		ImGui::Text("Collider: %s", collider.Name().c_str());
		int shape = static_cast<int>(collider.Shape());
		const char* shapeNames[] = { "Box", "Capsule" };
		bool changed = false;
		if (ImGui::Combo("Shape", &shape, shapeNames, 2)) { collider.SetShape(static_cast<LevelColliderShape>(std::clamp(shape, 0, 1))); changed = true; }
		glm::vec3 position = collider.Position(), rotation = collider.Rotation(), scale = collider.Scale();
		if (ImGui::DragFloat3("Position", &position.x, 1.0f)) { collider.SetPosition(position); changed = true; }
		if (ImGui::DragFloat3("Rotation", &rotation.x, 0.01f)) { collider.SetRotation(rotation); changed = true; }
		if (ImGui::DragFloat3("Scale", &scale.x, 0.01f, 0.001f, 1000.0f)) { collider.SetScale(scale); changed = true; }
		if (collider.Shape() == LevelColliderShape::Capsule) { float radius = collider.Radius(); if (ImGui::DragFloat("Radius", &radius, 1.0f, 0.001f, 100000.0f)) { collider.SetRadius(radius); changed = true; } float height = collider.Height(); if (ImGui::DragFloat("Height", &height, 1.0f, radius * 2.0f, 100000.0f)) { collider.SetHeight(height); changed = true; } }
		bool visible = collider.DebugVisible(); if (ImGui::Checkbox("Debug Visible", &visible)) collider.SetDebugVisible(visible);
		if (changed) PhysicsWorld::Instance().Update(collider);
	}
	ImGui::End();
}
