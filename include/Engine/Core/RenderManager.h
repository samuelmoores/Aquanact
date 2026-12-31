#pragma once
#include <cstddef>
#include <chrono>
#include <fstream>
#include <memory>
#include <string>
#include "Engine/Core/FrameAllocator.h"
#include "Engine/Core/Camera.h"
#include "Engine/Core/EngineCamera.h"
#include "Engine/Core/PathedCamera.h"
#include "Engine/Core/CameraManager.h"
#include "Engine/Core/RenderCommand.h"
#include "Engine/Core/GraphicsDevice.h"
#include "Engine/Core/LightingManager.h"
#include "Engine/Core/ProjectStateData.h"

class Window;
class Entity;
class Scene;
class SceneManager;
class FrontEndManager;
class FileManager;
class ProjectManager;
class Debug;
class Input;
class EngineState;
class ShaderProgram;

class RenderManager {
public:
	enum class CameraMode
	{
		ThirdPerson,
	};

	RenderManager() = default;
	~RenderManager();
	void startUp(Window& window);
	void shutDown();
	// Const and non-const accessors let callers read the camera from const code
	// while still allowing mutable access where the renderer owns the state.
	EngineCamera& GetEngineCamera();
	const EngineCamera& GetEngineCamera() const;
	PathedCamera& GetPathedCamera();
	const PathedCamera& GetPathedCamera() const;
	void SetEditorMode();
	void FocusEditorCamera(const glm::vec3& position, const glm::vec3& facing);
	void SetGameMode();
	void SetCutscenePreviewCamera(bool enabled);
	bool CutscenePreviewCamera() const { return m_cutscenePreviewCamera; }
	void SetCameraMode(CameraMode mode);
	CameraMode CameraModeValue() const { return m_cameraMode; }
	void SetActiveCamera(Camera& camera);
	Camera& ActiveCamera();
	const Camera& ActiveCamera() const;
	LightingManager& Lights();
	const LightingManager& Lights() const;
	void ApplyProjectState(const ProjectStateData::RenderStateData& renderState, bool restoreEditorCamera = true);
	void ResetForNewProject();
	void Submit(const RenderCommand& command);
	void Flush(const Camera& camera, unsigned int selectedEntityId = 0, int selectedSubmeshIndex = -1);
	void Loop(FrontEndManager& frontEndManager, FileManager& fileManager, SceneManager& SceneManager, ProjectManager& projectManager, Debug& debug, Input& input, Window& window, EngineState& engineState);
	// Used for startup frames that must be presented before normal scene work.
	void BeginFrame();
	void PresentFrame(Window& window);
	void UpdateCameraPhase(const Input& input, const EngineState& engineState);
	void ToggleCameraPoint(std::size_t pointIndex);
	// Clear non-owning entity references before a scene destroys its entities.
	void ClearPathedCameraTarget();

	std::size_t LastFrameCommandCount() const;
	std::size_t LastFrameSkippedObjects() const;
	std::size_t LastFrameFrustumCulledObjects() const;
	std::size_t LastFrameDrawCallsSaved() const;
	double LastFrameBuildMs() const;
	double LastFrameFlushMs() const;
	double LastFrameDebugOverlayMs() const;
	double LastFrameEditorGuiMs() const;
	double LastFrameUiCreatorMs() const;
	double LastFrameRuntimeGuiMs() const;
	std::size_t FrameAllocatorCapacityBytes() const;
	std::size_t FrameAllocatorUsedBytes() const;
	std::size_t FrameAllocatorPeakBytes() const;
	const GraphicsDevice::FrameStats& LastFrameGraphicsStats() const { return m_device->Stats(); }
	bool SetSplashTexture(const std::string& path);
	void StartRenderCapture();
	void StopRenderCapture();
	bool IsRenderCaptureActive() const { return m_renderCapture.is_open(); }
	const std::string& RenderCapturePath() const { return m_capturePath; }
	const std::string& RenderCaptureError() const { return m_captureError; }
	void RecordRenderCaptureFrame(double frameMs, double beforePacingMs, double frameCapFps);

private:
	void ResetFrameState();
	void BuildRenderCommands(FrontEndManager& frontEndManager, SceneManager& SceneManager, EngineState& engineState);
	void DrawEditorFrame(FrontEndManager& frontEndManager, FileManager& fileManager, SceneManager& SceneManager, ProjectManager& projectManager, Debug& debug);
	void DrawRuntimeFrame(FrontEndManager& frontEndManager, Debug& debug, Input& input);
	void DrawFrame(FrontEndManager& frontEndManager, FileManager& fileManager, SceneManager& SceneManager, ProjectManager& projectManager, Debug& debug, Input& input, EngineState& engineState);
	bool ShouldPreviewMainMenu(const FrontEndManager& frontEndManager, EngineState& engineState) const;
	void ApplyCameraMode(const EngineState& engineState);

