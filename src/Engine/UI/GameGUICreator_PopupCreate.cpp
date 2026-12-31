#include "Engine/UI/GameGUICreator.h"
#include "Engine/UI/GameGUIAssetUtils.h"
#include "Engine/UI/GameGUICreatorHelpers.h"

#include "Engine/Core/Debug.h"
#include "Engine/Core/FrontEndManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"

#include <imgui.h>
#include <algorithm>

namespace {
	Entity* FindEntity(Scene* scene, const std::string& name)
	{
		if (!scene)
		{
			return nullptr;
		}
		for (const std::unique_ptr<Entity>& entity : scene->Entities())
		{
			if (entity && entity->Name() == name)
			{
				return entity.get();
			}
		}
		return nullptr;
	}
}

void GameGUICreator::DrawCreateWidgetPopup()
{
	// Opening the popup is a two-step ImGui flow:
	// 1. request the popup once when the flag is set
	// 2. draw the popup every frame while ImGui keeps it open
	if (m_showCreateWidgetPopup)
	{
		ImGui::OpenPopup("Create Widget");
		m_showCreateWidgetPopup = false;
	}

	if (!ImGui::BeginPopupModal("Create Widget", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		return;
	}

	switch (m_newWidgetType)
	{
	case NewWidgetType::Panel:
		DrawCreatePanelPopup();
		break;
	case NewWidgetType::ProgressBar:
		DrawCreateProgressBarPopup();
		break;
	case NewWidgetType::Image:
		DrawCreateImagePopup();
		break;
	case NewWidgetType::Text:
		DrawCreateTextPopup();
		break;
	case NewWidgetType::Button:
	default:
		DrawCreateButtonPopup();
		break;
	}

	ImGui::EndPopup();
}

void GameGUICreator::OpenCreateWidgetPopup(NewWidgetType type)
{
	m_newWidgetType = type;
	m_showCreateWidgetPopup = true;
	m_newWidgetAction = GameGUIActionType::None;
	m_newWidgetLaunchLevel.clear();
	m_newWidgetTargetPanel.clear();
	m_newWidgetName[0] = '\0';
	m_newWidgetTexture[0] = '\0';
	m_newWidgetSkin.clear();
	m_newWidgetSolidWhiteBox = false;
	m_newWidgetImageWidth = 128;
	m_newWidgetImageHeight = 128;
	if (type == NewWidgetType::Panel)
	{
		m_newWidgetParentWidget.clear();
		m_newPanelVisible = std::none_of(CurrentGameGUI().widgets.begin(), CurrentGameGUI().widgets.end(), [](const GameGUIWidgetDef& widget)
		{
			return widget.type == "Panel";
		});
	}
	else
	{
		RefreshActiveEditingPanel();
		m_newWidgetParentWidget = m_activeEditingPanel;
	}
}

void GameGUICreator::DrawCreateWidgetPopupHeader(const char* title)
{
	ImGui::TextUnformatted(title);
	DrawCreateWidgetNameField();
}

void GameGUICreator::DrawCreateWidgetPopupFooter()
{
	ImGui::SameLine();
	if (ImGui::Button("Cancel"))
	{
		ImGui::CloseCurrentPopup();
	}
}

void GameGUICreator::DrawCreateWidgetNameField()
{
	ImGui::InputText("Name", m_newWidgetName, sizeof(m_newWidgetName));
}

void GameGUICreator::DrawCreateWidgetTextureField()
{
	// Texture picking is reused by image and progress bar creation.
	// The only widget-specific decision here is whether the field appears.
	std::string texturePath = m_newWidgetTexture;
	ImGui::TextUnformatted("Texture");
	if (GameGUICreatorHelpers::DrawTexturePicker("##NewWidgetTexture", texturePath, false, "<No Texture>"))
	{
		std::snprintf(m_newWidgetTexture, sizeof(m_newWidgetTexture), "%s", texturePath.c_str());
	}
}

void GameGUICreator::DrawCreateActionField()
{
	// Button creation is the only popup path that currently needs action binding.
	// If more widget types gain launch behavior, this block should become shared.
	GameGUIActionType action = m_newWidgetAction;
	const char* bindingLabel = GameGUICreatorHelpers::ActionLabel(action);
	if (ImGui::BeginCombo("Action", bindingLabel))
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
			}
			if (selected)
			{
				ImGui::SetItemDefaultFocus();
			}
		}
		ImGui::EndCombo();
	}
	m_newWidgetAction = action;
	if (m_newWidgetAction != GameGUIActionType::NewGame && m_newWidgetAction != GameGUIActionType::LoadScene)
	{
		m_newWidgetLaunchLevel.clear();
	}
	if (m_newWidgetAction != GameGUIActionType::SubPanel)
	{
		m_newWidgetTargetPanel.clear();
	}
}

