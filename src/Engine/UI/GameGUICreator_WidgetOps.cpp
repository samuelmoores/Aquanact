#include "Engine/UI/GameGUICreator.h"

#include "Engine/Core/Root.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/Window.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/UI/GameGUIAssetUtils.h"
#include "Engine/UI/GameGUICreatorHelpers.h"

#include <algorithm>
#include <cmath>
#include <imgui.h>
#include <iterator>
#include <limits>
#include <unordered_map>
#include <unordered_set>

void GameGUICreator::AddButtonWidget()
{
	GameGUIAsset& asset = CurrentGameGUI();
	GameGUIWidgetDef widget;
	widget.type = "Button";
	widget.name = MakeUniqueWidgetName(asset, m_newWidgetName[0] != '\0' ? m_newWidgetName : "Button");
	widget.text = widget.name;
	// Standalone buttons do not pass through ApplyPanelButtonLayout, so give
	// them usable dimensions before CenterWidget and preview creation.
	widget.defaultWidth = widget.width = 160;
	widget.defaultHeight = widget.height = 40;
	widget.texture = m_newWidgetTexture;
	widget.layer = "Main";
	widget.parentName = m_newWidgetParentWidget;
	widget.action = m_newWidgetAction;
	widget.launchLevel = m_newWidgetLaunchLevel;
	widget.targetPanel = m_newWidgetTargetPanel;
	CenterWidget(widget);
	asset.widgets.push_back(widget);
	if (!m_newWidgetParentWidget.empty())
	{
		auto panel = std::find_if(asset.widgets.begin(), asset.widgets.end(), [this](const GameGUIWidgetDef& candidate) { return candidate.type == "Panel" && candidate.name == m_newWidgetParentWidget; });
		if (panel != asset.widgets.end())
		{
			// Apply the panel's current text defaults only when the button is
			// created. Subsequent layout edits must preserve per-button styling.
			GameGUIWidgetDef& newButton = asset.widgets.back();
			newButton.textColor = panel->panelButtonTextColor;
			newButton.fontName = panel->panelButtonFontName;
			newButton.fontSize = panel->panelButtonFontSize;
			ApplyPanelButtonLayout(*panel);
			if (!panel->uniformButtonSpacing)
			{
				CenterWidget(newButton);
			}
		}
	}
	m_newWidgetParentWidget.clear();
	m_selectedWidgetIndex = static_cast<int>(asset.widgets.size() - 1);
}

bool GameGUICreator::AddImageWidget()
{
	GameGUIAsset& asset = CurrentGameGUI();
	GameGUIWidgetDef widget;
	widget.type = "Image";
	widget.name = MakeUniqueWidgetName(asset, m_newWidgetName[0] != '\0' ? m_newWidgetName : "Image");
	widget.parentName = m_newWidgetParentWidget;
	widget.solidWhiteBox = m_newWidgetSolidWhiteBox;
	widget.texture = widget.solidWhiteBox ? std::string{} : m_newWidgetTexture;
	widget.skin = m_newWidgetSkin;
	widget.layer = "Main";
	if (widget.solidWhiteBox)
	{
		widget.defaultWidth = widget.width = m_newWidgetImageWidth;
		widget.defaultHeight = widget.height = m_newWidgetImageHeight;
	}
	else if (!widget.texture.empty())
	{
		if (!GameGUICreatorHelpers::RefreshTextureBaseline(widget, widget.texture, false))
		{
			Root::Current().Debugger().LogMessage("Create Image aborted: select a valid image file first.");
			return false;
		}
		widget.width = widget.defaultWidth;
		widget.height = widget.defaultHeight;
	}
	else
	{
		widget.width = widget.defaultWidth = std::max(1, m_newWidgetImageWidth);
		widget.height = widget.defaultHeight = std::max(1, m_newWidgetImageHeight);
	}
	{
		CenterWidget(widget);
	}
	asset.widgets.push_back(widget);
	m_selectedWidgetIndex = static_cast<int>(asset.widgets.size() - 1);
	return true;
}

