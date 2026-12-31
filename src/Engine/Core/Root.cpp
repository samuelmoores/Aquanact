#include "Engine/Core/Root.h"

#include "Engine/Core/Window.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/FrontEndManager.h"
#include "Engine/UI/GameGUIManager.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/EventManager.h"
#include "Engine/Core/FileManager.h"
#include "Engine/Core/FileSystem.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/GameplayManager.h"
#include "Engine/Core/Input.h"
#include "Engine/Core/InputManager.h"
#include "Engine/Core/UIInputRouter.h"
#include "Engine/Core/FrameProfiler.h"
#include "Engine/Core/SpawnManager.h"
#include "Engine/Core/Audio.h"
#include "Engine/Core/GLHeaders.h"
#include "Engine/Core/ComponentRegistry.h"
#include "Engine/Core/BootLog.h"

#include <utility>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <thread>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

Root* Root::s_current = nullptr;

namespace
{
	std::filesystem::path DefaultProjectPath()
	{
		const std::filesystem::path executableProject = Root::Current().FileSystemRef().ExecutableDirectory() / "project.aqua";
		if (std::filesystem::exists(executableProject))
		{
			return executableProject;
		}

#ifdef AQUANACT_SOURCE_ROOT
		return std::filesystem::path(AQUANACT_SOURCE_ROOT) / "projects" / "NewProject" / "project.aqua";
#else
		return executableProject;
#endif
	}
}

Root::Root()
{
	s_current = this;
}

Root::~Root()
{
	if (s_current == this)
	{
		s_current = nullptr;
	}
}

Root& Root::Current()
{
	return *s_current;
}

bool Root::HasCurrent()
{
	return s_current != nullptr;
}

Window& Root::WindowRef() { return *m_window; }
RenderManager& Root::Render() { return *m_renderManager; }
void Root::SetCutscenePreviewCamera(bool enabled) { m_renderManager->SetCutscenePreviewCamera(enabled); }
FrontEndManager& Root::FrontEnd() { return *m_frontEndManager; }
Debug& Root::Debugger() { return *m_debug; }
EventManager& Root::Events() { return *m_eventManager; }
FileManager& Root::Files() { return *m_fileManager; }
FileSystem& Root::FileSystemRef() { return *m_fileSystem; }
SceneManager& Root::Scenes() { return *m_sceneManager; }
ProjectManager& Root::Projects() { return *m_projectManager; }
GameplayManager& Root::Gameplay() { return *m_gameplayManager; }
Input& Root::InputRef() { return *m_input; }
InputManager& Root::InputActions() { return *m_inputManager; }
FrameProfiler& Root::Profiler() { return *m_profiler; }
SpawnManager& Root::Spawns() { return *m_spawnManager; }
EngineState& Root::State() { return m_engineState; }
bool& Root::GameModeDebugFlag() { return m_gameModeDebug; }
bool& Root::EditorLaunchedGameSession() { return m_editorLaunchedGameSession; }
void Root::SetEditorSessionStartLocation(std::string activeScene, std::string startupScene)
{
	m_editorSessionStartScene = std::move(activeScene);
	m_editorSessionStartupScene = std::move(startupScene);
}
const std::string& Root::EditorSessionStartScene() const { return m_editorSessionStartScene; }
const std::string& Root::EditorSessionStartupScene() const { return m_editorSessionStartupScene; }

void Root::InitializeOwnedSystems()
{
	m_window = std::make_unique<Window>();
	m_renderManager = std::make_unique<RenderManager>();
	m_frontEndManager = std::make_unique<FrontEndManager>();
	m_debug = std::make_unique<Debug>();
	m_eventManager = std::make_unique<EventManager>();
	m_fileSystem = std::make_unique<FileSystem>();
	m_fileManager = std::make_unique<FileManager>(*m_fileSystem);
	m_sceneManager = std::make_unique<SceneManager>();
	m_projectManager = std::make_unique<ProjectManager>(*m_fileSystem);
	m_gameplayManager = std::make_unique<GameplayManager>();
	m_input = std::make_unique<Input>();
	m_inputManager = std::make_unique<InputManager>();
	m_profiler = std::make_unique<FrameProfiler>();
	m_spawnManager = std::make_unique<SpawnManager>();
	BootLog::SetStage("owned systems initialized");
}

