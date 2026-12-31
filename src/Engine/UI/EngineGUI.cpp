#include "Engine/UI/EngineGUI.h"

#include "Engine/Core/Debug.h"
#include "Engine/Core/BootLog.h"
#include "Engine/Core/FrontEndManager.h"
#include "Engine/Core/FileSystem.h"
#include "Engine/Core/GLHeaders.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/StbImage.h"
#include "Engine/Core/Window.h"

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_opengl3.h>
#ifdef AQUANACT_EDITOR
#include "ImGuizmo.h"
#endif

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <string>
#include <vector>
#include <utility>

namespace
{
#ifndef AQUANACT_GAME
	std::string FitTextToWidth(const std::string& text, float maxWidth)
	{
		if (ImGui::CalcTextSize(text.c_str()).x <= maxWidth)
			return text;
		std::size_t low = 0;
		std::size_t high = text.size();
		while (low < high)
		{
			const std::size_t middle = low + (high - low + 1) / 2;
			if (ImGui::CalcTextSize((text.substr(0, middle) + "...").c_str()).x <= maxWidth)
				low = middle;
			else
				high = middle - 1;
		}
		return low == 0 ? std::string() : text.substr(0, low) + "...";
	}
#endif

	std::filesystem::path SourceRoot()
	{
#ifdef AQUANACT_SOURCE_ROOT
		return std::filesystem::path(AQUANACT_SOURCE_ROOT);
#else
		return std::filesystem::current_path();
#endif
	}
}

// Lifecycle
void EngineGUI::startUp(Window& window)
{
	if (m_initialized)
	{
		return;
	}

	// Set up ImGui once and keep a pointer to the host window for later menu actions.
	m_window = &window;
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGuiIO& io = ImGui::GetIO();
	// ProjectManager owns ImGui layout persistence. Disable the process-local
	// imgui.ini so opening one project cannot leak its layout into another.
	io.IniFilename = nullptr;
	io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
	// Input owns the native GLFW cursor visibility. Prevent the ImGui backend
	// from restoring or reshaping the Windows cursor during NewFrame().
	io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

	ImGui::StyleColorsDark();
	ImGui_ImplGlfw_InitForOpenGL(window.GLFW(), true);
#ifdef __EMSCRIPTEN__
	// The bundled ImGui backend selects its ES 2.0 shader path on Emscripten.
	// WebGL 2 accepts these GLSL ES 1.00 shaders, but not the desktop 3.30 path.
	ImGui_ImplOpenGL3_Init("#version 100");
#else
	ImGui_ImplOpenGL3_Init("#version 330");
#endif
	m_initialized = true;
	m_waitingForStartupProject = Root::Current().State().IsEditorMode();
	m_bootImageTimeRemaining = 0.0f;
	m_startupProjectToOpen.clear();

	try
	{
		// Load the image used between project selection and the normal editor.
		StbImage bootImage;
		const std::filesystem::path bootImageRoot =
#ifdef AQUANACT_GAME
			Root::Current().FileSystemRef().ExecutableDirectory() / "resources" / "bootImage";
#else
			SourceRoot() / "resources" / "bootImage";
#endif
		const std::filesystem::path bootImagePath = bootImageRoot / "aquanact_boot_hologram_experimental.png";
		bootImage.loadFromFile(bootImagePath.string());
		m_bootTextureWidth = bootImage.getWidth();
		m_bootTextureHeight = bootImage.getHeight();

		// Upload the image into an OpenGL texture for the splash frame.
		glGenTextures(1, &m_bootTexture);
		glBindTexture(GL_TEXTURE_2D, m_bootTexture);
		GLint previousUnpackAlignment = 4;
		glGetIntegerv(GL_UNPACK_ALIGNMENT, &previousUnpackAlignment);
		glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(
			GL_TEXTURE_2D,
			0,
			GL_RGBA8,
			bootImage.getWidth(),
			bootImage.getHeight(),
			0,
			GL_RGBA,
			GL_UNSIGNED_BYTE,
			bootImage.getData());
		glPixelStorei(GL_UNPACK_ALIGNMENT, previousUnpackAlignment);
		glBindTexture(GL_TEXTURE_2D, 0);
	}
	catch (const std::exception& ex)
	{
		// A missing splash image should not block the editor from starting.
		Root::Current().Debugger().LogMessage("Boot image failed to load: " + std::string(ex.what()));
		if (m_bootTexture != 0)
		{
			glDeleteTextures(1, &m_bootTexture);
			m_bootTexture = 0;
		}
		m_bootTextureWidth = 0;
		m_bootTextureHeight = 0;
	}

}

