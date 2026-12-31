#include "Engine/UI/GameGUICreator.h"

#include "Engine/Core/Debug.h"
#include "Engine/Core/FrontEndManager.h"
#include "Engine/UI/GameGUIManager.h"
#include "Engine/UI/GameGUIAssetUtils.h"
#include "Engine/UI/GameGUICreatorHelpers.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/FileSystem.h"
#include "Engine/UI/EngineGUI.h"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace
{
	std::string EncodeWorldAnchorOffsets(const std::vector<GameGUIWidgetDef::WorldAnchorOffset>& offsets)
	{
		static constexpr char hex[] = "0123456789ABCDEF";
		std::string encoded;
		for (const auto& entry : offsets)
		{
			for (unsigned char character : entry.entityName)
			{
				encoded.push_back(hex[character >> 4]);
				encoded.push_back(hex[character & 0x0f]);
			}
			encoded += "," + std::to_string(entry.offset.x) + ","
				+ std::to_string(entry.offset.y) + "," + std::to_string(entry.offset.z) + ";";
		}
		return encoded;
	}

	void LogAssetReferenceWarnings(const GameGUIAsset& asset)
	{
		std::unordered_set<std::string> names;
		for (const GameGUIWidgetDef& widget : asset.widgets)
		{
			if (widget.id.empty() || !names.insert(widget.id).second)
			{
				Root::Current().Debugger().LogMessage("GameGUI save warning: empty or duplicate widget ID in " + asset.name + ": " + widget.id);
			}
		}

		for (const GameGUIWidgetDef& widget : asset.widgets)
		{
			if (!widget.parentName.empty() && names.find(widget.parentName) == names.end())
			{
				Root::Current().Debugger().LogMessage("GameGUI save warning: missing parent '" + widget.parentName + "' for widget " + widget.id);
			}
			if (widget.action != GameGUIActionType::SubPanel)
			{
				continue;
			}
			const auto target = std::find_if(asset.widgets.begin(), asset.widgets.end(), [&widget](const GameGUIWidgetDef& candidate)
			{
				return candidate.type == "Panel" && candidate.id == widget.targetPanel;
			});
			const GameGUIWidgetDef* source = GameGUIAssetUtils::FindOwningPanel(asset, widget);
			if (!source || widget.targetPanel.empty() || target == asset.widgets.end()
				|| target->id == source->id)
			{
				Root::Current().Debugger().LogMessage("GameGUI save warning: invalid SubPanel target for widget " + widget.id);
			}
		}
	}
}

void GameGUICreator::ReplaceSceneDestination(const std::string& previous, const std::string& replacement)
{
	for (GameGUIAsset& asset : m_assets)
		for (GameGUIWidgetDef& widget : asset.widgets)
			if ((widget.action == GameGUIActionType::NewGame || widget.action == GameGUIActionType::LoadScene) && widget.launchLevel == previous)
				widget.launchLevel = replacement;
}

void GameGUICreator::ApplyProjectState(const std::vector<ProjectStateData::PendingGameGUIAction>& actions)
{
	ReloadAssetsFromDisk();
	for (const ProjectStateData::PendingGameGUIAction& action : actions)
	{
		for (GameGUIAsset& asset : m_assets)
		{
			if (asset.name != action.assetName)
			{
				continue;
			}
			for (GameGUIWidgetDef& widget : asset.widgets)
			{
				if ((widget.id == action.widgetName || (widget.id == widget.name && widget.text == action.widgetName)) &&
					(widget.action == GameGUIActionType::NewGame || widget.action == GameGUIActionType::LoadScene))
				{
					widget.launchLevel = action.launchLevel;
					break;
				}
			}
			break;
		}
	}
}

