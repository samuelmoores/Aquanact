#include "Engine/Core/EntityStateMachine.h"

#include "Engine/Core/Entity.h"
#include "Engine/Core/Animation.h"
#include "Engine/Core/Controller.h"
#include "Engine/Core/Audio.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/FileSystem.h"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <filesystem>
#include <random>
#include <sstream>
#include <glm/common.hpp>

namespace
{
	std::string NormalizeAnimationPath(std::string value)
	{
		std::replace(value.begin(), value.end(), '\\', '/');
		std::transform(value.begin(), value.end(), value.begin(),
			[](unsigned char character) { return static_cast<char>(std::tolower(character)); });
		return value;
	}

	std::string PortableAnimationPath(std::string value)
	{
		value = NormalizeAnimationPath(std::move(value));
		const std::size_t assetsMarker = value.find("assets/");
		// Saved graph paths are relative to the assets directory (for example,
		// models/animations/griff_idle.fbx), while imported mesh sources may be
		// absolute paths. Compare both forms using the path below assets/.
		return assetsMarker == std::string::npos
			? value
			: value.substr(assetsMarker + std::string("assets/").size());
	}

}

// -----------------------------------------------------------------------------
// Construction and lifecycle.
// -----------------------------------------------------------------------------

EntityStateMachine::EntityStateMachine(Mesh* mesh)
{
	ReloadAnimations(mesh);
}

void EntityStateMachine::ReloadAnimations(Mesh* mesh)
{
	std::string activeAnimation;
	float activeSeconds = 0.0f;
	std::string activePartitionAnimation;
	float activePartitionSeconds = 0.0f;
	bool activeBaseLooping = true;
	if (m_animator)
	{
		const int activeClip = m_animator->BaseClipIndex();
		if (activeClip >= 0 && activeClip < static_cast<int>(m_animationNames.size()))
		{
			activeAnimation = m_animationNames[static_cast<std::size_t>(activeClip)];
			const float ticksPerSecond = m_animator->ClipTicksPerSecond(activeClip);
			if (ticksPerSecond > 0.0f)
				activeSeconds = m_animator->BaseTimeTicks() / ticksPerSecond;
		}
		activeBaseLooping = m_animator->BaseLooping();
		const int partitionClip = m_animator->PartitionClipIndex();
		if (partitionClip >= 0 && partitionClip < static_cast<int>(m_animationNames.size()))
		{
			activePartitionAnimation = m_animationNames[static_cast<std::size_t>(partitionClip)];
			const float ticksPerSecond = m_animator->ClipTicksPerSecond(partitionClip);
			if (ticksPerSecond > 0.0f)
				activePartitionSeconds = m_animator->PartitionTimeTicks() / ticksPerSecond;
		}
	}
	m_animationNames.clear();
	m_animator.reset();
	if (!mesh)
	{
		return;
	}

	m_animator = std::make_unique<Animator>(mesh->GetRootNode(), mesh->GetSkeletonPtr());
	for (int i = 0; i < mesh->NumAnimations(); ++i)
	{
		m_animator->AddClip(new Animation(mesh->GetAnimation(i)));
		m_animationNames.push_back(mesh->GetAnimationSource(i));
	}

	int activeClip = FindAnimationIndex(activeAnimation);
	if (activeClip < 0)
	{
		if (const State* state = FindState(m_currentState))
			activeClip = ResolveAnimationClipIndex(*state);
	}
	const State* baseState = FindState(m_currentState);
	const State* partitionState = FindState(m_partitionState);
	bool baseLoop = activeBaseLooping;
	if (baseState)
		baseLoop = baseState->loop;
	if (activeClip >= 0)
	{
		m_animator->SetLooping(baseLoop);
		m_animator->EvaluateClipAt(activeClip, activeSeconds, baseLoop);
	}
	if (partitionState)
	{
		int partitionClip = FindAnimationIndex(activePartitionAnimation);
		if (partitionClip < 0)
			partitionClip = ResolveAnimationClipIndex(*partitionState);
		if (partitionClip >= 0)
			m_animator->PlayPartition(partitionClip, partitionState->partitionBoneName,
				partitionState->partitionBelow, 0.0f, partitionState->loop, activePartitionSeconds);
	}
}

const char* EntityStateMachine::Name() const { return "EntityStateMachine"; }
void EntityStateMachine::startUp(Entity&) {}
void EntityStateMachine::FirstFrame(Entity& entity)
{
	if (!m_animator)
	{
		StartInitialState();
		ApplyTransformAnimation(entity);
		return;
	}

	StartInitialState();
}

void EntityStateMachine::UpdateEditorPreview(float dt)
{
	if (!m_editorPreviewAnimationEnabled)
	{
		if (m_animator)
			m_animator->EvaluateBindPose();
		return;
	}
	if (m_animator && dt > 0.0f)
	{
		m_animator->Update(dt);
	}
}

void EntityStateMachine::Update(Entity& entity, float dt)
{
	// Step 1: clear the previous frame's diagnostics and advance state timers.
	ResetTransitionDiagnostics();
	UpdateTimers(dt);

	if (!m_animator)
	{
		return;
	}

	// Capture each lane's cursor before evaluating transitions so state-local
	// timeline events only fire when that lane remains active for the full frame.
	const std::string previousBaseState = m_currentState;
	const int previousBaseClip = m_animator->BaseClipIndex();
	const float previousBaseTicks = m_animator->BaseTimeTicks();
	const std::string previousPartitionState = m_partitionState;
	const int previousPartitionClip = m_animator->PartitionClipIndex();
	const float previousPartitionTicks = m_animator->PartitionTimeTicks();

	// Explicit requests take priority; otherwise the base and partition lanes
	// evaluate their transitions independently.
	if (!ProcessDesiredStateChange() && !ProcessDesiredPartitionStateChange())
		EvaluateTransitions(entity);

	// Step 4: advance the animator after state selection for this frame.
	//***************************************
	//-----------------------------
	//|       animator update     |
	//-----------------------------
	m_animator->Update(dt);
	ApplyTransformAnimation(entity);
	//-----------------------------
	//|       animator update     |
	//-----------------------------
	//***************************************

	const int currentBaseClip = m_animator->BaseClipIndex();
	if (const State* baseState = FindState(m_currentState);
		baseState && m_currentState == previousBaseState
		&& currentBaseClip == previousBaseClip
		&& currentBaseClip == ResolveAnimationClipIndex(*baseState))
	{
		PlaySoundEventsCrossed(*baseState, previousBaseTicks, m_animator->BaseTimeTicks(),
			m_animator->ClipDurationTicks(currentBaseClip), m_animator->ClipFrameCount(currentBaseClip));
	}
	const int currentPartitionClip = m_animator->PartitionClipIndex();
	if (const State* partitionState = FindState(m_partitionState);
		partitionState && m_partitionState == previousPartitionState
		&& currentPartitionClip == previousPartitionClip
		&& currentPartitionClip == ResolveAnimationClipIndex(*partitionState))
	{
		PlaySoundEventsCrossed(*partitionState, previousPartitionTicks,
			m_animator->PartitionTimeTicks(), m_animator->ClipDurationTicks(currentPartitionClip),
			m_animator->ClipFrameCount(currentPartitionClip));
	}
}

