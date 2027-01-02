#include "Engine/Core/EntityStateMachine.h"

#include "Engine/Core/Entity.h"
#include "Engine/Core/Animation.h"
#include "Engine/Core/Controller.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/FileSystem.h"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <limits>
#include <sstream>
#include <glm/common.hpp>

namespace
{
	const Entity* ParentAtDepth(const Entity* entity, unsigned int parentDepth)
	{
		if (!parentDepth)
			return nullptr;
		for (unsigned int depth = 0; depth < parentDepth && entity; ++depth)
			entity = entity->Parent();
		return entity;
	}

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

const char* EntityStateMachine::Name() const { return "EntityStateMachine"; }
void EntityStateMachine::startUp(Entity&) {}
void EntityStateMachine::FirstFrame(Entity& entity)
{
	const bool startsAtEnd = StartInitialState();
	if (startsAtEnd || !GetAnimator())
		ApplyTransformAnimation(entity);
}

void EntityStateMachine::Update(Entity& entity, float dt)
{
	// Step 1: clear the previous frame's diagnostics and advance state timers.
	ResetTransitionDiagnostics();
	UpdateTimers(dt);

	Animator* animator = GetAnimator();
	if (!animator)
	{
		if (!ProcessDesiredStateChange())
			EvaluateTransitions(entity);
		ApplyTransformAnimation(entity);
		return;
	}

	// Capture each lane's cursor before evaluating transitions so state-local
	// timeline events only fire when that lane remains active for the full frame.
	const std::string previousBaseState = m_currentState;
	const int previousBaseClip = animator->BaseClipIndex();
	const float previousBaseTicks = animator->BaseTimeTicks();
	const std::string previousPartitionState = m_partitionState;
	const int previousPartitionClip = animator->PartitionClipIndex();
	const float previousPartitionTicks = animator->PartitionTimeTicks();

	// Explicit requests take priority; otherwise the base and partition lanes
	// evaluate their transitions independently.
	if (!ProcessDesiredStateChange() && !ProcessDesiredPartitionStateChange())
		EvaluateTransitions(entity);

	animator->Update(dt);
	ApplyTransformAnimation(entity);

	Sounds* sounds = entity.GetComponent<Sounds>();
	if (!sounds)
		return;
	const int currentBaseClip = animator->BaseClipIndex();
	if (const State* baseState = FindState(m_currentState);
		baseState && m_currentState == previousBaseState
		&& currentBaseClip == previousBaseClip
		&& currentBaseClip == ResolveAnimationClipIndex(*baseState))
	{
		sounds->PlayCrossed(baseState->name, previousBaseTicks, animator->BaseTimeTicks(),
			animator->ClipDurationTicks(currentBaseClip), animator->ClipFrameCount(currentBaseClip),
			false, baseState->soundVolume);
	}
	const int currentPartitionClip = animator->PartitionClipIndex();
	if (const State* partitionState = FindState(m_partitionState);
		partitionState && m_partitionState == previousPartitionState
		&& currentPartitionClip == previousPartitionClip
		&& currentPartitionClip == ResolveAnimationClipIndex(*partitionState))
	{
		sounds->PlayCrossed(partitionState->name, previousPartitionTicks,
			animator->PartitionTimeTicks(), animator->ClipDurationTicks(currentPartitionClip),
			animator->ClipFrameCount(currentPartitionClip), false, partitionState->soundVolume);
	}
}

void EntityStateMachine::ApplyTransformAnimation(Entity& owner)
{
	if (!m_transformAnimationEnabled)
		return;
	const State* state = FindState(m_currentState);
	if (!state || !state->useTransformAnimation)
		return;
	Animator* animator = GetAnimator();
	const bool loop = animator ? animator->BaseLooping() : state->loop;
	if (!state->transformAnimationName.empty())
	{
		glm::vec3 position;
		glm::vec3 rotation;
		glm::vec3 scale;
		if (const Animations* animations = owner.GetComponent<Animations>(); animations
			&& animations->FindTransformClip(state->transformAnimationName))
		{
			rotation = owner.Rotation();
			scale = owner.Scale();
			if (animations->EvaluateTransformClip(state->transformAnimationName,
				m_currentStateElapsed, loop, position, rotation, scale))
			{
				owner.Translate(position + m_transformAnimationOffset - owner.Position());
				owner.SetRotation(rotation);
				owner.SetScale(scale);
			}
			return;
		}
		if (!animator)
			return;
		const int clipIndex = FindAnimationIndex(state->transformAnimationName);
		if (animator->SampleClipRootTransform(clipIndex, m_currentStateElapsed, loop,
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
	if (loop)
		progress = std::fmod(std::max(0.0f, m_currentStateElapsed), duration) / duration;
	const glm::vec3 position = glm::mix(state->transformStartPosition, state->transformEndPosition, progress);
	const glm::vec3 rotation = glm::mix(state->transformStartRotation, state->transformEndRotation, progress);
	const glm::vec3 scale = glm::mix(state->transformStartScale, state->transformEndScale, progress);
	owner.Translate(position - owner.Position());
	owner.SetRotation(rotation);
	owner.SetScale(scale);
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
	if (!targetState || (targetClipIndex < 0 && GetAnimator() && !targetState->animationName.empty() && !targetState->useTransformAnimation))
	{
		return true;
	}

	// Desired-state changes bypass condition evaluation, but still use the
	// transition's configured blend time when one exists.
	const float blendSeconds = desiredTransition ? desiredTransition->blendSeconds : 0.25f;
	m_lastTransitionDebug = "Forced state change to " + m_desiredState
		+ " using blend " + std::to_string(blendSeconds);
	if (GetAnimator())
	{
		GetAnimator()->ClearPartition(blendSeconds);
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
			m_lastTransitionLeftOperandText = OperandToString(condition.left, &owner);
			m_lastTransitionRightOperandText = OperandToString(condition.right, &owner);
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
	if (!targetState || (targetClipIndex < 0 && GetAnimator() && !targetState->animationName.empty() && !targetState->useTransformAnimation)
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
		if (GetAnimator())
		{
			GetAnimator()->ClearPartition(transition.blendSeconds);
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
		if (GetAnimator())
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
		if (m_initialState != state->name)
			if (Animations* animations = Owner() ? Owner()->GetComponent<Animations>() : nullptr)
				animations->ResetPreview();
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
	if (GetAnimator())
	{
		if (!m_partitionState.empty())
			GetAnimator()->SetPartitionLooping(loop);
		else
			GetAnimator()->SetLooping(loop);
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
	updatedState.startTransformAtEnd = m_states[index].startTransformAtEnd;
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
	if (Owner() && previousName != updatedName)
		if (Sounds* sounds = Owner()->GetComponent<Sounds>())
			sounds->RenameState(previousName, updatedName);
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
	if (Owner())
		if (Sounds* sounds = Owner()->GetComponent<Sounds>())
			sounds->RemoveState(removedName);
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
		if (GetAnimator())
			GetAnimator()->ClearPartition(0.0f);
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

bool EntityStateMachine::SetStateCategory(std::size_t index, std::string category, int categoryOrder)
{
	if (index >= m_states.size() || categoryOrder < 0)
		return false;
	m_states[index].category = std::move(category);
	m_states[index].categoryOrder = categoryOrder;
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
	const Animations* animations = Owner() ? Owner()->GetComponent<Animations>() : nullptr;
	if (!animationName.empty() && !(animations && animations->FindTransformClip(animationName))
		&& !CanonicalizeAnimationReference(animationName))
		return false;
	State& state = m_states[index];
	state.transformAnimationName = std::move(animationName);
	state.useTransformAnimation = !state.transformAnimationName.empty();
	return true;
}

void EntityStateMachine::SetStateStartTransformAtEnd(std::size_t index, bool enabled)
{
	if (index < m_states.size())
		m_states[index].startTransformAtEnd = enabled;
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

bool EntityStateMachine::SetStateSoundVolume(const std::string& stateName, float volume)
{
	const auto state = std::find_if(m_states.begin(), m_states.end(), [&stateName](const State& candidate)
		{ return candidate.name == stateName; });
	if (state == m_states.end())
		return false;
	volume = std::clamp(volume, 0.0f, 100.0f);
	if (state->soundVolume == volume)
		return false;
	state->soundVolume = volume;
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
	auto* animations = Owner() ? Owner()->GetComponent<Animations>() : nullptr;
	return animations ? animations->RuntimeAnimator() : nullptr;
}

const Animator* EntityStateMachine::GetAnimator() const
{
	const auto* animations = Owner() ? Owner()->GetComponent<Animations>() : nullptr;
	return animations ? animations->RuntimeAnimator() : nullptr;
}

const std::vector<std::string>& EntityStateMachine::AnimationNames() const
{
	static const std::vector<std::string> empty;
	const auto* animations = Owner() ? Owner()->GetComponent<Animations>() : nullptr;
	return animations ? animations->Names() : empty;
}

int EntityStateMachine::FindAnimationIndex(const std::string& name) const
{
	const auto* animations = Owner() ? Owner()->GetComponent<Animations>() : nullptr;
	return animations ? animations->FindClip(name) : -1;
}

Animator* EntityStateMachine::GetEditorPreviewAnimator()
{
	auto* animations = Owner() ? Owner()->GetComponent<Animations>() : nullptr;
	if (!animations)
		return nullptr;
	const State* initial = FindState(m_initialState);
	if (!initial)
		return animations->PreviewAnimator();
	const std::string& animation = initial->useAnimationSequence && !initial->animationSequence.empty()
		? initial->animationSequence.front() : initial->animationName;
	return animations->PreviewAnimator(animations->FindClip(animation), initial->loop);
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
	const State* state = FindCurrentState();
	if (state && state->useTransformAnimation && !state->transformAnimationName.empty())
		if (const Animations* animations = Owner() ? Owner()->GetComponent<Animations>() : nullptr)
			if (const auto* clip = animations->FindTransformClip(state->transformAnimationName))
				return clip->lengthSeconds;
	if (!GetAnimator())
	{
		return 0.0f;
	}

	if (!state)
	{
		return 0.0f;
	}

	const int activeClip = m_partitionState.empty()
		? GetAnimator()->BaseClipIndex() : GetAnimator()->PartitionClipIndex();
	const int clipIndex = activeClip >= 0 ? activeClip : ResolveAnimationClipIndex(*state);
	return clipIndex >= 0 ? GetAnimator()->ClipDuration(clipIndex) : 0.0f;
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

float EntityStateMachine::Operand::SerializedValue() const
{
	return type == OperandType::ParentBinding ? static_cast<float>(parentDepth) : constantValue;
}

void EntityStateMachine::Operand::SetSerializedValue(float value)
{
	if (type != OperandType::ParentBinding)
	{
		constantValue = value;
		return;
	}
	const bool validDepth = value >= 1.0f && static_cast<double>(value) <= std::numeric_limits<unsigned int>::max()
		&& std::floor(value) == value;
	parentDepth = validDepth ? static_cast<unsigned int>(value) : 0;
}

std::string EntityStateMachine::OperandToString(const Operand& operand, const Entity* owner)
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
	if (operand.type == OperandType::PlayerBinding)
		return operand.componentName.empty() ? "Player." + memberName : "Player." + sourceName + "." + memberName;
	if (operand.type == OperandType::ParentBinding)
	{
		const Entity* parent = ParentAtDepth(owner, operand.parentDepth);
		const std::string name = parent ? std::string(parent->DisplayName()) : "<parent unavailable>";
		return operand.componentName.empty() ? name + "." + memberName : name + "." + sourceName + "." + memberName;
	}
	return sourceName + "." + memberName;
}

// -----------------------------------------------------------------------------
// Internal state management.
// -----------------------------------------------------------------------------

bool EntityStateMachine::StartInitialState(bool playSoundEvents, bool advanceAnimationSequence)
{
	const State* initialState = FindState(m_initialState);
	if (!initialState)
	{
		return false;
	}

	const int clipIndex = advanceAnimationSequence
		? ResolveAnimationClipForEntry(*initialState)
		: ResolveAnimationClipIndex(State{ initialState->name,
			initialState->useAnimationSequence && !initialState->animationSequence.empty()
				? initialState->animationSequence.front() : initialState->animationName });
	const Animations* animations = Owner() ? Owner()->GetComponent<Animations>() : nullptr;
	const auto* transformClip = animations ? animations->FindTransformClip(initialState->transformAnimationName) : nullptr;
	const bool hasTransformClip = !initialState->transformAnimationName.empty()
		&& (transformClip || FindAnimationIndex(initialState->transformAnimationName) >= 0);
	if (clipIndex < 0 && GetAnimator() && !initialState->animationName.empty() && !hasTransformClip)
	{
		Root::Current().Debugger().LogTagged(
			Debug::Severity::Warning,
			"Animation",
			"Initial state '" + initialState->name + "' could not resolve animation clip '"
			+ initialState->animationName + "'.");
		return false;
	}

	const bool startsAtEnd = initialState->startTransformAtEnd && !initialState->loop
		&& initialState->useTransformAnimation && !initialState->useAnimationPartition
		&& transformClip && !transformClip->keyframes.empty();
	m_currentState.clear();
	m_desiredState.clear();
	m_desiredStatePending = false;
	m_partitionState.clear();
	m_partitionDesiredState.clear();
	m_transitionCooldown = 0.0f;
	m_partitionTransitionCooldown = 0.0f;
	m_currentStateElapsed = startsAtEnd ? transformClip->lengthSeconds : 0.0f;
	m_partitionStateElapsed = 0.0f;
	m_currentStateLockedUntilComplete = false;
	if (GetAnimator())
	{
		GetAnimator()->SetLooping(initialState->loop);
		GetAnimator()->Restart(clipIndex);
	}
	if (GetAnimator() && initialState->useAnimationPartition && clipIndex >= 0)
	{
		m_partitionState = initialState->name;
		m_partitionDesiredState = initialState->name;
		GetAnimator()->PlayPartition(clipIndex, initialState->partitionBoneName,
			initialState->partitionBelow, 0.0f, initialState->loop);
	}
	else
	{
		m_currentState = initialState->name;
		m_desiredState = initialState->name;
		m_desiredStatePending = false;
	}
	if (playSoundEvents && !startsAtEnd)
		if (Sounds* sounds = Owner() ? Owner()->GetComponent<Sounds>() : nullptr)
			sounds->PlayAtStateStart(initialState->name, false, initialState->soundVolume);
	return startsAtEnd;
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
		if (GetAnimator())
			GetAnimator()->SetLooping(state->loop);
	}
	if (Sounds* sounds = Owner() ? Owner()->GetComponent<Sounds>() : nullptr)
		sounds->PlayAtStateStart(state->name, false, state->soundVolume);
}

void EntityStateMachine::PlayBaseAnimation(int clipIndex, float blendSeconds)
{
	if (!GetAnimator())
		return;
	GetAnimator()->Play(clipIndex, blendSeconds);
}

void EntityStateMachine::PlayPartitionAnimation(
	const State& state, int clipIndex, float blendSeconds)
{
	if (!GetAnimator())
		return;
	if (!GetAnimator()->PlayPartition(clipIndex, state.partitionBoneName,
		state.partitionBelow, blendSeconds, state.loop))
	{
		Root::Current().Debugger().LogTagged(Debug::Severity::Warning, "Animation",
			"Partition state '" + state.name + "' references an unavailable bone '"
			+ state.partitionBoneName + "'.");
	}
}

int EntityStateMachine::ResolveAnimationClipIndex(const State& state) const
{
	const auto& names = AnimationNames();
	if (names.empty() || state.animationName.empty())
	{
		return -1;
	}
	for (std::size_t i = 0; i < names.size(); ++i)
	{
		if (names[i] == state.animationName)
		{
			return static_cast<int>(i);
		}
	}

	// Project files may contain an absolute path, a source-root path, or a
	// portable assets path depending on where they were authored. Match the
	// normalized portable path as well so the initial state still resolves after
	// moving the project or changing path separators.
	const std::string savedPortablePath = PortableAnimationPath(state.animationName);
	for (std::size_t i = 0; i < names.size(); ++i)
	{
		if (PortableAnimationPath(names[i]) == savedPortablePath)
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
	for (std::size_t i = 0; i < names.size(); ++i)
	{
		std::string sourceStem = std::filesystem::path(names[i]).stem().string();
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
	if (animationName.empty() || AnimationNames().empty())
		return true;

	const int animationIndex = FindAnimationIndex(animationName);
	if (animationIndex < 0)
		return false;

	animationName = AnimationNames()[static_cast<std::size_t>(animationIndex)];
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

	const Entity* source = &entity;
	if (operand.type == OperandType::PlayerBinding)
	{
		const Scene* scene = Root::HasCurrent() ? Root::Current().Scenes().ActiveLevel() : nullptr;
		source = scene ? scene->PlayerEntity() : nullptr;
	}
	else if (operand.type == OperandType::ParentBinding)
		source = ParentAtDepth(&entity, operand.parentDepth);
	if (!source)
		return false;

	if (operand.componentName.empty())
	{
		return source->TryGetBindableValue(operand.memberName, value);
	}

	if (operand.componentName == Entity::PhysicsBindingSource)
		return source->TryGetPhysicsBindableValue(operand.memberName, value);

	const Component* component = source->GetComponentByName(operand.componentName);
	if (!component && operand.componentName == "Controller")
	{
		component = source->GetComponent<Controller>();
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
	if (!state)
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
	if (state.useTransformAnimation && !state.transformAnimationName.empty())
		if (const Animations* animations = Owner() ? Owner()->GetComponent<Animations>() : nullptr)
			if (const auto* clip = animations->FindTransformClip(state.transformAnimationName))
				return elapsedSeconds >= clip->lengthSeconds;
	if (!GetAnimator())
		return true;
	const int activeClip = partitionLane
		? GetAnimator()->PartitionClipIndex() : GetAnimator()->BaseClipIndex();
	const int clipIndex = activeClip >= 0 ? activeClip : ResolveAnimationClipIndex(state);
	const float clipDuration = clipIndex >= 0 ? GetAnimator()->ClipDuration(clipIndex) : 0.0f;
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