void EngineGUI::shutDown()
{
	if (!m_initialized)
	{
		return;
	}

	// Release the temporary splash texture before shutting down ImGui.
	if (m_bootTexture != 0)
	{
		glDeleteTextures(1, &m_bootTexture);
		m_bootTexture = 0;
	}
	m_bootTextureWidth = 0;
	m_bootTextureHeight = 0;
	m_waitingForStartupProject = true;
	m_bootImageTimeRemaining = 0.0f;
	m_startupProjectToOpen.clear();
	ImGui_ImplOpenGL3_Shutdown();
	ImGui_ImplGlfw_Shutdown();
	ImGui::DestroyContext();
	m_initialized = false;
	m_window = nullptr;
}

void EngineGUI::BeginFrame()
{
	ImGui_ImplOpenGL3_NewFrame();
	ImGui_ImplGlfw_NewFrame();
	ImGui::NewFrame();
#ifdef AQUANACT_EDITOR
	ImGuizmo::BeginFrame();
#endif
}

void EngineGUI::DrawBootImage() const
{
	// Draw above every editor/debug window so the transition contains only the
	// boot image, even when the loaded project restores visible diagnostics.
	ImDrawList* drawList = ImGui::GetForegroundDrawList();
	const ImVec2 displaySize = ImGui::GetIO().DisplaySize;
	drawList->AddRectFilled(ImVec2(0.0f, 0.0f), displaySize, IM_COL32(5, 5, 7, 255));
	if (m_bootTexture != 0 && m_bootTextureWidth > 0 && m_bootTextureHeight > 0)
	{
	const ImVec2 center(displaySize.x * 0.5f, displaySize.y * 0.5f);
	const float imageAspect = static_cast<float>(m_bootTextureWidth) / static_cast<float>(m_bootTextureHeight);
	// Keep the original square artwork centered. The extra canvas only
	// extends the beam to the right.
	const float imageHeight = std::min(displaySize.x * 0.195f, displaySize.y * 0.175f);
	const float imageWidth = imageHeight * imageAspect;

	const ImVec2 imageMin(center.x - imageHeight * 0.5f, center.y - imageHeight * 0.5f - 24.0f);
	const ImVec2 imageMax(imageMin.x + imageWidth, imageMin.y + imageHeight);
	drawList->AddImage(
		reinterpret_cast<ImTextureID>(static_cast<intptr_t>(m_bootTexture)),
		imageMin,
		imageMax,
		ImVec2(0.0f, 0.0f),
		ImVec2(1.0f, 1.0f));
	}
#ifndef AQUANACT_GAME
	const std::vector<std::string> lines = BootLog::RecentLines();
	if (!lines.empty() && !Root::Current().Debugger().HasProjectLoadData())
	{
		const float panelWidth = std::max(0.0f, std::min(displaySize.x - 32.0f, 620.0f));
		const float panelHeight = 34.0f + static_cast<float>(lines.size()) * 17.0f;
		const ImVec2 panelMin(16.0f, 16.0f);
		const ImVec2 panelMax(panelMin.x + panelWidth, panelMin.y + panelHeight);
		drawList->AddRectFilled(panelMin, panelMax, IM_COL32(12, 14, 18, 225), 8.0f);
		char timerText[32] = {};
		std::snprintf(timerText, sizeof(timerText), "%.1f s", BootLog::ElapsedMilliseconds() / 1000.0);
		const float timerFontSize = 12.0f;
		drawList->AddText(ImGui::GetFont(), timerFontSize,
			ImVec2(panelMin.x + 12.0f, panelMin.y + 9.0f), IM_COL32(110, 205, 255, 255), timerText);
		for (std::size_t index = 0; index < lines.size(); ++index)
		{
			const float y = panelMin.y + 28.0f + static_cast<float>(index) * 17.0f;
			const std::string displayLine = FitTextToWidth(BootLog::FormatDisplayLine(lines[index]), panelWidth - 24.0f);
			drawList->AddText(ImVec2(panelMin.x + 16.0f, y),
				IM_COL32(225, 230, 238, 255), displayLine.c_str());
		}
	}
	Root::Current().Debugger().DrawProjectLoadOverlay();
#endif
}

