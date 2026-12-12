#include "Engine/Core/GameplayManager.h"
#include "Engine/Core/Audio.h"

#include "Engine/Core/Controller.h"
#include "Engine/Core/Animator.h"
#include "Engine/Core/EntityStateMachine.h"
#include "Engine/Core/CutsceneAnimator.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/FrontEndManager.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/PathedCamera.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/SpawnManager.h"
#include "Engine/Core/FrameProfiler.h"
#include "Engine/Core/Input.h"
#include "Engine/Core/InputManager.h"
#include "Engine/Core/PhysicsWorld.h"
#include "Health.h"
#include "PlayerController.h"

#include <algorithm>
#include <filesystem>
#include <limits>
#include <sstream>

GameplayManager::~GameplayManager() = default;

namespace {
	constexpr const char* kMainMenuLevelName = "MainMenu";

	Scene* FindPlayableLevel(SceneManager& SceneManager)
	{
		if (Scene* startupLevel = SceneManager.FindLevel(SceneManager.StartupLevelName()); startupLevel &&
			SceneManager.SceneKindFor(startupLevel->Name()) == SceneManager::SceneKind::Level)
		{
			return startupLevel;
		}

		for (const auto& Scene : SceneManager.Levels())
		{
			if (Scene && SceneManager.SceneKindFor(Scene->Name()) == SceneManager::SceneKind::Level)
			{
				return Scene.get();
			}
		}

		return nullptr;
	}

	void PlayCutsceneSoundEvents(const CutsceneTimeline& timeline, float previousTime, float currentTime)
	{
		for (const CutsceneSoundEvent& event : timeline.soundEvents)
		{
			if (event.soundPath.empty() || event.startTime < previousTime || event.startTime > currentTime)
				continue;
			const std::filesystem::path requestedPath(event.soundPath);
			const std::string audioPath = requestedPath.is_absolute() || event.soundPath.rfind("assets/", 0) == 0
				? event.soundPath : "assets/" + event.soundPath;
			if (!Audio::IsSoundLoaded(audioPath)) Audio::LoadSound(audioPath, audioPath);
			Audio::PlaySound(audioPath, event.volume);
		}
	}
}

void GameplayManager::startUp(SceneManager& SceneManager, FrontEndManager& frontEndManager, Debug& debug, EngineState& engineState)
{
	m_levelManager = &SceneManager;
	m_state = GameState::MainMenu;
	// Publish the Main Menu input context at the same startup boundary as the
	// gameplay state. This prevents the next input update from briefly treating
	// the menu as Gameplay and hiding the mouse before the menu is rendered.
	Root::Current().InputRef().TransitionToContext(Input::InputContext::MainMenu);
	// Establish the native cursor state at the gameplay boundary as soon as the
	// session enters Main Menu. ReleaseCursorForUI hides it only when a connected
	// controller already owns input; otherwise it makes the mouse cursor visible.

	Root::Current().InputRef().ReleaseCursorForUI();

	if (m_levelManager)
	{
		// If the runtime UI is already initialized, set it to a known boot
		// state so the engine opens on the main menu instead of leaving
		// whatever screen was active from a previous session.
		if (frontEndManager.RuntimeGUI().HasRuntime())
		{
			frontEndManager.RuntimeGUI().SetUIMode(GameGUIManager::UIMode::MainMenu);
			frontEndManager.RuntimeGUI().RefreshUIMode();
		}
	}
}

void GameplayManager::shutDown()
{
	Audio::StopMusic();
	m_levelManager = nullptr;
	m_state = GameState::MainMenu;
	m_cutsceneActive = false;
	m_cutsceneElapsed = 0.0f;
	m_cutsceneNextLevel.clear();
	m_levelElapsedSeconds = 0.0f;
	m_levelTimeLimitSeconds = 30.0f;
	m_levelTimerDisabled = false;
	m_levelWon = false;
}

void GameplayManager::BootMainMenu(FrontEndManager& frontEndManager, Debug& debug)
{
	if (!m_levelManager)
	{
		return;
	}

	debug.LogMessage("GameplayManager::BootMainMenu()");
	Scene* mainMenuLevel = m_levelManager->FindLevel(kMainMenuLevelName);
	if (!mainMenuLevel)
	{
		mainMenuLevel = m_levelManager->CreateLevel(kMainMenuLevelName);
	}
	if (mainMenuLevel)
	{
		m_levelManager->SetActiveLevel(mainMenuLevel->Name());
		m_levelManager->SetStartupLevelName(mainMenuLevel->Name());
		m_levelManager->startUp();
		m_levelManager->CaptureActiveLevelEditorTransforms();
		mainMenuLevel->FirstFrame();
		if (!mainMenuLevel->MusicPath().empty())
			Audio::PlayMusic("assets/" + mainMenuLevel->MusicPath(), true, mainMenuLevel->MusicVolume());
	}
	EnterMainMenu(frontEndManager, debug);
}