void EntityStateMachine::ApplyTransformAnimation(Entity& owner)
{
	if (!m_transformAnimationEnabled)
		return;
	const State* state = FindState(m_currentState);
	if (!state || !state->useTransformAnimation)
		return;
	if (!state->transformAnimationName.empty() && m_animator)
	{
		const int clipIndex = FindAnimationIndex(state->transformAnimationName);
		glm::vec3 position;
		glm::vec3 rotation;
		glm::vec3 scale;
		if (m_animator->SampleClipRootTransform(clipIndex, m_currentStateElapsed, state->loop,
			position, rotation, scale))
		{
			owner.Translate(position + m_transformAnimationOffset - owner.Position());
			owner.SetRotation(rotation);
			owner.SetScale(scale);
		}
		return;
	}
	const float duration = std::max(0.0001f, state->transformDuration);
	float progress = glm::clamp(m_currentStateElapsed / duration, 0.0f, 1.0f);
	if (state->loop)
		progress = std::fmod(std::max(0.0f, m_currentStateElapsed), duration) / duration;
	const glm::vec3 position = glm::mix(state->transformStartPosition, state->transformEndPosition, progress);
	const glm::vec3 rotation = glm::mix(state->transformStartRotation, state->transformEndRotation, progress);
	const glm::vec3 scale = glm::mix(state->transformStartScale, state->transformEndScale, progress);
	owner.Translate(position - owner.Position());
	owner.SetRotation(rotation);
	owner.SetScale(scale);
}

void EntityStateMachine::PlaySoundEventsCrossed(const State& state,
	float previousTicks, float currentTicks, float duration, int frameCount)
{
	if (!Root::Current().State().IsGameMode() || duration <= 0.0f)
	{
		return;
	}

	// Check every sound event belonging to the active state. Events are stored
	// as animation-frame positions, while Animator reports its cursor in ticks.
	for (const SoundEvent& event : state.soundEvents)
	{
		// Convert the authored frame index into the corresponding animation tick.
		// The final frame maps to the end of the clip, so frameCount - 1 is used
		// as the divisor. A one-frame clip has no range to convert.
		const float eventTicks = frameCount > 1
			? duration * (std::max(0.0f, event.frame - 1.0f) / static_cast<float>(frameCount - 1))
			: event.frame;

		// An event is crossed when the cursor moves past it during this update.
		// If currentTicks is lower than previousTicks, the animation wrapped from
		// the end back to the beginning, so the comparison spans both ranges.
		const bool crossed = previousTicks <= currentTicks
			? (eventTicks > previousTicks && eventTicks <= currentTicks)
			: (eventTicks > previousTicks || eventTicks <= currentTicks);
		if (crossed)
			PlaySoundEvent(event);
	}
}

void EntityStateMachine::PlaySoundEvent(const SoundEvent& event)
{
	const auto resolveAssetPath = [](const std::string& relativePath)
	{
		const std::string normalizedPath = relativePath.rfind("assets/", 0) == 0
			? relativePath.substr(std::string("assets/").size()) : relativePath;
		const std::filesystem::path requested(normalizedPath);
		if (requested.is_absolute())
			return requested;
		if (Root::HasCurrent() && !Root::Current().Projects().CurrentProjectPath().empty())
			return Root::Current().Projects().ProjectAssetsDirectory() / requested;
		return std::filesystem::path("assets") / requested;
	};

	if (!event.randomSample)
	{
		if (!Audio::IsSoundLoaded(event.soundName))
		{
			const std::filesystem::path path = resolveAssetPath(event.soundName);
			if (std::filesystem::exists(path))
				Audio::LoadSound(event.soundName, path.string());
		}
		Audio::PlaySound(event.soundName, event.volume);
		return;
	}

	const std::filesystem::path folder = resolveAssetPath(event.soundName);
	std::vector<std::filesystem::path> samples;
	std::error_code error;
	if (!std::filesystem::is_directory(folder, error))
		return;
	for (const auto& entry : std::filesystem::directory_iterator(folder, error))
	{
		if (error || !entry.is_regular_file()) continue;
		const std::string extension = entry.path().extension().string();
		if (extension == ".wav" || extension == ".mp3" || extension == ".ogg" || extension == ".flac")
			samples.push_back(entry.path());
	}
	if (samples.empty()) return;

	static std::mt19937 generator(std::random_device{}());
	const auto selected = samples[std::uniform_int_distribution<std::size_t>(0, samples.size() - 1)(generator)];
	const std::string soundName = std::filesystem::relative(selected, "assets").generic_string();
	if (!Audio::IsSoundLoaded(soundName))
		Audio::LoadSound(soundName, std::filesystem::absolute(selected).string());
	Audio::PlaySound(soundName, event.volume);
}

void EntityStateMachine::PlaySoundEventsAtStateStart(const State& state)
{
	if (!Root::Current().State().IsGameMode())
	{
		return;
	}

	// Frame numbers in the editor are one-based. Trigger every event assigned
	// to frame 1 immediately when the state becomes active, before the first
	// animator update can move the cursor past the start of the clip.
	for (const SoundEvent& event : state.soundEvents)
	{
		if (event.frame > 1.0f)
		{
			continue;
		}

		PlaySoundEvent(event);
		std::cout << "played sound at volume: " << event.volume << std::endl;
	}
}

// -----------------------------------------------------------------------------
// Update phases.
// -----------------------------------------------------------------------------

void EntityStateMachine::ResetTransitionDiagnostics()
{
	// Transition diagnostics represent the last evaluated transition, not only
	// the current frame. Preserve the snapshot while cooldowns or wait gates
	// prevent a new evaluation, so the diagnostics window remains meaningful.
}

void EntityStateMachine::UpdateTimers(float dt)
{
	m_currentStateElapsed += dt;
	if (!m_partitionState.empty())
		m_partitionStateElapsed += dt;

	if (m_transitionCooldown > 0.0f)
	{
		m_transitionCooldown = std::max(0.0f, m_transitionCooldown - dt);
	}
	if (m_partitionTransitionCooldown > 0.0f)
		m_partitionTransitionCooldown = std::max(0.0f, m_partitionTransitionCooldown - dt);
}