void GameGUICreator::SaveSelectedRoleGUI()
{
	GameGUIAsset& asset = CurrentGameGUI();
	GameGUIAssetUtils::NormalizeParentHierarchy(asset);
	LogAssetReferenceWarnings(asset);
	asset.boxSkin = m_boxSkinIndex == 0 ? "WindowFrameSkin" : m_boxSkinIndex == 1 ? "PanelSkin" : m_boxSkinIndex == 2 ? "ButtonSkin" : m_boxSkinIndex == 3 ? "ButtonEmptySkin" : m_boxSkinIndex == 4 ? "TabPanelSkin" : "ClientDefaultSkin";
	asset.navigationMode = m_menuNavigationMode;
	asset.boxPadding = m_boxPadding;
	asset.boxOffsetX = m_boxOffsetX;
	asset.boxOffsetY = m_boxOffsetY;
	asset.pointerWidth = m_pointerWidth;
	asset.pointerHeight = m_pointerHeight;
	asset.pointerGap = m_pointerGap;
	asset.highlightR = m_highlightR;
	asset.highlightG = m_highlightG;
	asset.highlightB = m_highlightB;
	asset.selectedR = m_selectedR; asset.selectedG = m_selectedG; asset.selectedB = m_selectedB;
	asset.selectedR = m_selectedR; asset.selectedG = m_selectedG; asset.selectedB = m_selectedB;
	const std::filesystem::path projectAssetPath = GUIPathFor(asset);
	const std::filesystem::path executableAssetPath =
		Root::Current().FileSystemRef().ExecutableDirectory() / "assets" / "gameGUI" / (asset.name + ".json");

	std::ostringstream json;
	json << "{\n";
	json << "  \"name\": \"" << asset.name << "\",\n";
	json << "  \"testLevel\": \"" << asset.testLevel << "\",\n";
	json << "  \"designWidth\": " << asset.designWidth << ",\n";
	json << "  \"designHeight\": " << asset.designHeight << ",\n";
	json << "  \"creatorWindowLayouts\": \""
		<< GameGUIAssetUtils::EncodeCreatorWindowLayouts(asset.creatorWindowLayouts) << "\",\n";
	json << "  \"navigationMode\": \"" << (m_menuNavigationMode == MenuNavigationMode::Button ? "Button" : m_menuNavigationMode == MenuNavigationMode::TextHighlight ? "TextHighlight" : m_menuNavigationMode == MenuNavigationMode::Boxed ? "Boxed" : "Pointer") << "\",\n";
	json << "  \"boxSkin\": \"" << (m_boxSkinIndex == 0 ? "WindowFrameSkin" : m_boxSkinIndex == 1 ? "PanelSkin" : m_boxSkinIndex == 2 ? "ButtonSkin" : m_boxSkinIndex == 3 ? "ButtonEmptySkin" : m_boxSkinIndex == 4 ? "TabPanelSkin" : "ClientDefaultSkin") << "\",\n";
	const char* pointerSkins[] = { "ButtonRightSkin", "ButtonLeftSkin", "ButtonUpSkin", "ButtonDownSkin" };
	asset.pointerSkin = pointerSkins[m_pointerSkinIndex];
	json << "  \"pointerSkin\": \"" << pointerSkins[m_pointerSkinIndex] << "\",\n";
	json << "  \"boxPadding\": " << asset.boxPadding << ",\n";
	json << "  \"boxOffsetX\": " << asset.boxOffsetX << ",\n";
	json << "  \"boxOffsetY\": " << asset.boxOffsetY << ",\n";
	json << "  \"pointerWidth\": " << asset.pointerWidth << ",\n";
	json << "  \"pointerHeight\": " << asset.pointerHeight << ",\n";
	json << "  \"pointerGap\": " << asset.pointerGap << ",\n";
	json << "  \"highlightR\": " << asset.highlightR << ",\n";
	json << "  \"highlightG\": " << asset.highlightG << ",\n";
	json << "  \"highlightB\": " << asset.highlightB << ",\n";
	json << "  \"selectedR\": " << asset.selectedR << ",\n";
	json << "  \"selectedG\": " << asset.selectedG << ",\n";
	json << "  \"selectedB\": " << asset.selectedB << ",\n";
	json << "  \"selectedR\": " << asset.selectedR << ",\n";
	json << "  \"selectedG\": " << asset.selectedG << ",\n";
	json << "  \"selectedB\": " << asset.selectedB << ",\n";
	json << "  \"widgets\": [\n";
	for (std::size_t i = 0; i < asset.widgets.size(); ++i)
	{
		const GameGUIWidgetDef& widget = asset.widgets[i];
		json << "    {\n";
		json << "      \"type\": \"" << widget.type << "\",\n";
		json << "      \"id\": \"" << widget.id << "\",\n";
		json << "      \"name\": \"" << widget.name << "\",\n";
		json << "      \"parent\": \"" << widget.parentName << "\",\n";
		json << "      \"inputDevice\": \"" << GameGUIAssetUtils::InputDeviceToString(widget.inputDevice) << "\",\n";
		json << "      \"inputDeviceVariantSource\": \"" << widget.inputDeviceVariantSource << "\",\n";
		if (widget.parentName.empty() && widget.useAnyInputDevice)
			json << "      \"useAnyInputDevice\": " << (*widget.useAnyInputDevice ? "true" : "false") << ",\n";
		json << "      \"skin\": \"" << widget.skin << "\",\n";
		json << "      \"useSkin\": " << (widget.useSkin ? "true" : "false") << ",\n";
		json << "      \"fitToScreen\": " << (widget.fitToScreen ? "true" : "false") << ",\n";
		json << "      \"fitRestoreWidth\": " << widget.fitRestoreWidth << ",\n";
		json << "      \"fitRestoreHeight\": " << widget.fitRestoreHeight << ",\n";
		json << "      \"uniformButtonSpacing\": " << (widget.uniformButtonSpacing ? "true" : "false") << ",\n";
		json << "      \"panelButtonUseSkin\": " << (widget.panelButtonUseSkin ? "true" : "false") << ",\n";
		json << "      \"panelButtonSkin\": \"" << widget.panelButtonSkin << "\",\n";
		json << "      \"panelButtonScale\": " << widget.panelButtonScale << ",\n";
		json << "      \"horizontalButtonLayout\": " << (widget.horizontalButtonLayout ? "true" : "false") << ",\n";
		json << "      \"panelButtonGap\": " << widget.panelButtonGap << ",\n";
		json << "      \"panelButtonWidth\": " << widget.panelButtonWidth << ",\n";
		json << "      \"panelButtonHeight\": " << widget.panelButtonHeight << ",\n";
		json << "      \"panelButtonArrayAnchor\": \"" << GameGUIAssetUtils::AnchorToString(widget.panelButtonArrayAnchor) << "\",\n";
		json << "      \"panelButtonArrayX\": " << widget.panelButtonArrayX << ",\n";
		json << "      \"panelButtonArrayY\": " << widget.panelButtonArrayY << ",\n";
		json << "      \"panelButtonTextColor\": \"" << widget.panelButtonTextColor << "\",\n";
		json << "      \"panelButtonFontName\": \"" << widget.panelButtonFontName << "\",\n";
		json << "      \"panelButtonFontSize\": " << widget.panelButtonFontSize << ",\n";
		json << "      \"panelButtonFocusSound\": \"" << widget.panelButtonFocusSound << "\",\n";
		json << "      \"text\": \"" << widget.text << "\",\n";
		json << "      \"showButtonText\": " << (widget.showButtonText ? "true" : "false") << ",\n";
		json << "      \"textColor\": \"" << widget.textColor << "\",\n";
		json << "      \"texture\": \"" << widget.texture << "\",\n";
		json << "      \"solidWhiteBox\": " << (widget.solidWhiteBox ? "true" : "false") << ",\n";
		json << "      \"layer\": \"" << widget.layer << "\",\n";
		json << "      \"anchor\": \"" << GameGUIAssetUtils::AnchorToString(widget.anchor) << "\",\n";
		json << "      \"x\": " << widget.x << ",\n";
		json << "      \"y\": " << widget.y << ",\n";
		json << "      \"width\": " << widget.width << ",\n";
		json << "      \"height\": " << widget.height << ",\n";
		json << "      \"textureWidth\": " << widget.textureWidth << ",\n";
		json << "      \"textureHeight\": " << widget.textureHeight << ",\n";
		json << "      \"worldAnchored\": " << (widget.worldAnchored ? "true" : "false") << ",\n";
		json << "      \"worldAnchorFollowTrigger\": " << (widget.worldAnchorFollowTrigger ? "true" : "false") << ",\n";
		json << "      \"worldAnchorEntity\": \"" << widget.worldAnchorEntity << "\",\n";
		json << "      \"worldAnchorUseSubmesh\": " << (widget.worldAnchorUseSubmesh ? "true" : "false") << ",\n";
		json << "      \"worldAnchorSubmeshIndex\": " << widget.worldAnchorSubmeshIndex << ",\n";
		json << "      \"worldX\": " << widget.worldX << ",\n";
		json << "      \"worldY\": " << widget.worldY << ",\n";
		json << "      \"worldZ\": " << widget.worldZ << ",\n";
		json << "      \"worldAnchorOffsets\": \"" << EncodeWorldAnchorOffsets(widget.worldAnchorOffsets) << "\",\n";
		json << "      \"fontSize\": " << widget.fontSize << ",\n";
		json << "      \"fontName\": \"" << widget.fontName << "\",\n";
		json << "      \"visible\": " << (widget.visible ? "true" : "false") << ",\n";
		json << "      \"editorVisible\": " << (widget.editorVisible ? "true" : "false") << ",\n";
			json << "      \"alpha\": " << widget.alpha << ",\n";
		json << "      \"highlightColor\": \"" << widget.highlightColor << "\",\n";
		json << "      \"clickedColor\": \"" << widget.clickedColor << "\",\n";
		json << "      \"focusSound\": \"" << widget.focusSound << "\",\n";
		json << "      \"action\": \"" << GameGUICreatorHelpers::ActionToString(widget.action) << "\",\n";
		json << "      \"launchLevel\": \"" << widget.launchLevel << "\",\n";
		json << "      \"targetPanel\": \"" << widget.targetPanel << "\",\n";
		json << "      \"bindings\": \"" << GameGUIAssetUtils::EncodeBindings(widget.bindings) << "\"\n";
		json << "    }" << (i + 1 < asset.widgets.size() ? "," : "") << "\n";
	}
	json << "  ]\n";
	json << "}\n";

	const auto writeAsset = [&json](const std::filesystem::path& assetPath) -> bool
	{
		std::error_code ec;
		std::filesystem::create_directories(assetPath.parent_path(), ec);
		if (ec)
		{
			return false;
		}

		std::ofstream file(assetPath, std::ios::trunc);
		if (!file.is_open())
		{
			return false;
		}
		file << json.str();
		return file.good();
	};

	const bool projectSaved = writeAsset(projectAssetPath);
	const bool executableSaved = projectAssetPath == executableAssetPath
		? projectSaved
		: writeAsset(executableAssetPath);
	asset.savedOnDisk = projectSaved && executableSaved;

	if (!projectSaved)
	{
		Root::Current().Debugger().LogMessage("Failed to save project GUI asset: " + projectAssetPath.string());
	}
	else
	{
		Root::Current().FrontEnd().RuntimeGUI().RememberSceneDestinations(asset);
		Root::Current().Debugger().LogMessage("Saved project GUI asset: " + projectAssetPath.string());
	}
	if (!executableSaved)
	{
		Root::Current().Debugger().LogMessage("Failed to save executable GUI asset: " + executableAssetPath.string());
	}
	else if (projectAssetPath != executableAssetPath)
	{
		Root::Current().Debugger().LogMessage("Saved executable GUI asset: " + executableAssetPath.string());
	}

}