void Root::startUp(int argc, char** argv)
{
	(void)argc;
	(void)argv;

	InitializeOwnedSystems();

#ifdef AQUANACT_GAME
	m_engineState.SetMode(EngineMode::Game);
#else
	m_engineState.SetMode(EngineMode::Editor);
#endif
	m_editorLaunchedGameSession = false;

	BootLog::SetStage("window startup");
#ifdef AQUANACT_GAME
	std::string gameTitle = m_fileSystem->ReadTextFile(m_fileSystem->ExecutableDirectory() / "game-title.txt");
	if (gameTitle.starts_with("\xEF\xBB\xBF"))
		gameTitle.erase(0, 3);
	if (const auto last = gameTitle.find_last_not_of(" \t\r\n"); last != std::string::npos)
		gameTitle.resize(last + 1);
	else
		gameTitle.clear();
	m_window->startUp(gameTitle.empty() ? "Aquanact Game" : gameTitle.c_str());
#else
	m_window->startUp();
#endif

	// TODO: have window set this in its startUp
	m_targetFrameRate = m_window->RefreshRate();

	//TODO: make an audiomanager and call its startUp function here
	BootLog::SetStage("audio startup");
	Audio::Init();

	// render -> frontend -> input -> input -> debug -> files
	BootLog::SetStage("RenderManager startup");
	m_renderManager->startUp(*m_window);
	BootLog::SetStage("FrontEndManager startup");
	m_frontEndManager->startUp(*m_window);

#if defined(AQUANACT_GAME) && !defined(__EMSCRIPTEN__)
	// Present the packaged splash before initializing the remaining runtime
	// systems or loading project state. This gives the user visible feedback
	// during model, animation, and GUI asset loading.
	m_renderManager->BeginFrame();
	m_frontEndManager->BeginFrame();
	m_frontEndManager->EditorGUI().DrawBootImage();
	m_frontEndManager->EndFrame();
	m_renderManager->PresentFrame(*m_window);
	BootLog::SetDisplayCallback([this]()
	{
		if (!m_renderManager || !m_frontEndManager || !m_window)
			return;
		m_window->PollEvents();
		m_renderManager->BeginFrame();
		m_frontEndManager->BeginFrame();
		m_frontEndManager->EditorGUI().DrawBootImage();
		m_frontEndManager->EndFrame();
		m_renderManager->PresentFrame(*m_window);
	});
#endif

	BootLog::SetStage("input startup");
	m_input->startUp(*m_window);
	m_inputManager->startUp(*m_input);
	BootLog::SetStage("debug startup");
	m_debug->startUp();
	BootLog::SetStage("file manager startup");
	m_fileManager->startUp();

	// TODO: put this into a startUp function for projectmanager
	BootLog::SetStage("component registration");
	RegisterGameComponents();
#ifdef AQUANACT_GAME
	BootLog::SetStage("project loading");
	const std::filesystem::path projectPath = DefaultProjectPath();
	m_projectManager->LoadProject(projectPath, *m_sceneManager);
#endif

	// scene
	BootLog::SetStage("scene startup");
	m_sceneManager->startUp();

	// launch game or editor
	if (m_engineState.IsGameMode())
	{
		BootLog::SetStage("gameplay startup");
		m_gameplayManager->startUp(*m_sceneManager, *m_frontEndManager, *m_debug, m_engineState);
		m_gameplayManager->BootMainMenu(*m_frontEndManager, *m_debug);
	}
	else
	{
		m_editorLaunchedGameSession = false;
		m_frontEndManager->RuntimeGUI().SetUIMode(GameGUIManager::UIMode::MainMenu);
	}

#ifndef __EMSCRIPTEN__
	for (int index = 1; index < argc; ++index)
	{
		if (std::string_view(argv[index]) == "--render-capture")
		{
			m_renderManager->StartRenderCapture();
			if (!m_renderManager->RenderCaptureError().empty())
				m_debug->LogMessage(m_renderManager->RenderCaptureError());
			break;
		}
	}
#endif
	m_started = true;
}