bool EntityStateMachine::ProcessDesiredStateChange()
{
	// A desired state is optional. Returning false tells Update() to continue
	// with ordinary transition evaluation.
	if (!m_desiredStatePending || m_desiredState.empty())
	{
		return false;
	}
	const State* targetState = FindState(m_desiredState);
	if (targetState && targetState->useAnimationPartition)
	{
		m_partitionDesiredState = targetState->name;
		m_desiredStatePending = false;
		return true;
	}

	const Transition* desiredTransition = FindTransition(
		m_partitionState.empty() ? m_currentState : m_partitionState, m_desiredState);
	const State* currentState = FindState(m_currentState);
	const bool waitingForCurrentState = currentState
		&& currentState->waitForCompletion
		&& !StateCanTransitionOut(*currentState, m_currentStateElapsed, false);

	if (waitingForCurrentState)
	{
		// Keep the requested state pending. The next update will try again after
		// the current clip has completed.
		m_lastTransitionDebug = "Held " + m_currentState
			+ " until its clip completed before honoring desired state " + m_desiredState;
		return true;
	}

	// Resolve the requested state before changing runtime state. A missing state
	// or animation leaves the request active without corrupting playback.
	const int targetClipIndex = targetState ? ResolveAnimationClipForEntry(*targetState) : -1;
	if (!targetState || (targetClipIndex < 0 && (!m_animator || !targetState->useTransformAnimation)))
	{
		return true;
	}

	// Desired-state changes bypass condition evaluation, but still use the
	// transition's configured blend time when one exists.
	const float blendSeconds = desiredTransition ? desiredTransition->blendSeconds : 0.25f;
	m_lastTransitionDebug = "Forced state change to " + m_desiredState
		+ " using blend " + std::to_string(blendSeconds);
	if (m_animator)
	{
		m_animator->ClearPartition(blendSeconds);
		if (targetState->name != m_currentState)
			PlayBaseAnimation(targetClipIndex, blendSeconds);
	}
	m_partitionState.clear();
	m_partitionDesiredState.clear();
	m_partitionStateElapsed = 0.0f;
	m_partitionTransitionCooldown = 0.0f;
	if (targetState->name != m_currentState)
		ActivateState(m_desiredState, false);
	else
		m_desiredState = m_currentState;
	m_desiredStatePending = false;
	return true;
}

bool EntityStateMachine::ProcessDesiredPartitionStateChange()
{
	if (m_partitionDesiredState.empty() || m_partitionDesiredState == m_partitionState)
		return false;
	const State* targetState = FindState(m_partitionDesiredState);
	if (!targetState || !targetState->useAnimationPartition)
		return true;
	const State* sourceState = m_partitionState.empty()
		? FindState(m_currentState) : FindState(m_partitionState);
	const float sourceElapsed = m_partitionState.empty()
		? m_currentStateElapsed : m_partitionStateElapsed;
	const bool sourceIsPartition = !m_partitionState.empty();
	if (sourceState && sourceState->waitForCompletion
		&& !StateCanTransitionOut(*sourceState, sourceElapsed, sourceIsPartition))
		return true;
	const int clipIndex = ResolveAnimationClipForEntry(*targetState);
	if (clipIndex < 0)
		return true;
	const Transition* transition = FindTransition(
		sourceState ? sourceState->name : m_currentState, targetState->name);
	const float blendSeconds = transition ? transition->blendSeconds : 0.25f;
	PlayPartitionAnimation(*targetState, clipIndex, blendSeconds);
	ActivateState(targetState->name, true);
	m_partitionTransitionCooldown = 0.15f;
	return true;
}

void EntityStateMachine::EvaluateTransitions(Entity& owner)
{
	const std::string overlayAtStart = m_partitionState;
	if (m_transitionCooldown <= 0.0f && !m_currentState.empty())
		EvaluateTransitionsFrom(owner, m_currentState, false);
	if (!overlayAtStart.empty() && overlayAtStart == m_partitionState
		&& m_partitionTransitionCooldown <= 0.0f)
		EvaluateTransitionsFrom(owner, overlayAtStart, true);
}

bool EntityStateMachine::EvaluateTransitionsFrom(
	Entity& owner, const std::string& sourceState, bool partitionLane)
{
	const State* currentState = FindState(sourceState);
	const float elapsed = partitionLane ? m_partitionStateElapsed : m_currentStateElapsed;
	for (const Transition& transition : m_transitions)
	{
		if (transition.from != sourceState && transition.from != "*")
			continue;
		const State* targetState = FindState(transition.to);
		if (!targetState)
			continue;
		if (targetState->useAnimationPartition && targetState->name == m_partitionState)
			continue;
		if (!targetState->useAnimationPartition && !partitionLane
			&& targetState->name == m_currentState)
			continue;
		if (currentState && currentState->waitForCompletion
			&& !StateCanTransitionOut(*currentState, elapsed, partitionLane))
		{
			m_lastTransitionFrom = transition.from;
			m_lastTransitionTo = transition.to;
			m_lastTransitionWaitBlocked = true;
			m_lastTransitionBlockedReason = "Waiting for current animation to finish before allowing this transition";
			m_lastTransitionDebug = "Blocked " + transition.from + " -> " + transition.to
				+ " because the current state has not finished yet";
			continue;
		}
		float leftValue = 0.0f;
		float rightValue = 0.0f;
		bool operandsResolved = true;
		const bool conditionsPassed = EvaluateTransitionConditions(
			transition, owner, leftValue, rightValue, operandsResolved);
		m_lastTransitionFrom = transition.from;
		m_lastTransitionTo = transition.to;
		m_lastTransitionLeftValue = leftValue;
		m_lastTransitionRightValue = rightValue;
		m_lastTransitionPassed = conditionsPassed;
		m_lastTransitionWaitBlocked = false;
		if (!conditionsPassed)
		{
			m_lastTransitionBlockedReason = operandsResolved
				? "Condition failed after evaluating the transition operands"
				: "Condition could not be fully evaluated because one or more bindings were unavailable";
			m_lastTransitionDebug = operandsResolved
				? "Checked " + transition.from + " -> " + transition.to + " and condition failed: "
					+ m_lastTransitionLeftOperandText + " "
					+ ComparatorToString(transition.condition.comparator) + " "
					+ m_lastTransitionRightOperandText
				: "Checked " + transition.from + " -> " + transition.to
					+ " but a condition binding could not be resolved";
			continue;
		}
		if (FireTransition(transition, partitionLane))
			return true;
	}
	return false;
}

