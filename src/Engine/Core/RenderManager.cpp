#include "Engine/Core/RenderManager.h"
#include "Engine/Core/FrontEndManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/FileSystem.h"
#include "Engine/Core/GameplayManager.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/EngineCamera.h"
#include "Engine/Core/PathedCamera.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/Window.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/Pickup.h"
#include "Engine/Core/EntityStateMachine.h"
#include "Engine/Core/Input.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/ParticleSystem.h"
#include "Engine/Core/ProjectStateData.h"
#include "Engine/Core/FrameProfiler.h"
#include "Engine/Core/Frustum.h"
#include "Engine/Core/InteractionCapabilities.h"

#include <chrono>
#include <iomanip>
#include <iostream>
#include <algorithm>
#include <cmath>
#include <limits>
#include <locale>
#include <filesystem>
#include <glm/gtc/matrix_transform.hpp>

namespace
{
	bool CameraPathsEqual(const CameraPathData& left, const CameraPathData& right)
	{
		if (left.points.size() != right.points.size()) return false;
		for (std::size_t i = 0; i < left.points.size(); ++i)
		{
			const glm::vec3 delta = left.points[i].position - right.points[i].position;
			if (glm::dot(delta, delta) > 1e-8f) return false;
			if (left.points[i].name != right.points[i].name ||
				left.points[i].lookAtPlayer != right.points[i].lookAtPlayer ||
				left.points[i].island != right.points[i].island ||
				std::abs(left.points[i].triggerRadius - right.points[i].triggerRadius) > 1e-5f)
				return false;
			const glm::vec3 facingDelta = left.points[i].facing - right.points[i].facing;
			if (glm::dot(facingDelta, facingDelta) > 1e-8f) return false;
			const glm::vec3 triggerDelta = left.points[i].triggerPosition - right.points[i].triggerPosition;
			if (glm::dot(triggerDelta, triggerDelta) > 1e-8f) return false;
		}
		return true;
	}

	void TransformAabb(const glm::vec3& localMin, const glm::vec3& localMax,
		const glm::mat4& model, glm::vec3& worldMin, glm::vec3& worldMax)
	{
		const glm::vec3 localCenter = (localMin + localMax) * 0.5f;
		const glm::vec3 localExtent = (localMax - localMin) * 0.5f;
		const glm::vec3 worldCenter = glm::vec3(model * glm::vec4(localCenter, 1.0f));
		const glm::vec3 worldExtent =
			glm::abs(glm::vec3(model[0])) * localExtent.x +
			glm::abs(glm::vec3(model[1])) * localExtent.y +
			glm::abs(glm::vec3(model[2])) * localExtent.z;
		worldMin = worldCenter - worldExtent;
		worldMax = worldCenter + worldExtent;
	}
}
#include <filesystem>
#include <memory>
#include <vector>

namespace
{
}

void RenderManager::startUp(Window& window)
{
	m_frameAllocator.ResetCapacity(1024 * 1024);
	m_commands = nullptr;

	//Debug
	m_commandCapacity = 0;
	m_commandCount = 0;
	m_lastFrameCommandCount = 0;
	m_lastFrameSkippedObjects = 0;
	m_lastFrameFrustumCulledObjects = 0;
	m_lastFrameDrawCallsSaved = 0;
	m_lastFrameBuildTime = std::chrono::duration<double, std::milli>{ 0.0 };
	m_lastFrameFlushTime = std::chrono::duration<double, std::milli>{ 0.0 };
	m_lastFrameDebugOverlayTime = std::chrono::duration<double, std::milli>{ 0.0 };
	m_lastFrameEditorGuiTime = std::chrono::duration<double, std::milli>{ 0.0 };
	m_lastFrameUiCreatorTime = std::chrono::duration<double, std::milli>{ 0.0 };
	m_lastFrameRuntimeGuiTime = std::chrono::duration<double, std::milli>{ 0.0 };

	//Cameras
	if (!m_gameCamera)
	{
		m_gameCamera = std::make_unique<PathedCamera>();
		m_gameCamera->startUp();
	}

	if (!m_engineCamera)
	{
		m_engineCamera = std::make_unique<EngineCamera>();
	}
	m_engineCamera->startUp();
	m_cameraManager.startUp(*m_engineCamera, *m_gameCamera);
	if (Root::Current().State().IsGameMode())
	{
		m_cameraManager.SetGameMode(*m_gameCamera);
	}

	//Graphics Device
	// Keep backend selection at this seam so the scene/editor systems depend only
	// on GraphicsDevice. OpenGL is the initial implementation on every platform.
	m_device = CreateGraphicsDevice(GraphicsBackend::AQUANACT_GRAPHICS_BACKEND);
	m_device->startUp(window);
	m_activeSplashTexturePath = std::filesystem::path("spritesheets/rain splash.png").generic_string();

	//Lighting
	if (!m_lightingManager)
	{
		m_lightingManager = std::make_unique<LightingManager>();
	}
	m_lightingManager->startUp();
}

bool RenderManager::SetSplashTexture(const std::string& path)
{
	if (!m_device->SetSplashTexture(path))
		return false;
	m_activeSplashTexturePath = std::filesystem::path(path).lexically_normal().generic_string();
	return true;
}

EngineCamera& RenderManager::GetEngineCamera()
{
	return *m_engineCamera;
}

const EngineCamera& RenderManager::GetEngineCamera() const
{
	return *m_engineCamera;
}

PathedCamera& RenderManager::GetPathedCamera()
{
	if (Root::HasCurrent())
	{
		if (Scene* scene = Root::Current().Scenes().ActiveLevel())
		{
			scene->EnsureCameraSystemStarted();
			return scene->CameraSystem();
		}
	}
	return *m_gameCamera;
}

const PathedCamera& RenderManager::GetPathedCamera() const
{
	if (Root::HasCurrent())
	{
		if (const Scene* scene = Root::Current().Scenes().ActiveLevel())
		{
			return scene->CameraSystem();
		}
	}
	return *m_gameCamera;
}

LightingManager& RenderManager::Lights()
{
	if (Root::HasCurrent())
	{
		if (Scene* scene = Root::Current().Scenes().ActiveLevel())
		{
			return scene->Lights();
		}
	}
	return *m_lightingManager;
}

const LightingManager& RenderManager::Lights() const
{
	if (Root::HasCurrent())
	{
		if (const Scene* scene = Root::Current().Scenes().ActiveLevel())
		{
			return scene->Lights();
		}
	}
	return *m_lightingManager;
}

void RenderManager::SetEditorMode()
{
	m_cameraManager.SetEditorMode(*m_engineCamera);
}

