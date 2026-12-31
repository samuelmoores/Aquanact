#include "Engine/UI/GameGUICreator.h"
#include "Engine/UI/GameGUIAssetUtils.h"
#include "Engine/UI/GameGUICreatorHelpers.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/SceneManager.h"

#include <imgui.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace
{
	bool IsAudioFile(const std::filesystem::path& path)
	{
		const std::string extension = path.extension().string();
		return extension == ".wav" || extension == ".mp3" || extension == ".ogg" || extension == ".flac";
	}
}

namespace
{
	bool IsButtonControlledByPanel(const GameGUIAsset& asset, const GameGUIWidgetDef& widget)
	{
		return std::any_of(asset.widgets.begin(), asset.widgets.end(), [&widget](const GameGUIWidgetDef& candidate)
		{
			return candidate.type == "Panel" && candidate.id == widget.parentName;
		});
	}

	void DrawSceneCombo(const char* label, std::string& selectedScene)
	{
		SceneManager& sceneManager = Root::Current().Scenes();
		std::vector<std::string> sceneNames = sceneManager.SceneNames(SceneManager::SceneKind::Level);
		const std::vector<std::string> cutsceneNames = sceneManager.SceneNames(SceneManager::SceneKind::Cutscene);
		sceneNames.insert(sceneNames.end(), cutsceneNames.begin(), cutsceneNames.end());

		const char* sceneLabel = selectedScene.empty() ? "<Select Scene>" : selectedScene.c_str();
		if (ImGui::BeginCombo(label, sceneLabel))
		{
			for (const std::string& sceneName : sceneNames)
			{
				const bool selected = selectedScene == sceneName;
				if (ImGui::Selectable(sceneName.c_str(), selected))
				{
					selectedScene = sceneName;
				}
				if (selected)
				{
					ImGui::SetItemDefaultFocus();
				}
			}
			ImGui::EndCombo();
		}
		if (sceneNames.empty())
		{
			ImGui::TextDisabled("No levels or cutscenes are available.");
		}
	}
}

void GameGUICreator::DrawButtonLaunchSceneField(GameGUIWidgetDef& widget)
{
	if (widget.action != GameGUIActionType::NewGame && widget.action != GameGUIActionType::LoadScene)
	{
		widget.launchLevel.clear();
		return;
	}

	const std::string previousScene = widget.launchLevel;
	DrawSceneCombo(widget.action == GameGUIActionType::LoadScene ? "Scene to load" : "Level to load", widget.launchLevel);
	if (widget.launchLevel != previousScene)
	{
		SyncRuntimePreview();
		ProjectManager& projects = Root::Current().Projects();
		if (!projects.CurrentProjectPath().empty())
		{
			projects.SaveProject(projects.CurrentProjectPath(), Root::Current().Scenes());
		}
	}
}

