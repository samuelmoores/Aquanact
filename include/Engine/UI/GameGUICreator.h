#pragma once

#include "Engine/Core/ProjectStateData.h"
#include "Engine/UI/GameGUIAsset.h"
#include <filesystem>
#include <chrono>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <vector>
class Window;
class Camera;
class Scene;
class GameGUICreator {
public:
	using MenuNavigationMode = GameGUIMenuNavigationMode;
	enum class NewWidgetType { Button, Panel, Image, ProgressBar, Text };
	GameGUICreator() = default;

	// Lifecycle and frame flow
	void startUp(Window& window);
	void shutDown();
	void BeginFrame();
	void EndFrame();

	// External state and selection control
	void CaptureEditorViewState(bool showAxis, bool showGrid);
	bool IsMainMenuSelected() const;
	std::string SelectedGUIAssetName() const;
	std::vector<std::string> HUDWidgetNames() const;
	bool HUDWidgetFollowsActiveTrigger(const std::string& widgetName) const;
	bool SetHUDWidgetFollowActiveTrigger(const std::string& widgetName, bool follow);
	bool SelectGUIAsset(const std::string& assetName);
	void PreviewSelectedGUI();
	void RestoreEditorViewState();
	void ReplaceSceneDestination(const std::string& previous, const std::string& replacement);
	void ReloadAssetsFromDisk();
	bool SaveUnsavedChanges();
	void ApplyProjectState(const std::vector<ProjectStateData::PendingGameGUIAction>& actions);
	void SetMenuNavigationMode(MenuNavigationMode mode);

	friend class GameGUICreatorView;
	friend class FrontEndManager;

private:
	enum class GUIRole { MainMenu=0, HUD=1, PauseMenu=2, PlayerUI=3, Count=4 };

	// Asset access and persistence helpers.
	std::filesystem::path GUIPathFor(const GameGUIAsset& asset) const;
	GameGUIAsset& CurrentGameGUI();
	const GameGUIAsset& CurrentRoleGUI() const;
	GameGUIAsset& GUIFor(GUIRole role);
	const GameGUIAsset& GUIFor(GUIRole role) const;

	// Simple role-to-index / role-to-label helpers.
	static std::size_t GUIIndex(GUIRole role);
	static const char* GUIName(GUIRole role);
	void LoadNavigationSettingsFromAsset();

	// Persistence and runtime synchronization.
	bool SaveSelectedRoleGUI();
	bool SaveGUIAsset(std::size_t index);
	static void PrepareLoadedAsset(GameGUIAsset& asset);
	bool HasUnsavedChanges() const;
	bool AssetHasUnsavedChanges(std::size_t index) const;
	void DiscardUnsavedChanges();
	void LoadSelectedRoleGUI();
	bool UndoLastAction();
	void SyncRuntimePreview();
	bool IsWidgetInPreview(const GameGUIAsset& asset, const GameGUIWidgetDef& widget) const;
	void ShowWidgetDeviceVersion(const std::string& rootName, GameGUIInputDevice device, bool changeMode);
	void ApplyCreatorWindowLayout(const std::string& key);
	void CaptureCreatorWindowLayout(const std::string& key);
	// Widget creation and mutation helpers.
	void AddButtonWidget();
	bool AddImageWidget();
	void AddProgressBarWidget();
	void AddPanelWidget();
	void AddTextWidget();
	void CenterWidget(GameGUIWidgetDef& widget);
	void ApplyPanelButtonLayout(GameGUIWidgetDef& panel);
	void ReorderWidget(const std::string& name, const std::string& targetName, bool insertAfter);
	void DeleteSelectedWidget();
	bool MoveSelectedWidgetTo(const std::string& targetAssetName);
	void DrawWidgetParentPanelField(GameGUIAsset& asset, GameGUIWidgetDef& widget);
	std::string OwningPanelName(const GameGUIAsset& asset, const GameGUIWidgetDef& widget) const;
	void RefreshActiveEditingPanel();
	// Popup and detail rendering helpers.
	void DrawCreateWidgetPopup();
	void DrawCreateWidgetPopupHeader(const char* title);
	void DrawCreateWidgetPopupFooter();
	void DrawCreateWidgetNameField();
	void DrawCreateWidgetTextureField();
	void DrawCreateActionField();
	void DrawCreateLaunchLevelField();
	void DrawCreateParentWidgetField();
	void DrawCreateTargetPanelField();
	void OpenCreateWidgetPopup(NewWidgetType type);
	void DrawCreateButtonPopup();
	void DrawCreatePanelPopup();
	void DrawCreateImagePopup();
	void DrawCreateProgressBarPopup(); 
	void DrawCreateTextPopup();
	void DrawBindingPopup();
	void DrawButtonWidgetDetails(GameGUIAsset& asset, GameGUIWidgetDef& widget);
	void DrawButtonLaunchSceneField(GameGUIWidgetDef& widget);
	void DrawPanelWidgetDetails(GameGUIAsset& asset, GameGUIWidgetDef& widget);
	void DrawImageWidgetDetails(GameGUIAsset& asset, GameGUIWidgetDef& widget);
	void DrawImageSpriteField(GameGUIWidgetDef& widget);
	void DrawTextWidgetDetails(GameGUIAsset& asset, GameGUIWidgetDef& widget);
	bool DrawAddEntityOffset(GameGUIWidgetDef& widget, const Scene* scene);
	bool DrawRemoveEntityOffset(GameGUIAsset& asset, const GameGUIWidgetDef& widget);
	void DrawProgressBarWidgetDetails(GameGUICreator& creator, GameGUIAsset& asset, GameGUIWidgetDef& widget);

