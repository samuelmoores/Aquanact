#pragma once

#include "Engine/Core/ProjectStateData.h"
#include "Engine/UI/GameGUIAsset.h"

#include <memory>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class Window;
class GameGUI;

class GameGUIManager {
public:
	enum class UIMode { MainMenu, GameplayHUD, PauseMenu, PlayerUI, Custom };
	GameGUIManager();
	~GameGUIManager();
	void startUp(Window& window);
	void shutDown();
	void BeginFrame();
	void Draw();
	void EndFrame();
	void ReloadAssetsFromDisk();
	void ReplaceSceneDestination(const std::string& previous, const std::string& replacement);
	void RememberSceneDestinations(const GameGUIAsset& asset);
	void ApplySceneDestinations(GameGUIAsset& asset) const;
	void LoadUIAsset(const GameGUIAsset& asset);
	void LoadPreviewAsset(const GameGUIAsset& asset);
	void FocusFirstControllerButton();
	void ClearControllerFocus();
	void SetMenuNavigationMode(GameGUIMenuNavigationMode mode);
	void SetBoxStyle(int padding, int offsetX, int offsetY);
	void SetBoxSkin(const std::string& skin);
	void SetPointerStyle(int width, int height, int gap);
	void SetHighlightColour(float r, float g, float b);
	void SetPointerSkin(const std::string& skin);
	bool AddSceneAsset(const std::string& name);
	void RemoveSceneAsset(std::size_t index);
	void SetSceneAssets(const std::vector<std::string>& names);
	void UnloadUIAsset(const std::string& name);
	bool ActivateAsset(const std::string& name);
	std::vector<std::string> AssetNames() const;
	const std::vector<std::string>& SceneAssets() const;
	void DrawEditorWindow();
	void DrawDiagnosticsWindow();
	void DrawCreatorDiagnosticsWindow();
	bool ShowCreatorDiagnosticsWindow() const;
	void SetShowCreatorDiagnosticsWindow(bool show);
	bool ShowDiagnosticsWindow() const;
	void SetShowDiagnosticsWindow(bool show);
	void DrawReturnButton();
	void RequestQuit();
	bool ShowRuntimeDebugWindow() const;
	void SetShowRuntimeDebugWindow(bool show);
	bool ShowEditorWindow() const;
	void SetShowEditorWindow(bool showEditorWindow);
	void SetUIMode(UIMode mode);
	void RefreshUIMode();
	UIMode Mode() const;
	void HideAll();
	void LogAction(const std::string& message);
	void RecordClick(const std::string& message);
	void RecordButtonClick(const std::string& assetName, const std::string& widgetName, GameGUIActionType action);
	void AppendProjectState(std::string& contents, bool includePreview = true) const;
	void ApplyProjectState(
		const std::vector<std::string>& sceneAssets,
		const std::string& activeAssetName,
		const std::string& navigationMode,
		const std::vector<ProjectStateData::PendingGameGUIAction>& actions);
	void ClearUI();
	GameGUI* Runtime() const;
	std::size_t LoadedAssetCount() const;
	std::size_t PlacedAssetCount() const;
	std::string ActiveAssetName() const;
	bool HasRuntime() const;
private:
	void UpdateControllerNavigation();
	void ReturnToEditor();
	void ApplyActiveAsset();
	void ApplyMode();
	static const char* AssetNameForMode(UIMode mode);
	std::unique_ptr<GameGUI> m_runtime;
	std::vector<GameGUIAsset> m_assets;
	std::vector<ProjectStateData::PendingGameGUIAction> m_sceneDestinations;
	GameGUIAsset m_previewAsset;
	bool m_previewActive = false;
	std::vector<std::string> m_sceneAssets;
	std::vector<std::string> m_actionLog;
	std::string m_lastClickMessage;
	std::string m_lastButtonAssetName;
	std::string m_lastButtonWidgetName;
	std::string m_lastButtonActionName;
	std::size_t m_buttonClickCount = 0;
	int m_activeAssetIndex = -1;
	bool m_showEditorWindow = false;
	bool m_showDiagnosticsWindow = false;
	bool m_showCreatorDiagnosticsWindow = false;
	bool m_showRuntimeDebugWindow = true;
	bool m_returnToEditorRequested = false;
	bool m_showInputDiagnostics = false;
	UIMode m_mode = UIMode::MainMenu;
	bool m_previousDpadUp = false;
	bool m_previousDpadDown = false;
	bool m_previousControllerAccept = false;
	bool m_previousControllerBack = false;
	GameGUIMenuNavigationMode m_menuNavigationMode = GameGUIMenuNavigationMode::Pointer;
};
