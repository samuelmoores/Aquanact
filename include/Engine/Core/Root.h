#pragma once

#include <memory>
#include <string>

class Window;
class RenderManager;
class FrontEndManager;
class Debug;
class FileManager;
class FileSystem;
class EventManager;
class SceneManager;
class ProjectManager;
class GameplayManager;
class Input;
class InputManager;
class FrameProfiler;
class SpawnManager;

enum class EngineMode {
	Editor,
	Game
};

class EngineState {
public:
	void SetMode(EngineMode mode) { m_mode = mode; }
	EngineMode Mode() const { return m_mode; }
	bool IsEditorMode() const { return m_mode == EngineMode::Editor; }
	bool IsGameMode() const { return m_mode == EngineMode::Game; }

private:
	EngineMode m_mode = EngineMode::Editor;
};

class Root
{
public:
	Root();
	~Root();

	void startUp(int argc, char** argv);
	void run();
	void shutDown();

	static Root& Current();
	static bool HasCurrent();

	Window& WindowRef();
	RenderManager& Render();
	void SetCutscenePreviewCamera(bool enabled);
	FrontEndManager& FrontEnd();
	Debug& Debugger();
	EventManager& Events();
	FileManager& Files();
	FileSystem& FileSystemRef();
	SceneManager& Scenes();
	ProjectManager& Projects();
	GameplayManager& Gameplay();
	Input& InputRef();
	InputManager& InputActions();
	FrameProfiler& Profiler();
	SpawnManager& Spawns();
	EngineState& State();
	bool& GameModeDebugFlag();
	bool& EditorLaunchedGameSession();
	void SetEditorSessionStartLocation(std::string activeScene, std::string startupScene);
	const std::string& EditorSessionStartScene() const;
	const std::string& EditorSessionStartupScene() const;

private:
	void InitializeOwnedSystems();
	void RunFrame();

	std::unique_ptr<Window> m_window;
	std::unique_ptr<RenderManager> m_renderManager;
	std::unique_ptr<FrontEndManager> m_frontEndManager;
	std::unique_ptr<Debug> m_debug;
	std::unique_ptr<EventManager> m_eventManager;
	std::unique_ptr<FileSystem> m_fileSystem;
	std::unique_ptr<FileManager> m_fileManager;
	std::unique_ptr<SceneManager> m_sceneManager;
	std::unique_ptr<ProjectManager> m_projectManager;
	std::unique_ptr<GameplayManager> m_gameplayManager;
	std::unique_ptr<Input> m_input;
	std::unique_ptr<InputManager> m_inputManager;
	std::unique_ptr<FrameProfiler> m_profiler;
	std::unique_ptr<SpawnManager> m_spawnManager;
	bool m_frameCapEnabled = true;
	double m_targetFrameRate = 60.0;
	EngineState m_engineState;
	bool m_gameModeDebug = true;
	bool m_editorLaunchedGameSession = false;
	std::string m_editorSessionStartScene;
	std::string m_editorSessionStartupScene;
	bool m_previousDebugWindowsToggle = false;
	bool m_started = false;
	bool m_firstFrame = true;
	int m_bootDiagnosticFramesRemaining = 5;

	static Root* s_current;
};