bool EntityStateMachine::EvaluateTransitionConditions(
	const Transition& transition,
	const Entity& owner,
	float& leftValue,
	float& rightValue,
	bool& operandsResolved)
{
	// Every condition must resolve both operands and pass its comparison.
	// Resolution is tracked separately so diagnostics can explain the failure.
	bool conditionsPassed = true;
	const std::vector<Condition>& conditions = transition.conditions.empty()
		? std::vector<Condition>{ transition.condition }
		: transition.conditions;

	for (std::size_t conditionIndex = 0; conditionIndex < conditions.size(); ++conditionIndex)
	{
		const Condition& condition = conditions[conditionIndex];

		// Resolve both sides independently before comparing them.
		float conditionLeftValue = 0.0f;
		float conditionRightValue = 0.0f;
		const bool leftResolved = ResolveOperand(condition.left, owner, conditionLeftValue);
		const bool rightResolved = ResolveOperand(condition.right, owner, conditionRightValue);
		const bool conditionResolved = leftResolved && rightResolved;

		operandsResolved = operandsResolved && conditionResolved;
		const bool comparisonPassed = conditionResolved
			&& Compare(conditionLeftValue, conditionRightValue, condition.comparator);
		conditionsPassed = conditionsPassed && comparisonPassed;

		// The UI displays the first condition as the representative condition, while
		// the aggregate result above still includes every condition.
		if (conditionIndex == 0)
		{
			leftValue = conditionLeftValue;
			rightValue = conditionRightValue;
			m_lastTransitionLeftOperandText = OperandToString(condition.left);
			m_lastTransitionRightOperandText = OperandToString(condition.right);
			m_lastTransitionComparator = condition.comparator;
		}
	}

	return conditionsPassed;
}

bool EntityStateMachine::FireTransition(const Transition& transition, bool partitionLane)
{
	assert(!transition.from.empty());
	assert(!transition.to.empty());

	// Step 1: resolve the destination before changing the current state. This
	// keeps malformed transitions from leaving the machine in a half-state.
	const State* targetState = FindState(transition.to);
	const int targetClipIndex = targetState ? ResolveAnimationClipForEntry(*targetState) : -1;
	if (!targetState || (targetClipIndex < 0 && (!m_animator || !targetState->useTransformAnimation))
		|| (targetState->useAnimationPartition && targetClipIndex < 0))
	{
		m_lastResolvedTargetState = transition.to;
		m_lastResolvedTargetClipIndex = targetClipIndex;
		m_lastResolvedTargetFound = false;
		m_lastTransitionBlockedReason = "Target state/clip was invalid";
		m_lastTransitionDebug = "Transition passed but target state/clip was invalid for "
			+ transition.from + " -> " + transition.to;
		return false;
	}
	assert(!targetState->name.empty());

	// Step 2: record the successful transition for diagnostics before playback
	// changes the animator's active clip.
	m_lastTransitionDebug = "Transition fired: " + transition.from + " -> " + transition.to + " because "
		+ m_lastTransitionLeftOperandText + " "
		+ ComparatorToString(transition.condition.comparator) + " "
		+ m_lastTransitionRightOperandText;
	m_lastResolvedTargetState = targetState->name;
	m_lastResolvedTargetClipIndex = targetClipIndex;
	m_lastResolvedTargetFound = true;

	// Partition states run on the overlay lane. Normal states run on the base
	// lane, which continues evaluating locomotion transitions independently.
	if (targetState->useAnimationPartition)
	{
		PlayPartitionAnimation(*targetState, targetClipIndex, transition.blendSeconds);
		ActivateState(transition.to, true);
		m_partitionTransitionCooldown = 0.15f;
	}
	else if (partitionLane)
	{
		if (m_animator)
		{
			m_animator->ClearPartition(transition.blendSeconds);
			if (targetState->name != m_currentState)
				PlayBaseAnimation(targetClipIndex, transition.blendSeconds);
		}
		m_partitionState.clear();
		m_partitionDesiredState.clear();
		m_partitionStateElapsed = 0.0f;
		m_partitionTransitionCooldown = 0.0f;
		if (targetState->name != m_currentState)
			ActivateState(transition.to, false);
		m_transitionCooldown = 0.15f;
	}
	else
	{
		if (m_animator)
			PlayBaseAnimation(targetClipIndex, transition.blendSeconds);
		ActivateState(transition.to, false);
		m_transitionCooldown = 0.15f;
	}

	m_lastTransitionBlockedReason.clear();
	return true;
}

// -----------------------------------------------------------------------------
// State editing.
// -----------------------------------------------------------------------------

void EntityStateMachine::SetInitialState(const std::string& stateName)
{
	if (const State* state = FindState(stateName))
	{
		m_initialState = state->name;
		// Apply the saved/editor-selected state immediately. Scene FirstFrame will
		// restart it again at the play boundary, guaranteeing a clean session.
		StartInitialState(false, false);
	}
}

void EntityStateMachine::SetDesiredState(const std::string& stateName)
{
	if (stateName.empty())
		return;
	if (const State* state = FindState(stateName))
	{
		if (state->useAnimationPartition)
		{
			m_partitionDesiredState = stateName;
			m_desiredStatePending = false;
		}
		else
		{
			m_desiredState = stateName;
			m_partitionDesiredState.clear();
			m_desiredStatePending = true;
		}
	}
}

void EntityStateMachine::SetCurrentStateLooping(bool loop)
{
	const std::string activeState = m_partitionState.empty() ? m_currentState : m_partitionState;
	for (State& state : m_states)
		if (state.name == activeState)
		{
			state.loop = loop;
			break;
		}
	if (m_animator)
	{
		if (!m_partitionState.empty())
			m_animator->SetPartitionLooping(loop);
		else
			m_animator->SetLooping(loop);
	}
}

bool EntityStateMachine::AddState(std::string name, std::string animationName, bool blocksMovement, bool blocksInput,
	bool useAnimationSequence, std::vector<std::string> animationSequence, bool waitForCompletion, bool loop)
{
	if (name.empty() || FindState(name))
	{
		return false;
	}
	if (!CanonicalizeAnimationReference(animationName))
		return false;
	for (std::string& animation : animationSequence)
	{
		if (!CanonicalizeAnimationReference(animation))
			return false;
	}
	if (useAnimationSequence && animationSequence.empty())
		return false;
	if (animationName.empty() && !animationSequence.empty())
		animationName = animationSequence.front();

	// A graph with states should always have a usable startup state. The editor
	// can still replace this choice explicitly through SetInitialState().
	if (m_states.empty())
		m_initialState = name;
	State state;
	state.name = std::move(name);
	state.animationName = std::move(animationName);
	state.useAnimationSequence = useAnimationSequence;
	state.animationSequence = std::move(animationSequence);
	state.blocksMovement = blocksMovement;
	state.blocksInput = blocksInput;
	state.waitForCompletion = waitForCompletion;
	state.loop = loop;
	m_states.push_back(std::move(state));
	return true;
}

