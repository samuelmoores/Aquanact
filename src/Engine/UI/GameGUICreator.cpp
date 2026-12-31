#include "Engine/UI/GameGUICreator.h"

#include "Engine/Core/Camera.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/FileSystem.h"
#include "Engine/Core/FrontEndManager.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/Window.h"
#include "Engine/UI/EngineGUI.h"
#include "Engine/UI/GameGUICreatorHelpers.h"
#include "Engine/UI/GameGUI.h"

#include <MYGUI/MyGUI_ImageBox.h>
#include <MYGUI/MyGUI_Widget.h>
#include <imgui.h>

#include <MYGUI/MyGUI_Colour.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iterator>
#include <functional>

namespace {
	const char* GUIName(std::size_t index)
	{
		static constexpr const char* names[] = { "Main Menu", "HUD", "Pause Menu", "Player UI" };
		return index < std::size(names) ? names[index] : "Unknown";
	}

	const char* GUIAssetName(std::size_t index)
	{
		static constexpr const char* names[] = { "MainMenu", "HUD", "PauseMenu", "PlayerUI" };
		return index < std::size(names) ? names[index] : "Unknown";
	}

	Entity* FindEntity(Scene* scene, const std::string& name)
	{
	if (!scene) return nullptr;
		for (const auto& entity : scene->Entities())
		{
			if (entity && entity->Name() == name) return entity.get();
		}
		return nullptr;
	}

	bool IsSupportedTextureFile(const std::filesystem::path& path)
	{
		std::string extension = path.extension().string();
		std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return extension == ".png" || extension == ".jpg" || extension == ".jpeg" || extension == ".bmp" || extension == ".tga";
	}

	std::string MakePortableTexturePath(const std::filesystem::path& absolutePath)
	{
		std::error_code ec;
		const std::filesystem::path relativeToAssets = Root::Current().FileSystemRef().Relative(absolutePath, GameGUICreatorHelpers::SourceRoot() / "assets", ec);
		return (!ec && !relativeToAssets.empty()) ? relativeToAssets.generic_string() : absolutePath.generic_string();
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
		return asset;
	}

	GameGUIAsset MakeEmptyAsset(const char* name, int windowWidth, int windowHeight)
	{
		GameGUIAsset asset;
		asset.name = name;
		if (windowWidth > 0 && windowHeight > 0)
		{
			asset.designWidth = windowWidth;
			asset.designHeight = windowHeight;
		}
		asset.savedOnDisk = false;
		return asset;
	}
}

// Lifecycle and frame flow

void GameGUICreator::startUp(Window& window)
{
	if (m_initialized) return;
	m_window = &window;
	m_selectedGUI = GUIRole::MainMenu;
	ReloadAssetsFromDisk();
	m_initialized = true;
}

void GameGUICreator::ReloadAssetsFromDisk()
{
	m_appliedCreatorWindowLayouts.clear();
	m_undoHistory.clear();
	m_lastUndoActionTime.clear();
	m_assets.clear();
	m_assets.resize(GUIIndex(GUIRole::Count));
	int windowWidth = 0;
	int windowHeight = 0;
	if (m_window)
		m_window->GetFramebufferSize(windowWidth, windowHeight);
	for (std::size_t i = 0; i < m_assets.size(); ++i)
	{
		const std::filesystem::path assetPath = GameGUICreatorHelpers::AssetDirectory() / (std::string(GUIAssetName(i)) + ".json");
		m_assets[i] = std::filesystem::exists(assetPath)
			? GameGUICreatorHelpers::LoadAssetFile(assetPath)
			: MakeEmptyAsset(GUIAssetName(i), windowWidth, windowHeight);
		PrepareLoadedAsset(m_assets[i]);
	}
	m_savedAssets = m_assets;
	m_selectedWidgetIndex = m_assets[GUIIndex(m_selectedGUI)].widgets.empty() ? -1 : 0;
	LoadNavigationSettingsFromAsset();
	RefreshActiveEditingPanel();
}

