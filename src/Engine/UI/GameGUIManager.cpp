#include "Engine/UI/GameGUIManager.h"

#include "Engine/UI/GameGUI.h"
#include "Engine/UI/GameGUIAssetUtils.h"
#include "Engine/UI/GameGUICreatorHelpers.h"
#include "Engine/Core/FrontEndManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/Input.h"
#include "Engine/Core/InputManager.h"
#include "Engine/Core/GameplayManager.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/FrameProfiler.h"
#include "Engine/Core/Audio.h"
#include "Engine/Core/FileSystem.h"
#include "Engine/Core/ProjectStateFormat.h"
#include "Engine/Core/Window.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <imgui.h>
#include <MYGUI/MyGUI_InputManager.h>
#include <sstream>

namespace {
	bool EqualsIgnoreCase(const std::string& a, const std::string& b)
	{
		if (a.size() != b.size())
		{
			return false;
		}

		for (std::size_t i = 0; i < a.size(); ++i)
		{
			const unsigned char lhs = static_cast<unsigned char>(a[i]);
			const unsigned char rhs = static_cast<unsigned char>(b[i]);
			if (std::tolower(lhs) != std::tolower(rhs))
			{
				return false;
			}
		}
		return true;
	}

	const char* AssetNameForMode(GameGUIManager::UIMode mode)
	{
		switch (mode)
		{
		case GameGUIManager::UIMode::MainMenu:
			return "MainMenu";
		case GameGUIManager::UIMode::GameplayHUD:
			return "HUD";
		case GameGUIManager::UIMode::PauseMenu:
			return "PauseMenu";
		case GameGUIManager::UIMode::PlayerUI:
			return "PlayerUI";
		default:
			return nullptr;
		}
	}

	int ReadIntField(const std::string& value, int fallback = 0)
	{
		if (value.empty())
		{
			return fallback;
		}

		try
		{
			return std::stoi(value);
		}
		catch (...)
		{
			return fallback;
		}
	}

	float ReadFloatField(const std::string& value, float fallback = 0.0f)
	{
		if (value.empty())
		{
			return fallback;
		}

		try
		{
			return std::stof(value);
		}
		catch (...)
		{
			return fallback;
		}
	}

	std::filesystem::path AssetDirectory()
	{
		if (Root::HasCurrent() && !Root::Current().Projects().CurrentProjectPath().empty())
			return Root::Current().Projects().ProjectAssetsDirectory() / "gameGUI";
#ifdef AQUANACT_GAME
		return Root::Current().FileSystemRef().ExecutableDirectory() / "assets" / "gameGUI";
#else
#ifdef AQUANACT_SOURCE_ROOT
		// Keep authored GameGUI assets under the source tree so they survive
		// rebuilds and remain editable outside the build output directory.
		return std::filesystem::path(AQUANACT_SOURCE_ROOT) / "projects" / "project" / "assets" / "gameGUI";
#else
		return std::filesystem::current_path() / "assets" / "gameGUI";
#endif
#endif
	}