void RenderManager::FocusEditorCamera(const glm::vec3& position, const glm::vec3& facing)
{
	m_engineCamera->SetPose(position, facing);
	m_engineCameraPathInitialized = true;
	m_cutscenePreviewCamera = false;
	SetEditorMode();
}

void RenderManager::SetGameMode()
{
	m_cameraManager.SetGameMode(GetPathedCamera());
}

void RenderManager::SetCutscenePreviewCamera(bool enabled)
{
	m_cutscenePreviewCamera = enabled;
}

void RenderManager::SetCameraMode(CameraMode mode)
{
	m_cameraMode = mode;
}

void RenderManager::SetActiveCamera(Camera& camera)
{
	m_cameraManager.SetActiveCamera(camera);
}

void RenderManager::ClearPathedCameraTarget()
{
	m_cameraTarget = nullptr;
	m_cameraLastTargetPosition = glm::vec3(0.0f);
	m_cameraPlayerProgress = 0.0f;
	m_hasCameraTargetPosition = false;
	GetPathedCamera().SetTarget(nullptr);
}

RenderManager::~RenderManager()
{
	shutDown();
}

void RenderManager::shutDown()
{
	StopRenderCapture();
	//-----Reverse order from startUp------

	//Lighting
	if (m_lightingManager)
	{
		m_lightingManager->shutDown();
		m_lightingManager.reset();
	}

	if (m_gameCamera)
	{
	}

	//Graphics
	if (m_device)
		m_device->shutDown();
	m_activeSplashTexturePath.clear();

	//Camera
	if (m_engineCamera)
	{
		m_engineCamera->shutDown();
		m_engineCamera.reset();
	}
	if (m_gameCamera)
	{
		m_gameCamera->shutDown();
		m_gameCamera.reset();
	}
	m_cameraManager.shutDown();
	m_commands = nullptr;
	m_commandCapacity = 0;
	m_commandCount = 0;
	m_frameAllocator.Reset();
	m_particleCommands.clear();
}

void RenderManager::ApplyProjectState(const ProjectStateData::RenderStateData& renderState, bool restoreEditorCamera)
{
	PathedCamera& gameCamera = GetPathedCamera();
	if (restoreEditorCamera)
	{
		m_engineCamera->SetMoveSpeed(renderState.engineCameraMoveSpeed);
		m_engineCamera->SetLookSensitivity(renderState.engineCameraLookSensitivity);
	}
	gameCamera.SetPose(renderState.gameCameraPosition, renderState.gameCameraFacing);
	gameCamera.SetPath(renderState.cameraPath);
	gameCamera.ClearOverridePosition();
	m_cameraOverrideActive = false;
	m_cameraToggleAtIsland = false;
	m_cameraIslandPoint = static_cast<std::size_t>(-1);
	m_cameraIslandTriggerInside.assign(renderState.cameraPath.points.size(), false);
	m_engineCameraPathInitialized = !restoreEditorCamera;
	gameCamera.SetFollowSharpness(renderState.pathedCameraFollowSharpness);
	// Curve sampling is intentionally fixed for predictable camera behavior.
	gameCamera.SetPathSamplesPerSegment(16);
	for (const auto& sceneCamera : renderState.sceneCameras)
	{
		if (Scene* scene = Root::Current().Scenes().FindLevel(sceneCamera.sceneName))
		{
			scene->EnsureCameraSystemStarted();
			scene->CameraSystem().SetPose(sceneCamera.position, sceneCamera.facing);
			scene->CameraSystem().SetPath(sceneCamera.path);
			scene->CameraSystem().SetFollowSharpness(sceneCamera.followSharpness);
			scene->CameraSystem().SetPathSamplesPerSegment(sceneCamera.samplesPerSegment);
		}
	}
	if (const Scene* activeScene = Root::Current().Scenes().ActiveLevel())
	{
		gameCamera.SetPose(activeScene->CameraSystem().GetPosition(), activeScene->CameraSystem().GetFacing());
		gameCamera.SetPath(activeScene->CameraSystem().Path());
		gameCamera.SetFollowSharpness(activeScene->CameraSystem().FollowSharpness());
		gameCamera.SetPathSamplesPerSegment(activeScene->CameraSystem().PathSamplesPerSegment());
		Root::Current().FrontEnd().EditorGUI().CameraPath().Data() = activeScene->CameraSystem().Path();
	}
	Root::Current().FrontEnd().EditorGUI().CameraPath().Data() = renderState.cameraPath;
	Root::Current().FrontEnd().EditorGUI().SetShowCameraPath(renderState.showCameraPath);
	if (restoreEditorCamera && !renderState.cameraPath.points.empty())
	{
		glm::vec3 facing = m_engineCamera->GetFacing();
		if (const Scene* scene = Root::Current().Scenes().ActiveLevel())
		{
			for (const auto& object : scene->Objects())
			{
				if (object && object->GetCapability<IPlayerControlled>())
				{
					const glm::vec3 towardPlayer = object->WorldCenterPosition() - renderState.cameraPath.points.front().position;
					if (glm::dot(towardPlayer, towardPlayer) > 1e-8f)
						facing = glm::normalize(towardPlayer);
					break;
				}
			}
		}
		m_engineCamera->SetPose(renderState.cameraPath.points.front().position, facing);
	}
}

void RenderManager::ApplyCameraMode(const EngineState& engineState)
{
	const bool gameGUICreatorPreview = engineState.IsEditorMode()
		&& Root::Current().FrontEnd().FrontEndModeValue() == FrontEndMode::GameGUICreator
		&& !m_cutscenePreviewCamera;
	if (engineState.IsGameMode() ||
		(engineState.IsEditorMode() && (Root::Current().FrontEnd().FrontEndModeValue() == FrontEndMode::GameGUICreator || m_cutscenePreviewCamera)))
	{
		// The editor owns the authored path. Synchronize it when entering the
		// pathed-camera mode so point edits made after project load are used by
		// gameplay without resetting the camera every frame.
		const CameraPathData& authoredPath = Root::Current().FrontEnd().EditorGUI().CameraPath().Data();
		PathedCamera& gameCamera = GetPathedCamera();
		if (!CameraPathsEqual(authoredPath, gameCamera.Path()))
			gameCamera.SetPath(authoredPath);
		if (gameGUICreatorPreview)
		{
			const Scene* activeScene = Root::Current().Scenes().ActiveLevel();
			if (activeScene != m_gameGUICreatorCameraScene)
			{
				if (activeScene)
				{
					const CameraPathData& previewPath = gameCamera.Path();
					if (!previewPath.points.empty())
					{
						const CameraPathPoint& firstPoint = previewPath.points.front();
						glm::vec3 facing = firstPoint.facing;
						for (const auto& entity : activeScene->Objects())
						{
							if (!entity || !entity->GetCapability<IPlayerControlled>())
								continue;
							const glm::vec3 towardPlayer = entity->WorldCenterPosition() - firstPoint.position;
							if (glm::dot(towardPlayer, towardPlayer) > 1e-8f)
								facing = glm::normalize(towardPlayer);
							break;
						}
						gameCamera.SetPose(firstPoint.position, facing);
					}
					else
				{
						const PathedCamera& sceneCamera = activeScene->CameraSystem();
						gameCamera.SetPose(sceneCamera.GetPosition(), sceneCamera.GetFacing());
					}
				}
				m_gameGUICreatorCameraScene = activeScene;
			}
		}
		m_cameraManager.SetGameMode(gameCamera);
	}
	else
	{
		m_gameGUICreatorCameraScene = nullptr;
		m_cameraManager.SetEditorMode(*m_engineCamera);
		if (const Scene* scene = Root::Current().Scenes().ActiveLevel())
		{
			for (const auto& entity : scene->Objects())
			{
				if (!entity) continue;
				for (Component* component : entity->Components())
				{
					if (component)
						if (Camera* previewCamera = component->EditorPreviewCamera())
						{
							m_cameraManager.SetActiveCamera(*previewCamera);
							return;
						}
				}
			}
		}
	}
}