void Root::run()
{
	BootLog::SetStage("run loop entered");
	#ifdef __EMSCRIPTEN__
		emscripten_set_main_loop_arg([](void* userData)
		{
			static_cast<Root*>(userData)->RunFrame();
		}, this, 0, true);
	#else
	while (!m_window->ShouldClose())
	{
		RunFrame();
	}
	#endif
}

void Root::RunFrame()
{
	const bool reportBootProgress = m_bootDiagnosticFramesRemaining > 0;
	if (reportBootProgress)
		BootLog::SetStage(m_firstFrame ? "first frame begin" : "startup frame begin");
	if (m_window->ShouldClose())
	{
		#ifdef __EMSCRIPTEN__
			emscripten_cancel_main_loop();
		#endif
		return;
	}

		const auto frameStart = std::chrono::steady_clock::now();
		m_profiler->BeginFrame();
		if (reportBootProgress)
			BootLog::SetStage(m_firstFrame ? "first frame input" : "startup frame input");

		// input
		{
			FrameProfiler::Scope scope(*m_profiler, "Input");

			// Deliver GLFW callbacks before building this frame's input snapshot.
			// This keeps UI hover/click routing and gameplay actions on the same
			// event batch instead of making input one frame behind rendering.
			m_window->PollEvents();

			const UIInputRoute inputRoute = UIInputRouter::Resolve(
				m_engineState.IsGameMode(),
				m_gameplayManager->State(),
				m_frontEndManager->FrontEndModeValue());

			m_input->TransitionToContext(inputRoute.context);
			m_input->SetRuntimeOverlayOpen(
				m_engineState.IsGameMode() &&
				m_frontEndManager->RuntimeGUI().ShowRuntimeDebugWindow());

			// Input uses the same frame-level ownership decision for gameplay look.
			// This keeps low-level input independent from ImGui's global state.
			m_input->SetMouseCapturedByUI(inputRoute.captureMask.mouseButtons);
			m_input->Update();

			// MyGUI receives mouse events only when the frame router selects it.
			// Menus and the GameGUI preview are MyGUI-owned; an ImGui-owned mouse
			// interaction takes precedence over that route.
			m_input->DispatchPendingMouseEvents(inputRoute.dispatchMouseToMyGUI);
			m_inputManager->SetCaptureMask(inputRoute.captureMask);
			m_inputManager->Update();
			if (m_input->KeyDown(GLFW_KEY_ESCAPE))
			{
				const auto logPath = m_projectManager->CurrentProjectPath().parent_path() /
					"reports" / "pause_input_debug.txt";
				std::error_code error;
				std::filesystem::create_directories(logPath.parent_path(), error);
				std::ofstream log(logPath, std::ios::app);
				if (log)
				{
					log << "escapeDown=true pauseDown=" << m_inputManager->IsDown("Pause")
						<< " pausePressed=" << m_inputManager->WasPressed("Pause")
						<< " gameMode=" << m_engineState.IsGameMode()
						<< " gameplayState=" << static_cast<int>(m_gameplayManager->State())
						<< " guiMode=" << static_cast<int>(m_frontEndManager->FrontEndModeValue())
						<< " captureKeyboard=" << inputRoute.captureMask.keyboard << '\n';
				}
			}
			if (m_engineState.IsGameMode() && m_inputManager->WasPressed("Pause") &&
				(m_gameplayManager->State() == GameplayManager::GameState::Playing ||
				 m_gameplayManager->State() == GameplayManager::GameState::Paused))
			{
				const auto logPath = m_projectManager->CurrentProjectPath().parent_path() /
					"reports" / "pause_input_debug.txt";
				std::ofstream log(logPath, std::ios::app);
				if (log) log << "dispatch TogglePause\n";
				m_gameplayManager->ExecuteCommand(GameplayCommand::TogglePause,
					*m_frontEndManager, *m_debug);
			}

			// A New Game button can change the gameplay state while MyGUI is
			// processing this frame's click. Re-apply gameplay cursor capture after
			// UI processing so the menu cannot leave the mouse visible for a frame.
			if (m_engineState.IsGameMode() &&
				m_gameplayManager->State() == GameplayManager::GameState::Playing &&
				m_input->ActiveDevice() == Input::ActiveInputDevice::MouseKeyboard &&
				!m_frontEndManager->RuntimeGUI().ShowRuntimeDebugWindow())
			{
				m_input->EnsureGameplayCursorCaptured();
			}

			const bool debugWindowsToggleDown = m_input->KeyDown(GLFW_KEY_F1);
			if (m_engineState.IsGameMode() && debugWindowsToggleDown && !m_previousDebugWindowsToggle)
			{
				const bool showRuntimeDebugWindow = !m_frontEndManager->RuntimeGUI().ShowRuntimeDebugWindow();
				m_frontEndManager->RuntimeGUI().SetShowRuntimeDebugWindow(showRuntimeDebugWindow);
				if (showRuntimeDebugWindow)
				{
					m_input->RevealCursorForFrame();
				}
				else if (m_gameplayManager->State() == GameplayManager::GameState::Playing)
				{
					m_input->CaptureCursorForLevel();
				}
			}
			m_previousDebugWindowsToggle = debugWindowsToggleDown;
		}

		// gameplay
		if (reportBootProgress)
			BootLog::SetStage(m_firstFrame ? "first frame gameplay" : "startup frame gameplay");
		if (m_engineState.IsGameMode())
		{
			FrameProfiler::Scope scope(*m_profiler, "Gameplay");

			// main menu or HUD
			m_gameplayManager->SyncRuntimeUI(*m_frontEndManager);

			// are we playing?
			if (m_gameplayManager->State() == GameplayManager::GameState::Playing)
			{
				m_gameplayManager->Update(m_input->Frame().deltaTime, *m_frontEndManager, *m_debug, m_engineState);
			}
		}

		if (m_engineState.IsEditorMode())
			m_projectManager->ProcessEditorUndo(*m_sceneManager);

		// render
		if (reportBootProgress)
			BootLog::SetStage(m_firstFrame ? "first frame render" : "startup frame render");
		{
			FrameProfiler::Scope scope(*m_profiler, "Render");
			m_renderManager->Loop(*m_frontEndManager, *m_fileManager, *m_sceneManager, *m_projectManager, *m_debug, *m_input, *m_window, m_engineState);
		}

		// Frame pacing is independent from optional profiler sampling.
		const bool capturing = m_renderManager->IsRenderCaptureActive();
		const double beforePacingMs = capturing
			? std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - frameStart).count()
			: 0.0;
		if (reportBootProgress)
			BootLog::SetStage(m_firstFrame ? "first frame pacing" : "startup frame pacing");
		if (m_frameCapEnabled && m_targetFrameRate > 0.0)
		{
			const auto targetFrameDuration = std::chrono::duration<double>(1.0 / m_targetFrameRate);
			const auto targetFrameEnd = frameStart + targetFrameDuration;
			// Windows sleep calls may overshoot an 8.33 ms frame and effectively
			// turn a 120 Hz cap into 60 Hz. Yield until the precise deadline.
			while (std::chrono::steady_clock::now() < targetFrameEnd)
			{
				std::this_thread::yield();
			}
		}
		m_profiler->EndFrame();
		if (capturing)
			m_renderManager->RecordRenderCaptureFrame(m_profiler->FrameMs(), beforePacingMs,
				m_frameCapEnabled ? m_targetFrameRate : 0.0);
		if (reportBootProgress)
		{
			BootLog::SetStage(m_firstFrame ? "first frame complete" : "startup frame complete");
			if (m_firstFrame)
			{
				m_firstFrame = false;
			#ifdef __EMSCRIPTEN__
				EM_ASM({ if (Module['onFirstGameFrame']) Module['onFirstGameFrame'](); });
			#endif
			}
			--m_bootDiagnosticFramesRemaining;
			if (m_bootDiagnosticFramesRemaining == 0)
				BootLog::SetDisplayCallback({});
		}
}

void Root::shutDown()
{
	if (!m_started)
	{
		return;
	}

	m_gameplayManager->shutDown();
	Audio::Shutdown();
	m_fileManager->shutDown();
	m_debug->shutDown();
	m_inputManager->shutDown();
	m_input->shutDown();
	m_frontEndManager->shutDown();
	m_renderManager->shutDown();
	m_window->shutDown();
	m_started = false;
}