bool EntityStateMachine::UpdateState(std::size_t index, std::string name, std::string animationName, bool blocksMovement, bool blocksInput,
	bool useAnimationSequence, std::vector<std::string> animationSequence, bool waitForCompletion, bool loop)
{
	if (index >= m_states.size() || name.empty())
	{
		return false;
	}

	for (std::size_t stateIndex = 0; stateIndex < m_states.size(); ++stateIndex)
	{
		if (stateIndex != index && m_states[stateIndex].name == name)
		{
			return false;
		}
	}
	if (!CanonicalizeAnimationReference(animationName))
		return false;
	for (std::string& animation : animationSequence)
	{
		if (!CanonicalizeAnimationReference(animation))
			return false;
	}
	if (useAnimationSequence && animationSequence.empty())
		return false;
	if (animationName.empty() && !animationSequence.empty())
		animationName = animationSequence.front();

	const std::string previousName = m_states[index].name;
	const std::string updatedName = name;
	State updatedState;
	updatedState.name = std::move(name);
	updatedState.animationName = std::move(animationName);
	updatedState.useAnimationSequence = useAnimationSequence;
	updatedState.animationSequence = std::move(animationSequence);
	updatedState.blocksMovement = blocksMovement;
	updatedState.blocksInput = blocksInput;
	updatedState.waitForCompletion = waitForCompletion;
	updatedState.loop = loop;
	updatedState.soundEvents = m_states[index].soundEvents;
	updatedState.transformAnimationName = m_states[index].transformAnimationName;
	updatedState.useTransformAnimation = m_states[index].useTransformAnimation;
	updatedState.transformStartPosition = m_states[index].transformStartPosition;
	updatedState.transformEndPosition = m_states[index].transformEndPosition;
	updatedState.transformStartRotation = m_states[index].transformStartRotation;
	updatedState.transformEndRotation = m_states[index].transformEndRotation;
	updatedState.transformStartScale = m_states[index].transformStartScale;
	updatedState.transformEndScale = m_states[index].transformEndScale;
	updatedState.transformDuration = m_states[index].transformDuration;
	updatedState.useAnimationPartition = m_states[index].useAnimationPartition;
	updatedState.partitionBoneName = m_states[index].partitionBoneName;
	updatedState.partitionBelow = m_states[index].partitionBelow;
	m_states[index] = std::move(updatedState);
	m_animationSequenceIndices.erase(previousName);
	if (m_initialState == previousName)
		m_initialState = updatedName;
	if (m_currentState == previousName)
		m_currentState = updatedName;
	if (m_partitionState == previousName)
		m_partitionState = updatedName;
	if (m_desiredState == previousName)
		m_desiredState = updatedName;
	if (m_partitionDesiredState == previousName)
		m_partitionDesiredState = updatedName;
	return true;
}

bool EntityStateMachine::RemoveState(std::size_t index)
{
	if (index >= m_states.size())
	{
		return false;
	}

	const std::string removedName = m_states[index].name;
	m_states.erase(m_states.begin() + static_cast<std::ptrdiff_t>(index));

	// Removing a state also removes any state references that can no longer resolve.
	if (m_initialState == removedName)
	{
		m_initialState = m_states.empty() ? std::string{} : m_states.front().name;
	}
	if (m_currentState == removedName)
	{
		m_currentState.clear();
	}
	if (m_desiredState == removedName)
	{
		m_desiredState.clear();
		m_desiredStatePending = false;
	}
	if (m_partitionState == removedName)
	{
		m_partitionState.clear();
		m_partitionStateElapsed = 0.0f;
		m_partitionTransitionCooldown = 0.0f;
		if (m_animator)
			m_animator->ClearPartition(0.0f);
	}
	if (m_partitionDesiredState == removedName)
	{
		m_partitionDesiredState.clear();
	}

	m_transitions.erase(
		std::remove_if(m_transitions.begin(), m_transitions.end(), [&](const Transition& transition)
		{
			return transition.from == removedName || transition.to == removedName;
		}),
		m_transitions.end());
	return true;
}

bool EntityStateMachine::SetStateTransform(std::size_t index, bool enabled, glm::vec3 startPosition,
	glm::vec3 endPosition, glm::vec3 startRotation, glm::vec3 endRotation,
	glm::vec3 startScale, glm::vec3 endScale, float duration)
{
	if (index >= m_states.size() || !std::isfinite(duration) || duration <= 0.0f)
		return false;
	State& state = m_states[index];
	state.useTransformAnimation = enabled;
	state.transformStartPosition = startPosition;
	state.transformEndPosition = endPosition;
	state.transformStartRotation = startRotation;
	state.transformEndRotation = endRotation;
	state.transformStartScale = startScale;
	state.transformEndScale = endScale;
	state.transformDuration = duration;
	return true;
}

bool EntityStateMachine::SetStateTransform(std::size_t index, std::string animationName)
{
	if (index >= m_states.size())
		return false;
	if (!animationName.empty() && !CanonicalizeAnimationReference(animationName))
		return false;
	State& state = m_states[index];
	state.transformAnimationName = std::move(animationName);
	state.useTransformAnimation = !state.transformAnimationName.empty();
	return true;
}

bool EntityStateMachine::SetStateAnimationPartition(std::size_t index, bool enabled,
	std::string boneName, bool below)
{
	if (index >= m_states.size() || (enabled && boneName.empty()))
		return false;
	m_states[index].useAnimationPartition = enabled;
	m_states[index].partitionBoneName = std::move(boneName);
	m_states[index].partitionBelow = below;
	return true;
}

bool EntityStateMachine::AddStateSoundEvent(const std::string& stateName, SoundEvent event)
{
	State* state = nullptr;

	// is there a stateName state?
	for (State& candidate : m_states)
	{
		if (candidate.name == stateName)
		{
			state = &candidate;
			break;
		}
	}

	// is the state valid, does sound exists, is frame non negative
	if (!state || event.soundName.empty() || event.frame < 0.0f || event.volume < 0.0f)
	{
		return false;
	}

	// set volume
	event.volume = std::min(event.volume, 100.0f);

	// add the event
	state->soundEvents.push_back(std::move(event));

	// Keep events in animation order so the runtime can process them from the
	// earliest frame to the latest. A stable sort preserves insertion order when
	// multiple sounds share the same frame, making their playback order predictable.
	std::stable_sort(state->soundEvents.begin(), state->soundEvents.end(), [](const SoundEvent& left, const SoundEvent& right)
	{
		return left.frame < right.frame;
	});

	return true;
}

bool EntityStateMachine::UpdateStateSoundEvent(const std::string& stateName, std::size_t eventIndex, SoundEvent event)
{
	State* state = nullptr;

	for (State& candidate : m_states)
	{
		if (candidate.name == stateName)
		{
			state = &candidate;
			break;
		}
	}

	if (!state || eventIndex >= state->soundEvents.size()
		|| event.soundName.empty() || event.frame < 0.0f || event.volume < 0.0f)
	{
		return false;
	}

	event.volume = std::min(event.volume, 100.0f);
	state->soundEvents[eventIndex] = std::move(event);

	std::stable_sort(state->soundEvents.begin(), state->soundEvents.end(), [](const SoundEvent& left, const SoundEvent& right)
	{
		return left.frame < right.frame;
	});

	return true;
}