void RenderManager::BeginFrame()
{
	m_device->ConfigureDefaultState();
	m_device->Clear(0.0f, 0.0f, 0.0f, 0.0f);
	m_device->BeginFrame();
}

void RenderManager::PresentFrame(Window& window)
{
	(void)window;
	m_device->EndFrame();
}

void RenderManager::UpdateCameraPhase(const Input& input, const EngineState& engineState)
{
	PathedCamera& gameCamera = GetPathedCamera();
	// Select the active camera before updating gameplay or editor camera state.
	ApplyCameraMode(engineState);
	const bool isPlaying = engineState.IsGameMode() &&
		Root::Current().Gameplay().State() == GameplayManager::GameState::Playing;
	if (isPlaying)
	{
		// The camera follows the first active-level entity with player control.
		Entity* target = nullptr;
		if (const Scene* scene = Root::Current().Scenes().ActiveLevel())
		{
			for (const auto& object : scene->Objects())
			{
				if (object && object->GetCapability<IPlayerControlled>())
				{
					target = object.get();
					break;
				}
			}
		}
		m_cameraTarget = target;
		gameCamera.SetTarget(target);
		if (target)
		{
			const glm::vec3 position = target->WorldCenterPosition();
			const CameraPathData& path = gameCamera.Path();

			// Island triggers are edge-triggered: remaining inside a trigger does
			// not repeatedly toggle the camera every frame.
			if (m_cameraIslandTriggerInside.size() != path.points.size())
			{
				m_cameraIslandTriggerInside.assign(path.points.size(), false);
			}
			for (std::size_t index = 0; index < path.points.size(); ++index)
			{
				const CameraPathPoint& point = path.points[index];
				if (!point.island) continue;
				const glm::vec3 delta = position - point.triggerPosition;
				const bool inside = glm::dot(delta, delta) <= point.triggerRadius * point.triggerRadius;
				if (inside && !m_cameraIslandTriggerInside[index])
				{
					ToggleCameraPoint(index);
				}
				m_cameraIslandTriggerInside[index] = inside;
			}

			// Normal path-following is suspended while an island destination is
			// active; otherwise update progress from the player's path position.
			if (!m_cameraOverrideActive)
			{
				m_cameraPlayerProgress = gameCamera.ClosestPathDistance(position);
				// Do not let ordinary path-following cross into an island. The
				// camera stops at the point immediately before the island and only
				// reaches the island through its trigger-volume transition.
				for (std::size_t index = 1; index < path.points.size(); ++index)
				{
					const float islandProgress = static_cast<float>(index) /
						static_cast<float>(path.points.size() - 1);
					if (path.points[index].island && m_cameraPlayerProgress < islandProgress)
					{
						const float stopProgress = static_cast<float>(index - 1) /
							static_cast<float>(path.points.size() - 1);
						m_cameraPlayerProgress = std::min(m_cameraPlayerProgress, stopProgress);
						break;
					}
				}
				gameCamera.SetPlayerProgress(m_cameraPlayerProgress);
			}
		}
		// Reapply the override every frame so ordinary path updates cannot pull
		// the camera away from an island destination.
		if (m_cameraOverrideActive)
		{
			gameCamera.SetOverridePosition(m_cameraIslandPosition);
		}
		gameCamera.Update(input.Frame().deltaTime);
		if (const Scene* scene = Root::Current().Scenes().ActiveLevel())
		{
			for (const auto& entity : scene->Objects())
			{
				if (!entity) continue;
				for (Component* component : entity->Components())
				{
					if (component)
						if (Camera* overrideCamera = component->RuntimeCameraOverride())
						{
							m_cameraManager.SetActiveCamera(*overrideCamera);
							return;
						}
				}
			}
		}
	}
	if (engineState.IsEditorMode())
	{
		// Initialize the editor camera at the first authored point once per mode
		// entry, aiming at the player when the active level has one.
		if (!m_engineCameraPathInitialized)
		{
			const CameraPathData& path = gameCamera.Path();
			if (!path.points.empty())
			{
				glm::vec3 facing = m_engineCamera->GetFacing();
				if (const Scene* scene = Root::Current().Scenes().ActiveLevel())
				{
					for (const auto& object : scene->Objects())
					{
						if (object && object->GetCapability<IPlayerControlled>())
						{
							const glm::vec3 direction = object->WorldCenterPosition() - path.points.front().position;
							if (glm::dot(direction, direction) > 1e-8f)
							{
								facing = glm::normalize(direction);
							}
							break;
						}
					}
				}
				m_engineCamera->SetPose(path.points.front().position, facing);
				m_engineCameraPathInitialized = true;
			}
		}
		FrontEndManager& frontEnd = Root::Current().FrontEnd();
		if (frontEnd.FrontEndModeValue() == FrontEndMode::EngineEditor &&
			frontEnd.EditorGUI().UpdateEngineCameraFollow(Root::Current().Scenes().ActiveLevel(), *m_engineCamera))
		{
			m_cameraManager.SetActiveCamera(*m_engineCamera);
			return;
		}
		m_cameraManager.Update(input);
	}
}