void GameGUICreator::LoadSelectedRoleGUI()
{
	m_appliedCreatorWindowLayouts.clear();
	GameGUIAsset& asset = CurrentGameGUI();
	asset.widgets.clear();
	const std::filesystem::path assetPath = GUIPathFor(asset);
	std::ifstream file(assetPath);
	if (!file.is_open())
	{
		asset.savedOnDisk = false;
		return;
	}

	GameGUIAsset loadedAsset = GameGUICreatorHelpers::LoadAssetFile(assetPath);
	Root::Current().FrontEnd().RuntimeGUI().ApplySceneDestinations(loadedAsset);
	asset = std::move(loadedAsset);
	m_widgetDevicePreviews.clear();
	const std::string skins[] = { "WindowFrameSkin", "PanelSkin", "ButtonSkin", "ButtonEmptySkin", "TabPanelSkin", "ClientDefaultSkin" };
	m_boxSkinIndex = 0;
	for (int i = 0; i < 6; ++i) if (asset.boxSkin == skins[i]) { m_boxSkinIndex = i; break; }
	const std::string pointerSkins[] = { "ButtonRightSkin", "ButtonLeftSkin", "ButtonUpSkin", "ButtonDownSkin" };
	m_pointerSkinIndex = 0;
	for (int i = 0; i < 4; ++i) if (asset.pointerSkin == pointerSkins[i]) { m_pointerSkinIndex = i; break; }
	LoadNavigationSettingsFromAsset();
	m_selectedWidgetIndex = -1;
	for (std::size_t index = 0; index < asset.widgets.size(); ++index)
		if (IsWidgetInPreview(asset, asset.widgets[index]))
		{
			m_selectedWidgetIndex = static_cast<int>(index);
			break;
		}
	RefreshActiveEditingPanel();
}

