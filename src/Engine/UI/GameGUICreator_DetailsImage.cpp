#include "Engine/UI/GameGUICreator.h"
#include "Engine/UI/GameGUIAssetUtils.h"
#include "Engine/UI/GameGUICreatorHelpers.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"

#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <unordered_set>

bool GameGUICreator::DrawAddEntityOffset(GameGUIWidgetDef& widget, const Scene* scene)
{
	if (ImGui::SmallButton("Add Entity Offset"))
		ImGui::OpenPopup("Add Entity Offset");
	if (!ImGui::BeginPopup("Add Entity Offset"))
		return false;

	std::unordered_set<std::string> names;
	for (const auto& entry : widget.worldAnchorOffsets)
		names.insert(entry.entityName);
	const bool saveCurrentOffset = !widget.worldAnchorEntity.empty() && !names.contains(widget.worldAnchorEntity);
	bool hasCandidates = false;
	bool added = false;
	if (scene)
	{
		for (const auto& entity : scene->Objects())
		{
			if (!entity || entity->Name().empty() || !names.insert(entity->Name()).second)
				continue;

			hasCandidates = true;
			if (!ImGui::Selectable(entity->Name().c_str(), false))
				continue;

			const glm::vec3 currentOffset(widget.worldX, widget.worldY, widget.worldZ);
			const bool sameAnchor = widget.worldAnchorEntity == entity->Name();
			if (saveCurrentOffset)
				widget.SetWorldOffsetFor(widget.worldAnchorEntity, currentOffset);
			widget.SetWorldOffsetFor(entity->Name(), sameAnchor ? currentOffset : glm::vec3(0.0f));
			if (!sameAnchor)
			{
				widget.worldAnchorEntity = entity->Name();
				widget.worldAnchorUseSubmesh = false;
				widget.worldX = widget.worldY = widget.worldZ = 0.0f;
			}
			added = true;
			break;
		}
	}
	if (!hasCandidates)
		ImGui::TextDisabled("No other named entities in the active scene.");
	ImGui::EndPopup();
	return added;
}

bool GameGUICreator::DrawRemoveEntityOffset(GameGUIAsset& asset, const GameGUIWidgetDef& widget)
{
	if (widget.worldAnchorEntity.empty() || !ImGui::SmallButton("Remove Entity Offset"))
		return false;

	const std::string entityName = widget.worldAnchorEntity;
	const std::string& group = GameGUIAssetUtils::DeviceGroupName(widget);
	bool removed = false;
	for (auto& version : asset.widgets)
		if (GameGUIAssetUtils::DeviceGroupName(version) == group)
		{
			removed |= version.RemoveWorldOffsetFor(entityName);
			version.worldAnchorOffsetsConfigured = true;
		}
	return removed;
}

void GameGUICreator::DrawImageWidgetDetails(GameGUIAsset& asset, GameGUIWidgetDef& widget)
{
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
						return candidate.id == widget.parentName;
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

		if (widget.worldAnchored && ImGui::CollapsingHeader("Offsets###ImageOffsetsV1"))
		{
			ImGui::Indent();
			const Scene* scene = Root::Current().Scenes().ActiveLevel();
			const char* selectedName = widget.worldAnchorEntity.empty()
				? "<World Position>" : widget.worldAnchorEntity.c_str();
			ImGui::SetNextItemWidth(-1.0f);
			if (ImGui::BeginCombo("Entities", selectedName))
			{
				if (ImGui::Selectable("<World Position>", widget.worldAnchorEntity.empty()))
				{
					widget.worldAnchorEntity.clear();
					widget.worldAnchorUseSubmesh = false;
					SyncRuntimePreview();
				}
				for (const auto& entry : widget.worldAnchorOffsets)
				{
					const bool selected = widget.worldAnchorEntity == entry.entityName;
					if (ImGui::Selectable(entry.entityName.c_str(), selected))
					{
						widget.worldAnchorEntity = entry.entityName;
						if (!selected)
							widget.worldAnchorUseSubmesh = false;
						widget.worldX = entry.offset.x;
						widget.worldY = entry.offset.y;
						widget.worldZ = entry.offset.z;
						SyncRuntimePreview();
					}
					if (selected)
						ImGui::SetItemDefaultFocus();
				}
				ImGui::EndCombo();
			}

			if (DrawAddEntityOffset(widget, scene))
				SyncRuntimePreview();

			glm::vec3 position = widget.WorldOffsetFor(widget.worldAnchorEntity);
			ImGui::SetNextItemWidth(-1.0f);
			if (ImGui::DragFloat3(widget.worldAnchorEntity.empty() ? "World Position" : "World Offset",
				&position.x, 1.0f, -100000.0f, 100000.0f, "%.2f"))
			{
				widget.SetWorldOffsetFor(widget.worldAnchorEntity, position);
				widget.worldX = position.x;
				widget.worldY = position.y;
				widget.worldZ = position.z;
				SyncRuntimePreview();
			}
			if (DrawRemoveEntityOffset(asset, widget))
				SyncRuntimePreview();
			ImGui::Unindent();
		}
		ImGui::Unindent();
	}

}

void GameGUICreator::DrawImageSpriteField(GameGUIWidgetDef& widget)
{
	if (!GameGUICreatorHelpers::DrawImageSpritePicker(widget))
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