void GameGUICreator::DrawCreateParentWidgetField()
{
	GameGUIAsset& asset = CurrentGameGUI();
	const auto* currentParent = GameGUIAssetUtils::FindWidget(asset, m_newWidgetParentWidget);
	const char* parentLabel = currentParent ? currentParent->name.c_str() : "<No Parent>";
	if (!ImGui::BeginCombo("Parent Widget", parentLabel))
	{
		return;
	}
	if (ImGui::Selectable("<No Parent>", m_newWidgetParentWidget.empty()))
	{
		m_newWidgetParentWidget.clear();
		m_newWidgetTargetPanel.clear();
	}
	for (const GameGUIWidgetDef& parentWidget : asset.widgets)
	{
		if (!IsWidgetInPreview(asset, parentWidget))
			continue;
		const bool selected = m_newWidgetParentWidget == parentWidget.id;
		const std::string label = parentWidget.name + " (" + parentWidget.type + ")###" + parentWidget.id;
		if (ImGui::Selectable(label.c_str(), selected))
		{
			m_newWidgetParentWidget = parentWidget.id;
			const std::string owningPanel = OwningPanelName(asset, parentWidget);
			if (!owningPanel.empty())
				m_activeEditingPanel = owningPanel;
			if (m_newWidgetTargetPanel == owningPanel)
			{
				m_newWidgetTargetPanel.clear();
			}
		}
		if (selected)
		{
			ImGui::SetItemDefaultFocus();
		}
	}
	ImGui::EndCombo();
}

void GameGUICreator::DrawCreateTargetPanelField()
{
	if (m_newWidgetAction != GameGUIActionType::SubPanel)
	{
		return;
	}
	GameGUIAsset& asset = CurrentGameGUI();
	const auto parentWidget = std::find_if(asset.widgets.begin(), asset.widgets.end(), [this, &asset](const GameGUIWidgetDef& widget)
	{
		return widget.id == m_newWidgetParentWidget &&
			IsWidgetInPreview(asset, widget);
	});
	const std::string sourcePanel = parentWidget == asset.widgets.end()
		? std::string{} : OwningPanelName(asset, *parentWidget);
	if (sourcePanel.empty())
	{
		ImGui::TextDisabled("Choose a parent widget inside a panel before selecting a target.");
		return;
	}

	const auto* target = GameGUIAssetUtils::FindWidget(asset, m_newWidgetTargetPanel);
	const char* targetLabel = target ? target->name.c_str() : "<Select Panel>";
	if (ImGui::BeginCombo("Target Panel", targetLabel))
	{
		for (const GameGUIWidgetDef& panel : asset.widgets)
		{
			if (panel.type != "Panel" || panel.id == sourcePanel ||
				!IsWidgetInPreview(asset, panel))
			{
				continue;
			}
			const bool selected = m_newWidgetTargetPanel == panel.id;
			if (ImGui::Selectable((panel.name + "###" + panel.id).c_str(), selected))
			{
				m_newWidgetTargetPanel = panel.id;
			}
			if (selected)
			{
				ImGui::SetItemDefaultFocus();
			}
		}
		ImGui::EndCombo();
	}
}

