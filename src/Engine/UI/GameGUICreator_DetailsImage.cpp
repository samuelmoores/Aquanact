#include "Engine/UI/GameGUICreator.h"
#include "Engine/UI/GameGUICreatorHelpers.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"

#include <imgui.h>
#include <algorithm>
#include <cmath>

void GameGUICreator::DrawImageWidgetDetails(GameGUIAsset& asset, GameGUIWidgetDef& widget)
{
	char nameBuffer[256] = {};
	std::snprintf(nameBuffer, sizeof(nameBuffer), "%s", widget.name.c_str());
	if (ImGui::InputText("Name", nameBuffer, sizeof(nameBuffer)))
	{
		if (IsWidgetNameAvailable(asset, nameBuffer, &widget))
		{
			RenameWidget(asset, widget, nameBuffer);
			SyncRuntimePreview();
		}
	}
	if (ImGui::CollapsingHeader("Transform"))
	{
		ImGui::Indent();
		if (!widget.worldAnchored)
		{
			int imagePosition[2] = { widget.x, widget.y };
			if (ImGui::DragInt2("Position", imagePosition, 1.0f))
			{
				widget.x = imagePosition[0];
				widget.y = imagePosition[1];
				SyncRuntimePreview();
			}
			ImGui::SameLine();
		}
		if (ImGui::Checkbox("World Anchored", &widget.worldAnchored))
		{
			SyncRuntimePreview();
		}

		static bool lockXY = true;
		int size[2] = { std::max(1, widget.width), std::max(1, widget.height) };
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
		ImGui::SameLine();
		ImGui::Checkbox("Lock", &lockXY);

		if (widget.worldAnchored)
		{
			if (ImGui::Checkbox("Draw at Active Entity", &widget.worldAnchorFollowTrigger))
			{
				SyncRuntimePreview();
			}
			const bool drawAtActiveEntity = widget.worldAnchorFollowTrigger;
			if (drawAtActiveEntity)
				ImGui::Indent();
			const char* anchorLabel = widget.worldAnchorEntity.empty()
				? "<World Position>" : widget.worldAnchorEntity.c_str();
			const char* entityLabel = drawAtActiveEntity ? "Test Active Entity" : "World Object";
			if (ImGui::BeginCombo(entityLabel, anchorLabel))
			{
				if (ImGui::Selectable("<World Position>", widget.worldAnchorEntity.empty()))
				{
					widget.SetWorldOffsetFor(widget.worldAnchorEntity,
						glm::vec3(widget.worldX, widget.worldY, widget.worldZ));
					widget.worldAnchorEntity.clear();
					widget.worldAnchorUseSubmesh = false;
					widget.worldX = widget.worldY = widget.worldZ = 0.0f;
					SyncRuntimePreview();
				}
				if (Scene* scene = Root::Current().Scenes().ActiveLevel())
				{
					for (const std::unique_ptr<Entity>& object : scene->Objects())
					{
						if (!object)
							continue;
						const bool selected = widget.worldAnchorEntity == object->Name();
						if (ImGui::Selectable(object->Name().c_str(), selected))
						{
							widget.SetWorldOffsetFor(widget.worldAnchorEntity,
								glm::vec3(widget.worldX, widget.worldY, widget.worldZ));
							widget.worldAnchorEntity = object->Name();
							widget.worldAnchorUseSubmesh = false;
							const glm::vec3 objectOffset = widget.WorldOffsetFor(widget.worldAnchorEntity);
							widget.worldX = objectOffset.x;
							widget.worldY = objectOffset.y;
							widget.worldZ = objectOffset.z;
							SyncRuntimePreview();
						}
						if (selected)
							ImGui::SetItemDefaultFocus();
					}
				}
				ImGui::EndCombo();
			}
			float worldOffset[3] = { widget.worldX, widget.worldY, widget.worldZ };
			if (ImGui::DragFloat3("World Offset", worldOffset, 1.0f, -100000.0f, 100000.0f, "%.2f"))
			{
				widget.worldX = worldOffset[0];
				widget.worldY = worldOffset[1];
				widget.worldZ = worldOffset[2];
				widget.SetWorldOffsetFor(widget.worldAnchorEntity, glm::vec3(worldOffset[0], worldOffset[1], worldOffset[2]));
				SyncRuntimePreview();
			}
			if (drawAtActiveEntity)
				ImGui::Unindent();
		}
		ImGui::Unindent();
	}

	if (ImGui::CollapsingHeader("Parent / Child"))
	{
		ImGui::Indent();
		DrawWidgetParentPanelField(asset, widget);
		for (GameGUIWidgetDef& child : asset.widgets)
		{
			if (child.parentName != widget.name)
				continue;
			ImGui::PushID(child.name.c_str());
			ImGui::TextUnformatted(child.name.c_str());
			DrawWidgetParentPanelField(asset, child);
			ImGui::PopID();
		}
		ImGui::Unindent();
	}

	if (ImGui::Checkbox("Visible in editor", &widget.editorVisible))
	{
		SyncRuntimePreview();
	}

}