void RenderManager::ResetForNewProject()
{
	if (!m_engineCamera || !m_gameCamera)
	{
		return;
	}
	PathedCamera& gameCamera = GetPathedCamera();

	const glm::vec3 defaultEditorPosition(200.0f, 300.0f, 450.0f);
	m_engineCamera->SetMoveSpeed(300.0f);
	m_engineCamera->SetLookSensitivity(0.08f);
	m_engineCamera->SetPose(defaultEditorPosition, glm::normalize(-defaultEditorPosition));

	gameCamera.SetPose(glm::vec3(0.0f, 0.0f, -10.0f), glm::vec3(0.0f, 0.0f, 1.0f));
	gameCamera.SetPath(CameraPathData{});
	gameCamera.ClearOverridePosition();
	gameCamera.SetPlayerProgress(0.0f);
	gameCamera.SetFollowSharpness(8.0f);
	gameCamera.SetPathSamplesPerSegment(16);

	m_cameraTarget = nullptr;
	m_cameraLastTargetPosition = glm::vec3(0.0f);
	m_cameraPlayerProgress = 0.0f;
	m_hasCameraTargetPosition = false;
	m_engineCameraPathInitialized = false;
	m_cameraOverrideActive = false;
	m_cameraToggleAtIsland = false;
	m_cameraIslandPoint = static_cast<std::size_t>(-1);
	m_cameraIslandPosition = glm::vec3(0.0f);
	m_cameraPreviousPosition = glm::vec3(0.0f);
	m_cameraIslandTriggerInside.clear();
	m_cameraMode = CameraMode::ThirdPerson;
	Lights().ResetToDefaults();
	SetEditorMode();
}

void RenderManager::ToggleCameraPoint(std::size_t pointIndex)
{
	PathedCamera& gameCamera = GetPathedCamera();
	const CameraPathData& path = gameCamera.Path();
	if (pointIndex >= path.points.size() || !path.points[pointIndex].island)
	{
		return;
	}

	const glm::vec3 previousCameraFacing = gameCamera.GetFacing();
	const glm::vec3 islandPosition = path.points[pointIndex].position;
	if (m_cameraTarget)
	{
		if (IPlayerControlled* player = m_cameraTarget->GetCapability<IPlayerControlled>())
		{
			player->PreserveCameraDirection(previousCameraFacing);
		}
	}
	if (m_cameraToggleAtIsland && m_cameraIslandPoint == pointIndex)
	{
		// Each trigger is a fixed two-point toggle: its own island point on
		// entry, then the authored point immediately before it on exit.
		const std::size_t returnIndex = pointIndex > 0 ? pointIndex - 1 : pointIndex;
		m_cameraIslandPosition = path.points[returnIndex].position;
		m_cameraIslandPoint = returnIndex;
		m_cameraPlayerProgress = path.points.size() > 1
			? static_cast<float>(returnIndex) / static_cast<float>(path.points.size() - 1)
			: 0.0f;
		// The previous point may itself be another island. Keep that island
		// active so its trigger can switch to its own preceding point directly.
		m_cameraToggleAtIsland = path.points[returnIndex].island;
		m_cameraOverrideActive = m_cameraToggleAtIsland;
		if (!m_cameraOverrideActive)
		{
			gameCamera.ClearOverridePosition();
		}
	}
	else
	{
		// Preserve the position from before entering the island chain. When
		// moving directly between islands, the current camera position is
		// another island and must not replace the non-island return position.
		if (!m_cameraOverrideActive)
		{
			m_cameraPreviousPosition = gameCamera.GetPosition();
		}
		m_cameraIslandPosition = islandPosition;
		m_cameraIslandPoint = pointIndex;
		m_cameraToggleAtIsland = true;
		m_cameraOverrideActive = true;
	}
	if (m_cameraOverrideActive)
	{
		gameCamera.SetOverridePosition(m_cameraIslandPosition);
	}
	else
	{
		gameCamera.ClearOverridePosition();
	}
	glm::vec3 facing = gameCamera.GetFacing();
	if (m_cameraTarget)
	{
		const glm::vec3 direction = m_cameraTarget->WorldCenterPosition() - m_cameraIslandPosition;
		if (glm::dot(direction, direction) > 1e-8f)
		{
			facing = glm::normalize(direction);
		}
	}
	// Island transitions are teleports, not path travel. The camera begins at
	// the selected position and the normal target-facing behavior takes over.
	gameCamera.SetPose(m_cameraIslandPosition, facing);
}

void RenderManager::ResetFrameState()
{
	m_lastFrameCommandCount = 0;
	m_lastFrameSkippedObjects = 0;
	m_lastFrameFrustumCulledObjects = 0;
	m_lastFrameDrawCallsSaved = 0;
	// Particle commands borrow simulation-owned vectors, so they must never
	// survive the frame in which they were submitted.
	m_particleCommands.clear();
	m_frameAllocator.Reset();
	m_commands = nullptr;
	if (m_commandCapacity > 0)
	{
		m_commands = static_cast<RenderCommand*>(m_frameAllocator.Allocate(sizeof(RenderCommand) * m_commandCapacity, alignof(RenderCommand)));
	}
	if (!m_commands && m_commandCapacity != 0)
	{
		m_commandCapacity = 0;
	}
}

bool RenderManager::ShouldPreviewMainMenu(const FrontEndManager& frontEndManager, EngineState& engineState) const
{
	return engineState.IsEditorMode() &&
		frontEndManager.FrontEndModeValue() == FrontEndMode::GameGUICreator &&
		frontEndManager.Creator().IsMainMenuSelected();
}

