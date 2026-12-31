#include "Engine/UI/GameGUICreator.h"
#include "Engine/UI/GameGUIAssetUtils.h"
#include "Engine/UI/GameGUICreatorHelpers.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/Window.h"

#include <imgui.h>
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string_view>

namespace
{
	void LogPanelFitScreen(const std::string& message)
	{
		const auto projectPath = Root::Current().Projects().CurrentProjectPath();
		const auto path = projectPath.parent_path() / "reports" / "gamegui_fit_screen_debug.txt";
	std::error_code error;
	std::filesystem::create_directories(path.parent_path(), error);
	std::ofstream log(path, std::ios::app);
	if (log) log << message << '\n';
	}

	void SyncPanelChildButtonTextStyle(GameGUIAsset& asset, const GameGUIWidgetDef& panel)
	{
		for (GameGUIWidgetDef& child : asset.widgets)
		{
			if (child.type == "Button" && child.parentName == panel.id)
			{
				child.textColor = panel.panelButtonTextColor;
				child.fontName = panel.panelButtonFontName;
				child.fontSize = panel.panelButtonFontSize;
			}
		}
	}

	bool DrawPanelButtonFocusSound(GameGUIWidgetDef& widget)
	{
		bool changed = false;
		const auto audioRoot = GameGUICreatorHelpers::SourceRoot() / "assets";
		const std::string panelSoundFileName = widget.panelButtonFocusSound.empty()
			? std::string("<No panel focus sound>")
			: std::filesystem::path(widget.panelButtonFocusSound).filename().string();
		if (!ImGui::BeginCombo("Button focus sound", panelSoundFileName.c_str()))
		{
			return false;
		}

		if (ImGui::Selectable("<No panel focus sound>", widget.panelButtonFocusSound.empty()))
		{
			widget.panelButtonFocusSound.clear();
			changed = true;
		}
		std::error_code ec;
		if (std::filesystem::exists(audioRoot, ec))
		{
			for (const auto& entry : std::filesystem::recursive_directory_iterator(audioRoot, ec))
			{
				if (ec || !entry.is_regular_file())
				{
					continue;
				}
				const std::string extension = entry.path().extension().string();
				if (extension != ".wav" && extension != ".mp3" && extension != ".ogg" && extension != ".flac")
				{
					continue;
				}

				const std::string relative = std::filesystem::relative(entry.path(), audioRoot, ec).generic_string();
				const std::string fileName = entry.path().filename().string();
				if (ImGui::Selectable(fileName.c_str(), widget.panelButtonFocusSound == relative))
				{
					widget.panelButtonFocusSound = relative;
					changed = true;
				}
			}
		}
		ImGui::EndCombo();
		return changed;
	}
}