void GameGUICreator::DrawButtonWidgetDetails(GameGUIAsset& asset, GameGUIWidgetDef& widget)
{
	const bool controlledByPanel = IsButtonControlledByPanel(asset, widget);

	if (ImGui::CollapsingHeader("Button###ButtonWidgetDetailsV1"))
	{
		ImGui::Indent();
		char buttonText[256] = {};
		std::snprintf(buttonText, sizeof(buttonText), "%s", widget.text.c_str());
		if (ImGui::InputText("Button text", buttonText, sizeof(buttonText)))
		{
			widget.text = buttonText;
			SyncRuntimePreview();
		}
		if (!controlledByPanel)
		{
			if (ImGui::Checkbox("Visible in editor", &widget.editorVisible))
				SyncRuntimePreview();
			if (ImGui::Checkbox("Show button text", &widget.showButtonText))
				SyncRuntimePreview();
		}
		ImGui::Unindent();
	}

	if (!controlledByPanel && ImGui::CollapsingHeader("Transform###ButtonTransformV1"))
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
		int buttonPosition[2] = { widget.x, widget.y };
		if (ImGui::DragInt2("Position", buttonPosition, 1.0f))
		{
			widget.x = buttonPosition[0];
			widget.y = buttonPosition[1];
			SyncRuntimePreview();
		}
		int buttonSize[2] = { widget.width, widget.height };
		if (ImGui::DragInt2("Size", buttonSize, 1.0f, 1, 4000, "%d px", ImGuiSliderFlags_AlwaysClamp))
		{
			widget.width = buttonSize[0];
			widget.height = buttonSize[1];
			SyncRuntimePreview();
		}
		ImGui::Unindent();
	}

	if (!controlledByPanel && ImGui::CollapsingHeader("Appearance###ButtonAppearanceV1"))
	{
		ImGui::Indent();
		if (ImGui::Checkbox("Use button skin", &widget.useSkin))
			SyncRuntimePreview();

		if (ImGui::DragInt("Text size", &widget.fontSize, 1.0f, 1, 256, "%d px",
			ImGuiSliderFlags_AlwaysClamp))
			SyncRuntimePreview();

		float textColour[3] = { 0.0f, 0.0f, 0.0f };
		std::sscanf(widget.textColor.c_str(), "%f %f %f", &textColour[0], &textColour[1], &textColour[2]);
		if (ImGui::ColorEdit3("Text color", textColour))
		{
			char colourValue[96] = {};
			std::snprintf(colourValue, sizeof(colourValue), "%.3f %.3f %.3f", textColour[0], textColour[1], textColour[2]);
			widget.textColor = colourValue;
			SyncRuntimePreview();
		}

		const auto audioRoot = GameGUICreatorHelpers::SourceRoot() / "assets";
		std::string focusSoundLabel = widget.focusSound.empty() ? "<No focus sound>" : widget.focusSound;
		if (ImGui::BeginCombo("Focus sound", focusSoundLabel.c_str()))
		{
			if (ImGui::Selectable("<No focus sound>", widget.focusSound.empty()))
			{
				widget.focusSound.clear();
				SyncRuntimePreview();
			}
			std::error_code ec;
			if (std::filesystem::exists(audioRoot, ec))
			{
				for (const auto& entry : std::filesystem::recursive_directory_iterator(audioRoot, ec))
				{
					if (ec || !entry.is_regular_file() || !IsAudioFile(entry.path())) continue;
					const auto relative = std::filesystem::relative(entry.path(), audioRoot, ec).generic_string();
					if (ImGui::Selectable(relative.c_str(), widget.focusSound == relative))
					{
						widget.focusSound = relative;
						SyncRuntimePreview();
					}
				}
			}
			ImGui::EndCombo();
		}
		ImGui::Unindent();
	}

	if (ImGui::CollapsingHeader("Behavior###ButtonBehaviorV1"))
	{
		ImGui::Indent();
		GameGUIActionType action = widget.action;
		if (ImGui::BeginCombo("Action", GameGUICreatorHelpers::ActionLabel(action)))
		{
			const GameGUIActionType options[] = {
				GameGUIActionType::None,
				GameGUIActionType::NewGame,
				GameGUIActionType::LoadScene,
				GameGUIActionType::Pause,
				GameGUIActionType::Resume,
				GameGUIActionType::SubPanel,
				GameGUIActionType::Quit,
			};
			for (GameGUIActionType option : options)
			{
				const bool selected = option == action;
				if (ImGui::Selectable(GameGUICreatorHelpers::ActionLabel(option), selected))
				{
					action = option;
					widget.action = action;
					if (action != GameGUIActionType::NewGame && action != GameGUIActionType::LoadScene)
						widget.launchLevel.clear();
					if (action != GameGUIActionType::SubPanel)
						widget.targetPanel.clear();
					SyncRuntimePreview();
				}
				if (selected)
					ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}

		if (widget.action == GameGUIActionType::NewGame || widget.action == GameGUIActionType::LoadScene)
			DrawButtonLaunchSceneField(widget);

		if (widget.action == GameGUIActionType::SubPanel)
		{
			const std::string sourcePanel = OwningPanelName(asset, widget);
			if (sourcePanel.empty())
			{
				widget.targetPanel.clear();
				ImGui::TextDisabled("Sub Panel buttons must belong to a panel.");
			}
			else
			{
				const bool targetExists = std::any_of(asset.widgets.begin(), asset.widgets.end(), [&widget](const GameGUIWidgetDef& candidate)
				{
					return candidate.type == "Panel" && candidate.id == widget.targetPanel;
				});
				const bool targetValid = targetExists && widget.targetPanel != sourcePanel;
				const auto* target = GameGUIAssetUtils::FindWidget(asset, widget.targetPanel);
				const char* targetLabel = target ? target->name.c_str() : "<Select Panel>";
				if (ImGui::BeginCombo("Target panel", targetLabel))
				{
					for (const GameGUIWidgetDef& candidate : asset.widgets)
					{
						if (candidate.type != "Panel" || candidate.id == sourcePanel)
							continue;
						const bool selected = widget.targetPanel == candidate.id;
						if (ImGui::Selectable((candidate.name + "###" + candidate.id).c_str(), selected))
						{
							widget.targetPanel = candidate.id;
							SyncRuntimePreview();
						}
						if (selected)
							ImGui::SetItemDefaultFocus();
					}
					ImGui::EndCombo();
				}
				if (!widget.targetPanel.empty() && !targetValid)
					ImGui::TextDisabled("Target panel is missing or matches the source; choose a replacement.");
			}
		}
		ImGui::Unindent();
	}

	if (ImGui::CollapsingHeader("Hierarchy###ButtonHierarchyV1"))
	{
		ImGui::Indent();
		DrawWidgetParentPanelField(asset, widget);
		ImGui::Unindent();
	}
}
