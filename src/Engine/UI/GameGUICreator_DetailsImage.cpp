#include "Engine/UI/GameGUICreator.h"
#include "Engine/UI/GameGUIAssetUtils.h"
#include "Engine/UI/GameGUICreatorHelpers.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/TriggerSphere.h"

#include <imgui.h>
#include <algorithm>
#include <cmath>

void GameGUICreator::DrawImageWidgetDetails(GameGUIAsset& asset, GameGUIWidgetDef& widget)
{
	char nameBuffer[256] = {};
	std::snprintf(nameBuffer, sizeof(nameBuffer), "%s", widget.name.c_str());
	if (ImGui::InputText("Name", nameBuffer, sizeof(nameBuffer))
		&& IsWidgetNameAvailable(asset, nameBuffer, &widget))
	{
		RenameWidget(asset, widget, nameBuffer);
		SyncRuntimePreview();
	}
	DrawImageSpriteField(widget);
	DrawWidgetParentPanelField(asset, widget);

	if (ImGui::CollapsingHeader("Transform###ImageTransformV1"))
	{
		ImGui::Indent();
		if (!widget.worldAnchored)
		{
			static constexpr const char* anchorNames[] = {
				"Top Left", "Top Center", "Top Right",
				"Center Left", "Center", "Center Right",
				"Bottom Left", "Bottom Center", "Bottom Right"
			};
			int anchorIndex = static_cast<int>(widget.anchor);
			if (ImGui::Combo("Anchor", &anchorIndex, anchorNames, IM_ARRAYSIZE(anchorNames)))
			{
				int containerWidth = asset.designWidth;
				int containerHeight = asset.designHeight;
				if (!widget.parentName.empty())
				{
					const auto parent = std::find_if(asset.widgets.begin(), asset.widgets.end(), [&widget](const GameGUIWidgetDef& candidate)
					{
						return candidate.name == widget.parentName;
					});
					if (parent != asset.widgets.end())
					{
						containerWidth = parent->width;
						containerHeight = parent->height;
					}
				}
				GameGUIAssetUtils::SetAnchorPreservingPosition(widget,
					static_cast<GameGUIAnchor>(anchorIndex), containerWidth, containerHeight);
				SyncRuntimePreview();
			}
		}

		if (!widget.worldAnchored)
		{
			int imagePosition[2] = { widget.x, widget.y };
			if (ImGui::DragInt2("Position", imagePosition, 1.0f))
			{
				widget.x = imagePosition[0];
				widget.y = imagePosition[1];
				SyncRuntimePreview();
			}
		}
		if (ImGui::Checkbox("World Anchored", &widget.worldAnchored))
		{
			widget.worldAnchorFollowTrigger = widget.worldAnchored;
			SyncRuntimePreview();
		}
		if (widget.worldAnchored && !widget.worldAnchorFollowTrigger)
		{
			widget.worldAnchorFollowTrigger = true;
			SyncRuntimePreview();
		}

		static bool lockXY = true;
		int size[2] = { std::max(1, widget.width), std::max(1, widget.height) };
		ImGui::SetNextItemWidth(-1.0f);
		if (ImGui::DragInt2("Size", size, 1.0f, 1, 8192))
		{
			int newWidth = std::max(1, size[0]);
			int newHeight = std::max(1, size[1]);
			if (lockXY)
			{
				const float aspect = static_cast<float>(std::max(1, widget.height))
					/ static_cast<float>(std::max(1, widget.width));
				if (newWidth != widget.width)
					newHeight = std::max(1, static_cast<int>(std::lround(newWidth * aspect)));
				else
					newWidth = std::max(1, static_cast<int>(std::lround(newHeight / aspect)));
			}
			widget.width = newWidth;
			widget.height = newHeight;
			SyncRuntimePreview();
		}
		ImGui::Checkbox("Lock aspect", &lockXY);

		if (widget.worldAnchored)
		{
			Scene* scene = Root::Current().Scenes().ActiveLevel();
			if (scene && !widget.worldAnchorEntity.empty() && std::none_of(widget.worldAnchorOffsets.begin(),
				widget.worldAnchorOffsets.end(), [&widget](const GameGUIWidgetDef::WorldAnchorOffset& entry)
				{
					return entry.entityName == widget.worldAnchorEntity;
				}))
			{
				widget.SetWorldOffsetFor(widget.worldAnchorEntity,
					glm::vec3(widget.worldX, widget.worldY, widget.worldZ));
			}

			auto selectedEntry = std::find_if(widget.worldAnchorOffsets.begin(),
				widget.worldAnchorOffsets.end(), [&widget](const GameGUIWidgetDef::WorldAnchorOffset& entry)
				{
					return entry.entityName == widget.worldAnchorEntity;
				});
			if (selectedEntry == widget.worldAnchorOffsets.end() && !widget.worldAnchorOffsets.empty())
			{
				selectedEntry = widget.worldAnchorOffsets.begin();
				widget.worldAnchorEntity = selectedEntry->entityName;
				widget.worldX = selectedEntry->offset.x;
				widget.worldY = selectedEntry->offset.y;
				widget.worldZ = selectedEntry->offset.z;
			}

			const char* selectedName = selectedEntry == widget.worldAnchorOffsets.end()
				? "<World Position>" : selectedEntry->entityName.c_str();
			if (ImGui::CollapsingHeader("Offsets###ImageOffsetsV1"))
			{
				ImGui::Indent();
				ImGui::SetNextItemWidth(-1.0f);
				if (ImGui::BeginCombo("Entities", selectedName))
				{
				if (ImGui::Selectable("<World Position>", widget.worldAnchorEntity.empty()))
				{
					widget.worldAnchorEntity.clear();
					widget.worldAnchorUseSubmesh = false;
					SyncRuntimePreview();
				}
				for (const GameGUIWidgetDef::WorldAnchorOffset& entry : widget.worldAnchorOffsets)
				{
					const bool selected = widget.worldAnchorEntity == entry.entityName;
					if (ImGui::Selectable(entry.entityName.c_str(), selected))
					{
						widget.worldAnchorEntity = entry.entityName;
						widget.worldX = entry.offset.x;
						widget.worldY = entry.offset.y;
						widget.worldZ = entry.offset.z;
						SyncRuntimePreview();
					}
					if (selected)
						ImGui::SetItemDefaultFocus();
				}

				const bool hasAddableInteractTrigger = scene && std::any_of(
					scene->Objects().begin(), scene->Objects().end(), [&widget](const std::unique_ptr<Entity>& candidate)
					{
						if (!candidate)
							return false;
						const TriggerSphere* trigger = candidate->GetComponent<TriggerSphere>();
						if (!trigger || !trigger->Enabled() || !trigger->HasMode("Interact"))
							return false;
						return std::none_of(widget.worldAnchorOffsets.begin(), widget.worldAnchorOffsets.end(),
							[&candidate](const GameGUIWidgetDef::WorldAnchorOffset& entry)
							{
								return entry.entityName == candidate->Name();
							});
					});
				if (hasAddableInteractTrigger)
				{
					ImGui::Separator();
					if (ImGui::BeginMenu("+ Add Entity"))
					{
						for (const std::unique_ptr<Entity>& candidate : scene->Objects())
						{
							if (!candidate)
								continue;
							const TriggerSphere* trigger = candidate->GetComponent<TriggerSphere>();
							if (!trigger || !trigger->Enabled() || !trigger->HasMode("Interact"))
								continue;
							const bool alreadyAdded = std::any_of(widget.worldAnchorOffsets.begin(),
								widget.worldAnchorOffsets.end(), [&candidate](const GameGUIWidgetDef::WorldAnchorOffset& entry)
								{
									return entry.entityName == candidate->Name();
								});
							if (alreadyAdded)
								continue;
							const std::string itemLabel = candidate->Name() + "##" + std::to_string(candidate->Id());
							if (ImGui::MenuItem(itemLabel.c_str()))
							{
								widget.SetWorldOffsetFor(candidate->Name(), glm::vec3(0.0f));
								widget.worldAnchorEntity = candidate->Name();
								widget.worldAnchorUseSubmesh = false;
								widget.worldX = widget.worldY = widget.worldZ = 0.0f;
								SyncRuntimePreview();
							}
						}
						ImGui::EndMenu();
					}
				}
					ImGui::EndCombo();
				}

				selectedEntry = std::find_if(widget.worldAnchorOffsets.begin(),
				widget.worldAnchorOffsets.end(), [&widget](const GameGUIWidgetDef::WorldAnchorOffset& entry)
				{
					return entry.entityName == widget.worldAnchorEntity;
				});
			float position[3] = { widget.worldX, widget.worldY, widget.worldZ };
			if (selectedEntry != widget.worldAnchorOffsets.end())
			{
				Entity* selectedEntity = nullptr;
				if (scene)
					for (const std::unique_ptr<Entity>& candidate : scene->Objects())
						if (candidate && candidate->Name() == selectedEntry->entityName)
						{
							selectedEntity = candidate.get();
							break;
						}
				const TriggerSphere* selectedTrigger = selectedEntity
					? selectedEntity->GetComponent<TriggerSphere>() : nullptr;
				if (!selectedTrigger || !selectedTrigger->Enabled() || !selectedTrigger->HasMode("Interact"))
					ImGui::TextWrapped("Selected entity has no enabled Interact TriggerSphere.");
				position[0] = selectedEntry->offset.x;
				position[1] = selectedEntry->offset.y;
				position[2] = selectedEntry->offset.z;
			}
			ImGui::SetNextItemWidth(-1.0f);
			if (ImGui::DragFloat3("Position", position, 1.0f, -100000.0f, 100000.0f, "%.2f"))
			{
				if (selectedEntry != widget.worldAnchorOffsets.end())
					selectedEntry->offset = glm::vec3(position[0], position[1], position[2]);
				widget.worldX = position[0];
				widget.worldY = position[1];
				widget.worldZ = position[2];
				SyncRuntimePreview();
			}
			if (selectedEntry != widget.worldAnchorOffsets.end())
			{
				if (ImGui::SmallButton("Remove Entity"))
				{
					widget.worldAnchorOffsets.erase(selectedEntry);
					if (widget.worldAnchorOffsets.empty())
					{
						widget.worldAnchorEntity.clear();
						widget.worldX = widget.worldY = widget.worldZ = 0.0f;
					}
					else
					{
						widget.worldAnchorEntity = widget.worldAnchorOffsets.front().entityName;
						widget.worldX = widget.worldAnchorOffsets.front().offset.x;
						widget.worldY = widget.worldAnchorOffsets.front().offset.y;
						widget.worldZ = widget.worldAnchorOffsets.front().offset.z;
					}
					SyncRuntimePreview();
				}
			}
				ImGui::Unindent();
			}
		}
		ImGui::Unindent();
	}

}

void GameGUICreator::DrawImageSpriteField(GameGUIWidgetDef& widget)
{
	if (!GameGUICreatorHelpers::DrawImageSpriteCombo(widget))
		return;

	if (widget.solidWhiteBox)
	{
		if (widget.width <= 0 || widget.height <= 0)
			widget.width = widget.height = 128;
		widget.defaultWidth = widget.width;
		widget.defaultHeight = widget.height;
	}
	else if (!widget.texture.empty())
	{
		int textureWidth = 0;
		int textureHeight = 0;
		if (!GameGUICreatorHelpers::GetTextureDimensions(
			GameGUICreatorHelpers::ResolveTexturePath(widget.texture), textureWidth, textureHeight))
			return;
		GameGUICreatorHelpers::RefreshTextureBaseline(widget, widget.texture, false);
		widget.width = widget.defaultWidth;
		widget.height = widget.defaultHeight;
	}
	SyncRuntimePreview();
}