void GameGUICreator::DrawImageSpriteField(GameGUIWidgetDef& widget)
{
	std::string selectedTexture = widget.texture;
	if (!GameGUICreatorHelpers::DrawTextureCombo("Sprite", selectedTexture, true, "<White Box>"))
		return;

	if (selectedTexture.empty())
	{
		widget.texture.clear();
		widget.solidWhiteBox = true;
		if (widget.width <= 0 || widget.height <= 0)
			widget.width = widget.height = 128;
		widget.defaultWidth = widget.width;
		widget.defaultHeight = widget.height;
	}
	else
	{
		int textureWidth = 0;
		int textureHeight = 0;
		if (!GameGUICreatorHelpers::GetTextureDimensions(
			GameGUICreatorHelpers::ResolveTexturePath(selectedTexture), textureWidth, textureHeight))
			return;
		widget.texture = selectedTexture;
		widget.solidWhiteBox = false;
		GameGUICreatorHelpers::RefreshTextureBaseline(widget, selectedTexture, false);
		widget.width = widget.defaultWidth;
		widget.height = widget.defaultHeight;
	}
	SyncRuntimePreview();
}

void GameGUICreator::DrawIconWidgetDetails(GameGUIAsset& asset, GameGUIWidgetDef& widget)
{
	static const char* const iconSkins[] = {
		"ButtonRightSkin", "ButtonLeftSkin", "ButtonUpSkin", "ButtonDownSkin"
	};
	static const char* const iconNames[] = { "Arrow Right", "Arrow Left", "Arrow Up", "Arrow Down" };
	char nameBuffer[256] = {};
	std::snprintf(nameBuffer, sizeof(nameBuffer), "%s", widget.name.c_str());
	if (ImGui::InputText("Name", nameBuffer, sizeof(nameBuffer))
		&& IsWidgetNameAvailable(asset, nameBuffer, &widget))
	{
		RenameWidget(asset, widget, nameBuffer);
		SyncRuntimePreview();
	}
	DrawWidgetParentPanelField(asset, widget);

	int iconIndex = 0;
	for (int i = 0; i < 4; ++i)
		if (widget.skin == iconSkins[i])
			iconIndex = i;
	if (ImGui::Combo("Icon", &iconIndex, iconNames, IM_ARRAYSIZE(iconNames)))
	{
		widget.skin = iconSkins[iconIndex];
		SyncRuntimePreview();
	}

	int position[2] = { widget.x, widget.y };
	if (ImGui::DragInt2("Position", position, 1.0f))
	{
		widget.x = position[0];
		widget.y = position[1];
		SyncRuntimePreview();
	}
	int size = std::max(1, widget.width);
	if (ImGui::DragInt("Size", &size, 1.0f, 8, 1024))
	{
		widget.width = widget.height = widget.defaultWidth = widget.defaultHeight = std::max(8, size);
		SyncRuntimePreview();
	}

	ImGui::Separator();
}
