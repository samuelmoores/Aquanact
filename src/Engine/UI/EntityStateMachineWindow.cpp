#include "Engine/UI/EntityStateMachineWindow.h"
#include "Engine/UI/EntityWindow.h"
#include "Engine/UI/EngineGuiWidgets.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/ProjectManager.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <cctype>

namespace
{
	std::string NormalizedBindableTypeName(const BindableMember& member)
	{
		std::string typeName = member.typeName;
		std::transform(typeName.begin(), typeName.end(), typeName.begin(),
			[](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
		return typeName;
	}

	std::vector<BindableMember> EntityStateConditionMembers(const std::vector<BindableMember>& members)
	{
		std::vector<BindableMember> result;
		for (const BindableMember& member : members)
		{
			const std::string typeName = NormalizedBindableTypeName(member);
			if (typeName == "bool" || typeName == "int" || typeName == "float" || typeName == "double")
				result.push_back(member);
		}
		return result;
	}
}

void EntityStateMachineWindow::Open(EntityStateMachine& machine)
{
	m_machine = &machine;
	m_openRequested = true;
	m_popupOpenRequested = true;
}

void EntityStateMachineWindow::Close()
{
	m_openRequested = false;
	m_popupOpenRequested = false;
	m_popupOpen = false;
	m_machine = nullptr;
}

bool EntityStateMachineWindow::BeginPopup(EntityStateMachine& machine)
{
	if (m_machine != &machine)
		return false;

	if (m_popupOpenRequested)
	{
		ImGui::OpenPopup("State Machine##AquanactEntityStateMachine");
		float windowWidth = 520.0f;
		for (const EntityStateMachine::State& state : machine.States())
			if (!state.category.empty())
				windowWidth = std::max(windowWidth, ImGui::CalcTextSize(state.category.c_str()).x
					+ ImGui::GetFrameHeight() + ImGui::GetStyle().FramePadding.x * 2.0f + 360.0f);
		ImGui::SetNextWindowSize(ImVec2(windowWidth, 320.0f), ImGuiCond_Always);
		m_popupOpenRequested = false;
	}

	m_popupOpen = true;
	const bool visible = ImGui::BeginPopupModal(
		"State Machine##AquanactEntityStateMachine", &m_popupOpen,
		ImGuiWindowFlags_None);
	if (!visible && m_openRequested
		&& !ImGui::IsPopupOpen("State Machine##AquanactEntityStateMachine"))
	{
		m_states.erase(&machine);
		Close();
	}
	return visible;
}

void EntityStateMachineWindow::EndPopup(EntityStateMachine& machine)
{
	ImGui::EndPopup();
	if (!m_popupOpen)
	{
		m_states.erase(&machine);
		Close();
	}
}

void EntityStateMachineWindow::Draw(EntityStateMachine& machine)
{
	if (!BeginPopup(machine))
		return;

	EntityStateMachineUiState& ui = StateFor(machine);
	const std::vector<EntityStateBindingSource> bindingSources = BuildBindingSources(machine.Owner());
	const std::vector<EntityStateMachine::State> states = machine.States();
	const std::vector<EntityStateMachine::Transition> transitions = machine.Transitions();
	const auto& animationNames = machine.AnimationNames();

	InitializeState(ui, states);

	if (ImGui::CollapsingHeader("States"))
	{
		ImGui::Indent();
		for (const auto& state : states)
			if (!state.category.empty())
			{
				ui.stateCategories[state.category] = state.categoryOrder;
				ui.expandedStateCategories.try_emplace(state.category, true);
			}
		ImGui::TextUnformatted("Initial State");
		const char* initialState = machine.InitialState().empty()
			? "<none>"
			: machine.InitialState().c_str();
		EngineGuiWidgets::SetComboWidthToContents(initialState);
		if (ImGui::BeginCombo("##EntityStateInitialState", initialState))
		{
			for (const EntityStateMachine::State& state : states)
			{
				const bool selected = machine.InitialState() == state.name;
				if (ImGui::Selectable(state.name.c_str(), selected))
					machine.SetInitialState(state.name);
				if (selected)
					ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		ImGui::Separator();
		if (ImGui::Button("Add State"))
		{
			ui.editingStateIndex = -1;
			ui.addStatePopupInitialized = false;
			ui.editStatePopupRequested = true;
		}
		ImGui::SameLine();
		if (ImGui::Button("Add Category"))
		{
			ui.newStateCategory[0] = '\0';
			ui.addStateCategoryPopup = true;
			ImGui::OpenPopup("Add State Category##Aquanact");
		}
		if (ui.addStateCategoryPopup && ImGui::BeginPopup("Add State Category##Aquanact"))
		{
			ImGui::InputText("Name", ui.newStateCategory, sizeof(ui.newStateCategory));
			ImGui::SameLine();
			if (ImGui::Button("Create") && ui.newStateCategory[0] != '\0')
			{
				const std::string name = ui.newStateCategory;
				if (!ui.stateCategories.contains(name))
				{
					int nextOrder = 0;
					for (const auto& entry : ui.stateCategories) nextOrder = std::max(nextOrder, entry.second + 1);
					ui.stateCategories[name] = nextOrder;
				}
				ui.expandedStateCategories[name] = true;
				ui.addStateCategoryPopup = false;
				ImGui::CloseCurrentPopup();
			}
			ImGui::EndPopup();
		}
		ImGui::Separator();
		DrawStateOverview(machine, states, ui);
		ImGui::Separator();
		ImGui::Unindent();
	}
	if (ImGui::CollapsingHeader("Transitions"))
	{
		ImGui::Indent();
		DrawTransitionOverview(transitions, bindingSources, ui);
		ImGui::Separator();
		if (ImGui::Button("Create Transition"))
		{
			ui.editingTransitionIndex = -1;
			ui.addTransitionPopupInitialized = false;
			ImGui::OpenPopup("Edit Transition##AquanactEntityStateMachine");
		}
		ImGui::Unindent();
	}

	DrawStateEditPopup(machine, ui, states, transitions, animationNames);
	DrawTransitionPopup(machine, states, bindingSources, ui);
	EndPopup(machine);
}

bool EntityStateMachineWindow::DrawMedia(Entity& owner, EntityStateMachineMediaUiState& ui, bool allowRemoval)
{
	auto* animations = owner.GetComponent<Animations>();
	auto* sounds = owner.GetComponent<Sounds>();
	auto* machine = owner.GetEntityState();
	const std::string initialState = machine ? machine->InitialState() : std::string{};
	if (ui.entity != &owner || ui.entityId != owner.Id())
	{
		ui = {};
		ui.entity = &owner;
		ui.entityId = owner.Id();
	}

	const std::vector<EntityStateMachine::State> emptyStates;
	const auto& states = machine ? machine->States() : emptyStates;
	ImGui::PushID(&owner);
	const bool animationsOpen = animations && ImGui::CollapsingHeader("Animations");
	if (animationsOpen)
	{
		ImGui::Indent();
		if (ui.initialState != initialState)
		{
			ui.initialState = initialState;
			ui.previewStateIndex = -1;
			ui.previewFrame = 0;
			ui.previewPlaybackBaseClip = -1;
			ui.previewPlaybackOverlayClip = -1;
			ui.previewPartitionEnabled = false;
			ui.previewPartitionStateName.clear();
			ui.previewPartitionBaseAnimation.clear();
		}
		const auto& clips = animations->Names();
		if (std::find(clips.begin(), clips.end(), ui.previewAnimationName) == clips.end())
			ui.previewAnimationName = states.empty() && !clips.empty() ? clips.front() : std::string{};
		DrawAnimationOverview(*animations, machine, states, ui);

		ImGui::Separator();
		ImGui::TextUnformatted("Animations");
		ImGui::BeginDisabled(clips.empty());
		const std::string selectedClip = ui.previewAnimationName.empty()
			? (states.empty() ? "No clips" : "<Preview State>")
			: AnimationFileName(ui.previewAnimationName);
		if (ImGui::BeginCombo("##PreviewClip", selectedClip.c_str()))
		{
			const auto selectClip = [&ui](const std::string& clip)
			{
				ui.previewAnimationName = clip;
				ui.previewFrame = 0;
				ui.previewPlaybackBaseClip = -1;
				ui.previewPlaybackOverlayClip = -1;
				ui.previewPartitionEnabled = false;
			};
			if (!states.empty() && ImGui::Selectable("<Preview State>", ui.previewAnimationName.empty()))
				selectClip({});
			for (std::size_t index = 0; index < clips.size(); ++index)
			{
				ImGui::PushID(static_cast<int>(index));
				const bool selected = clips[index] == ui.previewAnimationName;
				if (ImGui::Selectable(AnimationFileName(clips[index]).c_str(), selected))
					selectClip(clips[index]);
				if (selected)
					ImGui::SetItemDefaultFocus();
				ImGui::PopID();
			}
			ImGui::EndCombo();
		}
		ImGui::EndDisabled();
		ImGui::Unindent();
	}
	bool changed = false;
	if (sounds && ImGui::CollapsingHeader("Sounds"))
	{
		ImGui::Indent();
		ImGui::BeginDisabled(states.empty());
		if (ImGui::Button("Add Sound Event"))
		{
			ui.selectedSoundEventIndex = -1;
			ui.selectedSoundStateIndex = 0;
			ui.soundEventFrame = 0;
			ui.soundEventVolume = 100.0f;
			ui.soundEventSoundPath.clear();
			ui.soundEventRandomSample = false;
			ImGui::OpenPopup("Add Sound Event##AquanactEntityStateMachine");
		}
		ImGui::EndDisabled();
		if (states.empty())
			ImGui::TextDisabled("Create a state to add sound events.");
		else
			DrawSoundEventOverview(*sounds, states, ui);
		if (allowRemoval && ImGui::SmallButton("Remove Sounds"))
			ImGui::OpenPopup("Remove Sounds##EntityMedia");
		ImGui::Unindent();
	}

	if (ui.soundEventPopupRequested)
	{
		ImGui::OpenPopup("Add Sound Event##AquanactEntityStateMachine");
		ui.soundEventPopupRequested = false;
	}

	if (sounds && ImGui::BeginPopupModal("Add Sound Event##AquanactEntityStateMachine", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		const char* selectedStateName = ui.selectedSoundStateIndex >= 0
			&& ui.selectedSoundStateIndex < static_cast<int>(states.size())
			? states[static_cast<std::size_t>(ui.selectedSoundStateIndex)].name.c_str() : "<Select state>";
		if (ImGui::BeginCombo("State", selectedStateName))
		{
			for (std::size_t stateIndex = 0; stateIndex < states.size(); ++stateIndex)
			{
				const bool selected = ui.selectedSoundStateIndex == static_cast<int>(stateIndex);
				if (ImGui::Selectable(states[stateIndex].name.c_str(), selected))
					ui.selectedSoundStateIndex = static_cast<int>(stateIndex);
				if (selected) ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		ImGui::SetNextItemWidth(90.0f);
		ImGui::InputInt("Frame", &ui.soundEventFrame);
		ui.soundEventFrame = std::max(0, ui.soundEventFrame);
		ImGui::Checkbox("Random Sample", &ui.soundEventRandomSample);
		const EngineGuiWidgets::AssetFilePickerOptions soundOptions{
			Root::Current().Projects().ProjectAssetsDirectory() / "audio/sfx",
			"audio/sfx/",
			ui.soundEventRandomSample ? std::vector<std::string>{} : std::vector<std::string>{ ".wav", ".mp3", ".ogg", ".flac" },
			ui.soundEventRandomSample,
			"<Select sound>" };
		EngineGuiWidgets::AssetFileCombo("Sound", ui.soundEventSoundPath, soundOptions);
		ImGui::SetNextItemWidth(120.0f);
		ImGui::SliderFloat("Volume", &ui.soundEventVolume, 0.0f, 100.0f);
		const bool canAddSoundEvent = ui.selectedSoundStateIndex >= 0
			&& ui.selectedSoundStateIndex < static_cast<int>(states.size())
			&& !ui.soundEventSoundPath.empty();
		if (ImGui::Button("Create") && canAddSoundEvent)
		{
			const auto& soundState = states[static_cast<std::size_t>(ui.selectedSoundStateIndex)];
			const Sounds::Event event{ ui.soundEventSoundPath, static_cast<float>(ui.soundEventFrame), ui.soundEventVolume, ui.soundEventRandomSample };
			changed = ui.selectedSoundEventIndex >= 0
				? sounds->Edit(soundState.name, static_cast<std::size_t>(ui.selectedSoundEventIndex), event)
				: sounds->Add(soundState.name, event);
			ui.soundEventSoundPath.clear(); ui.soundEventFrame = 0; ui.soundEventRandomSample = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
		ImGui::EndPopup();
	}
	if (allowRemoval && animations && EntityWindow::DrawRemoveComponentPopup(owner, *animations, "Remove Animations##EntityMedia"))
	{
		owner.RemoveComponent(animations);
		ui.previewPlaybackBaseClip = -1;
		ui.previewPlaybackOverlayClip = -1;
	}
	if (allowRemoval && sounds && EntityWindow::DrawRemoveComponentPopup(owner, *sounds, "Remove Sounds##EntityMedia"))
		owner.RemoveComponent(sounds);
	ImGui::PopID();
	return changed;
}

std::vector<EntityStateBindingSource> EntityStateMachineWindow::BuildBindingSources(Entity* owner)
{
	std::vector<EntityStateBindingSource> sources;
	if (!owner)
		return sources;

	std::vector<BindableMember> entityMembers = EntityStateConditionMembers(owner->GetBindableMembers());
	if (!entityMembers.empty())
		sources.push_back({ {}, "Entity", std::move(entityMembers) });
	sources.push_back({ Entity::PhysicsBindingSource, "Physics", Entity::PhysicsBindableMembers() });

	for (Component* component : owner->Components())
	{
		if (!component)
			continue;
		std::vector<BindableMember> members = EntityStateConditionMembers(component->GetBindableMembers());
		if (!members.empty())
			sources.push_back({ component->Name(), component->Name(), std::move(members) });
	}
	return sources;
}

void EntityStateMachineWindow::DrawStateOverview(
	EntityStateMachine& machine,
	const std::vector<EntityStateMachine::State>& states,
	EntityStateMachineUiState& ui)
{
	if (states.empty())
	{
		ImGui::TextDisabled("No states configured.");
		return;
	}

	std::vector<std::pair<std::string, int>> ordered(ui.stateCategories.begin(), ui.stateCategories.end());
	std::sort(ordered.begin(), ordered.end(), [](const auto& a, const auto& b)
	{
		return a.second == b.second ? a.first < b.first : a.second < b.second;
	});
	float categorySelectorWidth = ImGui::CalcTextSize("No Category").x;
	std::vector<std::string> categoryOptions{ "No Category" };
	for (const auto& category : ordered)
	{
		categorySelectorWidth = std::max(categorySelectorWidth, ImGui::CalcTextSize(category.first.c_str()).x);
		categoryOptions.push_back(category.first);
	}
	categorySelectorWidth += ImGui::GetStyle().FramePadding.x * 2.0f + ImGui::GetFrameHeight() + 12.0f;

	auto drawStateRow = [&](std::size_t stateIndex)
	{
		const EntityStateMachine::State& state = states[stateIndex];
		ImGui::BeginGroup();
		ImGui::PushID(static_cast<int>(stateIndex));
		bool& showTransitions = ui.visibleStateTransitions[state.name];
		ImGui::Checkbox("##ShowTransitions", &showTransitions);
		ImGui::SameLine();
		ImGui::TextUnformatted(state.name.c_str());
		ImGui::SameLine();
		if (ImGui::SmallButton("Edit"))
		{
			CopyStateName(ui.stateEditName, sizeof(ui.stateEditName), state.name);
			CopyStateName(ui.stateEditAnimationName, sizeof(ui.stateEditAnimationName), state.animationName);
			ui.stateEditBlocksMovement = state.blocksMovement; ui.stateEditBlocksInput = state.blocksInput;
			ui.stateEditWaitForCompletion = state.waitForCompletion; ui.stateEditLoop = state.loop;
			ui.stateEditUseAnimationSequence = state.useAnimationSequence;
			ui.stateEditAnimationSequence = state.animationSequence;
			ui.stateEditUseTransformAnimation = state.useTransformAnimation;
			ui.stateEditTransformStartPosition = state.transformStartPosition;
			ui.stateEditTransformEndPosition = state.transformEndPosition;
			ui.stateEditTransformStartRotation = state.transformStartRotation;
			ui.stateEditTransformEndRotation = state.transformEndRotation;
			ui.stateEditTransformStartScale = state.transformStartScale;
			ui.stateEditTransformEndScale = state.transformEndScale;
			ui.stateEditTransformDuration = state.transformDuration;
			ui.stateEditError.clear(); ui.editingStateIndex = static_cast<int>(stateIndex);
			ui.addStatePopupInitialized = false; ui.editStatePopupRequested = true;
		}
		ImGui::SameLine();
		if (ImGui::SmallButton("Delete"))
		{
			ui.visibleStateTransitions.erase(state.name); machine.RemoveState(stateIndex);
			ImGui::PopID();
			ImGui::EndGroup();
			return false;
		}
		ImGui::SameLine();
		ImGui::SetNextItemWidth(std::max(112.0f, categorySelectorWidth));
		int selectedCategory = 0;
		for (std::size_t categoryIndex = 0; categoryIndex < ordered.size(); ++categoryIndex)
			if (state.category == ordered[categoryIndex].first)
				selectedCategory = static_cast<int>(categoryIndex + 1);
		const auto categoryOptionGetter = [](void* data, int index) -> const char*
		{
			const auto& options = *static_cast<const std::vector<std::string>*>(data);
			return index >= 0 && index < static_cast<int>(options.size())
				? options[static_cast<std::size_t>(index)].c_str() : "";
		};
		if (ImGui::Combo("##StateCategory", &selectedCategory, categoryOptionGetter,
			&categoryOptions, static_cast<int>(categoryOptions.size())))
		{
			if (selectedCategory == 0)
				machine.SetStateCategory(stateIndex, "", 0);
			else
			{
				const std::string& category = categoryOptions[static_cast<std::size_t>(selectedCategory)];
				machine.SetStateCategory(stateIndex, category, ui.stateCategories[category]);
			}
		}
		ImGui::PopID();
		ImGui::EndGroup();
		return true;
	};

	for (std::size_t stateIndex = 0; stateIndex < states.size(); ++stateIndex)
	{
		if (states[stateIndex].category.empty() && !drawStateRow(stateIndex))
			return;
	}

	bool reordered = false;
	const float categoryRowX = ImGui::GetCursorPosX();
	for (std::size_t categoryIndex = 0; categoryIndex < ordered.size(); ++categoryIndex)
	{
		const std::string category = ordered[categoryIndex].first;
		bool& expanded = ui.expandedStateCategories[category];
		ImGui::SetCursorPosX(categoryRowX);
		ImGui::BeginGroup();
		ImGui::PushID(static_cast<int>(categoryIndex));
		ImGui::SetNextItemOpen(expanded, ImGuiCond_Always);
		const bool nodeOpen = ImGui::TreeNodeEx("##Category",
			ImGuiTreeNodeFlags_NoTreePushOnOpen, "%s", category.c_str());
		expanded = nodeOpen;
		ImGui::SameLine();
		if (ImGui::SmallButton("Edit"))
		{
			CopyStateName(ui.editingStateCategory, sizeof(ui.editingStateCategory), category);
			CopyStateName(ui.stateCategoryEditName, sizeof(ui.stateCategoryEditName), category);
			ui.editStateCategoryPopup = true;
		}
		ImGui::SameLine();
		if (categoryIndex > 0 && ImGui::SmallButton("Up"))
		{
			const std::string previous = ordered[categoryIndex - 1].first;
			std::swap(ui.stateCategories[category], ui.stateCategories[previous]);
			for (std::size_t i = 0; i < states.size(); ++i)
				if (states[i].category == category || states[i].category == previous)
					machine.SetStateCategory(i, states[i].category,
						ui.stateCategories[states[i].category]);
			reordered = true;
		}
		ImGui::SameLine();
		if (!reordered && categoryIndex + 1 < ordered.size() && ImGui::SmallButton("Down"))
		{
			const std::string next = ordered[categoryIndex + 1].first;
			std::swap(ui.stateCategories[category], ui.stateCategories[next]);
			for (std::size_t i = 0; i < states.size(); ++i)
				if (states[i].category == category || states[i].category == next)
					machine.SetStateCategory(i, states[i].category,
						ui.stateCategories[states[i].category]);
			reordered = true;
		}
		ImGui::PopID();
		ImGui::EndGroup();
		if (reordered)
		{
			break;
		}

		if (expanded)
		{
			ImGui::Separator();
			for (std::size_t stateIndex = 0; stateIndex < states.size(); ++stateIndex)
			{
				if (states[stateIndex].category == category)
				{
					ImGui::SetCursorPosX(categoryRowX + ImGui::GetStyle().IndentSpacing);
					if (!drawStateRow(stateIndex)) return;
				}
			}
		}
	}

	if (ui.editStateCategoryPopup)
	{
		ImGui::OpenPopup("Edit State Category##Aquanact");
		ui.editStateCategoryPopup = false;
	}
	if (ImGui::BeginPopupModal("Edit State Category##Aquanact", nullptr,
		ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::InputText("Category name", ui.stateCategoryEditName,
			sizeof(ui.stateCategoryEditName));
		const std::string oldName = ui.editingStateCategory;
		const std::string newName = ui.stateCategoryEditName;
		const bool duplicate = newName != oldName && ui.stateCategories.contains(newName);
		if (duplicate)
			ImGui::TextDisabled("A category with that name already exists.");
		ImGui::BeginDisabled(newName.empty() || duplicate);
		if (ImGui::Button("Save"))
		{
			if (newName != oldName)
			{
				const int order = ui.stateCategories[oldName];
				const bool categoryExpanded = ui.expandedStateCategories[oldName];
				ui.stateCategories.erase(oldName);
				ui.stateCategories[newName] = order;
				ui.expandedStateCategories.erase(oldName);
				ui.expandedStateCategories[newName] = categoryExpanded;
				for (std::size_t stateIndex = 0; stateIndex < states.size(); ++stateIndex)
					if (states[stateIndex].category == oldName)
						machine.SetStateCategory(stateIndex, newName, order);
			}
			ui.editStateCategoryPopup = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndDisabled();
		ImGui::SameLine();
		if (ImGui::Button("Cancel"))
		{
			ui.editStateCategoryPopup = false;
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
}

void EntityStateMachineWindow::DrawAnimationOverview(
	Animations& animations, EntityStateMachine* machine,
	const std::vector<EntityStateMachine::State>& states,
	EntityStateMachineMediaUiState& ui)
{
	const std::vector<std::string>& animationNames = animations.Names();
	if (states.empty() && ui.previewAnimationName.empty())
	{
		ImGui::TextDisabled("No animation clips are available.");
		return;
	}
	if (!states.empty())
	{
		if (ui.previewStateIndex < 0 || ui.previewStateIndex >= static_cast<int>(states.size()))
		{
			ui.previewStateIndex = 0;
			for (std::size_t index = 0; index < states.size(); ++index)
				if (machine && states[index].name == machine->InitialState())
				{
					ui.previewStateIndex = static_cast<int>(index);
					break;
				}
		}
		const char* previewStateName = ui.previewAnimationName.empty()
			? states[static_cast<std::size_t>(ui.previewStateIndex)].name.c_str()
			: "<Previewing clip>";
		if (ImGui::BeginCombo("##PreviewState", previewStateName))
		{
			for (std::size_t index = 0; index < states.size(); ++index)
			{
				const bool selected = ui.previewAnimationName.empty() && static_cast<int>(index) == ui.previewStateIndex;
				if (ImGui::Selectable(states[index].name.c_str(), selected))
				{
					ui.previewStateIndex = static_cast<int>(index);
					ui.previewAnimationName.clear();
					ui.previewFrame = 0;
					ui.previewPlaybackBaseClip = -1;
					ui.previewPlaybackOverlayClip = -1;
				}
				if (selected) ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
	}

	EntityStateMachine::State clipPreview;
	clipPreview.animationName = ui.previewAnimationName;
	const EntityStateMachine::State& previewState = ui.previewAnimationName.empty()
		? states[static_cast<std::size_t>(ui.previewStateIndex)] : clipPreview;
	if (previewState.useAnimationPartition)
	{
		const bool wasEnabled = ui.previewPartitionEnabled;
		ImGui::Checkbox("Preview Partition", &ui.previewPartitionEnabled);
		if (!wasEnabled && ui.previewPartitionEnabled)
		{
			if (const auto baseState = std::find_if(states.begin(), states.end(), [machine](const auto& state)
				{ return state.name == (machine ? machine->InitialState() : std::string{}) && !state.useAnimationPartition; });
				baseState != states.end())
				ui.previewPartitionBaseAnimation = baseState->useAnimationSequence
					&& !baseState->animationSequence.empty()
					? baseState->animationSequence.front() : baseState->animationName;
			else if (!animationNames.empty())
				ui.previewPartitionBaseAnimation = animationNames.front();
		}
		if (ui.previewPartitionEnabled)
		{
			if (ui.previewPartitionBaseAnimation.empty() && !animationNames.empty())
				ui.previewPartitionBaseAnimation = animationNames.front();
			const std::string selectedBaseAnimation = ui.previewPartitionBaseAnimation.empty()
				? "<No base animation>"
				: ui.previewPartitionBaseAnimation;
			if (ImGui::BeginCombo("Base Animation", selectedBaseAnimation.c_str()))
			{
				for (const std::string& animationName : animationNames)
				{
					const bool selected = animationName == ui.previewPartitionBaseAnimation;
					if (ImGui::Selectable(animationName.c_str(), selected))
						ui.previewPartitionBaseAnimation = animationName;
					if (selected)
						ImGui::SetItemDefaultFocus();
				}
				ImGui::EndCombo();
			}
		}
	}
	else
	{
		ui.previewPartitionEnabled = false;
	}
	const std::string previewAnimation = previewState.useAnimationSequence
		&& !previewState.animationSequence.empty()
		? previewState.animationSequence.front() : previewState.animationName;
	const int previewClip = animations.FindClip(previewAnimation);
	Animator* animator = machine ? machine->GetEditorPreviewAnimator() : animations.PreviewAnimator();
	if (!animator || previewClip < 0)
	{
		if (animator && !ui.previewPartitionStateName.empty())
			animator->ClearPartition(0.1f);
		ui.previewPartitionStateName.clear();
		ImGui::TextDisabled("No animation clip is available for this state.");
	}
	else
	{
		constexpr float mayaFramesPerSecond = 24.0f;
		const float ticksPerSecond = animator->ClipTicksPerSecond(previewClip);
		const float clipStartTicks = animator->ClipStartTicks(previewClip);
		const float clipDurationSeconds = ticksPerSecond > 0.0f
			? std::max(0.0f, animator->ClipDurationTicks(previewClip) - clipStartTicks) / ticksPerSecond
			: 0.0f;
		const int lastFrame = std::max(0, static_cast<int>(std::ceil(
			clipDurationSeconds * mayaFramesPerSecond)));
		if (ui.previewPlaying)
		{
			const float ticks = ui.previewPartitionEnabled
				? animator->PartitionTimeTicks() : animator->BaseTimeTicks();
			ui.previewFrame = std::clamp(static_cast<int>(std::round(
				std::max(0.0f, ticks - clipStartTicks) / std::max(0.001f, ticksPerSecond)
				* mayaFramesPerSecond)), 0, lastFrame);
		}
		ui.previewFrame = std::clamp(ui.previewFrame, 0, lastFrame);
		if (ImGui::Button(ui.previewPlaying ? "Pause Animation" : "Play Animation"))
		{
			ui.previewPlaying = !ui.previewPlaying;
			animator->SetPaused(!ui.previewPlaying);
			ui.previewPlaybackBaseClip = -1;
			ui.previewPlaybackOverlayClip = -1;
		}
		ImGui::SetNextItemWidth(-1.0f);
		ImGui::SliderInt("##PreviewFrame", &ui.previewFrame, 0, lastFrame, "", ImGuiSliderFlags_NoInput);
		ImGui::BeginDisabled(ui.previewFrame <= 0);
		if (ImGui::SmallButton("<<")) --ui.previewFrame;
		ImGui::EndDisabled();
		ImGui::SameLine();
		ImGui::BeginDisabled(ui.previewFrame >= lastFrame);
		if (ImGui::SmallButton(">>")) ++ui.previewFrame;
		ImGui::EndDisabled();
		const float previewSeconds = ticksPerSecond > 0.0f
			? clipStartTicks / ticksPerSecond
				+ static_cast<float>(ui.previewFrame) / mayaFramesPerSecond : 0.0f;
		int baseClip = previewClip;
		if (ui.previewPartitionEnabled)
		{
			const int resolvedBaseClip = animations.FindClip(ui.previewPartitionBaseAnimation);
			if (resolvedBaseClip >= 0)
				baseClip = resolvedBaseClip;
			if (ui.previewPlaying)
			{
				animator->SetPaused(false);
				if (ui.previewPlaybackBaseClip != baseClip)
					animator->Play(baseClip, 0.1f);
				if (ui.previewPartitionStateName != previewState.name
					|| ui.previewPlaybackOverlayClip != previewClip)
					animator->PlayPartition(previewClip, previewState.partitionBoneName,
						previewState.partitionBelow, 0.1f, previewState.loop);
				ui.previewPlaybackBaseClip = baseClip;
				ui.previewPlaybackOverlayClip = previewClip;
				ui.previewPartitionStateName = previewState.name;
			}
			else
			{
				animator->SetPaused(true);
				animator->EvaluateClipAt(baseClip, previewSeconds, false);
				if (ui.previewPartitionStateName != previewState.name
					|| animator->PartitionClipIndex() != previewClip)
				{
					animator->SetPaused(false);
					animator->PlayPartition(previewClip, previewState.partitionBoneName,
						previewState.partitionBelow, 0.1f, previewState.loop, previewSeconds);
					animator->Update(0.0f);
					animator->SetPaused(true);
					ui.previewPartitionStateName = previewState.name;
				}
			}
		}
		else
		{
			if (!ui.previewPartitionStateName.empty())
			{
				animator->SetPaused(false);
				animator->ClearPartition(0.1f);
				animator->Update(0.1f);
				ui.previewPartitionStateName.clear();
			}
			if (ui.previewPlaying)
			{
				animator->SetPaused(false);
				animator->SetLooping(previewState.loop);
				if (ui.previewPlaybackBaseClip != previewClip)
					animator->Play(previewClip, 0.1f);
				ui.previewPlaybackBaseClip = previewClip;
				ui.previewPlaybackOverlayClip = -1;
			}
			else
			{
				animator->SetPaused(true);
				animator->EvaluateClipAt(previewClip, previewSeconds, false);
				animator->Update(0.0f);
			}
		}
		ImGui::Text("Frame %d / %d", ui.previewFrame, lastFrame);
		ImGui::Text("%.3f seconds", previewSeconds);
		ImGui::Text("%.3f ticks/sec", ticksPerSecond);
	}

}

void EntityStateMachineWindow::DrawTransitionOverview(
	const std::vector<EntityStateMachine::Transition>& transitions,
	const std::vector<EntityStateBindingSource>& bindingSources,
	EntityStateMachineUiState& ui)
{
	if (ImGui::BeginTable("EntityStateTransitionDirectionTable", 2,
		ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp))
	{
		ImGui::TableNextRow();
		ImGui::TableSetColumnIndex(0);
		ImGui::Checkbox("incoming", &ui.showIncomingTransitions);
		ImGui::TableSetColumnIndex(1);
		ImGui::Checkbox("outgoing", &ui.showOutgoingTransitions);
		ImGui::EndTable();
	}

	if (ImGui::BeginTable("EntityStateTransitionTable", 2,
		ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_Resizable))
	{
		ImGui::TableSetupColumn("incoming", ImGuiTableColumnFlags_WidthStretch, 0.5f);
		ImGui::TableSetupColumn("outgoing", ImGuiTableColumnFlags_WidthStretch, 0.5f);
		ImGui::TableNextRow();
		for (int column = 0; column < 2; ++column)
		{
			ImGui::TableSetColumnIndex(column);
			for (std::size_t i = 0; i < transitions.size(); ++i)
			{
				const auto& transition = transitions[i];
				const bool visible = column == 0
					? ui.showIncomingTransitions && ui.visibleStateTransitions[transition.to]
					: ui.showOutgoingTransitions && ui.visibleStateTransitions[transition.from];
				if (!visible) continue;
				ImGui::PushID(static_cast<int>(i * 2 + column));
				ImGui::Text("%s -> %s", transition.from.c_str(), transition.to.c_str());
				ImGui::SameLine();
				const std::string key = transition.from + "->" + transition.to + "#" + std::to_string(i);
				bool& expanded = ui.expandedTransitionConditions[key];
				if (ImGui::SmallButton("Conditions")) expanded = !expanded;
				if (expanded)
				{
					const auto conditions = transition.conditions.empty() ? std::vector<EntityStateMachine::Condition>{ transition.condition } : transition.conditions;
					for (const auto& condition : conditions)
						ImGui::TextUnformatted(ConditionToText(condition, bindingSources).c_str());
				}
				ImGui::PopID();
			}
		}
		ImGui::EndTable();
	}
}

void EntityStateMachineWindow::DrawSoundEventOverview(const Sounds& sounds,
	const std::vector<EntityStateMachine::State>& states,
	EntityStateMachineMediaUiState& ui)
{
	bool hasEvents = false;
	for (std::size_t stateIndex = 0; stateIndex < states.size(); ++stateIndex)
	{
		const auto& state = states[stateIndex];
		const auto& events = sounds.EventsFor(state.name);
		if (events.empty())
			continue;
		hasEvents = true;
		ImGui::TextUnformatted(state.name.c_str());
		for (std::size_t i = 0; i < events.size(); ++i)
		{
			const auto& event = events[i];
			ImGui::PushID(static_cast<int>(stateIndex));
			ImGui::PushID(static_cast<int>(i));
			const std::string name = std::filesystem::path(event.soundName).filename().string();
			ImGui::BulletText("Frame %.0f: %s (Volume %.0f)%s", event.frame, name.c_str(),
				event.volume, event.randomSample ? " [Random]" : "");
			ImGui::SameLine();
			if (ImGui::SmallButton("Edit"))
			{
				ui.selectedSoundStateIndex = static_cast<int>(stateIndex);
				ui.selectedSoundEventIndex = static_cast<int>(i);
				ui.soundEventFrame = static_cast<int>(event.frame);
				ui.soundEventVolume = event.volume;
				ui.soundEventSoundPath = event.soundName;
				ui.soundEventRandomSample = event.randomSample;
				ui.soundEventPopupRequested = true;
			}
			ImGui::PopID();
			ImGui::PopID();
		}
	}
	if (!hasEvents)
		ImGui::TextDisabled("No sound events.");
}

void EntityStateMachineWindow::DrawTransitionEndpoints(
	const std::vector<EntityStateMachine::State>& states,
	EntityStateMachineUiState& ui)
{
	EngineGuiWidgets::SetComboWidthToContents(ui.transitionFromState[0] != '\0' ? ui.transitionFromState : "<from>");
	if (ImGui::BeginCombo("##TransitionFrom", ui.transitionFromState[0] != '\0' ? ui.transitionFromState : "<from>"))
	{
		for (const auto& state : states)
		{
			const bool selected = std::strcmp(ui.transitionFromState, state.name.c_str()) == 0;
			if (ImGui::Selectable(state.name.c_str(), selected)) CopyStateName(ui.transitionFromState, sizeof(ui.transitionFromState), state.name);
			if (selected) ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
	ImGui::SameLine();
	ImGui::TextUnformatted("->");
	ImGui::SameLine();
	EngineGuiWidgets::SetComboWidthToContents(ui.transitionToState[0] != '\0' ? ui.transitionToState : "<to>");
	if (ImGui::BeginCombo("##TransitionTo", ui.transitionToState[0] != '\0' ? ui.transitionToState : "<to>"))
	{
		for (const auto& state : states)
		{
			const bool selected = std::strcmp(ui.transitionToState, state.name.c_str()) == 0;
			if (ImGui::Selectable(state.name.c_str(), selected)) CopyStateName(ui.transitionToState, sizeof(ui.transitionToState), state.name);
			if (selected) ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
}

void EntityStateMachineWindow::DrawTransitionConditionControls(EntityStateMachineUiState& ui)
{
	ImGui::Separator();
	if (ImGui::Button("Add Condition"))
	{
		EntityStateMachine::Condition condition;
		condition.right.constantValue = 1.0f;
		ui.conditions.push_back(std::move(condition));
	}
	ImGui::SetNextItemWidth(120.0f);
	ImGui::InputFloat("Blend Seconds", &ui.transitionBlendSeconds, 0.0f, 0.0f, "%.2f");
}

bool EntityStateMachineWindow::DrawTransitionCommitControls(
	EntityStateMachine& machine, EntityStateMachineUiState& ui)
{
	if (ImGui::Button(ui.editingTransitionIndex >= 0 ? "Update" : "Create"))
	{
		if (ui.editingTransitionIndex >= 0)
		{
			machine.UpdateTransition(static_cast<std::size_t>(ui.editingTransitionIndex), ui.transitionFromState,
				ui.transitionToState, ui.transitionBlendSeconds,
				false, ui.conditions);
		}
		else
		{
			machine.AddTransition(ui.transitionFromState, ui.transitionToState, ui.transitionBlendSeconds,
				false, ui.conditions);
			ui.visibleStateTransitions[ui.transitionFromState] = true;
		}
		ui.editingTransitionIndex = -1;
		ui.addTransitionPopupInitialized = false;
		ui.transitionListNeedsRefresh = true;
		ImGui::CloseCurrentPopup();
		return true;
	}
	ImGui::SameLine();
	if (ImGui::Button("Cancel"))
	{
		ui.editingTransitionIndex = -1;
		ui.addTransitionPopupInitialized = false;
		ImGui::CloseCurrentPopup();
		return true;
	}
	return false;
}

bool EntityStateMachineWindow::DrawRemoveCondition(const EntityStateMachineUiState& ui)
{
	if (ui.conditions.size() <= 1 || !ImGui::SmallButton("Remove Condition"))
		return false;
	// The editor loop owns mutation of the condition vector.
	return true;
}

void EntityStateMachineWindow::DrawOperandEditor(
	const char* label, EntityStateMachine::Operand& operand,
	const std::vector<EntityStateBindingSource>& sources, bool booleanConstant,
	bool horizontal, bool drawType, bool drawValue)
{
	ImGui::PushID(label);
	if (label && label[0]) ImGui::TextUnformatted(label);
	const char* types[] = { "Constant", "Entity" };
	int type = static_cast<int>(operand.type);
	EngineGuiWidgets::SetComboWidthToContents(types[type]);
	if (drawType && ImGui::Combo("##OperandType", &type, types, IM_ARRAYSIZE(types)))
	{
		operand.type = static_cast<EntityStateMachine::OperandType>(type);
		if (operand.type == EntityStateMachine::OperandType::Binding && operand.memberName.empty() && !sources.empty() && !sources.front().members.empty())
		{
			operand.componentName = sources.front().componentName;
			operand.memberName = sources.front().members.front().name;
		}
	}
	if (!drawValue) { ImGui::PopID(); return; }
	if (operand.type == EntityStateMachine::OperandType::Constant)
	{
		if (booleanConstant)
		{
			const char* values[] = { "false", "true" };
			int value = operand.constantValue != 0.0f ? 1 : 0;
			EngineGuiWidgets::SetComboWidthToContents(values[value]);
			if (ImGui::Combo("##OperandValue", &value, values, IM_ARRAYSIZE(values))) operand.constantValue = static_cast<float>(value);
		}
		else ImGui::InputFloat("##OperandValue", &operand.constantValue, 0.0f, 0.0f, "%.3f");
		ImGui::PopID(); return;
	}
	const EntityStateBindingSource* source = nullptr;
	for (const auto& candidate : sources) if (candidate.componentName == operand.componentName) { source = &candidate; break; }
	EngineGuiWidgets::SetComboWidthToContents(source ? source->label.c_str() : "<select variable>");
	if (ImGui::BeginCombo("##OperandVariable", source ? source->label.c_str() : "<select variable>"))
	{
		for (const auto& candidate : sources) if (ImGui::Selectable(candidate.label.c_str(), source == &candidate))
		{
			operand.componentName = candidate.componentName;
			operand.memberName = candidate.members.empty() ? "" : candidate.members.front().name;
		}
		ImGui::EndCombo();
	}
	if (horizontal) ImGui::SameLine();
	EngineGuiWidgets::SetComboWidthToContents(operand.memberName.empty() ? "<select member>" : operand.memberName.c_str());
	if (source && ImGui::BeginCombo("##OperandMember", operand.memberName.empty() ? "<select member>" : operand.memberName.c_str()))
	{
		for (const auto& member : source->members) if (ImGui::Selectable(member.name.c_str(), member.name == operand.memberName)) operand.memberName = member.name;
		ImGui::EndCombo();
	}
	ImGui::PopID();
}

std::string EntityStateMachineWindow::ConditionToText(
	const EntityStateMachine::Condition& condition,
	const std::vector<EntityStateBindingSource>& bindingSources)
{
	const bool booleanCondition = IsBooleanCondition(condition, bindingSources);
	const auto operandText = [booleanCondition](const EntityStateMachine::Operand& operand)
	{
		if (booleanCondition && operand.type == EntityStateMachine::OperandType::Constant)
		{
			return std::string(operand.constantValue != 0.0f ? "true" : "false");
		}
		return EntityStateMachine::OperandToString(operand);
	};

	return operandText(condition.left) + " " +
		EntityStateMachine::ComparatorToString(condition.comparator) + " " +
		operandText(condition.right);
}

void EntityStateMachineWindow::DrawComparator(EntityStateMachine::Condition& condition, bool booleanCondition)
{
	const char* numeric[] = { "Equal", "Not Equal", "Greater", "Less", "Greater Equal", "Less Equal" };
	const char* boolean[] = { "Equal", "Not Equal" };
	const char** options = booleanCondition ? boolean : numeric;
	const int count = booleanCondition ? 2 : 6;
	int index = booleanCondition
		? condition.comparator == EntityStateMachine::Comparator::NotEqual ? 1 : 0
		: static_cast<int>(condition.comparator);
	if (booleanCondition && index > 1) index = 0;
	EngineGuiWidgets::SetComboWidthToContents(options[index]);
	if (ImGui::Combo("##Comparator", &index, options, count))
		condition.comparator = booleanCondition
			? index == 1 ? EntityStateMachine::Comparator::NotEqual : EntityStateMachine::Comparator::Equal
			: static_cast<EntityStateMachine::Comparator>(index);
}

bool EntityStateMachineWindow::IsBooleanCondition(
	const EntityStateMachine::Condition& condition,
	const std::vector<EntityStateBindingSource>& sources)
{
	const auto isBooleanBinding = [&sources](const EntityStateMachine::Operand& operand)
	{
		if (operand.type != EntityStateMachine::OperandType::Binding)
			return false;
		for (const EntityStateBindingSource& source : sources)
		{
			if (source.componentName != operand.componentName)
				continue;
			for (const BindableMember& member : source.members)
			{
				if (member.name != operand.memberName)
					continue;
				std::string typeName = member.typeName;
				std::transform(typeName.begin(), typeName.end(), typeName.begin(),
					[](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
				return typeName == "bool" || typeName == "boolean";
			}
		}
		return false;
	};
	return isBooleanBinding(condition.left) || isBooleanBinding(condition.right);
}

bool EntityStateMachineWindow::DrawConditionEditor(
	EntityStateMachine::Condition& condition,
	const std::vector<EntityStateBindingSource>& bindingSources,
	bool booleanCondition,
	EntityStateMachineUiState& ui,
	std::size_t conditionIndex)
{
	if (booleanCondition
		&& condition.comparator != EntityStateMachine::Comparator::Equal
		&& condition.comparator != EntityStateMachine::Comparator::NotEqual)
	{
		condition.comparator = EntityStateMachine::Comparator::Equal;
	}

	ImGui::PushID(static_cast<int>(conditionIndex));
	if (conditionIndex > 0)
		ImGui::Separator();

	ImGui::BeginTable("ConditionOperandLayout", 3, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp);
	ImGui::TableNextRow();
	ImGui::TableSetColumnIndex(0);
	ImGui::BeginGroup();
	ImGui::PushID("Left");
	DrawOperandEditor("", condition.left, bindingSources, booleanCondition, false, true, false);
	DrawOperandEditor("", condition.left, bindingSources, booleanCondition, false, false, true);
	ImGui::PopID();
	ImGui::EndGroup();

	ImGui::TableSetColumnIndex(1);
	ImGui::BeginGroup();
	ImGui::PushID("LeftValue");
	DrawComparator(condition, booleanCondition);
	ImGui::PopID();
	ImGui::EndGroup();

	ImGui::TableSetColumnIndex(2);
	ImGui::BeginGroup();
	ImGui::PushID("RightValue");
	DrawOperandEditor("", condition.right, bindingSources, booleanCondition, false, true, false);
	DrawOperandEditor("", condition.right, bindingSources, booleanCondition, false, false, true);
	ImGui::PopID();
	ImGui::EndGroup();
	ImGui::EndTable();

	ImGui::Separator();
	ImGui::TextUnformatted(ConditionToText(condition, bindingSources).c_str());
	ImGui::Separator();
	const bool removeRequested = DrawRemoveCondition(ui);
	ImGui::PopID();
	return removeRequested;
}

void EntityStateMachineWindow::DrawTransitionEditor(
	EntityStateMachine& machine,
	const std::vector<EntityStateMachine::State>& states,
	const std::vector<EntityStateBindingSource>& bindingSources,
	EntityStateMachineUiState& ui)
{
	if (!ui.addTransitionPopupInitialized)
	{
		if (!states.empty())
		{
			CopyStateName(ui.transitionFromState, sizeof(ui.transitionFromState), states.front().name);
			if (states.size() > 1)
				CopyStateName(ui.transitionToState, sizeof(ui.transitionToState), states[1].name);
		}
		ui.conditions.clear();
		EntityStateMachine::Condition defaultCondition;
		defaultCondition.right.constantValue = 1.0f;
		ui.conditions.push_back(std::move(defaultCondition));
		ui.transitionBlendSeconds = 0.25f;
		ui.transitionWaitForCurrentStateComplete = false;
		ui.addTransitionPopupInitialized = true;
	}

	DrawTransitionEndpoints(states, ui);
	ImGui::Separator();
	for (std::size_t conditionIndex = 0; conditionIndex < ui.conditions.size(); ++conditionIndex)
	{
		EntityStateMachine::Condition& condition = ui.conditions[conditionIndex];
		const bool booleanCondition = IsBooleanCondition(condition, bindingSources);
		if (DrawConditionEditor(condition, bindingSources, booleanCondition, ui, conditionIndex))
		{
			ui.conditions.erase(ui.conditions.begin() + static_cast<std::ptrdiff_t>(conditionIndex));
			break;
		}
	}

	DrawTransitionConditionControls(ui);
	DrawTransitionCommitControls(machine, ui);
}

void EntityStateMachineWindow::DrawTransitionPopup(
	EntityStateMachine& machine,
	const std::vector<EntityStateMachine::State>& states,
	const std::vector<EntityStateBindingSource>& bindingSources,
	EntityStateMachineUiState& ui)
{
	if (ui.editTransitionPopupRequested)
	{
		ImGui::OpenPopup("Edit Transition##AquanactEntityStateMachine");
		ui.editTransitionPopupRequested = false;
	}

	ImGui::SetNextWindowSize(ImVec2(720.0f, 0.0f), ImGuiCond_FirstUseEver);
	if (ImGui::BeginPopupModal("Edit Transition##AquanactEntityStateMachine", nullptr))
	{
		DrawTransitionEditor(machine, states, bindingSources, ui);
		ImGui::EndPopup();
	}
}

bool EntityStateMachineWindow::DrawStateEditPopup(
	EntityStateMachine& machine,
	EntityStateMachineUiState& ui,
	const std::vector<EntityStateMachine::State>& states,
	const std::vector<EntityStateMachine::Transition>& transitions,
	const std::vector<std::string>& animationNames)
{
	if (ui.editStatePopupRequested)
	{
		ImGui::OpenPopup("Edit State##AquanactEntityStateMachine");
		ui.editStatePopupRequested = false;
	}

	bool changed = false;
	if (!ImGui::BeginPopupModal("Edit State##AquanactEntityStateMachine", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		return changed;

	if (!ui.addStatePopupInitialized)
	{
		if (ui.editingStateIndex >= 0 && static_cast<std::size_t>(ui.editingStateIndex) < states.size())
		{
			const auto& state = states[static_cast<std::size_t>(ui.editingStateIndex)];
			CopyStateName(ui.stateEditName, sizeof(ui.stateEditName), state.name);
			CopyStateName(ui.stateEditAnimationName, sizeof(ui.stateEditAnimationName), state.animationName);
			ui.stateEditBlocksMovement = state.blocksMovement;
			ui.stateEditBlocksInput = state.blocksInput;
			ui.stateEditWaitForCompletion = state.waitForCompletion;
			ui.stateEditLoop = state.loop;
			ui.stateEditUseAnimationSequence = state.useAnimationSequence;
			ui.stateEditAnimationSequence = state.animationSequence;
			ui.stateEditUseAnimationPartition = state.useAnimationPartition;
			ui.stateEditPartitionBoneName = state.partitionBoneName;
			ui.stateEditPartitionBelow = state.partitionBelow;
			ui.stateEditTransformAnimationName = state.transformAnimationName;
			ui.stateEditError.clear();
		}
		else
		{
			ui.stateEditName[0] = '\0';
			ui.stateEditAnimationName[0] = '\0';
			ui.stateEditBlocksMovement = false;
			ui.stateEditBlocksInput = false;
			ui.stateEditWaitForCompletion = false;
			ui.stateEditLoop = true;
			ui.stateEditUseAnimationSequence = false;
			ui.stateEditAnimationSequence.clear();
			ui.stateEditUseAnimationPartition = false;
			ui.stateEditPartitionBoneName.clear();
			ui.stateEditPartitionBelow = true;
			ui.stateEditTransformAnimationName.clear();
			ui.stateEditUseTransformAnimation = false;
			ui.stateEditTransformStartPosition = glm::vec3(0.0f);
			ui.stateEditTransformEndPosition = glm::vec3(0.0f);
			ui.stateEditTransformStartRotation = glm::vec3(0.0f);
			ui.stateEditTransformEndRotation = glm::vec3(0.0f);
			ui.stateEditTransformStartScale = glm::vec3(1.0f);
			ui.stateEditTransformEndScale = glm::vec3(1.0f);
			ui.stateEditTransformDuration = 1.0f;
			ui.stateEditError.clear();
		}
		ui.addStatePopupInitialized = true;
	}

	ImGui::InputText("State Name", ui.stateEditName, sizeof(ui.stateEditName));
	if (ImGui::Checkbox("Sequence", &ui.stateEditUseAnimationSequence))
	{
		if (ui.stateEditUseAnimationSequence && ui.stateEditAnimationSequence.empty()
			&& ui.stateEditAnimationName[0] != '\0')
		{
			ui.stateEditAnimationSequence.emplace_back(ui.stateEditAnimationName);
		}
	}
	if (!ui.stateEditUseAnimationSequence)
	{
		DrawAnimationSelector(animationNames, ui.stateEditAnimationName, sizeof(ui.stateEditAnimationName));
	}
	else
	{
		ImGui::TextUnformatted("Animations played in order:");
		for (std::size_t index = 0; index < ui.stateEditAnimationSequence.size(); ++index)
		{
			ImGui::PushID(static_cast<int>(index));
			std::string selected = ui.stateEditAnimationSequence[index];
			const std::string previewName = selected.empty()
				? "<none>" : AnimationFileName(selected);
			const char* preview = previewName.c_str();
			if (ImGui::BeginCombo("Animation", preview))
			{
				for (const std::string& animationName : animationNames)
				{
					const bool isSelected = selected == animationName;
					const std::string displayName = AnimationFileName(animationName);
					const std::string selectableLabel = displayName + "##" + animationName;
					if (ImGui::Selectable(selectableLabel.c_str(), isSelected))
						ui.stateEditAnimationSequence[index] = animationName;
					if (isSelected) ImGui::SetItemDefaultFocus();
				}
				ImGui::EndCombo();
			}
			ImGui::SameLine();
			if (index > 0 && ImGui::SmallButton("Up"))
				std::swap(ui.stateEditAnimationSequence[index], ui.stateEditAnimationSequence[index - 1]);
			ImGui::SameLine();
			if (index + 1 < ui.stateEditAnimationSequence.size() && ImGui::SmallButton("Down"))
				std::swap(ui.stateEditAnimationSequence[index], ui.stateEditAnimationSequence[index + 1]);
			ImGui::SameLine();
			if (ImGui::SmallButton("Remove"))
			{
				ui.stateEditAnimationSequence.erase(ui.stateEditAnimationSequence.begin() + static_cast<std::ptrdiff_t>(index));
				ImGui::PopID();
				break;
			}
			ImGui::PopID();
		}
		DrawAnimationSelector(animationNames, ui.stateEditAnimationName, sizeof(ui.stateEditAnimationName));
		if (ImGui::Button("Add Animation") && ui.stateEditAnimationName[0] != '\0'
			&& std::find(ui.stateEditAnimationSequence.begin(), ui.stateEditAnimationSequence.end(), ui.stateEditAnimationName)
				== ui.stateEditAnimationSequence.end())
		{
			ui.stateEditAnimationSequence.emplace_back(ui.stateEditAnimationName);
		}
	}
	std::vector<std::string> partitionBoneNames;
	if (Entity* owner = machine.Owner())
	{
		if (Mesh* mesh = owner->GetMesh())
			for (const auto& bone : mesh->GetSkeleton().boneMapping)
				partitionBoneNames.push_back(bone.first);
	}
	ImGui::Checkbox("Partition animation to bone branch", &ui.stateEditUseAnimationPartition);
	if (ui.stateEditUseAnimationPartition)
	{
		const char* selectedBone = ui.stateEditPartitionBoneName.empty()
			? "<select bone>" : ui.stateEditPartitionBoneName.c_str();
		if (ImGui::BeginCombo("Partition Bone", selectedBone))
		{
			for (const std::string& boneName : partitionBoneNames)
			{
				const bool selected = ui.stateEditPartitionBoneName == boneName;
				if (ImGui::Selectable(boneName.c_str(), selected))
					ui.stateEditPartitionBoneName = boneName;
				if (selected) ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		int partitionDirection = ui.stateEditPartitionBelow ? 0 : 1;
		const char* partitionDirections[] = { "Below (bone and descendants)", "Above (ancestors)" };
		if (ImGui::Combo("Partition Direction", &partitionDirection,
			partitionDirections, IM_ARRAYSIZE(partitionDirections)))
			ui.stateEditPartitionBelow = partitionDirection == 0;
		if (partitionBoneNames.empty())
			ImGui::TextDisabled("This mesh has no skeleton bones to partition.");
	}
	ImGui::Checkbox("Block Movement", &ui.stateEditBlocksMovement);
	ImGui::Checkbox("Blocks Input", &ui.stateEditBlocksInput);
	ImGui::Checkbox("Wait for animation to finish", &ui.stateEditWaitForCompletion);
	ImGui::Checkbox("Loop", &ui.stateEditLoop);
	DrawTransformAnimationSelector(animationNames, ui.stateEditTransformAnimationName);
	if (!ui.stateEditError.empty())
		ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.25f, 1.0f), "%s", ui.stateEditError.c_str());

	const bool editing = ui.editingStateIndex >= 0
		&& static_cast<std::size_t>(ui.editingStateIndex) < states.size();
	if (editing)
	{
		const EntityStateMachine::State& editedState =
			states[static_cast<std::size_t>(ui.editingStateIndex)];
		ImGui::SeparatorText("Transitions");
		bool hasTransitions = false;
		for (std::size_t transitionIndex = 0; transitionIndex < transitions.size(); ++transitionIndex)
		{
			const EntityStateMachine::Transition& transition = transitions[transitionIndex];
			if (transition.from != editedState.name && transition.to != editedState.name)
			{
				continue;
			}

			hasTransitions = true;
			ImGui::PushID(static_cast<int>(transitionIndex));
			ImGui::Text("%s -> %s", transition.from.c_str(), transition.to.c_str());
			ImGui::SameLine();
			if (ImGui::SmallButton("Edit"))
			{
				CopyStateName(ui.transitionFromState, sizeof(ui.transitionFromState), transition.from);
				CopyStateName(ui.transitionToState, sizeof(ui.transitionToState), transition.to);
				ui.transitionBlendSeconds = transition.blendSeconds;
				ui.transitionWaitForCurrentStateComplete = transition.waitForCurrentStateComplete;
				ui.conditions = transition.conditions.empty()
					? std::vector<EntityStateMachine::Condition>{ transition.condition }
					: transition.conditions;
				ui.editingTransitionIndex = static_cast<int>(transitionIndex);
				ui.addTransitionPopupInitialized = true;
				ui.editTransitionPopupRequested = true;
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("Delete"))
			{
				const std::string key = transition.from + "->" + transition.to
					+ "#" + std::to_string(transitionIndex);
				ui.expandedTransitionConditions.erase(key);
				machine.RemoveTransition(transitionIndex);
				changed = true;
				ImGui::PopID();
				break;
			}
			ImGui::PopID();
		}
		if (!hasTransitions)
		{
			ImGui::TextDisabled("No transitions for this state.");
		}
	}

	const bool validName = HasStateName(states, ui.stateEditName);
	const bool duplicateName = validName && (!editing || states[static_cast<std::size_t>(ui.editingStateIndex)].name != ui.stateEditName);
	const bool validPartitionBone = std::find(partitionBoneNames.begin(), partitionBoneNames.end(),
		ui.stateEditPartitionBoneName) != partitionBoneNames.end();
	ImGui::BeginDisabled(ui.stateEditName[0] == '\0' || duplicateName
		|| (ui.stateEditUseAnimationPartition && !validPartitionBone));
	if (ImGui::Button(editing ? "Update" : "Create"))
	{
		bool stateCommitted = false;
		if (editing)
		{
			const std::string previousName = states[static_cast<std::size_t>(ui.editingStateIndex)].name;
			const bool visible = ui.visibleStateTransitions[previousName];
			if (machine.UpdateState(static_cast<std::size_t>(ui.editingStateIndex), ui.stateEditName,
				ui.stateEditAnimationName, ui.stateEditBlocksMovement, ui.stateEditBlocksInput,
				ui.stateEditUseAnimationSequence, ui.stateEditAnimationSequence,
				ui.stateEditWaitForCompletion, ui.stateEditLoop))
			{
				ui.visibleStateTransitions.erase(previousName);
				ui.visibleStateTransitions[ui.stateEditName] = visible;
				changed = true;
				stateCommitted = true;
				machine.SetStateAnimationPartition(static_cast<std::size_t>(ui.editingStateIndex),
					ui.stateEditUseAnimationPartition, ui.stateEditPartitionBoneName,
					ui.stateEditPartitionBelow);
				machine.SetStateTransform(static_cast<std::size_t>(ui.editingStateIndex), ui.stateEditTransformAnimationName);
			}
			else
			{
				ui.stateEditError = "Choose a valid animation for every sequence entry.";
			}
		}
		else
		{
			if (machine.AddState(ui.stateEditName, ui.stateEditAnimationName,
				ui.stateEditBlocksMovement, ui.stateEditBlocksInput,
				ui.stateEditUseAnimationSequence, ui.stateEditAnimationSequence,
				ui.stateEditWaitForCompletion, ui.stateEditLoop))
			{
				changed = true;
				stateCommitted = true;
				machine.SetStateAnimationPartition(states.size(),
					ui.stateEditUseAnimationPartition, ui.stateEditPartitionBoneName,
					ui.stateEditPartitionBelow);
				machine.SetStateTransform(states.size(), ui.stateEditTransformAnimationName);
			}
			else
			{
				ui.stateEditError = "Choose a valid animation for every sequence entry.";
			}
		}
		if (stateCommitted)
		{
			ui.editingStateIndex = -1;
			ui.addStatePopupInitialized = false;
			ImGui::CloseCurrentPopup();
		}
	}
	ImGui::EndDisabled();
	ImGui::SameLine();
	if (ImGui::Button("Cancel"))
	{
		ui.editingStateIndex = -1;
		ui.addStatePopupInitialized = false;
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndPopup();
	return changed;
}