	std::unique_ptr<EngineCamera> m_engineCamera;
	std::unique_ptr<PathedCamera> m_gameCamera;
	Entity* m_cameraTarget = nullptr;
	glm::vec3 m_cameraLastTargetPosition{0.0f};
	float m_cameraPlayerProgress = 0.0f;
	bool m_hasCameraTargetPosition = false;
	bool m_engineCameraPathInitialized = false;
	const Scene* m_gameGUICreatorCameraScene = nullptr;
	bool m_cameraOverrideActive = false;
	bool m_cameraToggleAtIsland = false;
	std::size_t m_cameraIslandPoint = static_cast<std::size_t>(-1);
	glm::vec3 m_cameraIslandPosition{0.0f};
	glm::vec3 m_cameraPreviousPosition{0.0f};
	std::vector<bool> m_cameraIslandTriggerInside;
	std::vector<ParticleRenderCommand> m_particleCommands;
	std::string m_activeSplashTexturePath;
	CameraManager m_cameraManager;
	CameraMode m_cameraMode = CameraMode::ThirdPerson;
	bool m_cutscenePreviewCamera = false;
	std::unique_ptr<GraphicsDevice> m_device;
	FrameAllocator m_frameAllocator;
	RenderCommand* m_commands = nullptr;
	std::unique_ptr<LightingManager> m_lightingManager = nullptr;

	//debug
	std::size_t m_commandCapacity = 0;
	std::size_t m_commandCount = 0;
	std::size_t m_lastFrameCommandCount = 0;
	std::size_t m_lastFrameSkippedObjects = 0;
	std::size_t m_lastFrameFrustumCulledObjects = 0;
	std::size_t m_lastFrameDrawCallsSaved = 0;
	std::chrono::duration<double, std::milli> m_lastFrameBuildTime{ 0.0 };
	std::chrono::duration<double, std::milli> m_lastFrameFlushTime{ 0.0 };
	std::chrono::duration<double, std::milli> m_lastFrameDebugOverlayTime{ 0.0 };
	std::chrono::duration<double, std::milli> m_lastFrameEditorGuiTime{ 0.0 };
	std::chrono::duration<double, std::milli> m_lastFrameUiCreatorTime{ 0.0 };
	std::chrono::duration<double, std::milli> m_lastFrameRuntimeGuiTime{ 0.0 };

	std::ofstream m_renderCapture;
	std::string m_capturePath;
	std::string m_captureError;
	std::uint64_t m_captureFrameNumber = 0;
	std::uint64_t m_captureFirstFrame = 0;
	std::chrono::steady_clock::time_point m_captureStart;
	struct CaptureFrame {
		std::string scene;
		glm::vec3 cameraPosition{0.0f};
		glm::vec3 cameraFacing{0.0f};
		GraphicsDevice::FrameStats graphics;
		int width = 0;
		int height = 0;
		double elapsedMs = 0.0;
		double frontendMs = 0.0;
		double presentMs = 0.0;
	};
	CaptureFrame m_captureFrame;
	bool m_captureFramePending = false;
};