bool GameplayManager::BootPlayableLevel(FrontEndManager& frontEndManager, Debug& debug)
{
	if (!m_levelManager)
	{
		return false;
	}

	Scene* playableLevel = FindPlayableLevel(*m_levelManager);
	if (!playableLevel)
	{
		debug.LogMessage("GameplayManager::BootPlayableLevel() failed: no non-UI Scene is available.");
		return false;
	}

	m_levelManager->SetActiveLevel(playableLevel->Name());
	m_levelManager->SetStartupLevelName(playableLevel->Name());
	m_levelElapsedSeconds = 0.0f;
	m_levelTimeLimitSeconds = 30.0f;
	m_levelTimerDisabled = false;
	m_levelWon = false;
	// A retry reuses the already-loaded scene. Remove transient entities such as
	// the attack sphere before Scene::startUp iterates its entity collection.
	Root::Current().Spawns().DespawnRuntimeInstances(*playableLevel);
	m_levelManager->RestoreActiveLevelEditorTransforms();
	m_levelManager->startUp();
	m_levelManager->CaptureActiveLevelEditorTransforms();
	playableLevel->FirstFrame();
	if (!playableLevel->MusicPath().empty())
		Audio::PlayMusic("assets/" + playableLevel->MusicPath(), true, playableLevel->MusicVolume());
	EnterGameplay(frontEndManager, debug);
	debug.LogMessage("GameplayManager::BootPlayableLevel() state=Playing Scene=" + playableLevel->Name());
	return true;
}

bool GameplayManager::StartCutscene(const std::string& cutsceneName, const std::string& levelName, FrontEndManager& frontEndManager, Debug& debug)
{
	if (!m_levelManager)
	{
		return false;
	}
	Scene* cutscene = m_levelManager->FindLevel(cutsceneName);
	Scene* nextLevel = m_levelManager->FindLevel(levelName);
	if (!cutscene || m_levelManager->SceneKindFor(cutsceneName) != SceneManager::SceneKind::Cutscene ||
		!nextLevel || m_levelManager->SceneKindFor(levelName) != SceneManager::SceneKind::Level)
	{
		return false;
	}

	m_levelManager->SetActiveLevel(cutsceneName);
	m_levelManager->startUp();
	m_levelManager->CaptureActiveLevelEditorTransforms();
	cutscene->FirstFrame();
	if (!cutscene->MusicPath().empty())
		Audio::PlayMusic("assets/" + cutscene->MusicPath(), true, cutscene->MusicVolume());
	m_cutsceneActive = true;
	m_cutsceneElapsed = 0.0f;
	m_cutsceneNextLevel = levelName;
	m_levelElapsedSeconds = 0.0f;
	m_levelTimeLimitSeconds = 30.0f;
	m_levelTimerDisabled = false;
	m_levelWon = false;
	EnterGameplay(frontEndManager, debug);
	debug.LogMessage("GameplayManager::StartCutscene() scene=" + cutsceneName + " next=" + levelName);
	return true;
}

void GameplayManager::StartGameSession(FrontEndManager& frontEndManager, Debug& debug, EngineState& engineState)
{
	if (!m_levelManager || !engineState.IsGameMode())
	{
		debug.LogMessage("GameplayManager::StartGameSession() skipped: no Scene manager or not in game mode.");
		return;
	}

	debug.LogMessage("GameplayManager::StartGameSession() begin");
	if (!m_levelManager->ActiveLevel()) // broken boundary
	{
		if (!m_levelManager->Levels().empty())
		{
			m_levelManager->SetActiveLevel(m_levelManager->Levels().front()->Name());
		}
		else
		{
			m_levelManager->CreateLevel("Default");
		}
	}

	// Play Scene can start directly on a cutscene, bypassing the New Game
	// action path. Route it through the same timeline state so authored camera
	// timing and animation tracks are evaluated before the next level loads.
	if (Scene* activeScene = m_levelManager->ActiveLevel(); activeScene &&
		m_levelManager->SceneKindFor(activeScene->Name()) == SceneManager::SceneKind::Cutscene &&
		!m_levelManager->IsMainMenuScene(activeScene->Name()))
	{
		if (Scene* nextLevel = FindPlayableLevel(*m_levelManager))
		{
			if (StartCutscene(activeScene->Name(), nextLevel->Name(), frontEndManager, debug))
			{
				debug.LogMessage("GameplayManager::StartGameSession() started cutscene timeline for Play Scene");
				return;
			}
		}
		debug.LogMessage("GameplayManager::StartGameSession() could not find a gameplay level after the cutscene.");
		return;
	}

	m_levelManager->startUp();
	m_levelManager->CaptureActiveLevelEditorTransforms();
	m_levelElapsedSeconds = 0.0f;
	m_levelTimeLimitSeconds = 30.0f;
	m_levelTimerDisabled = false;
	m_levelWon = false;
	Scene* activeLevel = m_levelManager->ActiveLevel();
	if (activeLevel)
	{
		activeLevel->FirstFrame();
		if (!activeLevel->MusicPath().empty())
			Audio::PlayMusic("assets/" + activeLevel->MusicPath(), true, activeLevel->MusicVolume());
	}
	EnterGameplay(frontEndManager, debug);
	debug.LogMessage("GameplayManager::StartGameSession() state=Playing");
}

