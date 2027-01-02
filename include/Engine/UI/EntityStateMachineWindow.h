#pragma once

#include "Engine/Core/EntityStateMachine.h"
#include <imgui.h>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>
#include <cstring>
#include <cstddef>
#include <filesystem>

class Entity;

struct EntityStateBindingSource
{
	std::string componentName;
	std::string label;
	std::vector<BindableMember> members;
	EntityStateMachine::OperandType type;
	unsigned int parentDepth = 0;
	const Entity* parent = nullptr;

	bool MatchesScope(const EntityStateMachine::Operand& operand) const
	{
		return type == operand.type
			&& (type != EntityStateMachine::OperandType::ParentBinding || parentDepth == operand.parentDepth);
	}
};

struct EntityStateMachineMediaUiState
{
	const Entity* entity = nullptr;
	unsigned int entityId = 0;
	std::string initialState;
	int previewStateIndex = -1;
	int previewFrame = 0;
	bool previewPlaying = false;
	int previewPlaybackBaseClip = -1;
	int previewPlaybackOverlayClip = -1;
	bool previewPartitionEnabled = false;
	std::string previewPartitionStateName;
	std::string previewPartitionBaseAnimation;
	std::string previewAnimationName;
	std::string positionAnimationName;
	char newPositionAnimationName[96] = "New Animation";
	float newPositionAnimationLength = 1.0f;
	bool newPositionAnimationHasRotation = false;
	float positionAnimationTime = 0.0f;
	bool positionAnimationPlaying = false;
	bool draggingPositionTimeline = false;
	int selectedPositionKeyframe = -1;
	bool showSoundControls = true;
	bool previewSoundTimelineInitialized = false;
	float previewSoundPreviousTicks = 0.0f;
	std::string previewSoundStateName;
	int draggingSoundTimelineEvent = -1;
	int draggedSoundTimelineFrame = 0;
	bool draggingPreviewPlayhead = false;
	bool soundEventWindowOpen = false;
	bool soundBrowserOpen = false;
	std::string soundBrowserDirectory;
	std::string soundBrowserSelectedFile;
	std::string soundPreviewAudioKey;
	int selectedSoundEventIndex = -1;
	int soundEventFrame = 0;
	float soundEventVolume = 100.0f;
	std::string soundEventSoundPath;
	bool soundEventRandomSample = false;
	int selectedSoundStateIndex = -1;
};

struct EntityStateMachineUiState
{
	bool initialized = false;
	char transitionFromState[64] = "";
	char transitionToState[64] = "";
	char transitionFilterFromState[64] = "";
	char transitionFilterToState[64] = "";
	std::map<std::string, bool> visibleStateTransitions;
	std::map<std::string, bool> expandedStateCategories;
	std::map<std::string, int> stateCategories;
	char newStateCategory[64] = "";
	bool addStateCategoryPopup = false;
	char editingStateCategory[64] = "";
	char stateCategoryEditName[64] = "";
	bool editStateCategoryPopup = false;
	bool showIncomingTransitions = true;
	bool showOutgoingTransitions = true;
	float transitionBlendSeconds = 0.25f;
	bool transitionWaitForCurrentStateComplete = false;
	bool addStatePopupInitialized = false;
	bool editStatePopupRequested = false;
	int editingStateIndex = -1;
	char stateEditName[64] = "";
	std::string stateEditAnimationName;
	bool stateEditBlocksMovement = false;
	bool stateEditBlocksInput = false;
	bool stateEditWaitForCompletion = false;
	bool stateEditLoop = true;
	bool stateEditAnimationSelectionChanged = false;
	bool stateEditUseAnimationSequence = false;
	bool stateEditUseAnimationPartition = false;
	std::string stateEditPartitionBoneName;
	bool stateEditPartitionBelow = true;
	std::string stateEditTransformAnimationName;
	std::vector<std::string> stateEditAnimationSequence;
	std::string stateEditError;
	bool addTransitionPopupInitialized = false;
	bool editTransitionPopupRequested = false;
	bool transitionListNeedsRefresh = false;
	int editingTransitionIndex = -1;
	std::map<std::string, bool> expandedTransitionConditions;
	std::vector<EntityStateMachine::Condition> conditions;
};