	GameGUIAsset LoadAssetFile(const std::filesystem::path& assetPath)
	{
		GameGUIAsset asset;
		asset.name = assetPath.stem().string();
		asset.savedOnDisk = true;

		std::ifstream file(assetPath);
		if (!file.is_open())
		{
			asset.savedOnDisk = false;
			return asset;
		}

		std::string contents((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
		const auto readAssetField = [&contents](const std::string& key) -> std::string
		{
			const std::size_t keyPos = contents.find("\"" + key + "\"");
			const std::size_t colon = keyPos == std::string::npos ? std::string::npos : contents.find(':', keyPos);
			const std::size_t start = colon == std::string::npos ? std::string::npos : contents.find_first_not_of(" \t", colon + 1);
			if (start == std::string::npos) return {};
			if (contents[start] == '"') { const std::size_t end = contents.find('"', start + 1); return end == std::string::npos ? std::string{} : contents.substr(start + 1, end - start - 1); }
			const std::size_t end = contents.find_first_of(",\r\n}", start);
			return contents.substr(start, end - start);
		};
		const std::size_t namePos = contents.find("\"name\":");
		if (namePos != std::string::npos)
		{
			const std::size_t firstQuote = contents.find('"', namePos + 7);
			const std::size_t secondQuote = firstQuote == std::string::npos ? std::string::npos : contents.find('"', firstQuote + 1);
			if (firstQuote != std::string::npos && secondQuote != std::string::npos)
			{
				asset.name = contents.substr(firstQuote + 1, secondQuote - firstQuote - 1);
			}
		}
		if (contents.find("\"navigationMode\": \"Button\"") != std::string::npos)
			asset.navigationMode = GameGUIMenuNavigationMode::Button;
		else if (contents.find("\"navigationMode\": \"TextHighlight\"") != std::string::npos)
		{
			asset.navigationMode = GameGUIMenuNavigationMode::TextHighlight;
		}
		else if (contents.find("\"navigationMode\": \"Boxed\"") != std::string::npos)
		{
			asset.navigationMode = GameGUIMenuNavigationMode::Boxed;
		}
		const std::string boxSkin = readAssetField("boxSkin");
		const std::string pointerSkin = readAssetField("pointerSkin");
		if (!boxSkin.empty()) asset.boxSkin = boxSkin;
		if (pointerSkin == "ButtonRightSkin" || pointerSkin == "ButtonLeftSkin" || pointerSkin == "ButtonUpSkin" || pointerSkin == "ButtonDownSkin") asset.pointerSkin = pointerSkin;
		asset.boxPadding = ReadIntField(readAssetField("boxPadding"), asset.boxPadding);
		asset.boxOffsetX = ReadIntField(readAssetField("boxOffsetX"), asset.boxOffsetX);
		asset.boxOffsetY = ReadIntField(readAssetField("boxOffsetY"), asset.boxOffsetY);
		asset.pointerWidth = ReadIntField(readAssetField("pointerWidth"), asset.pointerWidth);
		asset.pointerHeight = ReadIntField(readAssetField("pointerHeight"), asset.pointerHeight);
		asset.pointerGap = ReadIntField(readAssetField("pointerGap"), asset.pointerGap);
		asset.highlightR = ReadFloatField(readAssetField("highlightR"), asset.highlightR);
		asset.highlightG = ReadFloatField(readAssetField("highlightG"), asset.highlightG);
		asset.highlightB = ReadFloatField(readAssetField("highlightB"), asset.highlightB);
		asset.selectedR = ReadFloatField(readAssetField("selectedR"), asset.selectedR);
		asset.selectedG = ReadFloatField(readAssetField("selectedG"), asset.selectedG);
		asset.selectedB = ReadFloatField(readAssetField("selectedB"), asset.selectedB);
		asset.testLevel = readAssetField("testLevel");
		asset.designWidth = std::max(1, ReadIntField(readAssetField("designWidth"), asset.designWidth));
		asset.designHeight = std::max(1, ReadIntField(readAssetField("designHeight"), asset.designHeight));
		asset.creatorWindowLayouts = GameGUIAssetUtils::DecodeCreatorWindowLayouts(
			readAssetField("creatorWindowLayouts"));

		std::size_t widgetPos = contents.find("\"type\": \"");
		while (widgetPos != std::string::npos)
		{
			GameGUIWidgetDef widget;
			const std::size_t nextWidget = contents.find("\"type\": \"", widgetPos + 1);
			const auto readField = [&contents, nextWidget](const std::string& key, std::size_t start) -> std::string
			{
				const std::size_t keyPos = contents.find(key, start);
				if (keyPos >= nextWidget)
				{
					return {};
				}
				const std::size_t valueStart = contents.find_first_not_of(" \t", keyPos + key.size());
				if (valueStart == std::string::npos)
				{
					return {};
				}
				if (contents[valueStart] == '"')
				{
					const std::size_t valueEnd = contents.find('"', valueStart + 1);
					return valueEnd == std::string::npos ? std::string{} : contents.substr(valueStart + 1, valueEnd - valueStart - 1);
				}
				const std::size_t valueEnd = contents.find_first_of(",\n}", valueStart);
				return contents.substr(valueStart, valueEnd - valueStart);
			};

			widget.type = readField("\"type\":", widgetPos);
			widget.name = readField("\"name\":", widgetPos);
			widget.id = readField("\"id\":", widgetPos);
			widget.parentName = readField("\"parent\":", widgetPos);
			widget.inputDevice = GameGUIAssetUtils::InputDeviceFromString(readField("\"inputDevice\":", widgetPos));
			widget.inputDeviceVariantSource = readField("\"inputDeviceVariantSource\":", widgetPos);
			const std::string useAnyInputDevice = readField("\"useAnyInputDevice\":", widgetPos);
			if (useAnyInputDevice == "true" || useAnyInputDevice == "false")
				widget.useAnyInputDevice = useAnyInputDevice == "true";
			const std::string anchorField = readField("\"anchor\":", widgetPos);
			widget.anchor = anchorField.empty()
				? GameGUIAssetUtils::LegacyAnchorForWidget(!widget.parentName.empty())
				: GameGUIAssetUtils::AnchorFromString(anchorField);
			widget.skin = readField("\"skin\":", widgetPos);
			widget.useSkin = readField("\"useSkin\":", widgetPos).find("false") == std::string::npos;
			widget.fitToScreen = readField("\"fitToScreen\":", widgetPos).find("true") != std::string::npos;
			widget.fitRestoreWidth = ReadIntField(readField("\"fitRestoreWidth\":", widgetPos), 0);
			widget.fitRestoreHeight = ReadIntField(readField("\"fitRestoreHeight\":", widgetPos), 0);
			widget.uniformButtonSpacing = readField("\"uniformButtonSpacing\":", widgetPos).find("true") != std::string::npos;
			widget.panelButtonUseSkin = readField("\"panelButtonUseSkin\":", widgetPos).find("false") == std::string::npos;
			widget.panelButtonSkin = readField("\"panelButtonSkin\":", widgetPos);
			if (widget.panelButtonSkin.empty()) widget.panelButtonSkin = "MultiListButtonSkin";
			widget.panelButtonScale = std::max(0.1f, ReadFloatField(readField("\"panelButtonScale\":", widgetPos), 1.0f));
			widget.horizontalButtonLayout = readField("\"horizontalButtonLayout\":", widgetPos).find("true") != std::string::npos;
			if (widget.type == "Panel")
				widget.panelButtonGap = ReadIntField(readField("\"panelButtonGap\":", widgetPos), -1);
			widget.panelButtonWidth = ReadIntField(readField("\"panelButtonWidth\":", widgetPos), 100);
			widget.panelButtonHeight = ReadIntField(readField("\"panelButtonHeight\":", widgetPos), 30);
			widget.panelButtonArrayAnchor = GameGUIAssetUtils::AnchorFromString(
				readField("\"panelButtonArrayAnchor\":", widgetPos), GameGUIAnchor::Center);
			widget.panelButtonArrayX = ReadIntField(readField("\"panelButtonArrayX\":", widgetPos), 0);
			widget.panelButtonArrayY = ReadIntField(readField("\"panelButtonArrayY\":", widgetPos), 0);
			widget.panelButtonTextColor = readField("\"panelButtonTextColor\":", widgetPos);
			if (widget.panelButtonTextColor.empty()) widget.panelButtonTextColor = "0 0 0";
			widget.panelButtonFontName = readField("\"panelButtonFontName\":", widgetPos);
			widget.panelButtonFontSize = std::max(1, ReadIntField(readField("\"panelButtonFontSize\":", widgetPos), 10));
			widget.text = readField("\"text\":", widgetPos);
			widget.showButtonText = readField("\"showButtonText\":", widgetPos).find("false") == std::string::npos;
			widget.textColor = readField("\"textColor\":", widgetPos);
			if (widget.textColor.empty()) widget.textColor = "0 0 0";
			widget.texture = readField("\"texture\":", widgetPos);
			widget.solidWhiteBox = readField("\"solidWhiteBox\":", widgetPos).find("true") != std::string::npos;
			if (!widget.texture.empty())
			{
				GameGUICreatorHelpers::RefreshTextureBaseline(widget, widget.texture, false);
			}
			widget.textureWidth = ReadIntField(readField("\"textureWidth\":", widgetPos), widget.textureWidth);
			widget.textureHeight = ReadIntField(readField("\"textureHeight\":", widgetPos), widget.textureHeight);
			widget.worldAnchored = readField("\"worldAnchored\":", widgetPos).find("true") != std::string::npos;
			widget.worldAnchorFollowTrigger = readField("\"worldAnchorFollowTrigger\":", widgetPos).find("true") != std::string::npos;
			widget.worldAnchorEntity = readField("\"worldAnchorEntity\":", widgetPos);
			widget.worldAnchorUseSubmesh = readField("\"worldAnchorUseSubmesh\":", widgetPos).find("true") != std::string::npos;
			widget.worldAnchorSubmeshIndex = std::max(0, ReadIntField(readField("\"worldAnchorSubmeshIndex\":", widgetPos), 0));
			widget.worldX = ReadFloatField(readField("\"worldX\":", widgetPos), 0.0f);
			widget.worldY = ReadFloatField(readField("\"worldY\":", widgetPos), 0.0f);
			widget.worldZ = ReadFloatField(readField("\"worldZ\":", widgetPos), 0.0f);
			widget.worldAnchorOffsets = GameGUIAssetUtils::DecodeWorldAnchorOffsets(
				readField("\"worldAnchorOffsets\":", widgetPos));
			widget.worldAnchorOffsetsConfigured =
				readField("\"worldAnchorOffsetsConfigured\":", widgetPos).find("true") != std::string::npos;
			if (widget.defaultWidth <= 0) widget.defaultWidth = widget.textureWidth;
			if (widget.defaultHeight <= 0) widget.defaultHeight = widget.textureHeight;
			widget.layer = readField("\"layer\":", widgetPos);
			widget.x = ReadIntField(readField("\"x\":", widgetPos));
			widget.y = ReadIntField(readField("\"y\":", widgetPos));
			widget.width = ReadIntField(readField("\"width\":", widgetPos), widget.defaultWidth);
			widget.height = ReadIntField(readField("\"height\":", widgetPos), widget.defaultHeight);
			widget.fontSize = ReadIntField(readField("\"fontSize\":", widgetPos), 0);
			widget.fontName = readField("\"fontName\":", widgetPos);
			widget.visible = readField("\"visible\":", widgetPos).find("true") != std::string::npos;
			widget.alpha = ReadFloatField(readField("\"alpha\":", widgetPos), 1.0f);
			widget.highlightColor = readField("\"highlightColor\":", widgetPos);
			widget.clickedColor = readField("\"clickedColor\":", widgetPos);
			widget.focusSound = readField("\"focusSound\":", widgetPos);
			widget.action = GameGUICreatorHelpers::StringToAction(readField("\"action\":", widgetPos));
			widget.launchLevel = readField("\"launchLevel\":", widgetPos);
			widget.targetPanel = readField("\"targetPanel\":", widgetPos);
			widget.bindEntity = readField("\"bindEntity\":", widgetPos);
			widget.bindComponent = readField("\"bindComponent\":", widgetPos);
			widget.bindMember = readField("\"bindMember\":", widgetPos);
			widget.bindEvent = readField("\"bindEvent\":", widgetPos);
			widget.bindings = GameGUIAssetUtils::DecodeBindings(readField("\"bindings\":", widgetPos));
			widget.visibilityBindEntity = readField("\"visibilityBindEntity\":", widgetPos);
			widget.visibilityBindComponent = readField("\"visibilityBindComponent\":", widgetPos);
			widget.visibilityBindMember = readField("\"visibilityBindMember\":", widgetPos);
			widget.visibilityBindingEnabled = readField("\"visibilityBindingEnabled\":", widgetPos).find("true") != std::string::npos;
			const std::string bindingEnabledField = readField("\"bindingEnabled\":", widgetPos);
			const bool isTextWidget = widget.type == "Text" || widget.type == "TextBox";
			widget.bindingEnabled = bindingEnabledField.empty()
				? (isTextWidget && (!widget.bindEntity.empty() || !widget.bindComponent.empty()
					|| !widget.bindMember.empty() || !widget.bindEvent.empty()
					|| readField("\"bindToggle\":", widgetPos).find("true") != std::string::npos))
				: bindingEnabledField.find("true") != std::string::npos;
			widget.panelButtonFocusSound = readField("\"panelButtonFocusSound\":", widgetPos);
			asset.widgets.push_back(widget);
			widgetPos = nextWidget;
		}
		GameGUIAssetUtils::EnsureWidgetIds(asset);
		GameGUIAssetUtils::RestoreLegacyPanelButtonGaps(asset);
		GameGUIAssetUtils::NormalizeBindings(asset);
		GameGUIAssetUtils::NormalizeParentHierarchy(asset);

		return asset;
	}
}

GameGUIManager::GameGUIManager()
{
}

GameGUIManager::~GameGUIManager()
{
}

void GameGUIManager::startUp(Window& window)
{
	if (!m_runtime)
	{
		m_runtime = std::make_unique<GameGUI>();
	}
	// The runtime wrapper owns the live MyGUI session; the manager layers asset
	// loading and level placement on top of that runtime instance.
	m_runtime->startUp(window);

	m_mode = UIMode::MainMenu;
	ReloadAssetsFromDisk();
	ApplyMode();
}

void GameGUIManager::ReloadAssetsFromDisk()
{
	m_assets.clear();
	const std::filesystem::path assetDirectory = AssetDirectory();
	std::error_code ec;
	if (std::filesystem::exists(assetDirectory, ec) && !ec)
	{
		for (const auto& entry : std::filesystem::directory_iterator(assetDirectory, ec))
		{
			if (ec)
			{
				break;
			}
			if (!entry.is_regular_file() || entry.path().extension() != ".json")
			{
				continue;
			}
			GameGUIAsset asset = LoadAssetFile(entry.path());
			ApplySceneDestinations(asset);
			m_assets.push_back(std::move(asset));
		}
	}
	m_previewActive = false;
	m_activeAssetIndex = -1;
}

void GameGUIManager::ApplySceneDestinations(GameGUIAsset& asset) const
{
	for (const auto& action : m_sceneDestinations)
	{
		if (!EqualsIgnoreCase(asset.name, action.assetName))
			continue;
		for (auto& widget : asset.widgets)
			if ((widget.id == action.widgetName || (widget.id == widget.name && widget.text == action.widgetName)) &&
				(widget.action == GameGUIActionType::NewGame || widget.action == GameGUIActionType::LoadScene))
			{
				widget.launchLevel = action.launchLevel;
				break;
			}
	}
}

void GameGUIManager::RememberSceneDestinations(const GameGUIAsset& asset)
{
	std::erase_if(m_sceneDestinations, [&asset](const auto& action)
		{ return EqualsIgnoreCase(action.assetName, asset.name); });
	for (const auto& widget : asset.widgets)
		if (widget.action == GameGUIActionType::NewGame || widget.action == GameGUIActionType::LoadScene)
			m_sceneDestinations.push_back({asset.name, widget.id, widget.launchLevel});
	for (GameGUIAsset& loaded : m_assets)
		if (EqualsIgnoreCase(loaded.name, asset.name))
			ApplySceneDestinations(loaded);
	if (m_previewActive && EqualsIgnoreCase(m_previewAsset.name, asset.name))
		ApplySceneDestinations(m_previewAsset);
}

void GameGUIManager::ReplaceSceneDestination(const std::string& previous, const std::string& replacement)
{
	auto replace = [&previous, &replacement](GameGUIAsset& asset)
	{
		bool changed = false;
		for (auto& widget : asset.widgets)
			if ((widget.action == GameGUIActionType::NewGame || widget.action == GameGUIActionType::LoadScene) && widget.launchLevel == previous)
			{
				widget.launchLevel = replacement;
				changed = true;
			}
		return changed;
	};
	if (m_previewActive && replace(m_previewAsset))
		RememberSceneDestinations(m_previewAsset);
	for (GameGUIAsset& asset : m_assets)
		if (replace(asset))
			RememberSceneDestinations(asset);
}

void GameGUIManager::shutDown()
{
	if (m_runtime)
	{
		m_runtime->shutDown();
	}
	m_assets.clear();
	m_sceneDestinations.clear();
	m_previewAsset = {};
	m_previewActive = false;
	m_activeAssetIndex = -1;
	m_mode = UIMode::MainMenu;
}

void GameGUIManager::BeginFrame()
{
	if (m_runtime)
	{
		m_runtime->BeginFrame();
	}
}

void GameGUIManager::Draw()
{
	if (m_runtime)
	{
		m_runtime->UpdateInputDeviceVisibility();
		UpdateControllerNavigation();
		m_runtime->Draw();
	}
}

void GameGUIManager::UpdateControllerNavigation()
{
	const bool creatorPreview = Root::Current().State().IsEditorMode()
		&& Root::Current().FrontEnd().FrontEndModeValue() == FrontEndMode::GameGUICreator;
	if (!m_runtime || (!Root::Current().State().IsGameMode() && !creatorPreview))
	{
		return;
	}

	const Input& input = Root::Current().InputRef();
	const Input::InputFrame& frame = input.Frame();
	const bool connected = input.ControllerConnected();
	const bool dpadUp = input.ControllerButtonDown(GLFW_GAMEPAD_BUTTON_DPAD_UP);
	const bool dpadDown = input.ControllerButtonDown(GLFW_GAMEPAD_BUTTON_DPAD_DOWN);
	const bool accept = input.ControllerButtonDown(GLFW_GAMEPAD_BUTTON_A);
	const bool back = input.ControllerButtonDown(GLFW_GAMEPAD_BUTTON_B);
	const bool dpadUpPressed = dpadUp && !m_previousDpadUp;
	const bool dpadDownPressed = dpadDown && !m_previousDpadDown;
	const bool acceptPressed = accept && !m_previousControllerAccept;
	const bool acceptReleased = !accept && m_previousControllerAccept;
	const bool backPressed = back && !m_previousControllerBack;
	const bool deviceChanged = frame.deviceChangedThisFrame;
	if (deviceChanged && frame.activeDevice == Input::ActiveInputDevice::MouseKeyboard)
	{
		m_runtime->RelinquishControllerFocusToMouse();
	}

	if (deviceChanged && frame.activeDevice == Input::ActiveInputDevice::Gamepad)
	{
		m_runtime->FocusFirstControllerButton();
	}
	if (frame.activeDevice == Input::ActiveInputDevice::Gamepad && connected && backPressed)
	{
		const bool returnedFromSubPanel = m_runtime->NavigateBackFromSubPanel();
		if (!returnedFromSubPanel && m_mode == UIMode::PauseMenu &&
			Root::Current().Gameplay().State() == GameplayManager::GameState::Paused)
		{
			Root::Current().InputActions().SuppressControllerInputUntilRelease();
			Root::Current().Gameplay().ExecuteCommand(
				GameplayCommand::Resume,
				Root::Current().FrontEnd(),
				Root::Current().Debugger());
			Root::Current().FrontEnd().RuntimeGUI().RecordClick("Resume action requested via controller B");
			Root::Current().Debugger().LogMessage("GameGUI Resume action requested via controller B");
		}
	}

	// The input event that switches ownership to the gamepad should not also
	// activate the first menu item. Navigation begins on the following frame.
	if (!deviceChanged && frame.activeDevice == Input::ActiveInputDevice::Gamepad &&
		connected && (dpadUpPressed || dpadDownPressed || acceptPressed || acceptReleased))
	{
		if (!m_runtime->HasControllerFocus())
		{
			m_runtime->FocusFirstControllerButton();
		}
		if (dpadUpPressed)
		{
			m_runtime->NavigateControllerButtons(-1);
		}
		else if (dpadDownPressed)
		{
			m_runtime->NavigateControllerButtons(1);
		}
		if (acceptPressed)
		{
			m_runtime->PressFocusedControllerButton();
		}
		if (acceptReleased)
		{
			m_runtime->ActivateFocusedControllerButton();
		}
	}

	m_previousDpadUp = dpadUp;
	m_previousDpadDown = dpadDown;
	m_previousControllerAccept = accept;
	m_previousControllerBack = back;
}

void GameGUIManager::EndFrame()
{
	if (m_runtime)
	{
		m_runtime->EndFrame();
	}
	if (m_returnToEditorRequested)
	{
		m_returnToEditorRequested = false;
		ReturnToEditor();
	}
}

void GameGUIManager::LoadUIAsset(const GameGUIAsset& asset)
{
	m_previewActive = false;
	auto existing = std::find_if(m_assets.begin(), m_assets.end(), [&asset](const GameGUIAsset& other)
	{
		return other.name == asset.name;
	});
	if (existing == m_assets.end())
	{
		m_assets.push_back(asset);
		m_activeAssetIndex = static_cast<int>(m_assets.size() - 1);
	}
	else
	{
		*existing = asset;
		m_activeAssetIndex = static_cast<int>(std::distance(m_assets.begin(), existing));
	}
	ApplyActiveAsset();
}

void GameGUIManager::LoadPreviewAsset(const GameGUIAsset& asset)
{
	// Creator edits are displayed through the runtime widget system, but they
	// must not be inserted into the runtime asset library or active game state.
	m_previewAsset = asset;
	m_previewActive = true;
	if (m_runtime)
	{
		m_runtime->LoadUIAsset(m_previewAsset);
	}
}

void GameGUIManager::FocusFirstControllerButton()
{
	if (m_runtime)
	{
		m_runtime->FocusFirstControllerButton();
	}
}

void GameGUIManager::ClearControllerFocus()
{
	if (m_runtime)
		m_runtime->ClearControllerFocus();
}

void GameGUIManager::SetMenuNavigationMode(GameGUIMenuNavigationMode mode)
{
	m_menuNavigationMode = mode;
	if (m_runtime)
	{
		m_runtime->SetMenuNavigationMode(mode);
	}
}

void GameGUIManager::SetBoxStyle(int padding, int offsetX, int offsetY)
{
	if (m_runtime)
	{
		m_runtime->SetBoxStyle(padding, offsetX, offsetY);
	}
}

void GameGUIManager::SetBoxSkin(const std::string& skin)
{
	if (m_runtime)
	{
		m_runtime->SetBoxSkin(skin);
	}
}
void GameGUIManager::SetPointerStyle(int width, int height, int gap) { if (m_runtime) m_runtime->SetPointerStyle(width, height, gap); }
void GameGUIManager::SetHighlightColour(float r, float g, float b) { if (m_runtime) m_runtime->SetHighlightColour(r, g, b); }
void GameGUIManager::SetPointerSkin(const std::string& skin) { if (m_runtime) m_runtime->SetPointerSkin(skin); }

bool GameGUIManager::AddSceneAsset(const std::string& name)
{
	if (name.empty())
	{
		return false;
	}
	if (std::find(m_sceneAssets.begin(), m_sceneAssets.end(), name) != m_sceneAssets.end())
	{
		return false;
	}

	m_sceneAssets.push_back(name);
	ActivateAsset(name);
	return true;
}

void GameGUIManager::RemoveSceneAsset(std::size_t index)
{
	if (index >= m_sceneAssets.size())
	{
		return;
	}
	const std::string removedName = m_sceneAssets[index];
	m_sceneAssets.erase(m_sceneAssets.begin() + static_cast<std::ptrdiff_t>(index));
	if (m_sceneAssets.empty())
	{
		m_activeAssetIndex = -1;
		if (m_runtime)
		{
			m_runtime->ClearUI();
		}
		return;
	}
	if (m_activeAssetIndex >= 0 && m_activeAssetIndex < static_cast<int>(m_assets.size()) && m_assets[static_cast<std::size_t>(m_activeAssetIndex)].name == removedName)
	{
		m_activeAssetIndex = 0;
		ApplyActiveAsset();
	}
}

void GameGUIManager::SetSceneAssets(const std::vector<std::string>& names)
{
	// This is the project-level placement list, not the on-disk asset library.
	m_sceneAssets.clear();
	for (const auto& name : names)
	{
		if (name.empty())
		{
			continue;
		}
		if (std::find(m_sceneAssets.begin(), m_sceneAssets.end(), name) != m_sceneAssets.end())
		{
			continue;
		}
		m_sceneAssets.push_back(name);
	}
	if (m_sceneAssets.empty())
	{
		m_activeAssetIndex = -1;
		if (m_runtime)
		{
			m_runtime->ClearUI();
		}
		return;
	}
	ActivateAsset(m_sceneAssets.front());
}

bool GameGUIManager::ActivateAsset(const std::string& name)
{
	auto existing = std::find_if(m_assets.begin(), m_assets.end(), [&name](const GameGUIAsset& asset)
	{
		return EqualsIgnoreCase(asset.name, name);
	});
	if (existing == m_assets.end())
	{
		return false;
	}

	m_activeAssetIndex = static_cast<int>(std::distance(m_assets.begin(), existing));
	ApplyActiveAsset();
	return true;
}

std::vector<std::string> GameGUIManager::AssetNames() const
{
	std::vector<std::string> names;
	names.reserve(m_assets.size());
	for (const auto& asset : m_assets)
	{
		names.push_back(asset.name);
	}
	return names;
}

const std::vector<std::string>& GameGUIManager::SceneAssets() const
{
	return m_sceneAssets;
}

void GameGUIManager::DrawEditorWindow()
{
	bool open = m_showEditorWindow;
	if (!ImGui::Begin("GameGUI", &open, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::End();
		m_showEditorWindow = open;
		return;
	}
	ImGui::TextUnformatted("Placed GameGUI assets");
	for (std::size_t i = 0; i < m_sceneAssets.size(); ++i)
	{
		const std::string& name = m_sceneAssets[i];
		ImGui::Selectable((name + "##GameGUIPlaced" + std::to_string(i)).c_str(), false);
		ImGui::SameLine();
		if (ImGui::SmallButton(("Remove##GameGUIPlaced" + std::to_string(i)).c_str()))
		{
			RemoveSceneAsset(i);
			break;
		}
	}
	ImGui::Separator();
	if (ImGui::BeginCombo("Add Asset", "<select asset>"))
	{
		for (const auto& assetName : AssetNames())
		{
			if (ImGui::Selectable(assetName.c_str(), false))
			{
				AddSceneAsset(assetName);
			}
		}
		ImGui::EndCombo();
	}
	ImGui::End();
	m_showEditorWindow = open;
}

void GameGUIManager::DrawDiagnosticsWindow()
{
	if (!m_showDiagnosticsWindow)
	{
		return;
	}
	bool open = m_showDiagnosticsWindow;
	ImGui::Begin("GameGUIDiagnostics", &open, ImGuiWindowFlags_AlwaysAutoResize);
	ImGui::Text("Runtime wrapper: %s", m_runtime ? "ready" : "missing");
	ImGui::Text("Loaded assets: %zu", m_assets.size());
	ImGui::Text("Placed assets: %zu", m_sceneAssets.size());
	ImGui::Text("Active asset index: %d", m_activeAssetIndex);
	ImGui::Text("Active asset name: %s", ActiveAssetName().empty() ? "<none>" : ActiveAssetName().c_str());
	ImGui::Text("Last click: %s", m_lastClickMessage.empty() ? "<none>" : m_lastClickMessage.c_str());
	ImGui::Text("Button clicks: %zu", m_buttonClickCount);
	ImGui::Text("Last button asset: %s", m_lastButtonAssetName.empty() ? "<none>" : m_lastButtonAssetName.c_str());
	ImGui::Text("Last button widget: %s", m_lastButtonWidgetName.empty() ? "<none>" : m_lastButtonWidgetName.c_str());
	ImGui::Text("Last button action: %s", m_lastButtonActionName.empty() ? "<none>" : m_lastButtonActionName.c_str());
	ImGui::Separator();
	ImGui::Checkbox("Input", &m_showInputDiagnostics);
	if (m_showInputDiagnostics)
	{
		const Input& input = Root::Current().InputRef();
		const Input::InputFrame& frame = input.Frame();
		const char* context = "Unknown";
		switch (frame.context)
		{
		case Input::InputContext::Editor: context = "Editor"; break;
		case Input::InputContext::GameGUIPreview: context = "GameGUIPreview"; break;
		case Input::InputContext::MainMenu: context = "MainMenu"; break;
		case Input::InputContext::Gameplay: context = "Gameplay"; break;
		case Input::InputContext::Paused: context = "Paused"; break;
		}
		const char* device = frame.activeDevice == Input::ActiveInputDevice::Gamepad
			? "Gamepad" : "MouseKeyboard";
		const char* cursorMode = input.CursorMode() == GLFW_CURSOR_DISABLED ? "Disabled"
			: input.CursorMode() == GLFW_CURSOR_HIDDEN ? "Hidden" : "Normal";
		const ImGuiIO& imgui = ImGui::GetIO();
		const glm::ivec2 windowMouse = input.LastWindowMousePosition();
		const glm::ivec2 routedMouse = input.LastRoutedMousePosition();
		MyGUI::Widget* mouseFocus = MyGUI::InputManager::getInstance().getMouseFocusWidget();
		ImGui::Text("Context: %s", context);
		ImGui::Text("Active device: %s", device);
		ImGui::Text("Device changed: %s", frame.deviceChangedThisFrame ? "yes" : "no");
		ImGui::Text("Window focused: %s", frame.windowFocused ? "yes" : "no");
		ImGui::Text("UI mouse capture: %s", input.MouseCapturedByUI() ? "yes" : "no");
		ImGui::Text("Routed to MyGUI: %s", input.LastMouseRoutedToMyGUI() ? "yes" : "no");
		ImGui::Text("ImGui mouse capture: %s", imgui.WantCaptureMouse ? "yes" : "no");
		ImGui::Text("ImGui active item: %s", ImGui::IsAnyItemActive() ? "yes" : "no");
		ImGui::Text("Cursor mode: %s", cursorMode);
		ImGui::Text("MyGUI initialized: %s", m_runtime && m_runtime->IsInitialized() ? "yes" : "no");
		ImGui::Text("Window mouse: %d, %d", windowMouse.x, windowMouse.y);
		ImGui::Text("MyGUI mouse: %d, %d", routedMouse.x, routedMouse.y);
		ImGui::Text("Injected moves: %zu", input.LastInjectedMouseMoves());
		ImGui::Text("Injected presses: %zu", input.LastInjectedMousePresses());
		ImGui::Text("Injected releases: %zu", input.LastInjectedMouseReleases());
		ImGui::Text("MyGUI mouse focus: %s", mouseFocus ? mouseFocus->getName().c_str() : "<none>");
	}
	ImGui::Separator();
	ImGui::TextUnformatted("Action log:");
	if (m_actionLog.empty())
	{
		ImGui::BulletText("<empty>");
	}
	for (const auto& entry : m_actionLog)
	{
		ImGui::BulletText("%s", entry.c_str());
	}
	ImGui::Separator();
	ImGui::TextUnformatted("Loaded asset names:");
	for (const auto& asset : m_assets)
	{
		ImGui::BulletText("%s", asset.name.c_str());
	}
	ImGui::Separator();
	ImGui::TextUnformatted("Placed scene assets:");
	for (const auto& name : m_sceneAssets)
	{
		ImGui::BulletText("%s", name.c_str());
	}
	ImGui::Separator();
	ImGui::TextUnformatted("Button diagnostics:");
	bool foundButton = false;
	for (const auto& asset : m_assets)
	{
		for (const auto& widget : asset.widgets)
		{
			if (widget.type != "Button")
			{
				continue;
			}

			foundButton = true;
			ImGui::BulletText(
				"%s / %s -> %s",
				asset.name.c_str(),
				widget.id.c_str(),
				GameGUICreatorHelpers::ActionLabel(widget.action));
		}
	}
	if (!foundButton)
	{
		ImGui::BulletText("<no buttons loaded>");
	}
	ImGui::End();
	m_showDiagnosticsWindow = open;
}

void GameGUIManager::DrawCreatorDiagnosticsWindow()
{
	if (m_runtime && m_showCreatorDiagnosticsWindow)
	{
		m_runtime->DrawCreatorDiagnosticsWindow(&m_showCreatorDiagnosticsWindow);
	}
}

bool GameGUIManager::ShowCreatorDiagnosticsWindow() const
{
	return m_showCreatorDiagnosticsWindow;
}

void GameGUIManager::SetShowCreatorDiagnosticsWindow(bool show)
{
	m_showCreatorDiagnosticsWindow = show;
}

bool GameGUIManager::ShowDiagnosticsWindow() const
{
	return m_showDiagnosticsWindow;
}

void GameGUIManager::SetShowDiagnosticsWindow(bool show)
{
	m_showDiagnosticsWindow = show;
}

void GameGUIManager::RequestQuit()
{
	Root& root = Root::Current();
	if (!root.State().IsGameMode())
	{
		RecordClick("Quit is available during play.");
		return;
	}

	RecordClick("Quit requested");
	if (root.EditorLaunchedGameSession())
	{
		// Return after MyGUI has finished dispatching the button event.
		m_returnToEditorRequested = true;
		return;
	}

	glfwSetWindowShouldClose(root.WindowRef().GLFW(), GLFW_TRUE);
}

void GameGUIManager::ReturnToEditor()
{
	Root& root = Root::Current();
	Audio::StopMusic();
	root.FrontEnd().CaptureRuntimeLayout();
	root.Scenes().RestoreActiveLevelEditorTransforms();
	const std::string& startScene = root.EditorSessionStartScene();
	if (!startScene.empty() && root.Scenes().FindLevel(startScene))
	{
		root.Scenes().SetActiveLevel(startScene);
		root.Scenes().SetStartupLevelName(root.EditorSessionStartupScene());
	}
	else
	{
		const auto gameplayLevels = root.Scenes().SceneNames(SceneManager::SceneKind::Level);
		if (!gameplayLevels.empty())
		{
			root.Scenes().SetActiveLevel(gameplayLevels.front());
			root.Scenes().SetStartupLevelName(gameplayLevels.front());
		}
	}
	// Keep the editor's loaded scene instance alive when leaving play mode. A
	// second SceneManager startup restarts gameplay and causes a black transition.
	root.Gameplay().shutDown();
	root.Scenes().startUp();
	root.InputRef().ReleaseCursorForUI();
	root.EditorLaunchedGameSession() = false;
	root.SetEditorSessionStartLocation({}, {});
	root.State().SetMode(EngineMode::Editor);
	root.Render().SetEditorMode();
	if (root.FrontEnd().FrontEndModeValue() == FrontEndMode::GameGUICreator)
		root.FrontEnd().Creator().PreviewSelectedGUI();
	LogAction("Return to editor requested");
}

void GameGUIManager::DrawReturnButton()
{
	if (!m_showRuntimeDebugWindow)
	{
		return;
	}

	const bool inGameMode = Root::Current().State().IsGameMode();
	const bool editorLaunchedGameSession = Root::Current().EditorLaunchedGameSession();
	if (!inGameMode || !editorLaunchedGameSession)
	{
		return;
	}

	ImGui::Begin("Engine", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
	ImGui::Text("FPS: %.1f", Root::Current().Profiler().SmoothedFps());
	ImGui::Text("Frame: %.3f ms", Root::Current().Profiler().FrameMs());
	if (ImGui::Button("Return"))
	{
		m_returnToEditorRequested = true;
	}
	ImGui::Separator();
	ImGui::TextDisabled("Diagnostics");
	bool showGameInput = Root::Current().Debugger().ShowGameInputWindow();
	bool showGameplayDiagnostics = Root::Current().Debugger().ShowGameplayDiagnosticsWindow();
	bool showEntityStateDiagnostics = Root::Current().Debugger().ShowEntityStateDiagnosticsWindow();
	bool showAnimationDiagnostics = Root::Current().Debugger().ShowAnimationDiagnosticsWindow();
	bool showPhysicsDiagnostics = Root::Current().Debugger().ShowPhysicsDiagnosticsWindow();
	bool showMaterialsDiagnostics = Root::Current().Debugger().ShowMaterialsDiagnosticsWindow();
	bool showMotionDiagnostics = Root::Current().Debugger().ShowMotionDiagnostics();
	bool showCameraDiagnostics = Root::Current().Debugger().ShowCameraDiagnostics();
	bool showPathedCameraDiagnostics = Root::Current().Debugger().ShowPathedCameraDiagnostics();
	bool showGameGUIDiagnostics = Root::Current().FrontEnd().RuntimeGUI().ShowDiagnosticsWindow();
	bool showLevelColliders = Root::Current().Debugger().ShowLevelColliderDebugShapes();
	bool showRenderStats = Root::Current().Debugger().ShowStatsWindow();
	bool profilerEnabled = Root::Current().Profiler().IsEnabled();
	ImGui::Checkbox("Animation", &showAnimationDiagnostics);
	ImGui::Checkbox("Camera", &showCameraDiagnostics);
	ImGui::Checkbox("Entity State", &showEntityStateDiagnostics);
	ImGui::Checkbox("Game Input", &showGameInput);
	ImGui::Checkbox("GameGUI", &showGameGUIDiagnostics);
	ImGui::Checkbox("Gameplay", &showGameplayDiagnostics);
	ImGui::Checkbox("Level Colliders", &showLevelColliders);
	ImGui::Checkbox("Motion", &showMotionDiagnostics);
	ImGui::Checkbox("Materials", &showMaterialsDiagnostics);
	ImGui::Checkbox("Pathed Camera", &showPathedCameraDiagnostics);
	ImGui::Checkbox("Physics", &showPhysicsDiagnostics);
	ImGui::Checkbox("Profiler", &profilerEnabled);
	ImGui::Checkbox("Render Stats", &showRenderStats);
	Root::Current().Debugger().SetShowAnimationDiagnosticsWindow(showAnimationDiagnostics);
	Root::Current().Debugger().SetShowCameraDiagnostics(showCameraDiagnostics);
	Root::Current().Debugger().SetShowEntityStateDiagnosticsWindow(showEntityStateDiagnostics);
	Root::Current().Debugger().SetShowGameInputWindow(showGameInput);
	Root::Current().FrontEnd().RuntimeGUI().SetShowDiagnosticsWindow(showGameGUIDiagnostics);
	Root::Current().Debugger().SetShowGameplayDiagnosticsWindow(showGameplayDiagnostics);
	Root::Current().Debugger().SetShowLevelColliderDebugShapes(showLevelColliders);
	Root::Current().Debugger().SetShowMotionDiagnostics(showMotionDiagnostics);
	Root::Current().Debugger().SetShowPathedCameraDiagnostics(showPathedCameraDiagnostics);
	Root::Current().Debugger().SetShowPhysicsDiagnosticsWindow(showPhysicsDiagnostics);
	Root::Current().Debugger().SetShowMaterialsDiagnosticsWindow(showMaterialsDiagnostics);
	Root::Current().Profiler().SetEnabled(profilerEnabled);
	Root::Current().Debugger().SetShowStatsWindow(showRenderStats);
	ImGui::End();
}

bool GameGUIManager::ShowRuntimeDebugWindow() const
{
	return m_showRuntimeDebugWindow;
}

void GameGUIManager::SetShowRuntimeDebugWindow(bool show)
{
	m_showRuntimeDebugWindow = show;
}

bool GameGUIManager::ShowEditorWindow() const
{
	return m_showEditorWindow;
}

void GameGUIManager::SetShowEditorWindow(bool showEditorWindow)
{
	m_showEditorWindow = showEditorWindow;
}

const char* GameGUIManager::AssetNameForMode(UIMode mode)
{
	switch (mode)
	{
	case UIMode::MainMenu:
		return "MainMenu";
	case UIMode::GameplayHUD:
		return "HUD";
	case UIMode::PauseMenu:
		return "PauseMenu";
	case UIMode::PlayerUI:
		return "PlayerUI";
	default:
		return nullptr;
	}
}

void GameGUIManager::SetUIMode(UIMode mode)
{
	if (m_mode == mode)
	{
		return;
	}

	m_mode = mode;
	LogAction(std::string("SetUIMode -> ") + (AssetNameForMode(mode) ? AssetNameForMode(mode) : "Custom"));
	ApplyMode();
}

void GameGUIManager::RefreshUIMode()
{
	m_previewActive = false;
	ApplyMode();
}

GameGUIManager::UIMode GameGUIManager::Mode() const
{
	return m_mode;
}

void GameGUIManager::HideAll()
{
	m_mode = UIMode::Custom;
	if (m_runtime)
	{
		m_runtime->ClearUI();
	}
}

void GameGUIManager::LogAction(const std::string& message)
{
	if (message.empty())
	{
		return;
	}

	m_actionLog.push_back(message);
	if (m_actionLog.size() > 12)
	{
		m_actionLog.erase(m_actionLog.begin());
	}
}

void GameGUIManager::RecordClick(const std::string& message)
{
	if (message.empty())
	{
		return;
	}

	m_lastClickMessage = message;
	LogAction(message);
}

void GameGUIManager::RecordButtonClick(const std::string& assetName, const std::string& widgetName, GameGUIActionType action)
{
	++m_buttonClickCount;
	m_lastButtonAssetName = assetName;
	m_lastButtonWidgetName = widgetName;
	m_lastButtonActionName = GameGUICreatorHelpers::ActionLabel(action);
	LogAction(
		std::string("Button click: ") +
		assetName + " / " + widgetName + " -> " + m_lastButtonActionName);
}

void GameGUIManager::AppendProjectState(std::string& contents, bool includePreview) const
{
	for (const auto& assetName : m_sceneAssets)
	{
		contents += "gameguiasset;";
		contents += assetName;
		contents += "\n";
	}

	bool previewAssetWritten = false;
	for (const GameGUIAsset& asset : m_assets)
	{
		const bool usePreview = includePreview && m_previewActive && EqualsIgnoreCase(asset.name, m_previewAsset.name);
		const GameGUIAsset& savedAsset = usePreview ? m_previewAsset : asset;
		previewAssetWritten = previewAssetWritten || usePreview;
		for (const GameGUIWidgetDef& widget : savedAsset.widgets)
		{
			if (widget.action != GameGUIActionType::NewGame && widget.action != GameGUIActionType::LoadScene)
			{
				continue;
			}
			contents += "gameguinewgame;" + ProjectStateFormat::EscapeField(savedAsset.name) + ";" +
				ProjectStateFormat::EscapeField(widget.id) + ";" +
				ProjectStateFormat::EscapeField(widget.launchLevel) + "\n";
		}
	}
	if (includePreview && m_previewActive && !previewAssetWritten)
	{
		for (const GameGUIWidgetDef& widget : m_previewAsset.widgets)
		{
			if (widget.action != GameGUIActionType::NewGame && widget.action != GameGUIActionType::LoadScene)
			{
				continue;
			}
			contents += "gameguinewgame;" + ProjectStateFormat::EscapeField(m_previewAsset.name) + ";" +
				ProjectStateFormat::EscapeField(widget.id) + ";" +
				ProjectStateFormat::EscapeField(widget.launchLevel) + "\n";
		}
	}
	contents += "gameguinavigationmode;";
	contents += m_menuNavigationMode == GameGUIMenuNavigationMode::Button ? "Button" : m_menuNavigationMode == GameGUIMenuNavigationMode::TextHighlight ? "TextHighlight" : m_menuNavigationMode == GameGUIMenuNavigationMode::Boxed ? "Boxed" : "Pointer";
	contents += "\n";

	const std::string activeGameGUIAsset = ActiveAssetName();
	if (!activeGameGUIAsset.empty())
	{
		contents += "gameguiactive;";
		contents += activeGameGUIAsset;
		contents += "\n";
	}
}

void GameGUIManager::ApplyProjectState(
	const std::vector<std::string>& sceneAssets,
	const std::string& activeAssetName,
	const std::string& navigationMode,
	const std::vector<ProjectStateData::PendingGameGUIAction>& actions)
{
	// The project path is established immediately before this call. Reload now
	// so runtime UI state comes from this project's self-contained assets.
	m_sceneDestinations = actions;
	ReloadAssetsFromDisk();
	SetSceneAssets(sceneAssets);
	if (!navigationMode.empty())
	{
		SetMenuNavigationMode(navigationMode == "Button" ? GameGUIMenuNavigationMode::Button : navigationMode == "TextHighlight"
			? GameGUIMenuNavigationMode::TextHighlight
			: navigationMode == "Boxed" ? GameGUIMenuNavigationMode::Boxed
			: GameGUIMenuNavigationMode::Pointer);
	}
	if (!activeAssetName.empty())
	{
		ActivateAsset(activeAssetName);
	}
}

void GameGUIManager::UnloadUIAsset(const std::string& name)
{
	auto existing = std::find_if(m_assets.begin(), m_assets.end(), [&name](const GameGUIAsset& asset)
	{
		return asset.name == name;
	});
	if (existing == m_assets.end())
	{
		return;
	}
	const int removedIndex = static_cast<int>(std::distance(m_assets.begin(), existing));
	m_assets.erase(existing);
	if (m_assets.empty())
	{
		m_activeAssetIndex = -1;
		if (m_runtime)
		{
			m_runtime->ClearUI();
		}
		return;
	}
	if (m_activeAssetIndex == removedIndex)
	{
		m_activeAssetIndex = 0;
		ApplyActiveAsset();
	}
	else if (m_activeAssetIndex > removedIndex)
	{
		--m_activeAssetIndex;
	}
}

void GameGUIManager::ClearUI()
{
	m_assets.clear();
	m_sceneDestinations.clear();
	m_sceneAssets.clear();
	m_actionLog.clear();
	m_lastClickMessage.clear();
	m_lastButtonAssetName.clear();
	m_lastButtonWidgetName.clear();
	m_lastButtonActionName.clear();
	m_buttonClickCount = 0;
	m_activeAssetIndex = -1;
	if (m_runtime)
	{
		m_runtime->ClearUI();
	}
}

GameGUI* GameGUIManager::Runtime() const
{
	return m_runtime.get();
}

std::size_t GameGUIManager::LoadedAssetCount() const
{
	return m_assets.size();
}

std::size_t GameGUIManager::PlacedAssetCount() const
{
	return m_sceneAssets.size();
}

std::string GameGUIManager::ActiveAssetName() const
{
	if (m_activeAssetIndex < 0 || m_activeAssetIndex >= static_cast<int>(m_assets.size()))
	{
		return {};
	}
	return m_assets[static_cast<std::size_t>(m_activeAssetIndex)].name;
}

bool GameGUIManager::HasRuntime() const
{
	return m_runtime != nullptr;
}

void GameGUIManager::ApplyActiveAsset()
{
	if (!m_runtime)
	{
		return;
	}
	if (m_activeAssetIndex < 0 || m_activeAssetIndex >= static_cast<int>(m_assets.size()))
	{
		m_runtime->ClearUI();
		return;
	}
	m_runtime->LoadUIAsset(m_assets[static_cast<std::size_t>(m_activeAssetIndex)]);
	const Input& input = Root::Current().InputRef();
	if (input.ControllerConnected() && input.ActiveDevice() == Input::ActiveInputDevice::Gamepad)
	{
		m_runtime->FocusFirstControllerButton();
	}
}

void GameGUIManager::ApplyMode()
{
	const char* assetName = AssetNameForMode(m_mode);
	if (!assetName)
	{
		LogAction("ApplyMode skipped: no asset mapped for current UI mode");
		return;
	}

	if (!ActivateAsset(assetName))
	{
		LogAction(std::string("ApplyMode failed: asset not loaded -> ") + assetName);
	}
	else
	{
		LogAction(std::string("ApplyMode activated -> ") + assetName);
	}
}