void EngineGUI::PresentBootProgress() const
{
	Root& root = Root::Current();
	DrawBootImage();
	root.FrontEnd().EndFrame();
	root.Render().PresentFrame(root.WindowRef());
	root.WindowRef().PollEvents();
	root.Render().BeginFrame();
	root.FrontEnd().BeginFrame();
	DrawBootImage();
}

void EngineGUI::Draw(const Camera& camera, FileManager& fileManager, SceneManager& SceneManager, ProjectManager& projectManager)
{
	EngineGuiFrameContext context{
		m_window,
		&camera,
		&fileManager,
		&SceneManager,
		&projectManager,
		&m_selection,
		&m_gizmoTranslate,
		&m_gizmoRotate,
		&m_gizmoScale,
		&m_boxFaceDragMode,
		&m_cameraPathCreator,
		&m_showCameraPath,
		&m_windowState.showEntityWindow };

	if (m_waitingForStartupProject)
	{
		if (!m_forceProjectExplorer && !projectManager.CurrentProjectPath().empty())
		{
			m_waitingForStartupProject = false;
			m_bootImageTimeRemaining = 0.65f;
			DrawBootImage();
		}
		else
		{
			m_startupProjectToOpen = m_menuBar.DrawStartupProjectWindow(context);
			if (!m_startupProjectToOpen.empty())
			{
				m_waitingForStartupProject = false;
				m_bootImageTimeRemaining = 0.65f;
				// This foreground image covers the selector in the same rendered
				// frame as the click. Loading is deferred until the next frame.
				DrawBootImage();
			}
			else if (!m_forceProjectExplorer && !projectManager.CurrentProjectPath().empty())
			{
				// New Project creates its project immediately through the existing
				// modal; use the same boot transition once creation succeeds.
				m_waitingForStartupProject = false;
				m_bootImageTimeRemaining = 0.65f;
				DrawBootImage();
			}
		}
		return;
	}

	if (m_bootImageTimeRemaining != 0.0f)
	{
		if (!m_startupProjectToOpen.empty())
		{
			const std::filesystem::path projectToOpen = std::move(m_startupProjectToOpen);
			m_startupProjectToOpen.clear();
			BootLog::SetDisplayCallback([this]() { PresentBootProgress(); });
			bool projectLoaded = false;
			try
			{
				projectLoaded = projectManager.LoadProject(projectToOpen, SceneManager);
				if (projectLoaded)
				{
					m_forceProjectExplorer = false;
					SceneManager.startUp();
					projectManager.CaptureSavedState(SceneManager);
				}
			}
			catch (...)
			{
				BootLog::SetDisplayCallback({});
				throw;
			}
			BootLog::SetDisplayCallback({});
			if (!projectLoaded)
			{
				m_forceProjectExplorer = true;
				m_waitingForStartupProject = true;
				m_bootImageTimeRemaining = 0.0f;
				(void)m_menuBar.DrawStartupProjectWindow(context);
				Root::Current().Debugger().DrawProjectLoadOverlay();
				return;
			}
		}

		DrawBootImage();
		m_bootImageTimeRemaining = std::max(0.0f, m_bootImageTimeRemaining - ImGui::GetIO().DeltaTime);
		return;
	}

	ImGuiIO& editorIO = ImGui::GetIO();
	const bool commandOrControl = editorIO.KeyCtrl || editorIO.KeySuper;
	if (commandOrControl && !editorIO.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_S, false))
	{
		const std::filesystem::path& projectPath = projectManager.CurrentProjectPath();
		const bool saved = !projectPath.empty() && projectManager.SaveProject(projectPath, SceneManager);
		Root::Current().Debugger().LogMessage(saved ? "Project saved." : "Project save failed.");
	}
	if (commandOrControl && !editorIO.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Z, false))
	{
		projectManager.RequestEditorUndo();
	}

	Scene* activeLevel = SceneManager.ActiveLevel();
	bool selectedEntityStillExists = false;
	if (activeLevel && m_selection.entityId != 0)
	{
		for (const auto& object : activeLevel->Objects())
		{
			if (object && object->Id() == m_selection.entityId)
			{
				selectedEntityStillExists = true;
				break;
			}
		}
	}
	if (!selectedEntityStillExists)
	{
		m_selection.entityId = 0;
		m_selection.submeshIndex = -1;
		m_selection.submeshComponentEntityId = 0;
	}
	else if (m_selection.submeshIndex >= 0)
	{
		bool validSubmesh = false;
		bool validComponentEntity = false;
		for (const auto& object : activeLevel->Objects())
			if (object)
			{
				if (object->Id() == m_selection.entityId && object->GetMesh()
					&& m_selection.submeshIndex < object->GetMesh()->NumBuffers())
					validSubmesh = true;
				if (object->Id() == m_selection.submeshComponentEntityId
					&& object->IsSubmeshComponentOwner()
					&& object->SubmeshComponentParentId() == m_selection.entityId
					&& object->SubmeshComponentIndex() == m_selection.submeshIndex)
					validComponentEntity = true;
			}
		if (!validSubmesh || !validComponentEntity)
		{
			m_selection.submeshIndex = -1;
			m_selection.submeshComponentEntityId = 0;
		}
	}
	else
		m_selection.submeshComponentEntityId = 0;
	if (m_selection.entityId != 0)
	{
		m_selection.pointLightIndex = -1;
		m_selection.spotLightIndex = -1;
		m_selection.directionalLightSelected = false;
	}
	const std::size_t pointLightCount = Root::Current().Render().Lights().PointLights().size();
	if (m_selection.pointLightIndex < 0 ||
		m_selection.pointLightIndex >= static_cast<int>(pointLightCount))
	{
		m_selection.pointLightIndex = -1;
	}
	const std::size_t spotLightCount = Root::Current().Render().Lights().SpotLights().size();
	if (m_selection.spotLightIndex < 0 ||
		m_selection.spotLightIndex >= static_cast<int>(spotLightCount))
		m_selection.spotLightIndex = -1;
	if (m_selection.pointLightIndex >= 0)
	{
		m_selection.spotLightIndex = -1;
		m_selection.directionalLightSelected = false;
	}
	if (m_selection.spotLightIndex >= 0)
		m_selection.directionalLightSelected = false;
	if (m_selection.levelColliderIndex >= 0)
		m_selection.directionalLightSelected = false;

	const EngineMenuBarResult viewResult =
		m_menuBar.Draw(context, m_showAxis, m_showGrid, m_windowState, m_popupRequests);
	if (viewResult.openProjectExplorer)
	{
		m_forceProjectExplorer = true;
		m_waitingForStartupProject = true;
		m_startupProjectToOpen.clear();
		m_bootImageTimeRemaining = 0.0f;
		return;
	}

	m_buildGameWindow.DrawSettings(m_popupRequests.gameSettings, projectManager.CurrentProjectPath());
	m_buildGameWindow.Draw(m_popupRequests.buildGame);
	m_codeCreationWindow.Draw(m_window, m_popupRequests.addCodeFile, projectManager);
	m_sceneWindow.DrawNewLevelPopup(SceneManager, m_popupRequests.newScene);
	m_inputMapWindow.SetOpen(m_windowState.showInputMapWindow);
	m_inputMapWindow.Draw();
	m_windowState.showInputMapWindow = m_inputMapWindow.IsOpen();
	if (m_sceneListWindow.Draw(SceneManager, m_windowState.showSceneListWindow))
	{
		m_selection = {};
		m_boxFaceDragMode = false;
		m_cameraPathCreator.SelectPoint(-1);
		m_cameraPathCreator.SetMoveEntirePathGizmo(false);
		m_sceneInteraction.CancelBoxFaceDrag();
		m_stateMachineWindow.Close();
		m_cutsceneWindow = {};
	}
	m_cameraWindow.Draw(m_cameraPathCreator, m_windowState.showCameraWindow, m_showCameraPath);
	const InstanceManagerResult instanceManagerResult =
		m_instanceManager.Draw(SceneManager, m_windowState.showInstanceManagerWindow);
	if (instanceManagerResult.closeStateMachine)
		m_stateMachineWindow.Close();
	if (instanceManagerResult.openStateMachine && instanceManagerResult.stateMachineToDraw)
		m_stateMachineWindow.Open(*instanceManagerResult.stateMachineToDraw);
	if (instanceManagerResult.stateMachineToDraw && m_stateMachineWindow.OpenRequested())
	{
		m_stateMachineWindow.Draw(*instanceManagerResult.stateMachineToDraw);
		m_instanceManager.SyncStateMachineConfiguration();
	}
	m_spawnManagerWindow.Draw(SceneManager, m_windowState.showSpawnManagerWindow);
	m_particleSystemWindow.Draw(SceneManager, m_selection.entityId, m_windowState.showParticleSystemWindow);
	m_shaderWindow.Draw(SceneManager, m_selection.entityId, m_windowState.showShaderWindow);
	m_audioWindow.Draw(SceneManager, projectManager, m_windowState.showAudioWindow);
	m_cutsceneWindow.Draw(SceneManager, projectManager, m_windowState.showCutsceneWindow);
	m_componentDeletionWindow.Draw(SceneManager, m_popupRequests.deleteComponent);

	m_fileExplorerWindow.Draw(fileManager, m_windowState.showFileExplorer);

	if (m_windowState.showSceneWindow)
	{
		m_sceneWindow.Draw(context, m_windowState.showSceneWindow, m_windowState.showEntityWindow);
	}
	if (m_windowState.showLevelColliderWindow)
		m_sceneWindow.DrawLevelColliderWindow(context, m_windowState.showLevelColliderWindow);

	// EntityWindow owns the complete entity inspector.
	if (m_windowState.showEntityWindow)
	{
		const EntityWindowResult result = m_entityWindow.Draw(context, m_windowState.showEntityWindow);
		if (result.stateMachineToDraw)
		{
			if (result.openStateMachine)
				m_stateMachineWindow.Open(*result.stateMachineToDraw);
			if (m_stateMachineWindow.OpenRequested())
				m_stateMachineWindow.Draw(*result.stateMachineToDraw);
		}
	}

	// Evaluate scene interaction after every editor window has been submitted so
	// real UI ownership can be distinguished from ImGuizmo's next-frame mouse
	// capture request.
