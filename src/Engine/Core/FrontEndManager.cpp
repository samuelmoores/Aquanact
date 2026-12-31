#include "Engine/Core/FrontEndManager.h"

#include "Engine/UI/EngineGUI.h"
#include "Engine/UI/GameGUIManager.h"
#include "Engine/UI/GameGUICreator.h"
#include "Engine/Core/Window.h"
#include "Engine/Core/Camera.h"
#include "Engine/Core/FileManager.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/BootLog.h"
#include <imgui.h>

FrontEndManager::~FrontEndManager()
{
	shutDown();
}

// make sure this FrontEndManager is intentionally the owner of all three UI domains
void FrontEndManager::startUp(Window& window)
{
	// both engine and game need the game ui
	if (!m_gameGUI)
	{
		m_gameGUI = std::make_unique<GameGUIManager>();
	}

	// Dear ImGui is also used by the game-side diagnostics and input handling.
	// Keep the editor windows disabled in game mode, but initialize the shared
	// engine ImGui backend so those game-side calls always have a context.
	if (!m_engineGUI)
	{
		m_engineGUI = std::make_unique<EngineGUI>();
	}
	BootLog::SetStage("EngineGUI startup");
	m_engineGUI->startUp(window);

	// only the editor needs the engine creator UI
	if (Root::Current().State().IsEditorMode())
	{
		if (!m_uiCreator)
		{
			m_uiCreator = std::make_unique<GameGUICreator>();
		}
		BootLog::SetStage("GameGUICreator startup");
		m_uiCreator->startUp(window);
	}
	else
	{
		// only the built game needs to turn off game debugging
		Root::Current().GameModeDebugFlag() = false;
	}

	// both need the game ui
	BootLog::SetStage("GameGUI startup");
	m_gameGUI->startUp(window);
}

void FrontEndManager::shutDown()
{
	if (m_engineGUI)
	{
		m_engineGUI->shutDown();
		m_engineGUI.reset();
	}
	if (m_gameGUI)
	{
		m_gameGUI->shutDown();
		m_gameGUI.reset();
	}
	if (m_uiCreator)
	{
		m_uiCreator->shutDown();
		m_uiCreator.reset();
	}
}

void FrontEndManager::BeginFrame()
{
	if (m_engineGUI)
	{
		m_engineGUI->BeginFrame();
	}
	if (m_gameGUI)
	{
		m_gameGUI->BeginFrame();
	}
	if (m_uiCreator)
	{
		m_uiCreator->BeginFrame();
	}
}

void FrontEndManager::DrawEngineGUI(const Camera& camera, FileManager& fileManager, SceneManager& SceneManager, ProjectManager& projectManager)
{
	if (IsEditorMode() && m_mode == FrontEndMode::EngineEditor && m_engineGUI)
	{
		m_engineGUI->Draw(camera, fileManager, SceneManager, projectManager);
	}
}

void FrontEndManager::DrawRuntimeGUI()
{
	if (m_gameGUI && IsGameMode())
	{
		m_gameGUI->Draw();
		m_gameGUI->DrawDiagnosticsWindow();
		m_gameGUI->DrawReturnButton();
	}
}

void FrontEndManager::DrawRuntimePreviewGUI()
{
	if (m_gameGUI && IsEditorMode() && m_mode == FrontEndMode::GameGUICreator)
	{
		m_gameGUI->Draw();
		m_gameGUI->DrawCreatorDiagnosticsWindow();
		m_gameGUI->DrawReturnButton();
	}
}

void FrontEndManager::DrawCreatorGUI(const Camera& camera)
{
	if (IsEditorMode() && m_mode == FrontEndMode::GameGUICreator && m_uiCreator)
	{
		m_creatorView.Draw(*m_uiCreator, camera);
	}
}

void FrontEndManager::EndFrame()
{
	if (m_engineGUI)
	{
		m_engineGUI->EndFrame();
	}
	if (m_gameGUI)
	{
		m_gameGUI->EndFrame();
	}
	if (m_uiCreator)
	{
		m_uiCreator->EndFrame();
	}
}

void FrontEndManager::SetMode(FrontEndMode mode)
{
	m_mode = mode;
}