bool EntityStateMachine::RemoveStateSoundEvent(const std::string& stateName, std::size_t eventIndex)
{
	State* state = nullptr;
	for (State& candidate : m_states)
	{
		if (candidate.name == stateName)
		{
			state = &candidate;
			break;
		}
	}
	if (!state || eventIndex >= state->soundEvents.size())
	{
		return false;
	}

	state->soundEvents.erase(state->soundEvents.begin() + static_cast<std::ptrdiff_t>(eventIndex));
	return true;
}

// -----------------------------------------------------------------------------
// Transition editing.
// -----------------------------------------------------------------------------

bool EntityStateMachine::AddTransition(std::string from, std::string to, float blendSeconds,
	bool waitForCurrentStateComplete)
{
	return AddTransition(std::move(from), std::move(to), blendSeconds,
		waitForCurrentStateComplete, Condition{});
}

bool EntityStateMachine::AddTransition(std::string from, std::string to, float blendSeconds, bool waitForCurrentStateComplete, Condition condition)
{
	std::vector<Condition> conditions{ condition };
	return AddTransition(std::move(from), std::move(to), blendSeconds, waitForCurrentStateComplete, std::move(conditions));
}

bool EntityStateMachine::AddTransition(std::string from, std::string to, float blendSeconds, bool waitForCurrentStateComplete, std::vector<Condition> conditions)
{
	if (!FindState(from) || !FindState(to) || blendSeconds < 0.0f || conditions.empty())
	{
		return false;
	}

	m_transitions.push_back({ std::move(from), std::move(to), blendSeconds, waitForCurrentStateComplete, conditions.front(), std::move(conditions) });
	return true;
}

bool EntityStateMachine::UpdateTransition(std::size_t index, std::string from, std::string to,
	float blendSeconds, bool waitForCurrentStateComplete)
{
	return UpdateTransition(index, std::move(from), std::move(to), blendSeconds,
		waitForCurrentStateComplete, Condition{});
}

bool EntityStateMachine::UpdateTransition(std::size_t index, std::string from, std::string to, float blendSeconds, bool waitForCurrentStateComplete, Condition condition)
{
	std::vector<Condition> conditions{ condition };
	return UpdateTransition(index, std::move(from), std::move(to), blendSeconds, waitForCurrentStateComplete, std::move(conditions));
}

bool EntityStateMachine::UpdateTransition(std::size_t index, std::string from, std::string to, float blendSeconds, bool waitForCurrentStateComplete, std::vector<Condition> conditions)
{
	if (index >= m_transitions.size() || !FindState(from) || !FindState(to) || blendSeconds < 0.0f || conditions.empty())
	{
		return false;
	}

	m_transitions[index] = { std::move(from), std::move(to), blendSeconds, waitForCurrentStateComplete, conditions.front(), std::move(conditions) };
	return true;
}

bool EntityStateMachine::RemoveTransition(std::size_t index)
{
	if (index >= m_transitions.size())
	{
		return false;
	}

	m_transitions.erase(m_transitions.begin() + static_cast<std::ptrdiff_t>(index));
	return true;
}

// -----------------------------------------------------------------------------
// Runtime accessors.
// -----------------------------------------------------------------------------

Animator* EntityStateMachine::GetAnimator()
{
	return m_animator.get();
}

const Animator* EntityStateMachine::GetAnimator() const
{
	return m_animator.get();
}

const std::vector<std::string>& EntityStateMachine::AnimationNames() const
{
	return m_animationNames;
}

int EntityStateMachine::FindAnimationIndex(const std::string& animationName) const
{
	const std::string requested = PortableAnimationPath(animationName);
	for (std::size_t index = 0; index < m_animationNames.size(); ++index)
	{
		if (m_animationNames[index] == animationName ||
			PortableAnimationPath(m_animationNames[index]) == requested)
		{
			return static_cast<int>(index);
		}
	}

	// Keep legacy/truncated animation references usable by matching their file
	// stem to the imported source stem. The exact source path remains preferred.
	std::string requestedStem = std::filesystem::path(animationName).stem().string();
	std::transform(requestedStem.begin(), requestedStem.end(), requestedStem.begin(),
		[](unsigned char character) { return static_cast<char>(std::tolower(character)); });
	if (!requestedStem.empty())
	{
		for (std::size_t index = 0; index < m_animationNames.size(); ++index)
		{
			std::string sourceStem = std::filesystem::path(m_animationNames[index]).stem().string();
			std::transform(sourceStem.begin(), sourceStem.end(), sourceStem.begin(),
				[](unsigned char character) { return static_cast<char>(std::tolower(character)); });
			if (sourceStem == requestedStem
				|| sourceStem.rfind(requestedStem, 0) == 0
				|| (sourceStem.size() > requestedStem.size()
					&& sourceStem.compare(sourceStem.size() - requestedStem.size(), requestedStem.size(), requestedStem) == 0
					&& sourceStem[sourceStem.size() - requestedStem.size() - 1] == '_'))
				return static_cast<int>(index);
		}
	}
	return -1;
}

const std::vector<EntityStateMachine::State>& EntityStateMachine::States() const
{
	return m_states;
}

const std::vector<EntityStateMachine::Transition>& EntityStateMachine::Transitions() const
{
	return m_transitions;
}

const std::vector<EntityStateMachine::Condition>& EntityStateMachine::Conditions(const Transition& transition) const
{
	return transition.conditions;
}

const std::string& EntityStateMachine::InitialState() const
{
	return m_initialState;
}

const std::string& EntityStateMachine::CurrentState() const
{
	return m_currentState;
}

const std::string& EntityStateMachine::DesiredState() const
{
	return m_desiredState;
}

bool EntityStateMachine::CurrentStateLockedUntilComplete() const
{
	return CurrentStateWaitsForCompletion() && !CurrentStateCanTransitionOut();
}

bool EntityStateMachine::CurrentStateWaitsForCompletion() const
{
	const State* state = FindCurrentState();
	return state && state->waitForCompletion;
}

float EntityStateMachine::CurrentStateElapsedSeconds() const
{
	return m_partitionState.empty() ? m_currentStateElapsed : m_partitionStateElapsed;
}

float EntityStateMachine::CurrentStateClipDurationSeconds() const
{
	if (!m_animator)
	{
		return 0.0f;
	}

	const State* state = FindCurrentState();
	if (!state)
	{
		return 0.0f;
	}

	const int activeClip = m_partitionState.empty()
		? m_animator->BaseClipIndex() : m_animator->PartitionClipIndex();
	const int clipIndex = activeClip >= 0 ? activeClip : ResolveAnimationClipIndex(*state);
	return clipIndex >= 0 ? m_animator->ClipDuration(clipIndex) : 0.0f;
}