void GameGUICreator::AddProgressBarWidget()
{
	GameGUIAsset& asset = CurrentGameGUI();
	GameGUIWidgetDef widget;
	widget.type = "ProgressBar";
	widget.name = MakeUniqueWidgetName(asset, m_newWidgetName[0] != '\0' ? m_newWidgetName : "ProgressBar");
	widget.parentName = m_newWidgetParentWidget;
	widget.texture = m_newWidgetTexture;
	widget.layer = "Main";
	if (!GameGUICreatorHelpers::RefreshTextureBaseline(widget, widget.texture, true))
	{
		widget.defaultWidth = 256;
		widget.defaultHeight = 32;
	}
	widget.width = widget.defaultWidth;
	widget.height = widget.defaultHeight;
	CenterWidget(widget);
	asset.widgets.push_back(widget);
	m_selectedWidgetIndex = static_cast<int>(asset.widgets.size() - 1);
}

void GameGUICreator::AddPanelWidget()
{
	GameGUIAsset& asset = CurrentGameGUI();
	GameGUIWidgetDef panel;
	panel.type = "Panel";
	panel.name = MakeUniqueWidgetName(asset, m_newWidgetName[0] != '\0' ? m_newWidgetName : "Panel");
	panel.skin = "PanelSkin";
	panel.layer = "Main";
	panel.width = 300;
	panel.height = 300;
	panel.visible = m_newPanelVisible;
	{
		int framebufferWidth = 0;
		int framebufferHeight = 0;
		Root::Current().WindowRef().GetFramebufferSize(framebufferWidth, framebufferHeight);
		panel.x = std::max(0, (framebufferWidth - panel.width) / 2);
		panel.y = std::max(0, (framebufferHeight - panel.height) / 2);
	}
	asset.widgets.push_back(panel);
	m_activeEditingPanel = panel.name;
	m_selectedWidgetIndex = static_cast<int>(asset.widgets.size() - 1);
}

void GameGUICreator::AddTextWidget()
{
	GameGUIAsset& asset = CurrentGameGUI();
	GameGUIWidgetDef widget;
	widget.type = "Text";
	widget.name = MakeUniqueWidgetName(asset, m_newWidgetName[0] != '\0' ? m_newWidgetName : "Text");
	widget.parentName = m_newWidgetParentWidget;
	widget.text = widget.name;
	widget.width =         500;
	widget.height =        100;
	widget.defaultWidth = widget.width;
	widget.defaultHeight = widget.height;
	widget.fontSize = 30;

	widget.layer = "Main";

	CenterWidget(widget);

	asset.widgets.push_back(widget);
	m_selectedWidgetIndex = static_cast<int>(asset.widgets.size() - 1);
}

void GameGUICreator::CenterWidget(GameGUIWidgetDef& widget)
{
	widget.anchor = GameGUIAnchor::Center;
	widget.x = 0;
	widget.y = 0;
}

bool GameGUICreator::IsWidgetNameAvailable(const GameGUIAsset& asset, const std::string& name, const GameGUIWidgetDef* ignoredWidget) const
{
	if (name.empty())
	{
		return false;
	}
	return std::none_of(asset.widgets.begin(), asset.widgets.end(), [&name, ignoredWidget](const GameGUIWidgetDef& candidate)
	{
		return &candidate != ignoredWidget && candidate.name == name;
	});
}

std::string GameGUICreator::MakeUniqueWidgetName(const GameGUIAsset& asset, const std::string& preferredName) const
{
	const std::string baseName = preferredName.empty() ? "Widget" : preferredName;
	if (IsWidgetNameAvailable(asset, baseName))
	{
		return baseName;
	}
	for (int suffix = 2; ; ++suffix)
	{
		const std::string candidate = baseName + " " + std::to_string(suffix);
		if (IsWidgetNameAvailable(asset, candidate))
		{
			return candidate;
		}
	}
}