void GameGUICreator::SyncRuntimePreview()
{
	auto& runtimeGUI = Root::Current().FrontEnd().RuntimeGUI();
	RefreshActiveEditingPanel();
	GameGUIAsset previewAsset = CurrentGameGUI();
	const GameGUIAsset& asset = CurrentGameGUI();
	std::erase_if(previewAsset.widgets, [this, &asset](const GameGUIWidgetDef& widget)
	{
		return !IsWidgetInPreview(asset, widget);
	});
	for (GameGUIWidgetDef& widget : previewAsset.widgets)
	{
		widget.visible = widget.editorVisible;
		if (!m_activeEditingPanel.empty() && widget.type == "Panel")
		{
			widget.visible = widget.editorVisible && widget.id == m_activeEditingPanel;
		}
	}
	runtimeGUI.LoadPreviewAsset(previewAsset);
}

bool GameGUICreator::IsWidgetInPreview(const GameGUIAsset& asset, const GameGUIWidgetDef& widget) const
{
	const auto& root = GameGUIAssetUtils::WidgetRoot(asset, widget);
	if (GameGUIAssetUtils::UsesAnyInputDevice(asset, root))
		return root.inputDevice == GameGUIInputDevice::Any;

	const std::string& group = GameGUIAssetUtils::DeviceGroupName(root);
	const auto selection = m_widgetDevicePreviews.find(group);
	const auto device = selection == m_widgetDevicePreviews.end()
		? GameGUIInputDevice::KeyboardMouse : selection->second;
	const auto* selectedRoot = GameGUIAssetUtils::FindDeviceRoot(asset, group, device);
	if (!selectedRoot && device == GameGUIInputDevice::KeyboardMouse)
		selectedRoot = GameGUIAssetUtils::FindDeviceRoot(asset, group, GameGUIInputDevice::PlayStationController);
	return selectedRoot && root.id == selectedRoot->id;
}