void GameplayManager::EnterMainMenu(FrontEndManager& frontEndManager, Debug& debug)
{
	m_state = GameState::MainMenu;
	Root::Current().InputRef().ReleaseCursorForUI();
	SyncRuntimeUI(frontEndManager);
	debug.LogMessage("GameplayManager state=MainMenu");
	if (frontEndManager.RuntimeGUI().HasRuntime())
	{
		// Reapply the asset for editor play and hot-reloaded menus.
		frontEndManager.RuntimeGUI().RefreshUIMode();
	}
}

void GameplayManager::EnterGameplay(FrontEndManager& frontEndManager, Debug& debug)
{
	m_state = GameState::Playing;
	Root::Current().InputRef().CaptureCursorForLevel();
	SyncRuntimeUI(frontEndManager);
	debug.LogMessage("GameplayManager state=Playing");
}

void GameplayManager::EnterPauseMenu(FrontEndManager& frontEndManager, Debug& debug)
{
	m_state = GameState::Paused;
	Root::Current().InputRef().ReleaseCursorForUI();
	SyncRuntimeUI(frontEndManager);
	debug.LogMessage("GameplayManager state=Paused");
}

void GameplayManager::LeavePauseMenu(FrontEndManager& frontEndManager, Debug& debug)
{
	EnterGameplay(frontEndManager, debug);
}

void GameplayManager::SyncRuntimeUI(FrontEndManager& frontEndManager)
{
	if (!frontEndManager.RuntimeGUI().HasRuntime())
	{
		return;
	}
	if (m_cutsceneActive)
	{
		frontEndManager.RuntimeGUI().HideAll();
		return;
	}

	switch (m_state)
	{
	case GameState::MainMenu:
		frontEndManager.RuntimeGUI().SetUIMode(GameGUIManager::UIMode::MainMenu);
		break;
	case GameState::Playing:
		frontEndManager.RuntimeGUI().SetUIMode(GameGUIManager::UIMode::GameplayHUD);
		break;
	case GameState::Paused:
		frontEndManager.RuntimeGUI().SetUIMode(GameGUIManager::UIMode::PauseMenu);
		break;
	}
}

std::size_t GameplayManager::ControllerCount() const
{
	const Scene* activeLevel = m_levelManager ? m_levelManager->ActiveLevel() : nullptr;
	if (!activeLevel)
	{
		return 0;
	}

	std::size_t count = 0;
	bool animationDiagnosticsPublished = false;
	for (const auto& object : activeLevel->Objects())
	{
		if (object && object->GetController())
		{
			++count;
		}
	}
	return count;
}