void GameGUICreator::DrawCreateLaunchLevelField()
{
	if (m_newWidgetAction != GameGUIActionType::NewGame)
	{
		m_newWidgetLaunchLevel.clear();
		return;
	}

	// The launch-scene picker follows the same ImGui combo pattern as the action
	// combo above: compute the label, open the combo, draw each selectable row,
	// and preserve keyboard focus on the selected row.
	SceneManager& sceneManager = Root::Current().Scenes();
	std::vector<std::string> sceneNames = sceneManager.SceneNames(SceneManager::SceneKind::Level);
	const std::vector<std::string> cutsceneNames = sceneManager.SceneNames(SceneManager::SceneKind::Cutscene);
	sceneNames.insert(sceneNames.end(), cutsceneNames.begin(), cutsceneNames.end());
	const char* launchLabel = m_newWidgetLaunchLevel.empty() ? "<Select Scene>" : m_newWidgetLaunchLevel.c_str();
	if (ImGui::BeginCombo("Launch Scene", launchLabel))
	{
		for (const std::string& levelName : sceneNames)
		{
			const bool selected = m_newWidgetLaunchLevel == levelName;
			if (ImGui::Selectable(levelName.c_str(), selected))
			{
				m_newWidgetLaunchLevel = levelName;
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

void GameGUICreator::DrawCreateButtonPopup()
{
	DrawCreateWidgetPopupHeader("Create a button widget:");
	ImGui::Separator();
	ImGui::TextUnformatted("Binding");
	DrawCreateParentWidgetField();
	DrawCreateActionField();
	DrawCreateLaunchLevelField();
	DrawCreateTargetPanelField();

	const auto parentWidget = std::find_if(CurrentGameGUI().widgets.begin(), CurrentGameGUI().widgets.end(), [this](const GameGUIWidgetDef& widget)
	{
		return widget.id == m_newWidgetParentWidget;
	});
	const std::string sourcePanel = parentWidget == CurrentGameGUI().widgets.end()
		? std::string{} : OwningPanelName(CurrentGameGUI(), *parentWidget);
	const bool invalidSubPanel = m_newWidgetAction == GameGUIActionType::SubPanel &&
		(sourcePanel.empty() || m_newWidgetTargetPanel.empty() || sourcePanel == m_newWidgetTargetPanel);
	ImGui::BeginDisabled(invalidSubPanel);
	if (ImGui::Button("Create"))
	{
		AddButtonWidget();
		SyncRuntimePreview();
		Root::Current().Debugger().LogMessage("Create Button requested");
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndDisabled();
	if (invalidSubPanel)
	{
		ImGui::TextDisabled("Sub Panel requires different source and target panels.");
	}

	DrawCreateWidgetPopupFooter();
}

void GameGUICreator::DrawCreatePanelPopup()
{
	DrawCreateWidgetPopupHeader("Create a panel widget:");
	ImGui::Checkbox("Visible on load", &m_newPanelVisible);

	if (ImGui::Button("Create"))
	{
		AddPanelWidget();
		SyncRuntimePreview();
		Root::Current().Debugger().LogMessage("Create Panel requested");
		ImGui::CloseCurrentPopup();
	}

	DrawCreateWidgetPopupFooter();
}

void GameGUICreator::DrawCreateImagePopup()
{
	DrawCreateWidgetPopupHeader("Create an image widget:");
	DrawCreateParentWidgetField();

	GameGUIWidgetDef spriteSelection;
	spriteSelection.texture = m_newWidgetTexture;
	spriteSelection.skin = m_newWidgetSkin;
	spriteSelection.solidWhiteBox = m_newWidgetSolidWhiteBox;
	if (GameGUICreatorHelpers::DrawImageSpritePicker(spriteSelection))
	{
		std::snprintf(m_newWidgetTexture, sizeof(m_newWidgetTexture), "%s", spriteSelection.texture.c_str());
		m_newWidgetSkin = spriteSelection.skin;
		m_newWidgetSolidWhiteBox = spriteSelection.solidWhiteBox;
	}
	if (m_newWidgetSolidWhiteBox)
	{
		int size[2] = { m_newWidgetImageWidth, m_newWidgetImageHeight };
		if (ImGui::DragInt2("Size", size, 1.0f, 1, 8192))
		{
			m_newWidgetImageWidth = std::max(1, size[0]);
			m_newWidgetImageHeight = std::max(1, size[1]);
		}
	}

	int imageWidth = 0;
	int imageHeight = 0;
	const bool hasValidImage = m_newWidgetSolidWhiteBox
		? m_newWidgetImageWidth > 0 && m_newWidgetImageHeight > 0
		: m_newWidgetTexture[0] != '\0'
			? GameGUICreatorHelpers::GetTextureDimensions(
				GameGUICreatorHelpers::ResolveTexturePath(m_newWidgetTexture), imageWidth, imageHeight)
			: !m_newWidgetSkin.empty();
	ImGui::BeginDisabled(!hasValidImage);
	if (ImGui::Button("Create") && AddImageWidget())
	{
		SyncRuntimePreview();
		Root::Current().Debugger().LogMessage("Create Image requested");
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndDisabled();

	DrawCreateWidgetPopupFooter();
}

void GameGUICreator::DrawCreateProgressBarPopup()
{
	DrawCreateWidgetPopupHeader("Create a progress bar widget:");
	DrawCreateParentWidgetField();
	DrawCreateWidgetTextureField();

	if (ImGui::Button("Create"))
	{
		AddProgressBarWidget();
		SyncRuntimePreview();
		Root::Current().Debugger().LogMessage("Create Progress Bar requested");
		ImGui::CloseCurrentPopup();
	}

	DrawCreateWidgetPopupFooter();
}

void GameGUICreator::DrawCreateTextPopup()
{
	DrawCreateWidgetPopupHeader("Create a text widget:");
	DrawCreateParentWidgetField();

	if (ImGui::Button("Create"))
	{
		AddTextWidget();
		SyncRuntimePreview();
		Root::Current().Debugger().LogMessage("Create Text requested");
		ImGui::CloseCurrentPopup();
	}

	DrawCreateWidgetPopupFooter();
}