	// ************************
	// ******* Members ********
	// ************************

	// Asset selection and widget focus.
	Window* m_window = nullptr;
	bool m_initialized = false;
	std::vector<GameGUIAsset> m_assets;
	std::vector<GameGUIAsset> m_savedAssets;
	std::unordered_set<std::string> m_appliedCreatorWindowLayouts;
	GUIRole m_selectedGUI = GUIRole::MainMenu;
	int m_selectedWidgetIndex = -1;
	std::unordered_map<std::string, GameGUIInputDevice> m_widgetDevicePreviews;
	std::unordered_map<std::string, std::vector<GameGUIAsset>> m_undoHistory;
	std::unordered_map<std::string, std::chrono::steady_clock::time_point> m_lastUndoActionTime;
	GameGUIAsset m_frameStartAsset;
	std::string m_frameStartAssetName;
	bool m_skipUndoCapture = false;

	// Editor capture and restoration state.
	bool m_previousShowAxis = true;
	bool m_previousShowGrid = true;
	bool m_previousViewStateCaptured = false;

	// Frontend mode and visible tool windows.
	MenuNavigationMode m_menuNavigationMode = MenuNavigationMode::Pointer;
	bool m_showCreateWidgetPopup = false;
	bool m_showBindingPopup = false;
	bool m_showWidgetListWindow = true;
	bool m_showWidgetDetailsWindow = true;
	bool m_showNavigationModeWindow = false;
	bool m_previewNavigationIndicator = false;
	bool m_showCameraViewWindow = false;

	// Widget creation defaults and edit buffers.
	NewWidgetType m_newWidgetType = NewWidgetType::Button;
	char m_newWidgetName[64] = { 0 };
	char m_newWidgetTexture[256] = { 0 };
	std::string m_newWidgetSkin;
	bool m_newWidgetSolidWhiteBox = false;
	int m_newWidgetImageWidth = 128;
	int m_newWidgetImageHeight = 128;
	bool m_cameraPreviewLookAtPlayer = true;
	float m_cameraPreviewLookSensitivity = 0.08f;
	bool m_cameraPreviewSensitivityInitialized = false;
	glm::vec3 m_cameraPreviewFacing{ 0.0f, 0.0f, -1.0f };
	std::string m_cameraPreviewOrientationKey;
	std::string m_selectedCameraPoseKey = "path-point:0";
	bool m_sceneCameraPathMode = false;
	GameGUIActionType m_newWidgetAction = GameGUIActionType::None;
	std::string m_newWidgetLaunchLevel;
	std::string m_newWidgetTargetPanel;
	std::string m_newWidgetParentWidget;
	std::string m_activeEditingPanel;
	bool m_newPanelVisible = true;
	std::string m_bindingWidgetName;
	std::string m_dimensionRequestWidgetName;
	int m_dimensionRequestWidth = 32;
	int m_dimensionRequestHeight = 21;

	// Navigation and style values.
	int m_pointerWidth = 40;
	int m_pointerHeight = 40;
	int m_pointerGap = 24;
	float m_highlightR = 1.0f;
	float m_highlightG = 1.0f;
	float m_highlightB = 0.0f;
	float m_selectedR = 1.0f;
	float m_selectedG = 1.0f;
	float m_selectedB = 1.0f;
	int m_pointerSkinIndex = 0;
	int m_boxPadding = 8;
	int m_boxOffsetX = 0;
	int m_boxOffsetY = 0;
	int m_boxSkinIndex = 0;
};