float EntityStateMachine::CurrentStateSecondsUntilUnlock() const
{
	if (!CurrentStateWaitsForCompletion())
	{
		return 0.0f;
	}

	const float clipDuration = CurrentStateClipDurationSeconds();
	if (clipDuration <= 0.0f)
	{
		return 0.0f;
	}

	return std::max(0.0f, clipDuration - CurrentStateElapsedSeconds());
}


bool EntityStateMachine::CurrentStateBlocksMovement() const
{
	const State* baseState = FindState(m_currentState);
	const State* partitionState = FindState(m_partitionState);
	return (baseState && baseState->blocksMovement)
		|| (partitionState && partitionState->blocksMovement);
}

bool EntityStateMachine::CurrentStateBlocksInput() const
{
	const State* baseState = FindState(m_currentState);
	const State* partitionState = FindState(m_partitionState);
	return (baseState && baseState->blocksInput)
		|| (partitionState && partitionState->blocksInput);
}

// -----------------------------------------------------------------------------
// Debug and inspection data.
// -----------------------------------------------------------------------------

std::string EntityStateMachine::LastTransitionDebug() const
{
	return m_lastTransitionDebug;
}

const std::string& EntityStateMachine::LastTransitionFrom() const
{
	return m_lastTransitionFrom;
}

const std::string& EntityStateMachine::LastTransitionTo() const
{
	return m_lastTransitionTo;
}

const std::string& EntityStateMachine::LastTransitionLeftOperandText() const
{
	return m_lastTransitionLeftOperandText;
}

const std::string& EntityStateMachine::LastTransitionRightOperandText() const
{
	return m_lastTransitionRightOperandText;
}

std::string EntityStateMachine::LastTransitionComparatorText() const
{
	return ComparatorToString(m_lastTransitionComparator);
}

float EntityStateMachine::LastTransitionLeftValue() const
{
	return m_lastTransitionLeftValue;
}

float EntityStateMachine::LastTransitionRightValue() const
{
	return m_lastTransitionRightValue;
}

bool EntityStateMachine::LastTransitionPassed() const
{
	return m_lastTransitionPassed;
}

bool EntityStateMachine::LastTransitionWaitBlocked() const
{
	return m_lastTransitionWaitBlocked;
}

const std::string& EntityStateMachine::LastTransitionBlockedReason() const
{
	return m_lastTransitionBlockedReason;
}

const std::string& EntityStateMachine::LastResolvedTargetState() const
{
	return m_lastResolvedTargetState;
}

int EntityStateMachine::LastResolvedTargetClipIndex() const
{
	return m_lastResolvedTargetClipIndex;
}

bool EntityStateMachine::LastResolvedTargetFound() const
{
	return m_lastResolvedTargetFound;
}

// -----------------------------------------------------------------------------
// String helpers for UI and diagnostics.
// -----------------------------------------------------------------------------

const char* EntityStateMachine::ComparatorToString(Comparator comparator)
{
	switch (comparator)
	{
	case Comparator::NotEqual:
		return "!=";
	case Comparator::Greater:
		return ">";
	case Comparator::Less:
		return "<";
	case Comparator::GreaterEqual:
		return ">=";
	case Comparator::LessEqual:
		return "<=";
	case Comparator::Equal:
	default:
		return "==";
	}
}

std::string EntityStateMachine::OperandToString(const Operand& operand)
{
	if (operand.type == OperandType::Constant)
	{
		std::ostringstream value;
		value << operand.constantValue;
		return value.str();
	}

	const std::string sourceName = operand.componentName.empty()
		? "Entity"
		: operand.componentName;
	const std::string memberName = operand.memberName.empty()
		? "<unbound>"
		: operand.memberName;
	return sourceName + "." + memberName;
}

// -----------------------------------------------------------------------------
// Internal state management.
// -----------------------------------------------------------------------------

void EntityStateMachine::StartInitialState(bool playSoundEvents, bool advanceAnimationSequence)
{
	const State* initialState = FindState(m_initialState);
	if (!initialState)
	{
		return;
	}

	const int clipIndex = advanceAnimationSequence
		? ResolveAnimationClipForEntry(*initialState)
		: ResolveAnimationClipIndex(State{ initialState->name,
			initialState->useAnimationSequence && !initialState->animationSequence.empty()
				? initialState->animationSequence.front() : initialState->animationName });
	const bool hasTransformClip = !initialState->transformAnimationName.empty()
		&& FindAnimationIndex(initialState->transformAnimationName) >= 0;
	if (clipIndex < 0 && m_animator && !hasTransformClip)
	{
		Root::Current().Debugger().LogTagged(
			Debug::Severity::Warning,
			"Animation",
			"Initial state '" + initialState->name + "' could not resolve animation clip '"
			+ initialState->animationName + "'.");
		return;
	}

	m_currentState.clear();
	m_desiredState.clear();
	m_desiredStatePending = false;
	m_partitionState.clear();
	m_partitionDesiredState.clear();
	m_transitionCooldown = 0.0f;
	m_partitionTransitionCooldown = 0.0f;
	m_currentStateElapsed = 0.0f;
	m_partitionStateElapsed = 0.0f;
	m_currentStateLockedUntilComplete = false;
	if (!m_animator)
	{
		return;
	}

	m_animator->SetLooping(initialState->loop);
	m_animator->Restart(clipIndex);
	if (initialState->useAnimationPartition)
	{
		m_partitionState = initialState->name;
		m_partitionDesiredState = initialState->name;
		m_animator->PlayPartition(clipIndex, initialState->partitionBoneName,
			initialState->partitionBelow, 0.0f, initialState->loop);
	}
	else
	{
		m_currentState = initialState->name;
		m_desiredState = initialState->name;
		m_desiredStatePending = false;
	}
	if (playSoundEvents)
		PlaySoundEventsAtStateStart(*initialState);
}

void EntityStateMachine::ActivateState(const std::string& stateName, bool partitionLane)
{
	const State* state = FindState(stateName);
	if (!state)
	{
		return;
	}

	// Activation resets state-local timing. The transition evaluator owns the
	// cooldown, while the state's completion setting controls when its outgoing
	// transition conditions are allowed to be evaluated.
	if (partitionLane)
	{
		m_partitionState = state->name;
		m_partitionDesiredState = state->name;
		m_partitionStateElapsed = 0.0f;
	}
	else
	{
		m_currentState = state->name;
		m_desiredState = state->name;
		m_desiredStatePending = false;
		m_currentStateElapsed = 0.0f;
		m_currentStateLockedUntilComplete = false;
		if (m_animator)
			m_animator->SetLooping(state->loop);
	}
	PlaySoundEventsAtStateStart(*state);
}

void EntityStateMachine::PlayBaseAnimation(int clipIndex, float blendSeconds)
{
	if (!m_animator)
		return;
	m_animator->Play(clipIndex, blendSeconds);
}