std::string GameGUICreator::OwningPanelName(const GameGUIAsset& asset, const GameGUIWidgetDef& widget) const
{
	if (widget.type == "Panel")
	{
		return widget.name;
	}

	std::string parentName = widget.parentName;
	for (std::size_t depth = 0; !parentName.empty() && depth < asset.widgets.size(); ++depth)
	{
		auto parent = std::find_if(asset.widgets.begin(), asset.widgets.end(), [&parentName](const GameGUIWidgetDef& candidate)
		{
			return candidate.name == parentName;
		});
		if (parent == asset.widgets.end())
		{
			return {};
		}
		if (parent->type == "Panel")
		{
			return parent->name;
		}
		parentName = parent->parentName;
	}
	return {};
}

void GameGUICreator::RefreshActiveEditingPanel()
{
	GameGUIAsset& asset = CurrentGameGUI();
	const bool activePanelExists = std::any_of(asset.widgets.begin(), asset.widgets.end(), [this](const GameGUIWidgetDef& widget)
	{
		return widget.type == "Panel" && widget.name == m_activeEditingPanel;
	});
	if (activePanelExists)
	{
		return;
	}

	auto firstPanel = std::find_if(asset.widgets.begin(), asset.widgets.end(), [](const GameGUIWidgetDef& widget)
	{
		return widget.type == "Panel";
	});
	m_activeEditingPanel = firstPanel == asset.widgets.end() ? std::string{} : firstPanel->name;
}

void GameGUICreator::DrawWidgetParentPanelField(GameGUIAsset& asset, GameGUIWidgetDef& widget)
{
	const char* parentLabel = widget.parentName.empty() ? "<No Parent>" : widget.parentName.c_str();
	if (!ImGui::BeginCombo("Parent widget", parentLabel))
	{
		return;
	}

	auto selectParent = [this, &asset, &widget](const std::string& parentName)
	{
		const std::string previousParent = widget.parentName;
		widget.parentName = parentName;
		if (previousParent != parentName)
		{
			CenterWidget(widget);
		}
		std::string owningPanel;
		if (!parentName.empty())
		{
			const auto newParent = std::find_if(asset.widgets.begin(), asset.widgets.end(), [&parentName](const GameGUIWidgetDef& candidate)
			{
				return candidate.name == parentName;
			});
			if (newParent != asset.widgets.end())
				owningPanel = OwningPanelName(asset, *newParent);
		}
		if (widget.action == GameGUIActionType::SubPanel && widget.targetPanel == owningPanel)
			widget.targetPanel.clear();
		for (GameGUIWidgetDef& panel : asset.widgets)
		{
			if (panel.type == "Panel" && (panel.name == previousParent || panel.name == parentName))
			{
				ApplyPanelButtonLayout(panel);
			}
		}
		if (!owningPanel.empty())
			m_activeEditingPanel = owningPanel;
		SyncRuntimePreview();
	};

	if (ImGui::Selectable("<No Parent>", widget.parentName.empty()))
	{
		selectParent({});
	}
	for (const GameGUIWidgetDef& candidate : asset.widgets)
	{
		if (candidate.name == widget.name || GameGUICreatorHelpers::WouldCreateParentCycle(asset, widget.name, candidate.name))
		{
			continue;
		}
		const bool selected = widget.parentName == candidate.name;
		if (ImGui::Selectable(candidate.name.c_str(), selected))
		{
			selectParent(candidate.name);
		}
		if (selected)
		{
			ImGui::SetItemDefaultFocus();
		}
	}
	ImGui::EndCombo();
}