void RenderManager::BuildRenderCommands(FrontEndManager& frontEndManager, SceneManager& SceneManager, EngineState& engineState)
{
	(void)frontEndManager;
	(void)engineState;
	if (ShouldPreviewMainMenu(frontEndManager, engineState))
	{
		return;
	}

	const Scene* activeLevel = SceneManager.ActiveLevel();
	static const std::vector<std::unique_ptr<Entity>> emptyObjects;
	const auto& objects = activeLevel ? activeLevel->Objects() : emptyObjects;
	if (activeLevel)
	{
		const WeatherSystem& weather = activeLevel->Weather();
		const std::string splashTexturePath =
			(std::filesystem::path("spritesheets") / weather.Settings().splashTexturePath)
			.lexically_normal().generic_string();
		if (splashTexturePath != m_activeSplashTexturePath)
			SetSplashTexture(splashTexturePath);
		glm::vec3 worldBoundsMin(0.0f);
		glm::vec3 worldBoundsMax(0.0f);
		if (!weather.Particles().empty() && weather.WorldBounds(worldBoundsMin, worldBoundsMax))
		{
			m_particleCommands.push_back(ParticleRenderCommand{
				&weather.Particles(), glm::mat4(1.0f), worldBoundsMin, worldBoundsMax, true,
				ParticleBlendMode::Alpha, weather.VisualShape() });
		}
		if (!weather.SplashParticles().empty() && weather.WorldBounds(worldBoundsMin, worldBoundsMax))
		{
			m_particleCommands.push_back(ParticleRenderCommand{
				&weather.SplashParticles(), glm::mat4(1.0f), worldBoundsMin, worldBoundsMax, true,
				ParticleBlendMode::Alpha, ParticleVisualShape::SplashSpriteSheet,
				weather.Settings().splashBrightness, weather.Settings().splashOpacity });
		}
	}
	for (const auto& object : objects)
	{
		if (!object)
		{
			continue;
		}

		ParticleSystem* particles = object->GetComponent<ParticleSystem>();
		Mesh* mesh = object->GetMesh();
		ShaderProgram* shader = object->GetShader();
		const bool hasMesh = mesh && shader;
		const bool hasParticles = particles && !particles->Particles().empty();
		glm::mat4 modelMatrix(1.0f);
		const bool localParticles = hasParticles &&
			particles->SimulationSpace() == ParticleSimulationSpace::Local;
		if (hasMesh || localParticles)
			modelMatrix = object->BuildModelMatrix();

		if (!hasMesh)
		{
			if (!particles) ++m_lastFrameSkippedObjects;
		}
		else
		{
			const Skeleton* previewPose = object->EditorPreviewSkeleton();
			const bool skinned = object->skinned();
			const auto& children = object->SubmeshComponentEntities();
			const bool hasMovedSubmeshes = std::any_of(children.begin(), children.end(),
				[](const Entity* child) { return child->HasSubmeshTransform(); });
			if (hasMovedSubmeshes)
			{
				for (int index = 0; index < mesh->NumBuffers(); ++index)
				{
					Submit(RenderCommand{ mesh, shader,
						object->BuildSubmeshModelMatrix(index, modelMatrix), skinned, object->Id(),
						glm::vec3(0.0f), glm::vec3(0.0f), false, index, previewPose });
				}
			}
			else
			{
				glm::vec3 worldBoundsMin(0.0f);
				glm::vec3 worldBoundsMax(0.0f);
				const bool hasWorldBounds = object->WorldAABB(worldBoundsMin, worldBoundsMax);
				Submit(RenderCommand{ mesh, shader, modelMatrix, skinned, object->Id(),
					worldBoundsMin, worldBoundsMax, hasWorldBounds, -1, previewPose });
			}

#ifdef AQUANACT_EDITOR
			if (mesh->HasSkeleton() && engineState.IsEditorMode())
			{
				for (const SkeletalMeshSocket& socket : object->SkeletalSockets())
				{
					if (socket.previewPickupEntityId == 0)
						continue;
					Entity* previewEntity = nullptr;
					if (Scene* scene = Root::Current().Scenes().ActiveLevel())
						for (const std::unique_ptr<Entity>& candidate : scene->Objects())
							if (candidate && candidate->Id() == socket.previewPickupEntityId
								&& candidate->GetComponent<Pickup>())
							{
								previewEntity = candidate.get();
								break;
							}
					if (!previewEntity || !previewEntity->GetMesh() || !previewEntity->GetShader())
						continue;

					glm::mat4 boneTransform(1.0f);
					if (!mesh->BoneTransform(socket.boneName, boneTransform, previewPose))
						continue;
					glm::mat4 socketTransform(1.0f);
					if (socket.worldSpace)
					{
						const glm::mat4 boneWorldTransform = modelMatrix * boneTransform;
						socketTransform = glm::translate(glm::mat4(1.0f),
							glm::vec3(boneWorldTransform[3]) + socket.worldPosition);
						socketTransform = glm::rotate(socketTransform, socket.worldRotation.y, glm::vec3(0.0f, 1.0f, 0.0f));
						socketTransform = glm::rotate(socketTransform, socket.worldRotation.x, glm::vec3(1.0f, 0.0f, 0.0f));
						socketTransform = glm::rotate(socketTransform, socket.worldRotation.z, glm::vec3(0.0f, 0.0f, 1.0f));
						socketTransform = glm::inverse(boneWorldTransform) * socketTransform;
					}
					else
					{
						socketTransform = glm::translate(glm::mat4(1.0f), socket.localPosition);
						socketTransform = glm::rotate(socketTransform, socket.localRotation.y, glm::vec3(0.0f, 1.0f, 0.0f));
						socketTransform = glm::rotate(socketTransform, socket.localRotation.x, glm::vec3(1.0f, 0.0f, 0.0f));
						socketTransform = glm::rotate(socketTransform, socket.localRotation.z, glm::vec3(0.0f, 0.0f, 1.0f));
					}
					const Pickup* pickup = previewEntity->GetComponent<Pickup>();
					if (!pickup)
						continue;
					glm::mat4 pickupTransform = glm::translate(glm::mat4(1.0f), pickup->AttachmentPositionOffset());
					pickupTransform = glm::rotate(pickupTransform, pickup->AttachmentRotationOffset().y, glm::vec3(0.0f, 1.0f, 0.0f));
					pickupTransform = glm::rotate(pickupTransform, pickup->AttachmentRotationOffset().x, glm::vec3(1.0f, 0.0f, 0.0f));
					pickupTransform = glm::rotate(pickupTransform, pickup->AttachmentRotationOffset().z, glm::vec3(0.0f, 0.0f, 1.0f));
					pickupTransform = glm::scale(pickupTransform, previewEntity->Scale());
					Submit(RenderCommand{ previewEntity->GetMesh(), previewEntity->GetShader(),
						modelMatrix * boneTransform * socketTransform * pickupTransform, false, 0,
						glm::vec3(0.0f), glm::vec3(0.0f), false, -1 });
				}
			}
#endif
		}

		if (hasParticles)
		{
			const glm::mat4 particleModelMatrix = localParticles ? modelMatrix : glm::mat4(1.0f);
			glm::vec3 localBoundsMin(0.0f);
			glm::vec3 localBoundsMax(0.0f);
			if (particles->SimulationBounds(localBoundsMin, localBoundsMax))
			{
				glm::vec3 worldBoundsMin(0.0f);
				glm::vec3 worldBoundsMax(0.0f);
				TransformAabb(localBoundsMin, localBoundsMax, particleModelMatrix, worldBoundsMin, worldBoundsMax);
				m_particleCommands.push_back(ParticleRenderCommand{
					&particles->Particles(), particleModelMatrix, worldBoundsMin, worldBoundsMax, true,
					particles->BlendMode(), particles->VisualShape() });
			}
		}

	}
}