void GameGUICreator::shutDown()
{
	GameGUICreatorHelpers::ReleaseTexturePickerPreview();
	m_window = nullptr;
	m_initialized = false;
	m_assets.clear();
	m_savedAssets.clear();
	m_selectedGUI = GUIRole::MainMenu;
	m_selectedWidgetIndex = -1;
}

void GameGUICreator::BeginFrame()
{
	if (!m_initialized || m_assets.empty())
		return;
	m_frameStartAsset = CurrentGameGUI();
	m_frameStartAssetName = CurrentGameGUI().name;
}

void GameGUICreator::EndFrame()
{
	if (!m_initialized || m_assets.empty())
		return;
	if (m_skipUndoCapture)
	{
		m_skipUndoCapture = false;
		m_frameStartAsset = CurrentGameGUI();
		m_frameStartAssetName = CurrentGameGUI().name;
		return;
	}
	if (m_frameStartAssetName != CurrentGameGUI().name)
		return;

	GameGUIAsset before = m_frameStartAsset;
	GameGUIAsset after = CurrentGameGUI();
	before.savedOnDisk = after.savedOnDisk;
	if (!(before == after))
	{
		const auto now = std::chrono::steady_clock::now();
		auto& lastActionTime = m_lastUndoActionTime[m_frameStartAssetName];
		if (lastActionTime == std::chrono::steady_clock::time_point{}
			|| now - lastActionTime > std::chrono::milliseconds(350))
		{
			auto& history = m_undoHistory[m_frameStartAssetName];
			history.push_back(std::move(m_frameStartAsset));
			constexpr std::size_t maxUndoActions = 100;
			if (history.size() > maxUndoActions)
				history.erase(history.begin());
		}
		lastActionTime = now;
	}
}

bool GameGUICreator::UndoLastAction()
{
	if (m_assets.empty())
		return false;
	auto historyIt = m_undoHistory.find(CurrentGameGUI().name);
	if (historyIt == m_undoHistory.end() || historyIt->second.empty())
		return false;

	GameGUIAsset restored = std::move(historyIt->second.back());
	historyIt->second.pop_back();
	restored.savedOnDisk = false;
	CurrentGameGUI() = std::move(restored);
	m_menuNavigationMode = CurrentGameGUI().navigationMode;
	m_boxPadding = CurrentGameGUI().boxPadding;
	m_boxOffsetX = CurrentGameGUI().boxOffsetX;
	m_boxOffsetY = CurrentGameGUI().boxOffsetY;
	m_pointerWidth = CurrentGameGUI().pointerWidth;
	m_pointerHeight = CurrentGameGUI().pointerHeight;
	m_pointerGap = CurrentGameGUI().pointerGap;
	m_highlightR = CurrentGameGUI().highlightR;
	m_highlightG = CurrentGameGUI().highlightG;
	m_highlightB = CurrentGameGUI().highlightB;
	m_selectedR = CurrentGameGUI().selectedR;
	m_selectedG = CurrentGameGUI().selectedG;
	m_selectedB = CurrentGameGUI().selectedB;
	const std::string boxSkins[] = { "WindowFrameSkin", "PanelSkin", "ButtonSkin", "ButtonEmptySkin", "TabPanelSkin", "ClientDefaultSkin" };
	m_boxSkinIndex = 0;
	for (int i = 0; i < 6; ++i)
		if (CurrentGameGUI().boxSkin == boxSkins[i]) { m_boxSkinIndex = i; break; }
	const std::string pointerSkins[] = { "ButtonRightSkin", "ButtonLeftSkin", "ButtonUpSkin", "ButtonDownSkin" };
	m_pointerSkinIndex = 0;
	for (int i = 0; i < 4; ++i)
		if (CurrentGameGUI().pointerSkin == pointerSkins[i]) { m_pointerSkinIndex = i; break; }
	m_selectedWidgetIndex = CurrentGameGUI().widgets.empty() ? -1
		: std::clamp(m_selectedWidgetIndex, 0, static_cast<int>(CurrentGameGUI().widgets.size()) - 1);
	RefreshActiveEditingPanel();
	SyncRuntimePreview();
	m_lastUndoActionTime[CurrentGameGUI().name] = {};
	m_skipUndoCapture = true;
	return true;
}

