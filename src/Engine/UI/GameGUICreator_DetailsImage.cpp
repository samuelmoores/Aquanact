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
	// Image widgets are intentionally simple: name plus one live texture picker.
	char nameBuffer[256] = {};
	std::snprintf(nameBuffer, sizeof(nameBuffer), "%s", widget.name.c_str());
	if (ImGui::InputText("Name", nameBuffer, sizeof(nameBuffer)))
	{
		if (IsWidgetNameAvailable(asset, nameBuffer, &widget))
		{
			widget.name = nameBuffer;
			SyncRuntimePreview();
			SaveSelectedRoleGUI();
		}
	}
	DrawWidgetParentPanelField(asset, widget);

	if (ImGui::Checkbox("World Anchored", &widget.worldAnchored))
	{
		SyncRuntimePreview();
		SaveSelectedRoleGUI();
	}
	if (widget.worldAnchored)
	{
		if (ImGui::Checkbox("Follow Active UI Trigger", &widget.worldAnchorFollowTrigger))
		{
			SyncRuntimePreview();
			SaveSelectedRoleGUI();
		}
		const char* anchorLabel = widget.worldAnchorEntity.empty()
			? "<World Position>" : widget.worldAnchorEntity.c_str();
		if (ImGui::BeginCombo("World Object", anchorLabel))
		{
			if (ImGui::Selectable("<World Position>", widget.worldAnchorEntity.empty()))
			{
				widget.SetWorldOffsetFor(widget.worldAnchorEntity,
					glm::vec3(widget.worldX, widget.worldY, widget.worldZ));
				widget.worldAnchorEntity.clear();
				widget.worldAnchorUseSubmesh = false;
				widget.worldX = widget.worldY = widget.worldZ = 0.0f;
				SyncRuntimePreview();
				SaveSelectedRoleGUI();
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
						SaveSelectedRoleGUI();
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
			SaveSelectedRoleGUI();
		}
		if (widget.worldAnchorFollowTrigger)
			ImGui::TextDisabled("At runtime, the selected UI TriggerSphere supplies the active world object.");
	}

	if (ImGui::Checkbox("Solid White Box", &widget.solidWhiteBox))
	{
		if (widget.solidWhiteBox)
		{
			widget.texture.clear();
			if (widget.width <= 0 || widget.height <= 0)
				widget.width = widget.height = 128;
			widget.defaultWidth = widget.width;
			widget.defaultHeight = widget.height;
		}
		SyncRuntimePreview();
		SaveSelectedRoleGUI();
	}

	if (widget.solidWhiteBox)
	{
		int size[2] = { widget.width, widget.height };
		if (ImGui::DragInt2("Size", size, 1.0f, 1, 8192))
		{
			widget.width = widget.defaultWidth = std::max(1, size[0]);
			widget.height = widget.defaultHeight = std::max(1, size[1]);
			SyncRuntimePreview();
			SaveSelectedRoleGUI();
		}
	}
	else
	{
		std::string selectedTexture = widget.texture;
		if (GameGUICreatorHelpers::DrawTextureCombo("Texture", selectedTexture, true, "<No Texture>"))
		{
			int textureWidth = 0;
			int textureHeight = 0;
			const bool validSelection = selectedTexture.empty()
				|| GameGUICreatorHelpers::GetTextureDimensions(
					GameGUICreatorHelpers::ResolveTexturePath(selectedTexture), textureWidth, textureHeight);
			if (validSelection)
			{
				widget.texture = selectedTexture;
				if (!selectedTexture.empty())
				{
					const int previousWidth = widget.width;
					const int previousHeight = widget.height;
					GameGUICreatorHelpers::RefreshTextureBaseline(widget, selectedTexture, false);
					widget.width = widget.defaultWidth;
					widget.height = widget.defaultHeight;
					widget.x += (previousWidth - widget.width) / 2;
					widget.y += (previousHeight - widget.height) / 2;
				}
				SyncRuntimePreview();
				SaveSelectedRoleGUI();
			}
		}
	}

	// Screen position is only used while the image is not anchored in the world.
	if (!widget.worldAnchored)
	{
		const char* positionLabel = widget.parentName.empty() ? "Screen Position" : "Position in Parent";
		int imagePosition[2] = {
			widget.parentName.empty() ? widget.x + widget.width / 2 : widget.x,
			widget.parentName.empty() ? widget.y + widget.height / 2 : widget.y };
		if (ImGui::DragInt2(positionLabel, imagePosition, 1.0f))
		{
			widget.x = widget.parentName.empty() ? imagePosition[0] - widget.width / 2 : imagePosition[0];
			widget.y = widget.parentName.empty() ? imagePosition[1] - widget.height / 2 : imagePosition[1];
			SyncRuntimePreview();
		}
	}

	// Image widgets use a single scalar size so width and height stay in sync.
	const int baseWidth = widget.defaultWidth > 0 ? widget.defaultWidth : std::max(1, widget.width);
	const int baseHeight = widget.defaultHeight > 0 ? widget.defaultHeight : std::max(1, widget.height);
	float imageScale = static_cast<float>(widget.width) / static_cast<float>(baseWidth);
	if (ImGui::DragFloat("Size", &imageScale, 0.01f, 0.1f, 10.0f))
	{
		const int previousWidth = widget.width;
		const int previousHeight = widget.height;
		const int centerX = widget.x + previousWidth / 2;
		const int centerY = widget.y + previousHeight / 2;
		widget.width = std::max(1, static_cast<int>(std::lround(static_cast<float>(baseWidth) * imageScale)));
		widget.height = std::max(1, static_cast<int>(std::lround(static_cast<float>(baseHeight) * imageScale)));
		widget.x = centerX - widget.width / 2;
		widget.y = centerY - widget.height / 2;

		SyncRuntimePreview();
		SaveSelectedRoleGUI();
	}

	ImGui::Separator();
	if (ImGui::Checkbox("Bind Visibility", &widget.bindingEnabled))
	{
		if (!widget.bindingEnabled)
		{
			widget.bindEntity.clear();
			widget.bindComponent.clear();
			widget.bindMember.clear();
			widget.bindEvent.clear();
		}
		SyncRuntimePreview();
		SaveSelectedRoleGUI();
	}
	if (widget.bindingEnabled)
	{
		Scene* activeLevel = Root::Current().Scenes().ActiveLevel();
		if (GameGUICreatorHelpers::DrawValueBindingControls(widget, activeLevel))
		{
			SyncRuntimePreview();
			SaveSelectedRoleGUI();
		}
		if (ImGui::Button("Clear Visibility Binding"))
		{
			widget.bindEntity.clear();
			widget.bindComponent.clear();
			widget.bindMember.clear();
			widget.bindEvent.clear();
			SyncRuntimePreview();
			SaveSelectedRoleGUI();
		}
	}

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
		widget.name = nameBuffer;
		SyncRuntimePreview();
		SaveSelectedRoleGUI();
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
		SaveSelectedRoleGUI();
	}

	int position[2] = {
		widget.parentName.empty() ? widget.x + widget.width / 2 : widget.x,
		widget.parentName.empty() ? widget.y + widget.height / 2 : widget.y };
	if (ImGui::DragInt2(widget.parentName.empty() ? "Screen Position" : "Position in Parent", position, 1.0f))
	{
		widget.x = widget.parentName.empty() ? position[0] - widget.width / 2 : position[0];
		widget.y = widget.parentName.empty() ? position[1] - widget.height / 2 : position[1];
		SyncRuntimePreview();
		SaveSelectedRoleGUI();
	}
	int size = std::max(1, widget.width);
	if (ImGui::DragInt("Size", &size, 1.0f, 8, 1024))
	{
		const int centerX = widget.x + widget.width / 2;
		const int centerY = widget.y + widget.height / 2;
		widget.width = widget.height = widget.defaultWidth = widget.defaultHeight = std::max(8, size);
		widget.x = centerX - widget.width / 2;
		widget.y = centerY - widget.height / 2;
		SyncRuntimePreview();
		SaveSelectedRoleGUI();
	}

	ImGui::Separator();
	if (ImGui::Checkbox("Bind Visibility", &widget.bindingEnabled))
	{
		if (!widget.bindingEnabled)
		{
			widget.bindEntity.clear();
			widget.bindComponent.clear();
			widget.bindMember.clear();
			widget.bindEvent.clear();
		}
		SyncRuntimePreview();
		SaveSelectedRoleGUI();
	}
	if (widget.bindingEnabled)
	{
		Scene* activeLevel = Root::Current().Scenes().ActiveLevel();
		if (GameGUICreatorHelpers::DrawValueBindingControls(widget, activeLevel))
		{
			SyncRuntimePreview();
			SaveSelectedRoleGUI();
		}
		if (ImGui::Button("Clear Visibility Binding"))
		{
			widget.bindEntity.clear();
			widget.bindComponent.clear();
			widget.bindMember.clear();
			widget.bindEvent.clear();
			SyncRuntimePreview();
			SaveSelectedRoleGUI();
		}
	}
}