void RenderManager::DrawEditorFrame(FrontEndManager& frontEndManager, FileManager& fileManager, SceneManager& SceneManager, ProjectManager& projectManager, Debug& debug)
{
	frontEndManager.BeginFrame();
	const bool projectWasLoadedAtFrameStart = !projectManager.CurrentProjectPath().empty();
	const auto debugStart = std::chrono::high_resolution_clock::now();
	// Before a project is chosen, the startup selector is the editor's only UI.
	// Suppress project/debug overlays that would otherwise appear behind it.
	if (projectWasLoadedAtFrameStart)
	{
		debug.draw(ActiveCamera(), frontEndManager.EditorGUI());
	}
	const auto debugEnd = std::chrono::high_resolution_clock::now();
	m_lastFrameDebugOverlayTime = debugEnd - debugStart;

	const auto editorGuiStart = std::chrono::high_resolution_clock::now();
	frontEndManager.DrawEngineGUI(ActiveCamera(), fileManager, SceneManager, projectManager);
	if (projectWasLoadedAtFrameStart)
	{
		frontEndManager.DrawCreatorGUI(*m_engineCamera);
		if (frontEndManager.FrontEndModeValue() == FrontEndMode::GameGUICreator)
		{
			frontEndManager.DrawRuntimePreviewGUI();
		}
	}
	frontEndManager.DrawExitPrompt();
	if (frontEndManager.FrontEndModeValue() == FrontEndMode::EngineEditor)
		projectManager.ObserveEditorState(SceneManager);
	const auto editorGuiEnd = std::chrono::high_resolution_clock::now();
	m_lastFrameEditorGuiTime = editorGuiEnd - editorGuiStart;

	if (frontEndManager.FrontEndModeValue() == FrontEndMode::GameGUICreator)
	{
		m_lastFrameUiCreatorTime = m_lastFrameEditorGuiTime;
		m_lastFrameRuntimeGuiTime = std::chrono::duration<double, std::milli>{ 0.0 };
	}
	else
	{
		m_lastFrameUiCreatorTime = std::chrono::duration<double, std::milli>{ 0.0 };
		m_lastFrameRuntimeGuiTime = std::chrono::duration<double, std::milli>{ 0.0 };
	}
	frontEndManager.EndFrame();
}

void RenderManager::DrawRuntimeFrame(FrontEndManager& frontEndManager, Debug& debug, Input& input)
{
	frontEndManager.BeginFrame();
	const auto debugStart = std::chrono::high_resolution_clock::now();
	// Keep the text log available while Play replaces the editor interface. The
	// optional editor geometry remains governed by GameModeDebugFlag below.
	debug.DrawRuntimeLogWindow();
	if (Root::Current().GameModeDebugFlag())
	{
		debug.DrawPhysicsBoundingVolumes(ActiveCamera());
		debug.drawGameModeInput(input);
	}
	frontEndManager.DrawRuntimeGUI();
	frontEndManager.DrawExitPrompt();
	const auto debugEnd = std::chrono::high_resolution_clock::now();
	m_lastFrameDebugOverlayTime = debugEnd - debugStart;
	m_lastFrameEditorGuiTime = std::chrono::duration<double, std::milli>{ 0.0 };
	m_lastFrameUiCreatorTime = std::chrono::duration<double, std::milli>{ 0.0 };
	m_lastFrameRuntimeGuiTime = std::chrono::duration<double, std::milli>{ 0.0 };
	frontEndManager.EndFrame();
}

void RenderManager::DrawFrame(FrontEndManager& frontEndManager, FileManager& fileManager, SceneManager& SceneManager, ProjectManager& projectManager, Debug& debug, Input& input, EngineState& engineState)
{
	if (engineState.IsEditorMode())
	{
		DrawEditorFrame(frontEndManager, fileManager, SceneManager, projectManager, debug);
		return;
	}

	DrawRuntimeFrame(frontEndManager, debug, input);
}

Camera& RenderManager::ActiveCamera()
{
	return m_cameraManager.ActiveCamera();
}

const Camera& RenderManager::ActiveCamera() const
{
	return m_cameraManager.ActiveCamera();
}

void RenderManager::Submit(const RenderCommand& command)
{
	if (m_commandCount >= m_commandCapacity)
	{
		// Keep track of how much capacity we had before the growth so we can copy
		// the already-submitted commands into the new buffer.
		const std::size_t previousCapacity = m_commandCapacity;

		// Grow exponentially to avoid resizing on every extra object. If this is the
		// first allocation, start with a small fixed minimum so tiny levels still work.
		const std::size_t requiredCapacity = std::max<std::size_t>(previousCapacity == 0 ? 64 : previousCapacity * 2, m_commandCount + 1);

		// Reserve() may delete the old arena buffer, so copy the live commands before
		// growing it. Reading m_commands after Reserve() would be a use-after-free.
		std::vector<RenderCommand> previousCommands;
		previousCommands.reserve(m_commandCount);
		for (std::size_t i = 0; i < m_commandCount; ++i)
		{
			previousCommands.push_back(m_commands[i]);
		}

		m_frameAllocator.Reserve(requiredCapacity * sizeof(RenderCommand));

		// Allocate the new command buffer from the frame allocator and update the
		// tracked capacity so later Submit calls know how much room is available.
		m_commands = static_cast<RenderCommand*>(m_frameAllocator.AllocateArray<RenderCommand>(requiredCapacity));
		m_commandCapacity = requiredCapacity;

		// Copy all commands that were already submitted this frame into the new buffer.
		// The render loop builds commands incrementally, so growth must preserve prior work.
		for (std::size_t i = 0; i < m_commandCount; ++i)
		{
			m_commands[i] = previousCommands[i];
		}
	}

	// Store the next command in the current frame buffer and advance the write cursor.
	m_commands[m_commandCount++] = command;
}