void GameGUICreator::ApplyPanelButtonLayout(GameGUIWidgetDef& panel)
{
	GameGUIAsset& asset = CurrentGameGUI();
	panel.panelButtonSkin = "MultiListButtonSkin";
	int nativeWidth = 29;
	int nativeHeight = 26;
	if (panel.panelButtonSkin == "CheckBoxSkin") { nativeWidth = 23; nativeHeight = 21; }
	else if (panel.panelButtonSkin == "RadioButtonSkin") { nativeWidth = 21; nativeHeight = 20; }
	else if (panel.panelButtonSkin == "ButtonCloseSkin") { nativeWidth = 18; nativeHeight = 17; }
	else if (panel.panelButtonSkin == "EditBoxSkin") { nativeWidth = 29; nativeHeight = 26; }
	else if (panel.panelButtonSkin == "MenuBarSkin") { nativeWidth = 27; nativeHeight = 26; }
	else if (panel.panelButtonSkin == "MenuItemSkin") { nativeWidth = 25; nativeHeight = 20; }
	else if (panel.panelButtonSkin == "ListBoxItemSkin") { nativeWidth = 43; nativeHeight = 10; }
	else if (panel.panelButtonSkin == "ClientDefaultSkin") { nativeWidth = 66; nativeHeight = 59; }
	else if (panel.panelButtonSkin == "ClientTileSkin") { nativeWidth = 34; nativeHeight = 18; }
	else if (panel.panelButtonSkin == "ScrollPanelHSkin") { nativeWidth = 19; nativeHeight = 15; }
	else if (panel.panelButtonSkin == "ScrollPanelVSkin") { nativeWidth = 15; nativeHeight = 19; }
	else if (panel.panelButtonSkin == "PanelSkin") { nativeWidth = 23; nativeHeight = 22; }
	else if (panel.panelButtonSkin == "CaptionEmptySkin" || panel.panelButtonSkin == "CaptionSkin" || panel.panelButtonSkin == "CaptionWithButtonSkin") { nativeWidth = 68; nativeHeight = 28; }
	else if (panel.panelButtonSkin == "WindowFrameSkin") { nativeWidth = 23; nativeHeight = 20; }
	else if (panel.panelButtonSkin == "TabHeaderButtonSkin") { nativeWidth = 52; nativeHeight = 23; }
	else if (panel.panelButtonSkin == "TabPanelSkin") { nativeWidth = 43; nativeHeight = 39; }
	else if (panel.panelButtonSkin == "MenuItemNormalSkin") { nativeWidth = 43; nativeHeight = 10; }
	else if (panel.panelButtonSkin == "MultiListButtonSkin") { nativeWidth = 32; nativeHeight = 21; }

	if (panel.panelButtonWidth <= 0 || panel.panelButtonHeight <= 0)
	{
		panel.panelButtonWidth = std::max(1, static_cast<int>(std::lround(nativeWidth * panel.panelButtonScale)));
		panel.panelButtonHeight = std::max(1, static_cast<int>(std::lround(nativeHeight * panel.panelButtonScale)));
	}

	std::vector<GameGUIWidgetDef*> buttons;

	for (GameGUIWidgetDef& widget : asset.widgets)
	{
		if (widget.type == "Button" && widget.parentName == panel.name) 
			buttons.push_back(&widget);
	}

	if (buttons.empty())
		return;

	for (GameGUIWidgetDef* button : buttons)
	{
		button->width = std::max(1, panel.panelButtonWidth);
		button->height = std::max(1, panel.panelButtonHeight);
		// Text style is intentionally not copied here. This function is also
		// called for panel size, spacing, position, and order changes; those
		// layout edits must not reset per-button font settings.
	}

	std::vector<std::pair<int, int>> localPositions(buttons.size());
	int groupWidth = 0;
	int groupHeight = 0;
	if (panel.uniformButtonSpacing)
	{
		const int buttonCount = static_cast<int>(buttons.size());
		const int gap = panel.panelButtonGap;
		const bool horizontal = panel.horizontalButtonLayout;
		groupWidth = horizontal ? buttonCount * panel.panelButtonWidth + (buttonCount - 1) * gap
			: panel.panelButtonWidth;
		groupHeight = horizontal ? panel.panelButtonHeight
			: buttonCount * panel.panelButtonHeight + (buttonCount - 1) * gap;
		int offset = 0;
		for (std::size_t index = 0; index < buttons.size(); ++index)
		{
			localPositions[index] = horizontal ? std::pair<int, int>{ offset, 0 }
				: std::pair<int, int>{ 0, offset };
			offset += (horizontal ? panel.panelButtonWidth : panel.panelButtonHeight) + gap;
		}
	}
	else
	{
		std::vector<std::pair<int, int>> currentPositions;
		currentPositions.reserve(buttons.size());
		int minX = std::numeric_limits<int>::max();
		int minY = std::numeric_limits<int>::max();
		int maxX = std::numeric_limits<int>::min();
		int maxY = std::numeric_limits<int>::min();
		for (GameGUIWidgetDef* button : buttons)
		{
			const auto position = GameGUIAssetUtils::ResolveAnchoredPosition(button->anchor,
				button->x, button->y, button->width, button->height, panel.width, panel.height);
			currentPositions.push_back(position);
			minX = std::min(minX, position.first);
			minY = std::min(minY, position.second);
			maxX = std::max(maxX, position.first + button->width);
			maxY = std::max(maxY, position.second + button->height);
		}
		groupWidth = maxX - minX;
		groupHeight = maxY - minY;
		for (std::size_t index = 0; index < currentPositions.size(); ++index)
			localPositions[index] = { currentPositions[index].first - minX, currentPositions[index].second - minY };
	}

	const auto [groupLeft, groupTop] = GameGUIAssetUtils::ResolveAnchoredPosition(
		panel.panelButtonArrayAnchor, panel.panelButtonArrayX, panel.panelButtonArrayY,
		groupWidth, groupHeight, panel.width, panel.height);
	for (std::size_t index = 0; index < buttons.size(); ++index)
	{
		GameGUIWidgetDef& button = *buttons[index];
		const auto [buttonX, buttonY] = GameGUIAssetUtils::OffsetForAnchoredPosition(button.anchor,
			groupLeft + localPositions[index].first, groupTop + localPositions[index].second,
			button.width, button.height, panel.width, panel.height);
		button.x = buttonX;
		button.y = buttonY;
	}
}