void EntityStateMachine::PlayPartitionAnimation(
	const State& state, int clipIndex, float blendSeconds)
{
	if (!m_animator)
		return;
	if (!m_animator->PlayPartition(clipIndex, state.partitionBoneName,
		state.partitionBelow, blendSeconds, state.loop))
	{
		Root::Current().Debugger().LogTagged(Debug::Severity::Warning, "Animation",
			"Partition state '" + state.name + "' references an unavailable bone '"
			+ state.partitionBoneName + "'.");
	}
}

int EntityStateMachine::ResolveAnimationClipIndex(const State& state) const
{
	if (!m_animator || state.animationName.empty())
	{
		return -1;
	}
	for (std::size_t i = 0; i < m_animationNames.size(); ++i)
	{
		if (m_animationNames[i] == state.animationName)
		{
			return static_cast<int>(i);
		}
	}

	// Project files may contain an absolute path, a source-root path, or a
	// portable assets path depending on where they were authored. Match the
	// normalized portable path as well so the initial state still resolves after
	// moving the project or changing path separators.
	const std::string savedPortablePath = PortableAnimationPath(state.animationName);
	for (std::size_t i = 0; i < m_animationNames.size(); ++i)
	{
		if (PortableAnimationPath(m_animationNames[i]) == savedPortablePath)
		{
			return static_cast<int>(i);
		}
	}

	// Older instance/project data may contain a truncated or otherwise stale
	// source path. Recover those states from the state name and the imported
	// animation filename (for example, `idle` -> `drsalvador_idle.fbx`).
	std::string stateName = state.name;
	std::transform(stateName.begin(), stateName.end(), stateName.begin(),
		[](unsigned char character) { return static_cast<char>(std::tolower(character)); });
	for (std::size_t i = 0; i < m_animationNames.size(); ++i)
	{
		std::string sourceStem = std::filesystem::path(m_animationNames[i]).stem().string();
		std::transform(sourceStem.begin(), sourceStem.end(), sourceStem.begin(),
			[](unsigned char character) { return static_cast<char>(std::tolower(character)); });
		if (sourceStem == stateName
			|| (sourceStem.size() > stateName.size()
				&& sourceStem.compare(sourceStem.size() - stateName.size(), stateName.size(), stateName) == 0
				&& sourceStem[sourceStem.size() - stateName.size() - 1] == '_'))
		{
			return static_cast<int>(i);
		}
	}
	return -1;
}

int EntityStateMachine::ResolveAnimationClipForEntry(const State& state)
{
	if (state.useAnimationSequence && !state.animationSequence.empty())
	{
		std::size_t& nextIndex = m_animationSequenceIndices[state.name];
		for (std::size_t attempt = 0; attempt < state.animationSequence.size(); ++attempt)
		{
			const std::size_t sequenceIndex = (nextIndex + attempt) % state.animationSequence.size();
			const int clipIndex = ResolveAnimationClipIndex(State{ state.name, state.animationSequence[sequenceIndex] });
			if (clipIndex >= 0)
			{
				nextIndex = (sequenceIndex + 1) % state.animationSequence.size();
				return clipIndex;
			}
		}
		return -1;
	}
	return ResolveAnimationClipIndex(state);
}

bool EntityStateMachine::CanonicalizeAnimationReference(std::string& animationName) const
{
	if (animationName.empty())
		return true;

	const int animationIndex = FindAnimationIndex(animationName);
	if (animationIndex < 0)
		return false;

	animationName = m_animationNames[static_cast<std::size_t>(animationIndex)];
	return true;
}

// -----------------------------------------------------------------------------
// Transition condition evaluation and state lookups.
// -----------------------------------------------------------------------------

bool EntityStateMachine::TransitionConditionPasses(
	const Transition& transition,
	const Entity& entity,
	float& leftValue,
	float& rightValue,
	bool& operandsResolved) const
{
	const bool leftResolved = ResolveOperand(transition.condition.left, entity, leftValue);
	const bool rightResolved = ResolveOperand(transition.condition.right, entity, rightValue);
	operandsResolved = leftResolved && rightResolved;
	return operandsResolved && Compare(leftValue, rightValue, transition.condition.comparator);
}

bool EntityStateMachine::ResolveOperand(const Operand& operand, const Entity& entity, float& value) const
{
	if (operand.type == OperandType::Constant)
	{
		value = operand.constantValue;
		return true;
	}

	if (operand.memberName.empty())
	{
		return false;
	}

	if (operand.componentName.empty())
	{
		return entity.TryGetBindableValue(operand.memberName, value);
	}

	const Component* component = entity.GetComponentByName(operand.componentName);
	if (!component && operand.componentName == "Controller")
	{
		component = entity.GetComponent<Controller>();
	}

	return component && component->TryGetBindableValue(operand.memberName, value);
}

bool EntityStateMachine::Compare(float lhs, float rhs, Comparator comparator) const
{
	switch (comparator)
	{
	case Comparator::NotEqual:
		return lhs != rhs;
	case Comparator::Greater:
		return lhs > rhs;
	case Comparator::Less:
		return lhs < rhs;
	case Comparator::GreaterEqual:
		return lhs >= rhs;
	case Comparator::LessEqual:
		return lhs <= rhs;
	case Comparator::Equal:
	default:
		return lhs == rhs;
	}
}

bool EntityStateMachine::CurrentStateCanTransitionOut() const
{
	const State* state = FindCurrentState();
	if (!state || !m_animator)
	{
		return true;
	}
	const bool partitionLane = !m_partitionState.empty();
	const float elapsed = partitionLane ? m_partitionStateElapsed : m_currentStateElapsed;
	return StateCanTransitionOut(*state, elapsed, partitionLane);
}

bool EntityStateMachine::StateCanTransitionOut(
	const State& state, float elapsedSeconds, bool partitionLane) const
{
	if (!m_animator)
		return true;
	const int activeClip = partitionLane
		? m_animator->PartitionClipIndex() : m_animator->BaseClipIndex();
	const int clipIndex = activeClip >= 0 ? activeClip : ResolveAnimationClipIndex(state);
	const float clipDuration = clipIndex >= 0 ? m_animator->ClipDuration(clipIndex) : 0.0f;
	if (clipDuration <= 0.0f)
	{
		return true;
	}

	return elapsedSeconds >= clipDuration;
}

const EntityStateMachine::Transition* EntityStateMachine::FindTransition(
	const std::string& from,
	const std::string& to) const
{
	for (const Transition& transition : m_transitions)
	{
		if ((transition.from == from || transition.from == "*") && transition.to == to)
		{
			return &transition;
		}
	}

	return nullptr;
}

const EntityStateMachine::State* EntityStateMachine::FindState(const std::string& name) const
{
	for (const State& state : m_states)
	{
		if (state.name == name)
		{
			return &state;
		}
	}

	return nullptr;
}

const EntityStateMachine::State* EntityStateMachine::FindCurrentState() const
{
	return FindState(m_currentState);
}
