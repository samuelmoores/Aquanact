#include "Engine/UI/GameGUICreatorView.h"
#include "Engine/UI/GameGUICreator.h"
#include "Engine/UI/GameGUICreatorHelpers.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/SceneManager.h"

#include <imgui.h>
#include <algorithm>
#include <cmath>

void GameGUICreatorView::DrawProgressBarWidgetDetails(GameGUICreator& creator, GameGUIAsset& asset, GameGUIWidgetDef& widget)
{
	char nameBuffer[256] = {};
	std::snprintf(nameBuffer, sizeof(nameBuffer), "%s", widget.name.c_str());
	if (ImGui::InputText("Name", nameBuffer, sizeof(nameBuffer)))
	{
		if (creator.IsWidgetNameAvailable(asset, nameBuffer, &widget))
		{
			creator.RenameWidget(asset, widget, nameBuffer);
			creator.SyncRuntimePreview();
		}
	}
	if (ImGui::Checkbox("Visible in editor", &widget.editorVisible))
	{
		creator.SyncRuntimePreview();
	}
	creator.DrawWidgetParentPanelField(asset, widget);

	if (GameGUICreatorHelpers::DrawTextureCombo("Fill texture", widget.texture, false, "<No Texture>"))
	{
		if (GameGUICreatorHelpers::RefreshTextureBaseline(widget, widget.texture, true))
		{
			widget.width = widget.defaultWidth;
			widget.height = widget.defaultHeight;
		}
		creator.SyncRuntimePreview();
	}

	int position[2] = { widget.x, widget.y };
	bool changed = false;
	const char* positionLabel = widget.parentName.empty() ? "Screen Position" : "Position in Parent";
	if (ImGui::DragInt2(positionLabel, position, 1.0f))
	{
		widget.x = position[0];
		widget.y = position[1];
		changed = true;
	}

	int size[2] = { widget.width, widget.height };
	if (ImGui::DragInt2("Size", size, 1.0f, 1, 4000))
	{
		widget.width = std::max(1, size[0]);
		widget.height = std::max(1, size[1]);
		changed = true;
	}

	if (changed)
	{
		creator.SyncRuntimePreview();
	}

}