void GameGUICreator::DeleteSelectedWidget()
{
	GameGUIAsset& asset = CurrentGameGUI();

	if (m_selectedWidgetIndex < 0 || m_selectedWidgetIndex >= static_cast<int>(asset.widgets.size()))
	{
		return;
	}

	const std::size_t selectedIndex = static_cast<std::size_t>(m_selectedWidgetIndex);
	const std::string deletedName = asset.widgets[selectedIndex].name;
	const bool deletedWidgetWorldAnchored = asset.widgets[selectedIndex].worldAnchored;
	const std::string parentName = asset.widgets[selectedIndex].type == "Button"
		? asset.widgets[selectedIndex].parentName : std::string{};

	for (GameGUIWidgetDef& widget : asset.widgets)
	{
		if (widget.parentName == deletedName)
		{
			if (!widget.worldAnchored && !deletedWidgetWorldAnchored)
			{
				int absoluteX = widget.x;
				int absoluteY = widget.y;
				const GameGUIWidgetDef* current = &widget;
				std::unordered_set<std::string> visited;
				while (current && !current->parentName.empty()
					&& visited.insert(current->name).second)
				{
					const GameGUIWidgetDef* parent = GameGUIAssetUtils::FindWidget(asset, current->parentName);
					if (!parent || parent->worldAnchored)
						break;
					absoluteX += parent->x + (parent->width - current->width) / 2;
					absoluteY += parent->y + (parent->height - current->height) / 2;
					current = parent;
				}
				if (current && current->parentName.empty())
				{
					widget.x = absoluteX;
					widget.y = absoluteY;
				}
			}
			widget.parentName.clear();
		}
		if (widget.targetPanel == deletedName)
		{
			widget.targetPanel.clear();
		}
	}

	asset.widgets.erase(asset.widgets.begin() + static_cast<std::ptrdiff_t>(m_selectedWidgetIndex));
	if (m_newWidgetParentWidget == deletedName)
		m_newWidgetParentWidget.clear();
	if (m_newWidgetTargetPanel == deletedName)
		m_newWidgetTargetPanel.clear();
	if (!parentName.empty())
	{
		const auto parent = std::find_if(asset.widgets.begin(), asset.widgets.end(), [&parentName](const GameGUIWidgetDef& widget)
		{
			return widget.type == "Panel" && widget.name == parentName;
		});
		if (parent != asset.widgets.end() && parent->uniformButtonSpacing)
			ApplyPanelButtonLayout(*parent);
	}

	if (asset.widgets.empty())
	{
		m_selectedWidgetIndex = -1;
	}
	else if (m_selectedWidgetIndex >= static_cast<int>(asset.widgets.size()))
	{
		m_selectedWidgetIndex = static_cast<int>(asset.widgets.size() - 1);
	}
	RefreshActiveEditingPanel();

	SyncRuntimePreview();
}