#ifdef AQUANACT_EDITOR
	const bool editorShortcutsAvailable = !commandOrControl && !editorIO.KeyAlt && !editorIO.KeyShift
		&& !editorIO.WantTextInput && !ImGui::IsAnyItemActive()
		&& !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)
		&& !ImGui::IsMouseDown(ImGuiMouseButton_Right)
		&& !ImGui::IsMouseDown(ImGuiMouseButton_Left);
	if (editorShortcutsAvailable)
	{
		const bool translate = ImGui::IsKeyPressed(ImGuiKey_W, false);
		const bool rotate = ImGui::IsKeyPressed(ImGuiKey_E, false);
		if (translate || rotate)
		{
			m_gizmoTranslate = !rotate;
			m_gizmoRotate = rotate;
			m_gizmoScale = false;
		}
	}
#endif
	m_sceneInteraction.Draw(context);
#ifdef AQUANACT_EDITOR
	if (editorShortcutsAvailable && ImGui::IsKeyPressed(ImGuiKey_F, false))
	{
		if (EditorSceneInteraction::FocusSelectedEntity(context))
		{
			m_cameraWindow.StopEngineCameraFollow();
			m_cutsceneWindow.UseEngineCamera();
		}
	}
#endif

	// Apply menu changes after engine windows have been drawn. A window opened
	// from the menu therefore cannot cover or close that menu in this frame.
	if (viewResult.showFileExplorer)
	{
		m_windowState.showFileExplorer = *viewResult.showFileExplorer;
	}
	if (viewResult.showSceneWindow)
	{
		m_windowState.showSceneWindow = *viewResult.showSceneWindow;
	}
	if (viewResult.showEntityWindow)
	{
		m_windowState.showEntityWindow = *viewResult.showEntityWindow;
	}
	if (viewResult.showCutsceneWindow)
	{
		m_windowState.showCutsceneWindow = *viewResult.showCutsceneWindow;
	}

}