// External state and selection control

void GameGUICreator::CaptureEditorViewState(bool showAxis, bool showGrid)
{
	m_previousShowAxis = showAxis;
	m_previousShowGrid = showGrid;
	m_previousViewStateCaptured = true;
}

bool GameGUICreator::IsMainMenuSelected() const
{
	return m_selectedGUI == GUIRole::MainMenu;
}

std::string GameGUICreator::SelectedGUIAssetName() const
{
	return GUIAssetName(GUIIndex(m_selectedGUI));
}

void GameGUICreator::ApplyCreatorWindowLayout(const std::string& key)
{
	GameGUIAsset& asset = CurrentGameGUI();
	const std::string appliedKey = asset.name + "::" + key;
	if (!m_appliedCreatorWindowLayouts.insert(appliedKey).second)
		return;
	const auto layout = std::find_if(asset.creatorWindowLayouts.begin(), asset.creatorWindowLayouts.end(),
		[&key](const GameGUIWindowLayout& candidate) { return candidate.key == key; });
	if (layout == asset.creatorWindowLayouts.end() || layout->width <= 0 || layout->height <= 0)
		return;
	ImGui::SetNextWindowPos(ImVec2(static_cast<float>(layout->x), static_cast<float>(layout->y)), ImGuiCond_Always);
	ImGui::SetNextWindowSize(ImVec2(static_cast<float>(layout->width), static_cast<float>(layout->height)), ImGuiCond_Always);
}

void GameGUICreator::CaptureCreatorWindowLayout(const std::string& key)
{
	GameGUIAsset& asset = CurrentGameGUI();
	const ImVec2 position = ImGui::GetWindowPos();
	const ImVec2 size = ImGui::GetWindowSize();
	auto layout = std::find_if(asset.creatorWindowLayouts.begin(), asset.creatorWindowLayouts.end(),
		[&key](const GameGUIWindowLayout& candidate) { return candidate.key == key; });
	if (layout == asset.creatorWindowLayouts.end())
	{
		asset.creatorWindowLayouts.push_back({ key });
		layout = std::prev(asset.creatorWindowLayouts.end());
	}
	layout->x = static_cast<int>(std::lround(position.x));
	layout->y = static_cast<int>(std::lround(position.y));
	layout->width = std::max(1, static_cast<int>(std::lround(size.x)));
	layout->height = std::max(1, static_cast<int>(std::lround(size.y)));
}

bool GameGUICreator::SelectGUIAsset(const std::string& assetName)
{
	for (std::size_t i = 0; i < m_assets.size(); ++i)
	{
		if (m_assets[i].name != assetName && GUIAssetName(i) != assetName)
		{
			continue;
		}

		m_selectedGUI = static_cast<GUIRole>(i);
		m_selectedWidgetIndex = m_assets[i].widgets.empty() ? -1 : 0;
		LoadNavigationSettingsFromAsset();
		RefreshActiveEditingPanel();
		m_frameStartAsset = m_assets[i];
		m_frameStartAssetName = m_assets[i].name;
		m_lastUndoActionTime[m_assets[i].name] = {};
		return true;
	}

	return false;
}

void GameGUICreator::SetMenuNavigationMode(MenuNavigationMode mode)
{
	m_menuNavigationMode = mode;
	if (!m_assets.empty()) CurrentGameGUI().navigationMode = mode;
	if (m_initialized)
	{
		SyncRuntimePreview();
	}
}

// Asset access and persistence helpers.
std::filesystem::path GameGUICreator::GUIPathFor(const GameGUIAsset& asset) const
{
	return GameGUICreatorHelpers::AssetDirectory() / (asset.name + ".json");
}

GameGUIAsset& GameGUICreator::CurrentGameGUI()
{
	return m_assets[GUIIndex(m_selectedGUI)];
}