FrontEndMode FrontEndManager::FrontEndModeValue() const
{
	return m_mode;
}

void FrontEndManager::OpenGameGUICreator(const std::string& assetName)
{
	if (m_engineGUI && m_uiCreator)
	{
		m_uiCreator->CaptureEditorViewState(m_engineGUI->ShowAxis(), m_engineGUI->ShowGrid());
		m_engineGUI->SetShowAxis(false);
		m_engineGUI->SetShowGrid(false);
	}
	if (m_uiCreator)
	{
		const std::string& selectedAsset = assetName.empty() ? m_lastCreatorAssetName : assetName;
		if (m_uiCreator->SelectGUIAsset(selectedAsset))
			m_lastCreatorAssetName = selectedAsset;
	}
	m_mode = FrontEndMode::GameGUICreator;
	if (m_uiCreator)
	{
		// Load the selected creator asset immediately. The preview path remains
		// separate from the runtime asset library used by the game.
		m_uiCreator->PreviewSelectedGUI();
	}
	Root::Current().Render().SetActiveCamera(Root::Current().Render().GetPathedCamera());
}

void FrontEndManager::CaptureRuntimeLayout()
{
	size_t imguiIniSize = 0;
	if (const char* imguiIniData = ImGui::SaveIniSettingsToMemory(&imguiIniSize))
	{
		m_runtimeImguiLayout.assign(imguiIniData, imguiIniSize);
	}
}

void FrontEndManager::RestoreRuntimeLayout()
{
	if (!m_runtimeImguiLayout.empty())
	{
		ImGui::LoadIniSettingsFromMemory(m_runtimeImguiLayout.c_str(), m_runtimeImguiLayout.size());
	}
}

void FrontEndManager::ApplyProjectState(
	bool editorShowAxis,
	bool editorShowGrid,
	const std::vector<std::string>& sceneAssets,
	const std::vector<ProjectStateData::PendingGameGUIAction>& gameGUIActions,
	const std::string& activeAssetName,
	const std::string& gameGUINavigationMode,
	const std::string& imguiLayout)
{
	if (m_engineGUI)
	{
		m_engineGUI->SetShowAxis(editorShowAxis);
		m_engineGUI->SetShowGrid(editorShowGrid);
	}
	if (m_gameGUI)
	{
		m_gameGUI->ApplyProjectState(sceneAssets, activeAssetName, gameGUINavigationMode, gameGUIActions);
	}
	if (m_uiCreator)
	{
		m_uiCreator->ApplyProjectState(gameGUIActions);
	}
	if (!imguiLayout.empty())
	{
		ImGui::LoadIniSettingsFromMemory(imguiLayout.c_str(), imguiLayout.size());
	}
}

void FrontEndManager::ReturnToEngineGUIEditor()
{
	if (m_uiCreator)
	{
		m_lastCreatorAssetName = m_uiCreator->SelectedGUIAssetName();
		m_uiCreator->RestoreEditorViewState();
	}
	m_mode = FrontEndMode::EngineEditor;
}

EngineMode FrontEndManager::AppMode() const
{
	return Root::Current().State().Mode();
}

bool FrontEndManager::IsEditorMode() const
{
	return Root::Current().State().IsEditorMode();
}

bool FrontEndManager::IsGameMode() const
{
	return Root::Current().State().IsGameMode();
}

EngineGUI& FrontEndManager::EditorGUI()
{
	return *m_engineGUI;
}

const EngineGUI& FrontEndManager::EditorGUI() const
{
	return *m_engineGUI;
}

unsigned int FrontEndManager::SelectedEditorEntityId() const
{
	return m_engineGUI ? m_engineGUI->SelectedEntityId() : 0;
}

int FrontEndManager::SelectedEditorSubmeshIndex() const
{
	return m_engineGUI ? m_engineGUI->SelectedSubmeshIndex() : -1;
}

GameGUIManager& FrontEndManager::RuntimeGUI()
{
	return *m_gameGUI;
}

const GameGUIManager& FrontEndManager::RuntimeGUI() const
{
	return *m_gameGUI;
}

GameGUICreator& FrontEndManager::Creator()
{
	return *m_uiCreator;
}

const GameGUICreator& FrontEndManager::Creator() const
{
	return *m_uiCreator;
}




