#pragma once

#include "Engine/UI/EngineGUI.h"
#include "Engine/UI/GameGUIManager.h"
#include "Engine/UI/GameGUICreator.h"
#include "Engine/UI/GameGUICreatorView.h"

#include <memory>
#include <string>
#include <vector>

class Window;
class Camera;
class FileManager;
class SceneManager;
class ProjectManager;
enum class EngineMode;

enum class FrontEndMode {
	EngineEditor,
	GameGUICreator
};

class FrontEndManager {
public:
	FrontEndManager() = default;
	~FrontEndManager();

	void startUp(Window& window);
	void shutDown();

	void BeginFrame();
	void DrawEngineGUI(const Camera& camera, FileManager& fileManager, SceneManager& SceneManager, ProjectManager& projectManager);
	void DrawRuntimeGUI();
	void DrawRuntimePreviewGUI();
	void DrawCreatorGUI(const Camera& camera);
	void EndFrame();
	void CaptureRuntimeLayout();
	void RestoreRuntimeLayout();
	void ApplyProjectState(
		bool editorShowAxis,
		bool editorShowGrid,
		const std::vector<std::string>& sceneAssets,
		const std::vector<ProjectStateData::PendingGameGUIAction>& gameGUIActions,
		const std::string& activeAssetName,
		const std::string& gameGUINavigationMode,
		const std::string& imguiLayout, bool reloadCreator = true);

	void SetMode(FrontEndMode mode);
	FrontEndMode FrontEndModeValue() const;
	void OpenGameGUICreator(const std::string& assetName = {});
	void ReturnToEngineGUIEditor();
	void DrawExitPrompt();
	EngineMode AppMode() const;

	bool IsEditorMode() const;
	bool IsGameMode() const;
	EngineGUI& EditorGUI();
	const EngineGUI& EditorGUI() const;
	unsigned int SelectedEditorEntityId() const;
	int SelectedEditorSubmeshIndex() const;
	GameGUIManager& RuntimeGUI();
	const GameGUIManager& RuntimeGUI() const;
	GameGUICreator& Creator();
	const GameGUICreator& Creator() const;

private:
	void FinishLeavingCreator();
	std::unique_ptr<EngineGUI> m_engineGUI;
	std::unique_ptr<GameGUIManager> m_gameGUI;
	std::unique_ptr<GameGUICreator> m_uiCreator;
	GameGUICreatorView m_creatorView;
	std::string m_lastCreatorAssetName = "MainMenu";
	std::string m_runtimeImguiLayout;
	bool m_leaveCreatorPrompt = false;
	bool m_leaveCreatorPopupOpen = false;
	bool m_closePopupOpen = false;
	std::string m_closeSaveError;
	bool m_creatorSaveFailed = false;
	FrontEndMode m_mode = FrontEndMode::EngineEditor;
};