const GameGUIAsset& GameGUICreator::CurrentRoleGUI() const
{
	return m_assets[GUIIndex(m_selectedGUI)];
}

std::vector<std::string> GameGUICreator::HUDWidgetNames() const
{
	std::vector<std::string> names;
	const std::size_t hudIndex = GUIIndex(GUIRole::HUD);
	if (hudIndex >= m_assets.size())
		return names;

	for (const GameGUIWidgetDef& widget : m_assets[hudIndex].widgets)
		if (!widget.id.empty())
			names.push_back(widget.id);
	return names;
}

bool GameGUICreator::HUDWidgetFollowsActiveTrigger(const std::string& widgetName) const
{
	const std::size_t hudIndex = GUIIndex(GUIRole::HUD);
	if (widgetName.empty() || hudIndex >= m_assets.size())
		return false;
	const auto widget = std::find_if(m_assets[hudIndex].widgets.begin(), m_assets[hudIndex].widgets.end(),
		[&widgetName](const GameGUIWidgetDef& definition) { return definition.id == widgetName; });
	return widget != m_assets[hudIndex].widgets.end() && widget->worldAnchorFollowTrigger;
}

bool GameGUICreator::SetHUDWidgetFollowActiveTrigger(const std::string& widgetName, bool follow)
{
	const std::size_t hudIndex = GUIIndex(GUIRole::HUD);
	if (widgetName.empty() || hudIndex >= m_assets.size())
		return false;
	auto widget = std::find_if(m_assets[hudIndex].widgets.begin(), m_assets[hudIndex].widgets.end(),
		[&widgetName](const GameGUIWidgetDef& definition) { return definition.id == widgetName; });
	if (widget == m_assets[hudIndex].widgets.end())
		return false;
	widget->worldAnchorFollowTrigger = follow;
	if (follow)
		widget->worldAnchored = true;

	if (m_initialized && m_selectedGUI == GUIRole::HUD)
		SyncRuntimePreview();
	return true;
}

GameGUIAsset& GameGUICreator::GUIFor(GUIRole role)
{
	return m_assets[GUIIndex(role)];
}

const GameGUIAsset& GameGUICreator::GUIFor(GUIRole role) const
{
	return m_assets[GUIIndex(role)];
}

// Simple role-to-index / role-to-label helpers.
std::size_t GameGUICreator::GUIIndex(GUIRole role)
{
	return static_cast<std::size_t>(role);
}

const char* GameGUICreator::GUIName(GUIRole role)
{
	return ::GUIName(GUIIndex(role));
}

void GameGUICreator::LoadNavigationSettingsFromAsset()
{
	if (m_assets.empty()) return;
	const GameGUIAsset& asset = CurrentGameGUI();
	m_menuNavigationMode = asset.navigationMode;
	m_boxPadding = asset.boxPadding;
	m_boxOffsetX = asset.boxOffsetX;
	m_boxOffsetY = asset.boxOffsetY;
	m_pointerWidth = asset.pointerWidth;
	m_pointerHeight = asset.pointerHeight;
	m_pointerGap = asset.pointerGap;
	m_highlightR = asset.highlightR;
	m_highlightG = asset.highlightG;
	m_highlightB = asset.highlightB;
	m_selectedR = asset.selectedR; m_selectedG = asset.selectedG; m_selectedB = asset.selectedB;
	const std::string boxSkins[] = { "WindowFrameSkin", "PanelSkin", "ButtonSkin", "ButtonEmptySkin", "TabPanelSkin", "ClientDefaultSkin" };
	m_boxSkinIndex = 0;
	for (int i = 0; i < 6; ++i) if (asset.boxSkin == boxSkins[i]) { m_boxSkinIndex = i; break; }
	const std::string pointerSkins[] = { "ButtonRightSkin", "ButtonLeftSkin", "ButtonUpSkin", "ButtonDownSkin" };
	m_pointerSkinIndex = 0;
	for (int i = 0; i < 4; ++i) if (asset.pointerSkin == pointerSkins[i]) { m_pointerSkinIndex = i; break; }
}