void RenderManager::Flush(const Camera& camera, unsigned int selectedEntityId, int selectedSubmeshIndex)
{
	const auto flushStart = std::chrono::high_resolution_clock::now();
	m_lastFrameCommandCount = 0;

	for (std::size_t i = 0; i < m_commandCount; ++i)
	{
		const RenderCommand& command = m_commands[i];
		m_lastFrameCommandCount += command.subMeshIndex >= 0 ? 1 :
			static_cast<std::size_t>(std::max(command.mesh->NumBuffers(), 0));
	}

	const LightingManager& lighting = Lights();
	m_device->RenderShadowMaps(m_commands, m_commandCount, lighting);
	if (m_captureFramePending)
		m_device->BeginSceneGpuTiming(m_captureFrameNumber);

	const Frustum frustum = Frustum::FromViewProjection(
		camera.GetProjectionMatrix() * camera.GetViewMatrix());

	for (std::size_t i = 0; i < m_commandCount; ++i) 
	{
		const RenderCommand& command = m_commands[i];

		// Commands without trustworthy bounds remain visible. Shadow maps receive
		// the full list above because off-camera entities can cast visible shadows.
		if (command.hasWorldBounds &&
			!frustum.IntersectsAabb(command.worldBoundsMin, command.worldBoundsMax))
		{
			const std::size_t subMeshCount = static_cast<std::size_t>(
				std::max(command.mesh->NumBuffers(), 0));

			m_lastFrameFrustumCulledObjects += subMeshCount;
			m_lastFrameDrawCallsSaved += subMeshCount;

			continue;
		}

		if (command.isSkinned)
		{
			m_device->Draw(command, camera, lighting);
		}
		else
		{
			std::size_t visibleSubMeshes = 0;
			std::size_t culledSubMeshes = 0;

			m_device->DrawCulled(command, camera, lighting, frustum,
				visibleSubMeshes, culledSubMeshes);

			m_lastFrameFrustumCulledObjects += culledSubMeshes;
			m_lastFrameDrawCallsSaved += culledSubMeshes;
		}
	}

	if (selectedEntityId != 0)
		m_device->DrawSelectionOutline(m_commands, m_commandCount, selectedEntityId, selectedSubmeshIndex, camera);

	// Reject whole emitters using their simulation bounds. Individual points are
	// submitted directly from simulation-owned storage and clipped by the GPU,
	// avoiding a second particle walk, per-emitter allocation, and particle copy.
	std::size_t culledParticleEmitters = 0;
	std::size_t visibleParticleEmitterCount = 0;
	for (std::size_t commandIndex = 0; commandIndex < m_particleCommands.size(); ++commandIndex)
	{
		const ParticleRenderCommand& command = m_particleCommands[commandIndex];
		if (command.hasWorldBounds &&
			!frustum.IntersectsAabb(command.worldBoundsMin, command.worldBoundsMax))
		{
			++culledParticleEmitters;
			continue;
		}

		if (visibleParticleEmitterCount != commandIndex)
			m_particleCommands[visibleParticleEmitterCount] = command;
		++visibleParticleEmitterCount;
	}
	m_particleCommands.resize(visibleParticleEmitterCount);
	const glm::vec3 cameraPosition = camera.GetPosition();
	std::stable_sort(m_particleCommands.begin(), m_particleCommands.end(),
		[&cameraPosition](const ParticleRenderCommand& left, const ParticleRenderCommand& right)
		{
			if (left.blendMode != right.blendMode)
				return static_cast<int>(left.blendMode) < static_cast<int>(right.blendMode);
			if (left.blendMode != ParticleBlendMode::Alpha)
				return false;
			const glm::vec3 leftCenter = (left.worldBoundsMin + left.worldBoundsMax) * 0.5f;
			const glm::vec3 rightCenter = (right.worldBoundsMin + right.worldBoundsMax) * 0.5f;
			const glm::vec3 leftOffset = leftCenter - cameraPosition;
			const glm::vec3 rightOffset = rightCenter - cameraPosition;
			return glm::dot(leftOffset, leftOffset) > glm::dot(rightOffset, rightOffset);
		});
	m_lastFrameFrustumCulledObjects += culledParticleEmitters;
	m_lastFrameDrawCallsSaved += culledParticleEmitters;
	m_lastFrameCommandCount += m_particleCommands.size();
	m_device->DrawParticles(m_particleCommands.data(), m_particleCommands.size(), camera, lighting);
	if (m_captureFramePending)
		m_device->EndSceneGpuTiming();

	m_commandCount = 0;
	const auto flushEnd = std::chrono::high_resolution_clock::now();
	m_lastFrameFlushTime = flushEnd - flushStart;
}

void RenderManager::StartRenderCapture()
{
	if (IsRenderCaptureActive())
		return;

	m_captureError.clear();
	m_capturePath.clear();
	const auto directory = Root::Current().FileSystemRef().ExecutableDirectory() / "logs";
	std::error_code error;
	std::filesystem::create_directories(directory, error);
	if (error)
	{
		m_captureError = "Could not create the render capture directory: " + error.message();
		return;
	}
	const auto timestamp = std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::system_clock::now().time_since_epoch()).count();
	const auto path = directory / ("render-capture-" + std::to_string(timestamp) + ".csv");
	m_capturePath = path.string();
	m_renderCapture.clear();
	m_renderCapture.open(path);
	if (!m_renderCapture)
	{
		m_captureError = "Could not open the render capture file.";
		return;
	}
	m_renderCapture.imbue(std::locale::classic());
	m_renderCapture << std::fixed << std::setprecision(4)
		<< "frame,elapsed_ms,scene,build,camera_x,camera_y,camera_z,facing_x,facing_y,facing_z,width,height,"
		<< "frame_ms,before_pacing_ms,cap_fps,build_cpu_ms,flush_cpu_ms,visibility_cpu_ms,shadow_cpu_ms,"
		<< "frontend_cpu_ms,present_cpu_ms,candidate_buffers,frustum_culled,main_draws,main_triangles,"
		<< "shadow_draws,shadow_triangles,batch_draws_saved,gpu_sample_frame,gpu_main_ms\n";
	m_captureStart = std::chrono::steady_clock::now();
	m_captureFirstFrame = m_captureFrameNumber + 1;
}

void RenderManager::StopRenderCapture()
{
	m_captureFramePending = false;
	if (m_renderCapture.is_open())
	{
		m_renderCapture.close();
		if (!m_renderCapture)
			m_captureError = "Could not finish writing the render capture.";
	}
}

void RenderManager::RecordRenderCaptureFrame(double frameMs, double beforePacingMs, double frameCapFps)
{
	if (!m_captureFramePending || !IsRenderCaptureActive())
		return;

	m_captureFramePending = false;
	const CaptureFrame& frame = m_captureFrame;
	const auto& graphics = frame.graphics;
#ifdef NDEBUG
	constexpr const char* build = "optimized";
#else
	constexpr const char* build = "debug";
#endif
	m_renderCapture << m_captureFrameNumber << ',' << frame.elapsedMs << ','
		<< std::quoted(frame.scene, '"', '"') << ',' << build << ','
		<< frame.cameraPosition.x << ',' << frame.cameraPosition.y << ',' << frame.cameraPosition.z << ','
		<< frame.cameraFacing.x << ',' << frame.cameraFacing.y << ',' << frame.cameraFacing.z << ','
		<< frame.width << ',' << frame.height << ',' << frameMs << ',' << beforePacingMs << ','
		<< frameCapFps << ',' << LastFrameBuildMs() << ',' << LastFrameFlushMs() << ','
		<< graphics.mainVisibilityTestMs << ',' << graphics.shadowPassMs << ','
		<< frame.frontendMs << ',' << frame.presentMs << ','
		<< m_lastFrameCommandCount << ',' << m_lastFrameFrustumCulledObjects << ','
		<< graphics.mainDrawCalls << ',' << graphics.mainTriangles << ','
		<< graphics.shadowDrawCalls << ',' << graphics.shadowTriangles << ','
		<< graphics.mainDrawCallsSavedByBatching << ',';
	// GPU results typically become available several frames after submission.
	// The sample frame column identifies the CPU row they belong to.
	const auto gpu = m_device->PollSceneGpuTiming();
	if (gpu && gpu->frame >= m_captureFirstFrame)
		m_renderCapture << gpu->frame << ',' << gpu->milliseconds;
	else
		m_renderCapture << ',';
	m_renderCapture << '\n';
	if ((m_captureFrameNumber - m_captureFirstFrame + 1) % 120 == 0)
		m_renderCapture.flush();
	if (!m_renderCapture)
		StopRenderCapture();
}