class EntityStateMachineWindow
{
public:
	// Draws the Edit State popup. Returns true when state-dependent UI should
	// refresh after the popup commits a change.
	bool DrawStateEditPopup(
		EntityStateMachine& machine,
		EntityStateMachineUiState& ui,
		const std::vector<EntityStateMachine::State>& states,
		const std::vector<EntityStateMachine::Transition>& transitions,
		const std::vector<std::string>& animationNames);
	void DrawTransitionOverview(
		const std::vector<EntityStateMachine::Transition>& transitions,
		const std::vector<EntityStateBindingSource>& bindingSources,
		EntityStateMachineUiState& ui, const Entity* owner);
	static void DrawSoundEventOverview(const Sounds& sounds,
		const std::vector<EntityStateMachine::State>& states,
		EntityStateMachineMediaUiState& ui);
	void DrawStateOverview(
		EntityStateMachine& machine,
		const std::vector<EntityStateMachine::State>& states,
		EntityStateMachineUiState& ui);
	static bool DrawAnimationOverview(
		Animations& animations, EntityStateMachine* machine, Sounds* sounds,
		const std::vector<EntityStateMachine::State>& states,
		EntityStateMachineMediaUiState& ui);
	void DrawTransitionEndpoints(
		const std::vector<EntityStateMachine::State>& states,
		EntityStateMachineUiState& ui);
	void DrawTransitionConditionControls(EntityStateMachineUiState& ui);
	bool DrawTransitionCommitControls(EntityStateMachine& machine, EntityStateMachineUiState& ui);
	void DrawTransitionEditor(EntityStateMachine& machine,
		const std::vector<EntityStateMachine::State>& states,
		const std::vector<EntityStateBindingSource>& bindingSources,
		EntityStateMachineUiState& ui);
	void DrawTransitionPopup(EntityStateMachine& machine,
		const std::vector<EntityStateMachine::State>& states,
		const std::vector<EntityStateBindingSource>& bindingSources,
		EntityStateMachineUiState& ui);
	bool DrawRemoveCondition(const EntityStateMachineUiState& ui);
	bool DrawConditionEditor(EntityStateMachine::Condition& condition,
		const std::vector<EntityStateBindingSource>& bindingSources,
		bool booleanCondition,
		EntityStateMachineUiState& ui,
		std::size_t conditionIndex, const Entity* owner);
	static void DrawOperandEditor(const char* label, EntityStateMachine::Operand& operand,
		const std::vector<EntityStateBindingSource>& sources, bool booleanConstant = false,
		bool horizontal = false, bool drawType = true, bool drawValue = true);
	static std::string ConditionToText(
		const EntityStateMachine::Condition& condition,
		const std::vector<EntityStateBindingSource>& bindingSources, const Entity* owner);
	static void DrawComparator(EntityStateMachine::Condition& condition, bool booleanCondition);
	static bool IsBooleanCondition(const EntityStateMachine::Condition& condition,
		const std::vector<EntityStateBindingSource>& sources);
	static std::vector<EntityStateBindingSource> BuildBindingSources(Entity* owner);

	bool BeginPopup(EntityStateMachine& machine);
	void EndPopup(EntityStateMachine& machine);
	void Draw(EntityStateMachine& machine);
	static bool DrawMedia(Entity& owner, EntityStateMachineMediaUiState& ui, bool allowRemoval);

	static void CopyStateName(char* destination, std::size_t destinationSize, const std::string& value)
	{
		std::strncpy(destination, value.c_str(), destinationSize - 1);
		destination[destinationSize - 1] = '\0';
	}

	static bool HasStateName(const std::vector<EntityStateMachine::State>& states, const char* name)
	{
		if (!name || name[0] == '\0')
			return false;
		for (const EntityStateMachine::State& state : states)
			if (state.name == name)
				return true;
		return false;
	}

	static std::string AnimationFileName(const std::string& animationPath)
	{
		const std::size_t separator = animationPath.find_last_of("/\\");
		return separator == std::string::npos ? animationPath : animationPath.substr(separator + 1);
	}

	static bool DrawAnimationSelector(const std::vector<std::string>& animationNames,
		std::string& selectedAnimation, const Animations* animations = nullptr,
		std::string* selectedTransform = nullptr);

	void InitializeState(EntityStateMachineUiState& ui, const std::vector<EntityStateMachine::State>& states) const
	{
		if (!ui.initialized)
		{
			ui.stateEditName[0] = '\0';
			ui.transitionFromState[0] = '\0';
			ui.transitionToState[0] = '\0';
			ui.transitionFilterFromState[0] = '\0';
			ui.transitionFilterToState[0] = '\0';
			ui.visibleStateTransitions.clear();
			ui.showIncomingTransitions = true;
			ui.showOutgoingTransitions = true;
			ui.expandedTransitionConditions.clear();
			ui.initialized = true;
		}

		auto copyName = [](char* destination, std::size_t size, const std::string& value)
		{
			std::strncpy(destination, value.c_str(), size - 1);
			destination[size - 1] = '\0';
		};
		if (ui.stateEditName[0] == '\0' && !states.empty())
			copyName(ui.stateEditName, sizeof(ui.stateEditName), states.front().name);
		if (ui.transitionFromState[0] == '\0' && !states.empty())
			copyName(ui.transitionFromState, sizeof(ui.transitionFromState), states.front().name);
		if (ui.transitionToState[0] == '\0' && states.size() > 1)
			copyName(ui.transitionToState, sizeof(ui.transitionToState), states[1].name);
	}

	void Open(EntityStateMachine& machine);
	void Close();
	bool OpenRequested() const { return m_openRequested; }
	EntityStateMachineUiState& StateFor(EntityStateMachine& machine) { return m_states[&machine]; }
	void Forget(EntityStateMachine& machine) { m_states.erase(&machine); }

private:
	using StateMap = std::unordered_map<EntityStateMachine*, EntityStateMachineUiState>;
	StateMap m_states;
	bool m_openRequested = false;
	bool m_popupOpenRequested = false;
	bool m_popupOpen = true;
	EntityStateMachine* m_machine = nullptr;
};