void GameplayManager::Update(float dt, FrontEndManager& frontEndManager, Debug& debug, EngineState& engineState)
{
	// if we are not playing the game we should not be in the Game Loop
	if (m_state != GameState::Playing)
	{
		return;
	}

	// why is the game loop running if there could be no active Scene?
	// how can we check this before starting the game loop?
	Scene* activeLevel = m_levelManager ? m_levelManager->ActiveLevel() : nullptr;
	if (!activeLevel)
	{
		return;
	}

	if (m_cutsceneActive)
	{
		PathedCamera& camera = activeLevel->CameraSystem();
		const float cutsceneDuration = std::max(0.1f, activeLevel->Cutscene().duration);
		const float previousCutsceneTime = m_cutsceneElapsed;
		m_cutsceneElapsed += std::max(0.0f, dt);
		PlayCutsceneSoundEvents(activeLevel->Cutscene(), previousCutsceneTime, m_cutsceneElapsed);
		camera.SetPlayerProgress(CameraPathProgressAtTime(camera.Path(), m_cutsceneElapsed, cutsceneDuration));
		// Cutscene playback must land on the authored curve for the current
		// timeline time. The normal camera update intentionally smooths toward a
		// target, which would make the camera lag behind and miss the final pose
		// when the scene transitions.
		camera.SnapToPath();
		for (const CutsceneAnimationTrack& track : activeLevel->Cutscene().animationTracks)
		{
			if (m_cutsceneElapsed < track.startTime)
				continue;
			Entity* entity = nullptr;
			for (const auto& object : activeLevel->Objects())
			{
				if (object && object->Id() == track.entityId)
				{
					entity = object.get();
					break;
				}
			}
			CutsceneAnimator* cutsceneAnimator = entity ? entity->GetCutsceneAnimator() : nullptr;
			Animator* animator = cutsceneAnimator ? cutsceneAnimator->GetAnimator() : nullptr;
			if (!cutsceneAnimator || !animator)
				continue;
			const int clipIndex = cutsceneAnimator->FindAnimationIndex(track.animationName);
			if (clipIndex >= 0)
			{
				const float localTime = std::max(0.0f, m_cutsceneElapsed - track.startTime) * std::max(0.01f, track.speed);
				animator->EvaluateClipAt(clipIndex, std::min(localTime, track.duration), track.loop && localTime <= track.duration);
			}
		}
		if (m_cutsceneElapsed >= cutsceneDuration)
		{
			const std::string nextLevel = m_cutsceneNextLevel;
			m_cutsceneActive = false;
			m_cutsceneElapsed = 0.0f;
			m_cutsceneNextLevel.clear();
			m_levelElapsedSeconds = 0.0f;
			m_levelTimeLimitSeconds = 30.0f;
			m_levelTimerDisabled = false;
			m_levelWon = false;
			if (m_levelManager->SetActiveLevel(nextLevel))
			{
				m_levelManager->startUp();
				m_levelManager->CaptureActiveLevelEditorTransforms();
				if (Scene* transitionedLevel = m_levelManager->ActiveLevel())
				{
					transitionedLevel->FirstFrame();
					if (!transitionedLevel->MusicPath().empty())
						Audio::PlayMusic("assets/" + transitionedLevel->MusicPath(), true, transitionedLevel->MusicVolume());
				}
				debug.LogMessage("GameplayManager::StartCutscene() transitioned to " + nextLevel);
			}
			return;
		}
		// Cutscene tracks own animation pose and movement while the timeline is
		// active; gameplay state machines must not overwrite the authored pose.
		return;
	}

	// Publish hits from the previous step before any entity evaluates its graph.
	// Contacts between entities are visible together regardless of update order.
	for (const auto& object : activeLevel->Objects())
		if (object)
			object->SnapshotPhysicsEvents();

	if (!m_levelWon)
	{
		if (Root::Current().InputActions().WasPressed("Attack"))
		{
			m_levelTimerDisabled = true;
			m_levelTimeLimitSeconds = std::numeric_limits<float>::infinity();
		}
		if (!m_levelTimerDisabled)
		{
			m_levelElapsedSeconds += std::max(0.0f, dt);
			if (m_levelElapsedSeconds >= m_levelTimeLimitSeconds)
			{
				Entity* player = nullptr;
				Entity* salvador = nullptr;
				for (const auto& object : activeLevel->Objects())
				{
					if (!object)
						continue;
					if (object->GetComponent<PlayerController>())
						player = object.get();
					if (object->Name() == "DrSalvador" || object->Name() == "drsalvador.fbx")
						salvador = object.get();
				}

			if (salvador)
			{
				if (Health* health = salvador->GetComponent<Health>())
				{
					if (!health->IsDead())
					{
						Entity& damageSource = player ? *player : *salvador;
						health->ReceiveDamage(damageSource, health->CurrentHealth());
					}
					if (EntityStateMachine* stateMachine = salvador->GetEntityState())
					{
						const bool hasDieState = std::any_of(
							stateMachine->States().begin(), stateMachine->States().end(),
							[](const EntityStateMachine::State& state) { return state.name == "die"; });
						if (!hasDieState)
						{
							stateMachine->AddState("die", "drsalvador_die.fbx", true, true,
								false, {}, true, false);
						}
						stateMachine->SetDesiredState("die");
					}
					m_levelWon = health->IsDead();
				}
			}
			if (m_levelWon && player)
			{
				if (PlayerController* playerController = player->GetComponent<PlayerController>())
					playerController->SetMovementLocked(true);
			}
		}
	}
	}

	// How can we move this to the debugger?
	debug.SetGameplayContext(
		activeLevel->Name(),
		activeLevel->Objects().size(),
		ControllerCount(),
		engineState.IsGameMode() ? "Game" : "Editor");


	bool animationDiagnosticsPublished = false;
	// Runtime components may spawn instances. Iterate over the entities that
	// existed at the start of this pass so adding a unique_ptr to the scene's
	// vector cannot invalidate a range-for iterator or unexpectedly update a new
	// entity during the same frame.
	const std::size_t objectCountAtFrameStart = activeLevel->Objects().size();
	for (std::size_t objectIndex = 0; objectIndex < objectCountAtFrameStart; ++objectIndex)
	{
		Entity* object = activeLevel->Objects()[objectIndex].get();
		if (object)
		{
			if (object->GetController() || object->IsRigidBody())
			{
				// Controllers and rigid bodies move during this gameplay pass. Refresh
				// their bounds before collision queries; static geometry stays cached.
				FrameProfiler::Scope physicsSyncScope(Root::Current().Profiler(), "Physics Sync");
				PhysicsWorld::Instance().Update(*object);
			}

			FrameProfiler::Scope controllerScope(Root::Current().Profiler(), "Entity Updates");
			object->UpdateComponents(dt);
			if (object->GetController())
			{
				// Camera queries run after gameplay. Refresh again after movement so
				// the followed player and other dynamic blockers use this frame's
				// transforms instead of the previous frame's cached bounds.
				FrameProfiler::Scope physicsSyncScope(Root::Current().Profiler(), "Physics Sync");
				PhysicsWorld::Instance().Update(*object);
			}
			else if (object->IsRigidBody())
			{
				FrameProfiler::Scope rigidBodyScope(Root::Current().Profiler(), "Rigid Body Simulation");
				PhysicsWorld::Instance().SimulateRigidBody(*object, dt);
			}
			if (EntityStateMachine* animator = object->GetEntityState())
			{
				if (animationDiagnosticsPublished || animator->States().empty() || animator->CurrentState().empty())
					continue;
				std::string stateListText;
				for (const auto& state : animator->States())
				{
					const std::string animationLabel = state.animationName.empty()
						? "<none>"
						: std::filesystem::path(state.animationName).filename().string();
					stateListText += state.name + " -> animation " + animationLabel + "\n";
				}

				// but all this debugging should be moved out of the game loop
				debug.SetAnimationDiagnostics(
					animator->CurrentState(),
					animator->DesiredState(),
					animator->LastTransitionDebug(),
					animator->LastTransitionFrom(),
					animator->LastTransitionTo(),
					animator->LastTransitionLeftOperandText(),
					animator->LastTransitionComparatorText(),
					animator->LastTransitionRightOperandText(),
					animator->LastTransitionLeftValue(),
					animator->LastTransitionRightValue(),
					animator->LastTransitionPassed(),
					animator->LastResolvedTargetState(),
					animator->LastResolvedTargetClipIndex(),
					animator->LastResolvedTargetFound(),
					stateListText);
				animationDiagnosticsPublished = true;
			}
		}
	}

}

void GameplayManager::ExecuteCommand(GameplayCommand command, FrontEndManager& frontEndManager, Debug& debug)
{
	switch (command)
	{
	case GameplayCommand::Pause:
		SetPaused(true, frontEndManager, debug);
		break;
	case GameplayCommand::Resume:
		SetPaused(false, frontEndManager, debug);
		break;
	case GameplayCommand::TogglePause:
		TogglePaused(frontEndManager, debug);
		break;
	}
}

void GameplayManager::SetPaused(bool paused, FrontEndManager& frontEndManager, Debug& debug)
{
	if (paused)
	{
		if (m_state == GameState::Playing)
		{
			EnterPauseMenu(frontEndManager, debug);
		}
	}
	else if (m_state == GameState::Paused)
	{
		LeavePauseMenu(frontEndManager, debug);
	}
}

void GameplayManager::TogglePaused(FrontEndManager& frontEndManager, Debug& debug)
{
	SetPaused(m_state != GameState::Paused, frontEndManager, debug);
}

bool GameplayManager::IsPaused() const
{
	return m_state == GameState::Paused;
}

GameplayManager::GameState GameplayManager::State() const
{
	return m_state;
}