bool GameGUICreator::MoveSelectedWidgetTo(const std::string& targetAssetName)
{
	if (m_selectedWidgetIndex < 0 || m_selectedWidgetIndex >= static_cast<int>(CurrentGameGUI().widgets.size()))
		return false;

	const std::size_t sourceIndex = GUIIndex(m_selectedGUI);
	std::size_t targetIndex = m_assets.size();
	for (std::size_t i = 0; i < m_assets.size(); ++i)
		if (m_assets[i].name == targetAssetName)
		{
			targetIndex = i;
			break;
		}
	if (targetIndex >= m_assets.size() || targetIndex == sourceIndex)
		return false;

	GameGUIAsset& source = m_assets[sourceIndex];
	GameGUIAsset& target = m_assets[targetIndex];
	const GameGUIWidgetDef selected = source.widgets[static_cast<std::size_t>(m_selectedWidgetIndex)];
	const std::string selectedName = selected.name;

	// Move the selected widget and its descendants as one hierarchy so parent
	// references remain valid in the destination GameGUI.
	std::unordered_set<std::string> movingNames{ selectedName };
	bool foundChild = true;
	while (foundChild)
	{
		foundChild = false;
		for (const GameGUIWidgetDef& candidate : source.widgets)
			if (!candidate.parentName.empty() && movingNames.contains(candidate.parentName)
				&& movingNames.insert(candidate.name).second)
				foundChild = true;
	}
	std::vector<GameGUIWidgetDef> moving;
	for (const GameGUIWidgetDef& candidate : source.widgets)
		if (movingNames.contains(candidate.name))
			moving.push_back(candidate);

	// Detach the moved root from its old parent and preserve its approximate
	// absolute layout position using the same coordinate rule as widget deletion.
	auto movedRoot = std::find_if(moving.begin(), moving.end(), [&selectedName](const GameGUIWidgetDef& widget)
	{
		return widget.name == selectedName;
	});
	if (movedRoot != moving.end() && !movedRoot->parentName.empty() && !movedRoot->worldAnchored)
	{
		int absoluteX = movedRoot->x;
		int absoluteY = movedRoot->y;
		const GameGUIWidgetDef* current = &*movedRoot;
		std::unordered_set<std::string> visited;
		while (current && !current->parentName.empty() && visited.insert(current->name).second)
		{
			const GameGUIWidgetDef* parent = GameGUIAssetUtils::FindWidget(source, current->parentName);
			if (!parent || parent->worldAnchored)
				break;
			absoluteX += parent->x + (parent->width - current->width) / 2;
			absoluteY += parent->y + (parent->height - current->height) / 2;
			current = parent;
		}
		if (current && current->parentName.empty())
		{
			movedRoot->x = absoluteX;
			movedRoot->y = absoluteY;
		}
	}
	if (movedRoot != moving.end())
		movedRoot->parentName.clear();

	source.widgets.erase(std::remove_if(source.widgets.begin(), source.widgets.end(), [&movingNames](const GameGUIWidgetDef& widget)
	{
		return movingNames.contains(widget.name);
	}), source.widgets.end());
	for (GameGUIWidgetDef& remaining : source.widgets)
	{
		if (movingNames.contains(remaining.parentName))
			remaining.parentName.clear();
		if (movingNames.contains(remaining.targetPanel))
			remaining.targetPanel.clear();
	}
	if (m_newWidgetParentWidget.size() && movingNames.contains(m_newWidgetParentWidget))
		m_newWidgetParentWidget.clear();
	if (movingNames.contains(m_newWidgetTargetPanel))
		m_newWidgetTargetPanel.clear();

	// Make destination names unique, then remap links within the moved subtree.
	std::unordered_set<std::string> reservedNames;
	for (const GameGUIWidgetDef& widget : target.widgets)
		reservedNames.insert(widget.name);
	std::unordered_map<std::string, std::string> renamed;
	for (GameGUIWidgetDef& widget : moving)
	{
		const std::string originalName = widget.name;
		std::string uniqueName = originalName;
		for (int suffix = 2; reservedNames.contains(uniqueName); ++suffix)
			uniqueName = originalName + "_" + std::to_string(suffix);
		reservedNames.insert(uniqueName);
		renamed.emplace(originalName, uniqueName);
		widget.name = std::move(uniqueName);
	}
	for (GameGUIWidgetDef& widget : moving)
	{
		if (const auto parent = renamed.find(widget.parentName); parent != renamed.end())
			widget.parentName = parent->second;
		else
			widget.parentName.clear();
		if (const auto panel = renamed.find(widget.targetPanel); panel != renamed.end())
			widget.targetPanel = panel->second;
		else if (!widget.targetPanel.empty() && !GameGUIAssetUtils::FindWidget(target, widget.targetPanel))
			widget.targetPanel.clear();
	}

	const std::string movedRootName = renamed[selectedName];
	const std::size_t movedRootIndex = target.widgets.size();
	target.widgets.insert(target.widgets.end(), std::make_move_iterator(moving.begin()), std::make_move_iterator(moving.end()));

	m_selectedWidgetIndex = source.widgets.empty() ? -1 : std::min(m_selectedWidgetIndex, static_cast<int>(source.widgets.size()) - 1);
	RefreshActiveEditingPanel();
	SaveSelectedRoleGUI();

	m_selectedGUI = static_cast<GUIRole>(targetIndex);
	m_selectedWidgetIndex = static_cast<int>(movedRootIndex);
	LoadNavigationSettingsFromAsset();
	m_activeEditingPanel.clear();
	RefreshActiveEditingPanel();
	SyncRuntimePreview();
	SaveSelectedRoleGUI();
	Root::Current().Debugger().LogMessage("Moved GameGUI widget hierarchy '" + selectedName + "' to " + target.name
		+ " as '" + movedRootName + "'");
	return true;
}

void GameGUICreator::RenameWidget(GameGUIAsset& asset, GameGUIWidgetDef& widget, const std::string& newName)
{
	if (newName.empty() || newName == widget.name)
		return;

	const std::string previousName = widget.name;
	widget.name = newName;
	if (m_newWidgetParentWidget == previousName)
		m_newWidgetParentWidget = newName;
	for (GameGUIWidgetDef& other : asset.widgets)
	{
		if (other.parentName == previousName)
			other.parentName = newName;
		if (other.targetPanel == previousName)
			other.targetPanel = newName;
	}
	if (m_activeEditingPanel == previousName)
		m_activeEditingPanel = newName;
}
