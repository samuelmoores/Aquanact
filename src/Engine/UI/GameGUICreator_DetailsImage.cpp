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
			SaveSelectedRoleGUI();
		}
	}
	if (ImGui::CollapsingHeader("Transform"))
	{
		ImGui::Indent();
		if (!widget.worldAnchored)
		{
			const char* positionLabel = widget.parentName.empty() ? "Position" : "Position in Parent";
			int imagePosition[2] = {
				widget.parentName.empty() ? widget.x + widget.width / 2 : widget.x,
				widget.parentName.empty() ? widget.y + widget.height / 2 : widget.y };
			if (ImGui::DragInt2(positionLabel, imagePosition, 1.0f))
			{
				widget.x = widget.parentName.empty() ? imagePosition[0] - widget.width / 2 : imagePosition[0];
				widget.y = widget.parentName.empty() ? imagePosition[1] - widget.height / 2 : imagePosition[1];
				SyncRuntimePreview();
				SaveSelectedRoleGUI();
			}
		}
		else
			ImGui::TextDisabled("Position is controlled by the world anchor below.");
		ImGui::SameLine();
		if (ImGui::Checkbox("World Anchored", &widget.worldAnchored))
		{
			SyncRuntimePreview();
			SaveSelectedRoleGUI();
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
			const int centerX = widget.x + widget.width / 2;
			const int centerY = widget.y + widget.height / 2;
			widget.width = newWidth;
			widget.height = newHeight;
			widget.x = centerX - widget.width / 2;
			widget.y = centerY - widget.height / 2;
			SyncRuntimePreview();
			SaveSelectedRoleGUI();
		}
		ImGui::SameLine();
		ImGui::Checkbox("Lock", &lockXY);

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
		ImGui::Unindent();
	}

	if (ImGui::CollapsingHeader("Bindings"))
	{
		ImGui::Indent();
		std::string selectedTexture = widget.texture;
		if (GameGUICreatorHelpers::DrawTextureCombo("Sprite", selectedTexture, true, "<White Box>"))
		{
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
				const int previousWidth = widget.width;
				const int previousHeight = widget.height;
				widget.texture = selectedTexture;
				widget.solidWhiteBox = false;
				GameGUICreatorHelpers::RefreshTextureBaseline(widget, selectedTexture, false);
				widget.width = widget.defaultWidth;
				widget.height = widget.defaultHeight;
				widget.x += (previousWidth - widget.width) / 2;
				widget.y += (previousHeight - widget.height) / 2;
			}
			SyncRuntimePreview();
			SaveSelectedRoleGUI();
		}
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
		SaveSelectedRoleGUI();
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
		RenameWidget(asset, widget, nameBuffer);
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