void GameGUICreator::ShowWidgetDeviceVersion(const std::string& rootName, GameGUIInputDevice device, bool changeMode)
{
	GameGUIAsset& asset = CurrentGameGUI();
	const auto* root = GameGUIAssetUtils::FindWidget(asset, rootName);
	if (!root || !root->parentName.empty())
		return;

	const std::size_t oldCount = asset.widgets.size();
	const std::string baseName = GameGUIAssetUtils::CopyMissingDeviceTree(asset, rootName, GameGUIInputDevice::Any);
	std::string selectedName = baseName;
	if (device != GameGUIInputDevice::Any)
	{
		selectedName = GameGUIAssetUtils::CopyMissingDeviceTree(asset, baseName, device);
		if (changeMode)
		{
			const auto otherDevice = device == GameGUIInputDevice::KeyboardMouse
				? GameGUIInputDevice::PlayStationController : GameGUIInputDevice::KeyboardMouse;
			GameGUIAssetUtils::CopyMissingDeviceTree(asset, baseName, otherDevice);
		}
		m_widgetDevicePreviews[baseName] = device;
	}

	for (std::size_t i = 0; i < asset.widgets.size(); ++i)
	{
		auto& widget = asset.widgets[i];
		if (changeMode && widget.id == baseName)
			widget.useAnyInputDevice = device == GameGUIInputDevice::Any;
		if (widget.id == selectedName)
		{
			m_selectedWidgetIndex = static_cast<int>(i);
			if (widget.type == "Panel")
				m_activeEditingPanel = widget.id;
		}
	}
	if (changeMode || asset.widgets.size() != oldCount)
		asset.savedOnDisk = false;

	const auto* parent = GameGUIAssetUtils::FindWidget(asset, m_newWidgetParentWidget);
	if (parent && !IsWidgetInPreview(asset, *parent))
		m_newWidgetParentWidget.clear();
	SyncRuntimePreview();
}

void GameGUICreator::PreviewSelectedGUI()
{
	if (m_initialized)
	{
		GameGUIAsset& asset = CurrentGameGUI();
		const auto rootPanel = std::find_if(asset.widgets.begin(), asset.widgets.end(), [](const GameGUIWidgetDef& widget)
		{
			return widget.type == "Panel" && widget.parentName.empty();
		});
		if (rootPanel != asset.widgets.end())
			m_activeEditingPanel = rootPanel->id;
		else
			m_activeEditingPanel.clear();
		SyncRuntimePreview();
	}
}

void GameGUICreator::RestoreEditorViewState()
{
	if (!m_previousViewStateCaptured)
	{
		return;
	}

	EngineGUI& engineGUI = Root::Current().FrontEnd().EditorGUI();
	engineGUI.SetShowAxis(m_previousShowAxis);
	engineGUI.SetShowGrid(m_previousShowGrid);
	m_previousViewStateCaptured = false;
}