void GameGUICreator::DrawPanelWidgetDetails(GameGUIAsset& asset, GameGUIWidgetDef& widget)
{
	bool changed = false;
	bool layoutChanged = false;
	if (ImGui::CollapsingHeader("Panel###PanelDetailsV2"))
	{
		ImGui::Indent();
		const char* currentSkin = widget.skin.empty() ? "PanelSkin" : widget.skin.c_str();
		if (ImGui::BeginCombo("Panel skin", widget.useSkin ? currentSkin : "None"))
		{
			if (ImGui::Selectable("Box", widget.useSkin && widget.skin == "__SolidColorBox"))
			{
				widget.skin = "__SolidColorBox";
				widget.useSkin = true;
				changed = true;
			}
			if (ImGui::Selectable("None", !widget.useSkin) && widget.useSkin)
			{
				widget.useSkin = false;
				changed = true;
			}
			static constexpr const char* panelSkins[] = { "PanelSkin", "WindowFrameSkin", "TabPanelSkin", "ClientDefaultSkin" };
			for (const char* skin : panelSkins)
			{
				const bool selected = widget.useSkin && std::string_view(currentSkin) == skin;
				if (ImGui::Selectable(skin, selected) && !selected)
				{
					widget.skin = skin;
					widget.useSkin = true;
					changed = true;
					break;
				}
			}
			ImGui::EndCombo();
		}
		if (widget.useSkin && widget.skin == "__SolidColorBox")
		{
			float color[3] = { 1.0f, 1.0f, 1.0f };
			std::sscanf(widget.textColor.c_str(), "%f %f %f", &color[0], &color[1], &color[2]);
			if (ImGui::ColorEdit3("Box color", color))
			{
				char value[96];
				std::snprintf(value, sizeof(value), "%g %g %g", color[0], color[1], color[2]);
				widget.textColor = value;
				changed = true;
			}
			if (ImGui::SliderFloat("Box alpha", &widget.alpha, 0.0f, 1.0f)) changed = true;
		}
		if (ImGui::Checkbox("Visible in editor", &widget.editorVisible))
			changed = true;
		ImGui::Unindent();
	}

	if (ImGui::CollapsingHeader("Transform###PanelTransformV2"))
	{
		ImGui::Indent();
		static constexpr const char* anchorNames[] = {
			"Top Left", "Top Center", "Top Right",
			"Center Left", "Center", "Center Right",
			"Bottom Left", "Bottom Center", "Bottom Right"
		};
		int anchorIndex = static_cast<int>(widget.anchor);
		if (ImGui::Combo("Anchor", &anchorIndex, anchorNames, IM_ARRAYSIZE(anchorNames)))
		{
			GameGUIAssetUtils::SetAnchorPreservingPosition(widget,
				static_cast<GameGUIAnchor>(anchorIndex), asset.designWidth, asset.designHeight);
			changed = true;
		}
		int panelPosition[] = { widget.x, widget.y };
		if (ImGui::DragInt2("Position", panelPosition, 1.0f))
		{
			widget.x = panelPosition[0];
			widget.y = panelPosition[1];
			changed = true;
		}
	int panelSize[] = { widget.width, widget.height };
	if (!widget.fitToScreen && ImGui::DragInt2("Size", panelSize, 1.0f, 1, 4000, "%d px", ImGuiSliderFlags_AlwaysClamp))
		{
			widget.width = panelSize[0];
			widget.height = panelSize[1];
			layoutChanged = true;
		}
		bool fitToScreen = widget.fitToScreen;
		if (ImGui::Checkbox("Fit to screen", &fitToScreen))
		{
			if (fitToScreen)
			{
				widget.fitRestoreWidth = widget.width;
				widget.fitRestoreHeight = widget.height;
				int windowWidth = 0;
				int windowHeight = 0;
				Root::Current().WindowRef().GetWindowSize(windowWidth, windowHeight);
				widget.width = std::max(1, windowWidth);
				widget.height = std::max(1, windowHeight);
			}
			else if (widget.fitRestoreWidth > 0 && widget.fitRestoreHeight > 0)
			{
				widget.width = widget.fitRestoreWidth;
				widget.height = widget.fitRestoreHeight;
			}
			widget.fitToScreen = fitToScreen;
			LogPanelFitScreen("toggle panel=" + widget.id + " enabled=" + (widget.fitToScreen ? "true" : "false") +
				" authoredSize=" + std::to_string(widget.width) + "x" + std::to_string(widget.height));
			changed = true;
		}
		ImGui::Unindent();
	}

	std::vector<std::size_t> buttonIndices;
	for (std::size_t index = 0; index < asset.widgets.size(); ++index)
	{
		const GameGUIWidgetDef& candidate = asset.widgets[index];
		if (candidate.type == "Button" && candidate.parentName == widget.id)
			buttonIndices.push_back(index);
	}

	if (ImGui::CollapsingHeader("Button Array###PanelButtonArrayV2"))
	{
		ImGui::Indent();
		if (ImGui::Button("Add Button"))
		{
			OpenCreateWidgetPopup(NewWidgetType::Button);
			m_newWidgetParentWidget = widget.id;
		}

		if (ImGui::CollapsingHeader("Transform###PanelButtonArrayTransformV1"))
		{
			ImGui::Indent();
			static constexpr const char* anchorNames[] = {
				"Top Left", "Top Center", "Top Right",
				"Center Left", "Center", "Center Right",
				"Bottom Left", "Bottom Center", "Bottom Right"
			};
			int anchorIndex = static_cast<int>(widget.panelButtonArrayAnchor);
			if (ImGui::Combo("Anchor", &anchorIndex, anchorNames, IM_ARRAYSIZE(anchorNames)))
			{
				widget.panelButtonArrayAnchor = static_cast<GameGUIAnchor>(anchorIndex);
				layoutChanged = true;
			}
			int position[] = { widget.panelButtonArrayX, widget.panelButtonArrayY };
			if (ImGui::DragInt2("Position", position, 1.0f))
			{
				widget.panelButtonArrayX = position[0];
				widget.panelButtonArrayY = position[1];
				layoutChanged = true;
			}
			int buttonSize[] = { widget.panelButtonWidth, widget.panelButtonHeight };
			if (ImGui::DragInt2("Button size", buttonSize, 1.0f, 1, 4000, "%d px", ImGuiSliderFlags_AlwaysClamp))
			{
				widget.panelButtonWidth = buttonSize[0];
				widget.panelButtonHeight = buttonSize[1];
				layoutChanged = true;
			}
			if (ImGui::DragInt("Text size", &widget.panelButtonFontSize, 1.0f, 1, 256, "%d px",
				ImGuiSliderFlags_AlwaysClamp))
			{
				SyncPanelChildButtonTextStyle(asset, widget);
				changed = true;
			}
			ImGui::Unindent();
		}

		if (ImGui::CollapsingHeader("Layout###PanelButtonArrayLayoutV1"))
		{
			ImGui::Indent();
			layoutChanged |= ImGui::Checkbox("Auto arrange buttons", &widget.uniformButtonSpacing);
			if (widget.uniformButtonSpacing)
			{
				layoutChanged |= ImGui::Checkbox("Horizontal layout", &widget.horizontalButtonLayout);
				layoutChanged |= ImGui::DragInt("Button gap", &widget.panelButtonGap, 1.0f, 0, 4000, "%d px",
					ImGuiSliderFlags_AlwaysClamp);

				if (!buttonIndices.empty())
				{
					const auto buttonCount = static_cast<long long>(buttonIndices.size());
					const int buttonExtent = widget.horizontalButtonLayout ? widget.panelButtonWidth : widget.panelButtonHeight;
					const int panelExtent = widget.horizontalButtonLayout ? widget.width : widget.height;
					if (buttonCount * buttonExtent + (buttonCount - 1) * widget.panelButtonGap > panelExtent)
						ImGui::TextDisabled("Buttons extend past the panel edge.");
				}
			}
			if (buttonIndices.size() > 1)
			{
				ImGui::Separator();
				ImGui::TextDisabled("Order");
				for (std::size_t orderIndex = 0; orderIndex < buttonIndices.size(); ++orderIndex)
				{
					GameGUIWidgetDef& button = asset.widgets[buttonIndices[orderIndex]];
					ImGui::PushID(static_cast<int>(orderIndex));
					ImGui::BeginDisabled(orderIndex == 0);
					const bool moveUp = ImGui::ArrowButton("##MoveButtonUp", ImGuiDir_Up);
					ImGui::EndDisabled();
					ImGui::SameLine();

					ImGui::BeginDisabled(orderIndex + 1 == buttonIndices.size());
					const bool moveDown = ImGui::ArrowButton("##MoveButtonDown", ImGuiDir_Down);
					ImGui::EndDisabled();
					ImGui::SameLine();
					ImGui::TextUnformatted(button.name.c_str());
					ImGui::PopID();

					if (moveUp || moveDown)
					{
						const std::size_t adjacentIndex = moveUp ? orderIndex - 1 : orderIndex + 1;
						GameGUIWidgetDef& adjacent = asset.widgets[buttonIndices[adjacentIndex]];
						std::swap(button, adjacent);
						if (!widget.uniformButtonSpacing)
						{
							std::swap(button.x, adjacent.x);
							std::swap(button.y, adjacent.y);
						}
						layoutChanged = true;
						break;
					}
				}
			}
			ImGui::Unindent();
		}

		if (ImGui::CollapsingHeader("Style###PanelButtonArrayStyleV1"))
		{
			ImGui::Indent();
			changed |= ImGui::Checkbox("Show button skins", &widget.panelButtonUseSkin);

			float textColour[3] = {};
			std::sscanf(widget.panelButtonTextColor.c_str(), "%f %f %f", &textColour[0], &textColour[1], &textColour[2]);
			bool textChanged = false;
			if (ImGui::ColorEdit3("Text color", textColour))
			{
				char colourValue[96] = {};
				std::snprintf(colourValue, sizeof(colourValue), "%.3f %.3f %.3f", textColour[0], textColour[1], textColour[2]);
				widget.panelButtonTextColor = colourValue;
				textChanged = true;
			}
			if (textChanged)
			{
				SyncPanelChildButtonTextStyle(asset, widget);
				changed = true;
			}
			changed |= DrawPanelButtonFocusSound(widget);
			ImGui::Unindent();
		}
		ImGui::Unindent();
	}

	if (layoutChanged)
		ApplyPanelButtonLayout(widget);
	if (changed || layoutChanged)
	{
		SyncRuntimePreview();
	}
}