void RenderManager::Loop(FrontEndManager& frontEndManager, FileManager& fileManager, SceneManager& SceneManager, ProjectManager& projectManager, Debug& debug, Input& input, Window& window, EngineState& engineState)
{
	ResetFrameState();
	const auto buildStart = std::chrono::high_resolution_clock::now();
	BeginFrame();

	// Advance editor poses independently of the gameplay state machines.
	if (engineState.IsEditorMode() && !ShouldPreviewMainMenu(frontEndManager, engineState))
	{
		Root::Current().Debugger().SetAnimationDiagnostics(
			{}, {}, {}, {}, {}, {}, {}, {}, 0.0f, 0.0f, false, {}, -1, false, {});
		if (Scene* activeLevel = SceneManager.ActiveLevel())
		{
			for (const std::unique_ptr<Entity>& object : activeLevel->Objects())
			{
				if (object)
				{
					// Gameplay components remain disabled in the editor, but particle
					// emitters are visual authoring aids and should preview in place.
					if (ParticleSystem* particles = object->GetComponent<ParticleSystem>())
						particles->Update(*object, input.Frame().deltaTime);

					if (Animations* animations = object->GetComponent<Animations>();
						animations && !object->GetCutsceneAnimator())
					{
						EntityStateMachine* stateMachine = object->GetEntityState();
						Animator* preview = stateMachine ? stateMachine->GetEditorPreviewAnimator() : animations->PreviewAnimator();
						if (preview)
							preview->Update(input.Frame().deltaTime);
					}
				}
			}
		}
	}
	{
		FrameProfiler::Scope scope(Root::Current().Profiler(), "Camera");
		UpdateCameraPhase(input, engineState);
	}
	if (!ShouldPreviewMainMenu(frontEndManager, engineState))
	{
		if (Scene* activeLevel = SceneManager.ActiveLevel())
			activeLevel->Weather().Update(input.Frame().deltaTime, ActiveCamera(), *activeLevel);
	}
	{
		FrameProfiler::Scope scope(Root::Current().Profiler(), "RenderCommands");
		BuildRenderCommands(frontEndManager, SceneManager, engineState);
	}
	const auto buildEnd = std::chrono::high_resolution_clock::now();
	m_lastFrameBuildTime = buildEnd - buildStart;

	m_captureFramePending = IsRenderCaptureActive();
	if (m_captureFramePending)
	{
		++m_captureFrameNumber;
		const Scene* scene = SceneManager.ActiveLevel();
		m_captureFrame.scene = scene ? scene->Name() : "";
		m_captureFrame.cameraPosition = ActiveCamera().GetPosition();
		m_captureFrame.cameraFacing = ActiveCamera().GetFacing();
		window.GetFramebufferSize(m_captureFrame.width, m_captureFrame.height);
		m_captureFrame.elapsedMs = std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now() - m_captureStart).count();
	}
	{
		FrameProfiler::Scope scope(Root::Current().Profiler(), "Flush");
		unsigned int selectedEntityId = 0;
		int selectedSubmeshIndex = -1;
		if (engineState.IsEditorMode() && frontEndManager.FrontEndModeValue() == FrontEndMode::EngineEditor)
		{
			selectedEntityId = frontEndManager.SelectedEditorEntityId();
			selectedSubmeshIndex = frontEndManager.SelectedEditorSubmeshIndex();
		}
		Flush(ActiveCamera(), selectedEntityId, selectedSubmeshIndex);
	}
	std::chrono::steady_clock::time_point frontendStart;
	if (m_captureFramePending)
	{
		m_captureFrame.graphics = m_device->Stats();
		frontendStart = std::chrono::steady_clock::now();
	}
	{
		FrameProfiler::Scope scope(Root::Current().Profiler(), "Frontend");
		DrawFrame(frontEndManager, fileManager, SceneManager, projectManager, debug, input, engineState);
	}

	std::chrono::steady_clock::time_point presentStart;
	if (m_captureFramePending)
	{
		presentStart = std::chrono::steady_clock::now();
		m_captureFrame.frontendMs = std::chrono::duration<double, std::milli>(
			presentStart - frontendStart).count();
	}
	{
		FrameProfiler::Scope scope(Root::Current().Profiler(), "Present");
		PresentFrame(window);
	}
	if (m_captureFramePending)
		m_captureFrame.presentMs = std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now() - presentStart).count();
}

std::size_t RenderManager::LastFrameCommandCount() const
{
	return m_lastFrameCommandCount;
}

std::size_t RenderManager::LastFrameSkippedObjects() const
{
	return m_lastFrameSkippedObjects;
}

std::size_t RenderManager::LastFrameFrustumCulledObjects() const
{
	return m_lastFrameFrustumCulledObjects;
}

std::size_t RenderManager::LastFrameDrawCallsSaved() const
{
	return m_lastFrameDrawCallsSaved;
}

double RenderManager::LastFrameBuildMs() const
{
	return m_lastFrameBuildTime.count();
}

double RenderManager::LastFrameFlushMs() const
{
	return m_lastFrameFlushTime.count();
}

double RenderManager::LastFrameDebugOverlayMs() const
{
	return m_lastFrameDebugOverlayTime.count();
}

double RenderManager::LastFrameEditorGuiMs() const
{
	return m_lastFrameEditorGuiTime.count();
}

double RenderManager::LastFrameUiCreatorMs() const
{
	return m_lastFrameUiCreatorTime.count();
}

double RenderManager::LastFrameRuntimeGuiMs() const
{
	return m_lastFrameRuntimeGuiTime.count();
}

std::size_t RenderManager::FrameAllocatorCapacityBytes() const
{
	return m_frameAllocator.CapacityBytes();
}

std::size_t RenderManager::FrameAllocatorUsedBytes() const
{
	return m_frameAllocator.UsedBytes();
}

std::size_t RenderManager::FrameAllocatorPeakBytes() const
{
	return m_frameAllocator.PeakBytes();
}