bool EngineGUI::UpdateEngineCameraFollow(const Scene* scene, EngineCamera& camera)
{
	return m_windowState.showCameraWindow && m_cameraWindow.UpdateEngineCameraFollow(m_cameraPathCreator, scene, camera);
}

void EngineGUI::PrepareForSceneRestore()
{
	m_selection = {};
	m_boxFaceDragMode = false;
	m_sceneInteraction.CancelBoxFaceDrag();
	m_cameraPathCreator.SelectPoint(-1);
	m_cameraPathCreator.SetMoveEntirePathGizmo(false);
	m_stateMachineWindow.Close();
	m_cutsceneWindow = {};
}

void EngineGUI::EndFrame()
{
	ImGui::Render();
	ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
}

// Visibility Flags
bool EngineGUI::ShowAxis() const
{
	return m_showAxis;
}

bool EngineGUI::ShowGrid() const
{
	return m_showGrid;
}

bool EngineGUI::ShowLevelWindow() const
{
	return m_windowState.showSceneWindow;
}

bool EngineGUI::ShowEntityWindow() const
{
	return m_windowState.showEntityWindow;
}

bool EngineGUI::ShowFileExplorer() const
{
	return m_windowState.showFileExplorer;
}

bool EngineGUI::ShowInputMapWindow() const
{
	return m_windowState.showInputMapWindow;
}

bool EngineGUI::ShowCameraWindow() const
{
	return m_windowState.showCameraWindow;
}

bool EngineGUI::ShowInstanceManagerWindow() const
{
	return m_windowState.showInstanceManagerWindow;
}

void EngineGUI::SetShowAxis(bool showAxis)
{
	m_showAxis = showAxis;
}

void EngineGUI::SetShowGrid(bool showGrid)
{
	m_showGrid = showGrid;
}

void EngineGUI::SetShowLevelWindow(bool showLevelWindow)
{
	m_windowState.showSceneWindow = showLevelWindow;
}

void EngineGUI::SetShowEntityWindow(bool showEntityWindow)
{
	m_windowState.showEntityWindow = showEntityWindow;
}

void EngineGUI::SetShowFileExplorer(bool showFileExplorer)
{
	m_windowState.showFileExplorer = showFileExplorer;
}

void EngineGUI::SetShowInputMapWindow(bool showInputMapWindow)
{
	m_windowState.showInputMapWindow = showInputMapWindow;
}

void EngineGUI::SetShowCameraWindow(bool showCameraWindow)
{
	m_windowState.showCameraWindow = showCameraWindow;
}

bool EngineGUI::ShowCameraPath() const
{
	return m_showCameraPath;
}

void EngineGUI::SetShowCameraPath(bool showCameraPath)
{
	m_showCameraPath = showCameraPath;
}

CameraPathCreator& EngineGUI::CameraPath()
{
	return m_cameraPathCreator;
}

const CameraPathCreator& EngineGUI::CameraPath() const
{
	return m_cameraPathCreator;
}
