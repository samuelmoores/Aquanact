#include "Engine/UI/EntityStateMachineWindow.h"
#include "Engine/UI/EntityWindow.h"
#include "Engine/UI/EngineGuiWidgets.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/Audio.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <cctype>
#include <functional>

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

	bool DrawTransformTimeline(Entity& owner, Animations& animations,
		const Animations::PositionClip& clip, EntityStateMachineMediaUiState& ui)
	{
		if (ImGui::Button(ui.positionAnimationPlaying ? "Pause Animation" : "Play Animation"))
			ui.positionAnimationPlaying = !ui.positionAnimationPlaying;
		if (ui.positionAnimationPlaying)
			ui.positionAnimationTime = std::fmod(ui.positionAnimationTime + ImGui::GetIO().DeltaTime,
				clip.lengthSeconds);
		ImGui::SameLine();
		ImGui::Text("%.2f / %.2f s", ui.positionAnimationTime, clip.lengthSeconds);

		const float width = std::max(1.0f, ImGui::GetContentRegionAvail().x);
		ImGui::InvisibleButton("##PositionAnimationTimeline", ImVec2(width, 24.0f));
		const ImVec2 timelineMin = ImGui::GetItemRectMin();
		const ImVec2 timelineMax = ImGui::GetItemRectMax();
		const float left = timelineMin.x + 5.0f;
		const float span = std::max(1.0f, timelineMax.x - 5.0f - left);
		const auto timeToX = [&](float seconds)
		{
			return left + std::clamp(seconds / clip.lengthSeconds, 0.0f, 1.0f) * span;
		};
		bool scrubbed = false;
		if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		{
			ui.positionAnimationPlaying = false;
			ui.selectedPositionKeyframe = -1;
			float nearestDistance = 9.0f;
			const float mouseX = ImGui::GetIO().MousePos.x;
			for (std::size_t index = 0; index < clip.keyframes.size(); ++index)
			{
				const float distance = std::abs(timeToX(clip.keyframes[index].seconds) - mouseX);
				if (distance < nearestDistance)
				{
					nearestDistance = distance;
					ui.selectedPositionKeyframe = static_cast<int>(index);
				}
			}
			ui.draggingPositionTimeline = ui.selectedPositionKeyframe < 0;
			if (!ui.draggingPositionTimeline)
			{
				ui.positionAnimationTime = clip.keyframes[ui.selectedPositionKeyframe].seconds;
				scrubbed = true;
			}
		}
		if (ui.draggingPositionTimeline)
		{
			const bool mouseDown = ImGui::IsMouseDown(ImGuiMouseButton_Left);
			if (mouseDown || ImGui::IsMouseReleased(ImGuiMouseButton_Left))
			{
				ui.positionAnimationTime = std::clamp((ImGui::GetIO().MousePos.x - left) / span, 0.0f, 1.0f)
					* clip.lengthSeconds;
				scrubbed = true;
			}
			ui.draggingPositionTimeline = mouseDown;
		}

		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddRectFilled(timelineMin, timelineMax, IM_COL32(35, 39, 46, 255), 4.0f);
		drawList->AddRect(timelineMin, timelineMax, IM_COL32(90, 96, 106, 255), 4.0f);
		const float playheadX = timeToX(ui.positionAnimationTime);
		drawList->AddLine(ImVec2(playheadX, timelineMin.y + 1.0f), ImVec2(playheadX, timelineMax.y - 1.0f),
			IM_COL32(255, 170, 55, 255), 9.0f);
		for (std::size_t index = 0; index < clip.keyframes.size(); ++index)
		{
			const float x = timeToX(clip.keyframes[index].seconds);
			const ImU32 color = static_cast<int>(index) == ui.selectedPositionKeyframe
				? IM_COL32(255, 235, 90, 255) : IM_COL32(70, 210, 255, 255);
			drawList->AddLine(ImVec2(x, timelineMin.y + 2.0f), ImVec2(x, timelineMax.y - 2.0f), color, 6.0f);
		}

		const bool addKeyframe = ImGui::Button("Add Keyframe");
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("Save the entity's current transform at the playhead.");
		ImGui::SameLine();
		ImGui::BeginDisabled(ui.selectedPositionKeyframe < 0
			|| static_cast<std::size_t>(ui.selectedPositionKeyframe) >= clip.keyframes.size());
		const bool deleteKeyframe = ImGui::Button("Delete Keyframe");
		ImGui::EndDisabled();

		if (addKeyframe)
		{
			ui.positionAnimationPlaying = false;
			ui.draggingPositionTimeline = false;
			const bool changed = animations.AddTransformKeyframe(clip.name, ui.positionAnimationTime,
				owner.Position(), owner.Rotation(), owner.Scale());
			const auto key = std::find_if(clip.keyframes.begin(), clip.keyframes.end(),
				[&ui](const auto& value) { return std::abs(value.seconds - ui.positionAnimationTime) < 0.0001f; });
			ui.selectedPositionKeyframe = key == clip.keyframes.end()
				? -1 : static_cast<int>(key - clip.keyframes.begin());
			return changed;
		}
		if (deleteKeyframe)
		{
			ui.positionAnimationPlaying = false;
			const bool changed = animations.RemoveTransformKeyframe(clip.name,
				static_cast<std::size_t>(ui.selectedPositionKeyframe));
			ui.selectedPositionKeyframe = -1;
			return changed;
		}
		if (scrubbed || ui.positionAnimationPlaying)
		{
			glm::vec3 position = owner.Position();
			glm::vec3 rotation = owner.Rotation();
			glm::vec3 scale = owner.Scale();
			if (animations.EvaluateTransformClip(clip.name, ui.positionAnimationTime, false, position, rotation, scale))
			{
				owner.Translate(position - owner.Position());
				owner.SetRotation(rotation);
				owner.SetScale(scale);
			}
		}
		return false;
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
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted("Initial State");
		ImGui::SameLine();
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
		const auto initial = std::find_if(states.begin(), states.end(), [&machine](const auto& state)
			{ return state.name == machine.InitialState(); });
		if (initial != states.end())
		{
			const Animations* animations = machine.Owner() ? machine.Owner()->GetComponent<Animations>() : nullptr;
			const bool canStartAtEnd = !initial->loop && !initial->useAnimationPartition
				&& initial->useTransformAnimation
				&& animations && animations->FindTransformClip(initial->transformAnimationName);
			bool startAtEnd = initial->startTransformAtEnd;
			ImGui::SameLine();
			ImGui::BeginDisabled(!canStartAtEnd);
			if (ImGui::Checkbox("Start at final pose", &startAtEnd))
				machine.SetStateStartTransformAtEnd(static_cast<std::size_t>(initial - states.begin()), startAtEnd);
			ImGui::EndDisabled();
			if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
				ImGui::SetTooltip("Start at the last key of the initial state's non-looping transform clip.");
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
		DrawTransitionOverview(transitions, bindingSources, ui, machine.Owner());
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
		if (!ui.soundPreviewAudioKey.empty())
			Audio::StopSound(ui.soundPreviewAudioKey);
		ui = {};
		ui.entity = &owner;
		ui.entityId = owner.Id();
	}

	const std::vector<EntityStateMachine::State> emptyStates;
	const auto& states = machine ? machine->States() : emptyStates;
	ImGui::PushID(&owner);
	bool changed = false;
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
		const auto& positionClips = animations->PositionClips();
		const auto selectTransformClip = [&ui](const std::string& name)
		{
			ui.positionAnimationName = name;
			ui.positionAnimationTime = 0.0f;
			ui.positionAnimationPlaying = false;
			ui.draggingPositionTimeline = false;
			ui.selectedPositionKeyframe = -1;
		};

		const Animations::PositionClip* transformClip = animations->FindTransformClip(ui.positionAnimationName);
		if (!transformClip && clips.empty() && !positionClips.empty())
		{
			transformClip = &positionClips.front();
			selectTransformClip(transformClip->name);
		}
		if (!transformClip)
			ui.positionAnimationName.clear();
		if (std::find(clips.begin(), clips.end(), ui.previewAnimationName) == clips.end())
			ui.previewAnimationName = states.empty() && !clips.empty() ? clips.front() : std::string{};

		const auto selectSkeletalClip = [&ui, &selectTransformClip](const std::string& name)
		{
			selectTransformClip({});
			ui.previewAnimationName = name;
			ui.previewFrame = 0;
			ui.previewPlaybackBaseClip = -1;
			ui.previewPlaybackOverlayClip = -1;
			ui.previewPartitionEnabled = false;
		};

		bool addTransformClip = false;
		bool deleteTransformClip = false;
		const std::string selectedClip = transformClip ? transformClip->name
			: !ui.previewAnimationName.empty() ? AnimationFileName(ui.previewAnimationName)
			: states.empty() || clips.empty() ? "No clips" : "<Preview State>";
		if (ImGui::BeginCombo("##PreviewClip", selectedClip.c_str()))
		{
			if (!states.empty() && !clips.empty()
				&& ImGui::Selectable("<Preview State>", !transformClip && ui.previewAnimationName.empty()))
				selectSkeletalClip({});
			for (const auto& clip : positionClips)
			{
				const bool selected = ui.positionAnimationName == clip.name;
				if (ImGui::Selectable((clip.name + " [Transform]").c_str(), selected))
					selectTransformClip(clip.name);
				if (selected)
					ImGui::SetItemDefaultFocus();
			}
			for (std::size_t index = 0; index < clips.size(); ++index)
			{
				ImGui::PushID(static_cast<int>(index));
				const bool selected = ui.positionAnimationName.empty() && clips[index] == ui.previewAnimationName;
				if (ImGui::Selectable(AnimationFileName(clips[index]).c_str(), selected))
					selectSkeletalClip(clips[index]);
				if (selected)
					ImGui::SetItemDefaultFocus();
				ImGui::PopID();
			}
			if (!positionClips.empty() || !clips.empty())
				ImGui::Separator();
			addTransformClip = ImGui::Selectable("+ Add Transform Animation...");
			if (transformClip)
				deleteTransformClip = ImGui::Selectable("Delete Transform Animation...");
			ImGui::EndCombo();
		}

		if (addTransformClip)
		{
			std::snprintf(ui.newPositionAnimationName, sizeof(ui.newPositionAnimationName), "New Animation");
			ui.newPositionAnimationLength = 1.0f;
			ui.newPositionAnimationHasRotation = false;
			ImGui::OpenPopup("Add Transform Animation");
		}
		if (deleteTransformClip)
			ImGui::OpenPopup("Delete Transform Animation?##EntityMedia");

		if (transformClip && ImGui::BeginPopupModal("Delete Transform Animation?##EntityMedia", nullptr,
			ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::Text("Delete '%s' and its keyframes?", transformClip->name.c_str());
			if (ImGui::Button("Delete"))
			{
				const std::string deletedName = transformClip->name;
				if (animations->RemovePositionClip(deletedName))
				{
					if (machine)
						for (std::size_t index = 0; index < machine->States().size(); ++index)
							if (machine->States()[index].transformAnimationName == deletedName)
								machine->SetStateTransform(index, std::string{});
					selectTransformClip({});
					changed = true;
				}
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel"))
				ImGui::CloseCurrentPopup();
			ImGui::EndPopup();
		}
		if (ImGui::BeginPopupModal("Add Transform Animation", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::InputText("Name", ui.newPositionAnimationName, sizeof(ui.newPositionAnimationName));
			ImGui::DragFloat("Length (seconds)", &ui.newPositionAnimationLength, 0.05f, 0.01f, 3600.0f, "%.2f s");
			ImGui::Checkbox("Animate Rotation", &ui.newPositionAnimationHasRotation);
			if (ImGui::Button("Create") && animations->AddPositionClip(ui.newPositionAnimationName,
				ui.newPositionAnimationLength, ui.newPositionAnimationHasRotation, false))
			{
				selectTransformClip(ui.newPositionAnimationName);
				ui.selectedPositionKeyframe = 0;
				animations->AddTransformKeyframe(ui.positionAnimationName, 0.0f,
					owner.Position(), owner.Rotation(), owner.Scale());
				EntityStateMachine* timelineMachine = owner.GetEntityState();
				if (!timelineMachine)
					timelineMachine = owner.AddComponent<EntityStateMachine>();
				if (timelineMachine && timelineMachine->AddState(ui.positionAnimationName))
					timelineMachine->SetStateTransform(timelineMachine->States().size() - 1,
						ui.positionAnimationName);
				changed = true;
				ImGui::CloseCurrentPopup();
			}
			ImGui::SameLine();
			if (ImGui::Button("Cancel")) ImGui::CloseCurrentPopup();
			ImGui::EndPopup();
		}
		if (const auto* clip = animations->FindTransformClip(ui.positionAnimationName))
			changed |= DrawTransformTimeline(owner, *animations, *clip, ui);
		else if (!clips.empty())
			changed |= DrawAnimationOverview(*animations, machine, sounds, states, ui);
		ImGui::Unindent();
	}
	if (sounds && ui.showSoundControls && ImGui::CollapsingHeader("Sounds"))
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
			ui.soundEventWindowOpen = true;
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

	if (!ui.showSoundControls)
	{
		ui.previewSoundTimelineInitialized = false;
		ui.soundEventWindowOpen = false;
		ui.soundBrowserOpen = false;
		ui.draggingSoundTimelineEvent = -1;
		if (!ui.soundPreviewAudioKey.empty())
		{
			Audio::StopSound(ui.soundPreviewAudioKey);
			ui.soundPreviewAudioKey.clear();
		}
	}
	if (sounds && ui.showSoundControls && ui.soundEventWindowOpen)
	{
		bool windowOpen = ui.soundEventWindowOpen;
		if (ImGui::Begin("Add Sound Event", &windowOpen, ImGuiWindowFlags_AlwaysAutoResize))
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
		const std::string soundPreview = ui.soundEventSoundPath.empty()
			? "<Select sound or folder>"
			: std::filesystem::path(ui.soundEventSoundPath).filename().string();
		ImGui::Text("%s: %s", ui.soundEventRandomSample ? "Folder" : "Sound", soundPreview.c_str());
		ImGui::SameLine();
		if (ImGui::Button("Browse..."))
		{
			ui.soundBrowserOpen = true;
			ui.soundBrowserSelectedFile.clear();
			std::filesystem::path current(ui.soundEventSoundPath);
			if (current.generic_string().rfind("audio/", 0) == 0)
				current = current.lexically_relative("audio");
			else
				current.clear();
			if (ui.soundEventRandomSample && !current.empty())
				ui.soundBrowserDirectory = current.generic_string();
			else
				ui.soundBrowserDirectory = current.has_filename() ? current.parent_path().generic_string() : current.generic_string();
		}
		ImGui::SetNextItemWidth(110.0f);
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
			windowOpen = false;
		}
		ImGui::SameLine();
		if (ImGui::Button("Cancel")) windowOpen = false;
		}
		ImGui::End();
		ui.soundEventWindowOpen = windowOpen;
	}
	if (sounds && ui.showSoundControls && ui.soundBrowserOpen)
	{
		bool browserOpen = ui.soundBrowserOpen;
		if (ImGui::Begin("Sound Browser", &browserOpen, ImGuiWindowFlags_NoCollapse))
		{
			const std::filesystem::path audioRoot = Root::Current().Projects().ProjectAssetsDirectory() / "audio";
			ImGui::TextUnformatted("Audio Assets");
			ImGui::Separator();
			const float folderPaneWidth = 220.0f;
			ImGui::BeginChild("SoundFolders", ImVec2(folderPaneWidth, 320.0f), true);
			const std::filesystem::path selectedDirectory(ui.soundBrowserDirectory);
			std::function<void(const std::filesystem::path&, const std::filesystem::path&)> drawFolders;
			drawFolders = [&](const std::filesystem::path& directory, const std::filesystem::path& relativeDirectory)
			{
				std::vector<std::filesystem::directory_entry> folders;
				std::error_code error;
				for (std::filesystem::directory_iterator iterator(directory, error), end;
					iterator != end && !error; iterator.increment(error))
					if (iterator->is_directory(error))
						folders.push_back(*iterator);
				std::sort(folders.begin(), folders.end(), [](const auto& left, const auto& right)
				{
					return left.path().filename().string() < right.path().filename().string();
				});
				for (const auto& folder : folders)
				{
					const auto relativeFolder = relativeDirectory / folder.path().filename();
					const std::string folderId = relativeFolder.generic_string();
					const bool selected = folderId == selectedDirectory.generic_string();
					const bool open = ImGui::TreeNodeEx(folderId.c_str(),
						ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth
						| (selected ? ImGuiTreeNodeFlags_Selected : 0), "%s", folder.path().filename().string().c_str());
					if (ImGui::IsItemClicked())
						ui.soundBrowserDirectory = folderId;
					if (open)
					{
						drawFolders(folder.path(), relativeFolder);
						ImGui::TreePop();
					}
				}
			};
			std::error_code rootError;
			if (std::filesystem::is_directory(audioRoot, rootError) && !rootError)
				drawFolders(audioRoot, {});
			ImGui::EndChild();
			ImGui::SameLine();
			ImGui::BeginChild("SoundFiles", ImVec2(0.0f, 320.0f), true);
			ImGui::Text("%s", ui.soundBrowserDirectory.empty() ? "audio" : ("audio/" + ui.soundBrowserDirectory).c_str());
			ImGui::Separator();
			std::vector<std::filesystem::directory_entry> soundFiles;
			const std::filesystem::path currentDirectory = audioRoot / selectedDirectory;
			std::error_code filesError;
			if (std::filesystem::is_directory(currentDirectory, filesError) && !filesError)
			{
				for (std::filesystem::directory_iterator iterator(currentDirectory, filesError), end;
					iterator != end && !filesError; iterator.increment(filesError))
				{
					if (!iterator->is_regular_file(filesError))
						continue;
					const std::string extension = iterator->path().extension().string();
					if (extension == ".wav" || extension == ".mp3" || extension == ".ogg" || extension == ".flac")
						soundFiles.push_back(*iterator);
				}
			}
			std::sort(soundFiles.begin(), soundFiles.end(), [](const auto& left, const auto& right)
			{
				return left.path().filename().string() < right.path().filename().string();
			});
			for (const auto& soundFile : soundFiles)
			{
				const std::string fileName = soundFile.path().filename().string();
				const std::string relativeFile = (selectedDirectory / soundFile.path().filename()).generic_string();
				if (ImGui::Selectable(fileName.c_str(), ui.soundBrowserSelectedFile == relativeFile))
					ui.soundBrowserSelectedFile = relativeFile;
			}
			if (soundFiles.empty())
				ImGui::TextDisabled("No supported audio files in this folder.");
			ImGui::EndChild();

			const std::filesystem::path selectedFile(ui.soundBrowserSelectedFile);
			const std::filesystem::path selectedFilePath = audioRoot / selectedFile;
			const bool hasSelectedFile = !ui.soundBrowserSelectedFile.empty()
				&& std::filesystem::is_regular_file(selectedFilePath, filesError);
			ImGui::BeginDisabled(!hasSelectedFile);
			if (ImGui::Button("Play Preview") && hasSelectedFile)
			{
				if (!ui.soundPreviewAudioKey.empty())
					Audio::StopSound(ui.soundPreviewAudioKey);
				ui.soundPreviewAudioKey = "__aquanact_editor_preview__:" + ui.soundBrowserSelectedFile;
				if (!Audio::IsSoundLoaded(ui.soundPreviewAudioKey))
					Audio::LoadSound(ui.soundPreviewAudioKey, selectedFilePath.string());
				Audio::PlaySound(ui.soundPreviewAudioKey);
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(ui.soundPreviewAudioKey.empty());
			if (ImGui::Button("Stop Preview") && !ui.soundPreviewAudioKey.empty())
				Audio::StopSound(ui.soundPreviewAudioKey);
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(ui.soundBrowserDirectory.empty());
			if (ImGui::Button("Use This Folder") && !ui.soundBrowserDirectory.empty())
			{
				ui.soundEventSoundPath = "audio/" + ui.soundBrowserDirectory;
				ui.soundEventRandomSample = true;
				browserOpen = false;
			}
			ImGui::EndDisabled();
			ImGui::SameLine();
			ImGui::BeginDisabled(!hasSelectedFile);
			if (ImGui::Button("Use Selected Sound") && hasSelectedFile)
			{
				ui.soundEventSoundPath = "audio/" + ui.soundBrowserSelectedFile;
				ui.soundEventRandomSample = false;
				browserOpen = false;
			}
			ImGui::EndDisabled();
		}
		ImGui::End();
		if (!browserOpen && !ui.soundPreviewAudioKey.empty())
		{
			Audio::StopSound(ui.soundPreviewAudioKey);
			ui.soundPreviewAudioKey.clear();
		}
		ui.soundBrowserOpen = browserOpen;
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

	const auto addSources = [&sources](const Entity& entity, EntityStateMachine::OperandType type,
		unsigned int parentDepth = 0)
	{
		const Entity* parent = parentDepth ? &entity : nullptr;
		std::vector<BindableMember> entityMembers = EntityStateConditionMembers(entity.GetBindableMembers());
		if (!entityMembers.empty())
			sources.push_back({ {}, "Entity", std::move(entityMembers), type, parentDepth, parent });
		sources.push_back({ Entity::PhysicsBindingSource, "Physics", Entity::PhysicsBindableMembers(), type, parentDepth, parent });
		for (const Component* component : entity.Components())
		{
			if (!component)
				continue;
			std::vector<BindableMember> members = EntityStateConditionMembers(component->GetBindableMembers());
			if (!members.empty())
				sources.push_back({ component->Name(), component->Name(), std::move(members), type, parentDepth, parent });
		}
	};
	addSources(*owner, EntityStateMachine::OperandType::Binding);
	if (const Scene* scene = Root::HasCurrent() ? Root::Current().Scenes().ActiveLevel() : nullptr)
		if (const Entity* player = scene->PlayerEntity())
			addSources(*player, EntityStateMachine::OperandType::PlayerBinding);
	unsigned int parentDepth = 1;
	for (const Entity* parent = owner->Parent(); parent; parent = parent->Parent(), ++parentDepth)
		addSources(*parent, EntityStateMachine::OperandType::ParentBinding, parentDepth);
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
			ui.editingStateIndex = static_cast<int>(stateIndex);
			ui.addStatePopupInitialized = false;
			ui.editStatePopupRequested = true;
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

bool EntityStateMachineWindow::DrawAnimationOverview(
	Animations& animations, EntityStateMachine* machine, Sounds* sounds,
	const std::vector<EntityStateMachine::State>& states,
	EntityStateMachineMediaUiState& ui)
{
	bool changed = false;
	const std::vector<std::string>& animationNames = animations.Names();
	if (states.empty() && ui.previewAnimationName.empty())
	{
		ImGui::TextDisabled("No animation clips are available.");
		return changed;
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
		ImGui::SetNextItemWidth(120.0f);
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
		ImGui::SameLine();
		if (ImGui::Checkbox("Sounds", &ui.showSoundControls))
			ui.previewSoundTimelineInitialized = false;
		if (ui.showSoundControls)
		{
		std::string soundComboPreview = "Sound Events";
		if (!ui.previewAnimationName.empty())
			soundComboPreview = "Clip preview";
		else if (sounds)
		{
			const auto& events = sounds->EventsFor(states[static_cast<std::size_t>(ui.previewStateIndex)].name);
			if (ui.selectedSoundStateIndex == ui.previewStateIndex
				&& ui.selectedSoundEventIndex >= 0
				&& ui.selectedSoundEventIndex < static_cast<int>(events.size()))
			{
				const Sounds::Event& event = events[static_cast<std::size_t>(ui.selectedSoundEventIndex)];
				soundComboPreview = "Frame " + std::to_string(static_cast<int>(std::round(event.frame)))
					+ ": " + std::filesystem::path(event.soundName).filename().string();
			}
		}
		ImGui::BeginDisabled(!sounds || !ui.previewAnimationName.empty());
		ImGui::SetNextItemWidth(125.0f);
		if (ImGui::BeginCombo("##PreviewSoundEvents", soundComboPreview.c_str()))
		{
			if (ImGui::Selectable("+ Add Sound Event..."))
			{
				ui.selectedSoundStateIndex = ui.previewStateIndex;
				ui.selectedSoundEventIndex = -1;
				ui.soundEventFrame = ui.previewFrame + 1;
				ui.soundEventVolume = 100.0f;
				ui.soundEventSoundPath.clear();
				ui.soundEventRandomSample = false;
				ui.soundEventWindowOpen = true;
			}
			const auto& events = sounds->EventsFor(states[static_cast<std::size_t>(ui.previewStateIndex)].name);
			if (events.empty())
				ImGui::TextDisabled("No sound events for this state.");
			for (std::size_t index = 0; index < events.size(); ++index)
			{
				const Sounds::Event& event = events[index];
				const std::string eventName = std::filesystem::path(event.soundName).filename().string();
				const std::string label = "Frame " + std::to_string(static_cast<int>(std::round(event.frame)))
					+ ": " + eventName + (event.randomSample ? " [Random]" : "");
				if (ImGui::Selectable(label.c_str(), ui.selectedSoundEventIndex == static_cast<int>(index)
					&& ui.selectedSoundStateIndex == ui.previewStateIndex))
				{
					ui.selectedSoundStateIndex = ui.previewStateIndex;
					ui.selectedSoundEventIndex = static_cast<int>(index);
					ui.soundEventFrame = static_cast<int>(std::round(event.frame));
					ui.soundEventVolume = event.volume;
					ui.soundEventSoundPath = event.soundName;
					ui.soundEventRandomSample = event.randomSample;
					ui.soundEventWindowOpen = true;
				}
			}
			ImGui::EndCombo();
		}
		ImGui::EndDisabled();
		}
	}

	EntityStateMachine::State clipPreview;
	clipPreview.animationName = ui.previewAnimationName;
	const EntityStateMachine::State& previewState = ui.previewAnimationName.empty()
		? states[static_cast<std::size_t>(ui.previewStateIndex)] : clipPreview;
	if (ui.showSoundControls && machine && ui.previewAnimationName.empty())
	{
		float stateVolume = previewState.soundVolume;
		ImGui::SetNextItemWidth(180.0f);
		if (ImGui::SliderFloat("State Volume", &stateVolume, 0.0f, 100.0f, "%.0f%%"))
			changed |= machine->SetStateSoundVolume(previewState.name, stateVolume);
		if (ImGui::IsItemHovered())
			ImGui::SetTooltip("Scales all sound events in this state.");
	}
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
		return changed;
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
		const float timelineWidth = std::max(1.0f, ImGui::GetContentRegionAvail().x);
		ImGui::InvisibleButton("##PreviewTimeline", ImVec2(timelineWidth, 24.0f));
		const ImVec2 timelineMin = ImGui::GetItemRectMin();
		const ImVec2 timelineMax = ImGui::GetItemRectMax();
		const float timelineLeft = timelineMin.x + 5.0f;
		const float timelineRight = std::max(timelineLeft + 1.0f, timelineMax.x - 5.0f);
		const float timelineSpan = timelineRight - timelineLeft;
		const float frameRange = static_cast<float>(std::max(1, lastFrame));
		const float sourceFrameRange = static_cast<float>(std::max(0, animator->ClipFrameCount(previewClip) - 1));
		const float sourceDurationTicks = animator->ClipDurationTicks(previewClip);
		const auto frameToX = [&](float zeroBasedFrame)
		{
			return timelineLeft + std::clamp(zeroBasedFrame / frameRange, 0.0f, 1.0f) * timelineSpan;
		};
		const auto frameAtX = [&](float x)
		{
			return std::clamp(static_cast<int>(std::round(
				(std::clamp(x, timelineLeft, timelineRight) - timelineLeft) / timelineSpan * frameRange)), 0, lastFrame);
		};
		const auto eventToTimelineFrame = [&](float eventFrame)
		{
			if (sourceFrameRange <= 0.0f || sourceDurationTicks <= 0.0f || ticksPerSecond <= 0.0f)
				return 0.0f;
			const float eventTicks = sourceDurationTicks
				* std::clamp((eventFrame - 1.0f) / sourceFrameRange, 0.0f, 1.0f);
			return std::clamp((eventTicks - clipStartTicks) / ticksPerSecond * mayaFramesPerSecond,
				0.0f, frameRange);
		};
		const auto timelineToEventFrame = [&](int timelineFrame)
		{
			if (sourceFrameRange <= 0.0f || sourceDurationTicks <= 0.0f || ticksPerSecond <= 0.0f)
				return 1.0f;
			const float eventTicks = clipStartTicks + static_cast<float>(timelineFrame)
				/ mayaFramesPerSecond * ticksPerSecond;
			return 1.0f + std::clamp(eventTicks / sourceDurationTicks, 0.0f, 1.0f) * sourceFrameRange;
		};
		ImDrawList* drawList = ImGui::GetWindowDrawList();
		drawList->AddRectFilled(timelineMin, timelineMax, IM_COL32(35, 39, 46, 255), 4.0f);
		drawList->AddRect(timelineMin, timelineMax, IM_COL32(90, 96, 106, 255), 4.0f);
		const std::vector<Sounds::Event> noTimelineEvents;
		const auto& timelineEvents = ui.showSoundControls && sounds && ui.previewAnimationName.empty() && !previewState.name.empty()
			? sounds->EventsFor(previewState.name) : noTimelineEvents;
		const float currentFrameX = frameToX(static_cast<float>(ui.previewFrame));
		drawList->AddLine(ImVec2(currentFrameX, timelineMin.y + 1.0f),
			ImVec2(currentFrameX, timelineMax.y - 1.0f), IM_COL32(255, 170, 55, 255), 9.0f);
		for (std::size_t index = 0; index < timelineEvents.size(); ++index)
		{
			const float eventFrame = ui.draggingSoundTimelineEvent == static_cast<int>(index)
				? static_cast<float>(ui.draggedSoundTimelineFrame)
				: eventToTimelineFrame(timelineEvents[index].frame);
			const float x = frameToX(eventFrame);
			const ImU32 soundColor = IM_COL32(70, 210, 255, 255);
			drawList->AddLine(ImVec2(x, timelineMin.y + 2.0f), ImVec2(x, timelineMax.y - 2.0f), soundColor, 6.0f);
		}
		if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		{
			ui.previewPlaying = false;
			animator->SetPaused(true);
			const float mouseX = ImGui::GetIO().MousePos.x;
			float nearestDistance = 10.0f;
			int nearestEvent = -1;
			for (std::size_t index = 0; index < timelineEvents.size(); ++index)
			{
				const float eventFrame = eventToTimelineFrame(timelineEvents[index].frame);
				const float distance = std::abs(frameToX(eventFrame) - mouseX);
				if (distance < nearestDistance)
				{
					nearestDistance = distance;
					nearestEvent = static_cast<int>(index);
				}
			}
			const float currentFrameDistance = std::abs(currentFrameX - mouseX);
			if (nearestEvent >= 0 && nearestDistance <= currentFrameDistance)
			{
				ui.draggingSoundTimelineEvent = nearestEvent;
				ui.draggingPreviewPlayhead = false;
				ui.draggedSoundTimelineFrame = frameAtX(mouseX);
				ui.selectedSoundStateIndex = ui.previewStateIndex;
				ui.selectedSoundEventIndex = nearestEvent;
			}
			else
			{
				ui.previewFrame = frameAtX(mouseX);
				ui.draggingPreviewPlayhead = true;
			}
		}
		if (ui.draggingPreviewPlayhead)
		{
			if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
				ui.previewFrame = frameAtX(ImGui::GetIO().MousePos.x);
			if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
			{
				ui.previewFrame = frameAtX(ImGui::GetIO().MousePos.x);
				ui.draggingPreviewPlayhead = false;
			}
			else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
				ui.draggingPreviewPlayhead = false;
		}
		if (ui.draggingSoundTimelineEvent >= 0 && ui.draggingSoundTimelineEvent < static_cast<int>(timelineEvents.size()))
		{
			if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
				ui.draggedSoundTimelineFrame = frameAtX(ImGui::GetIO().MousePos.x);
			if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
			{
				ui.draggedSoundTimelineFrame = frameAtX(ImGui::GetIO().MousePos.x);
				Sounds::Event movedEvent = timelineEvents[static_cast<std::size_t>(ui.draggingSoundTimelineEvent)];
				movedEvent.frame = timelineToEventFrame(ui.draggedSoundTimelineFrame);
				changed |= sounds->Edit(previewState.name, static_cast<std::size_t>(ui.draggingSoundTimelineEvent), movedEvent);
				ui.draggingSoundTimelineEvent = -1;
			}
		}
		if (ui.draggingSoundTimelineEvent >= 0 && !ImGui::IsMouseDown(ImGuiMouseButton_Left)
			&& !ImGui::IsMouseReleased(ImGuiMouseButton_Left))
			ui.draggingSoundTimelineEvent = -1;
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
		if (ui.showSoundControls && sounds && !previewState.name.empty())
		{
			const float currentTicks = clipStartTicks + static_cast<float>(ui.previewFrame)
				/ mayaFramesPerSecond * ticksPerSecond;
			if (!ui.previewSoundTimelineInitialized || ui.previewSoundStateName != previewState.name)
			{
				ui.previewSoundStateName = previewState.name;
				ui.previewSoundPreviousTicks = currentTicks;
				ui.previewSoundTimelineInitialized = true;
				if (ui.previewFrame == 0)
					sounds->PlayAtStateStart(previewState.name, true, previewState.soundVolume);
			}
			else if (currentTicks > ui.previewSoundPreviousTicks ||
				(ui.previewPlaying && currentTicks < ui.previewSoundPreviousTicks))
			{
				sounds->PlayCrossed(previewState.name, ui.previewSoundPreviousTicks, currentTicks,
					animator->ClipDurationTicks(previewClip), animator->ClipFrameCount(previewClip),
					true, previewState.soundVolume);
				ui.previewSoundPreviousTicks = currentTicks;
			}
			else if (currentTicks < ui.previewSoundPreviousTicks)
			{
				ui.previewSoundPreviousTicks = currentTicks;
			}
		}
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
	return changed;
}

void EntityStateMachineWindow::DrawTransitionOverview(
	const std::vector<EntityStateMachine::Transition>& transitions,
	const std::vector<EntityStateBindingSource>& bindingSources,
	EntityStateMachineUiState& ui, const Entity* owner)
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
						ImGui::TextUnformatted(ConditionToText(condition, bindingSources, owner).c_str());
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
				ui.soundEventWindowOpen = true;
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
	const auto selectMemberInScope = [&]
	{
		const auto existing = std::find_if(sources.begin(), sources.end(), [&operand](const auto& source)
		{
			return source.MatchesScope(operand) && source.componentName == operand.componentName
				&& std::any_of(source.members.begin(), source.members.end(),
					[&operand](const auto& member) { return member.name == operand.memberName; });
		});
		if (existing != sources.end())
			return;
		const auto first = std::find_if(sources.begin(), sources.end(),
			[&operand](const auto& source) { return source.MatchesScope(operand); });
		operand.componentName = first == sources.end() ? std::string{} : first->componentName;
		operand.memberName = first == sources.end() ? std::string{} : first->members.front().name;
	};
	using OperandType = EntityStateMachine::OperandType;
	if (drawType)
	{
		const std::pair<const char*, OperandType> standardSources[] = {
			{ "Constant", OperandType::Constant },
			{ "Entity", OperandType::Binding },
			{ "Player", OperandType::PlayerBinding }
		};
		std::string preview = "<source unavailable>";
		for (const auto& [name, type] : standardSources)
			if (type == operand.type)
				preview = name;
		if (operand.type == OperandType::ParentBinding)
		{
			const auto selected = std::find_if(sources.begin(), sources.end(),
				[&operand](const auto& source) { return source.MatchesScope(operand); });
			preview = selected == sources.end() ? "<parent unavailable>" : std::string(selected->parent->DisplayName());
		}
		EngineGuiWidgets::SetComboWidthToContents(preview.c_str());
		if (ImGui::BeginCombo("##OperandType", preview.c_str()))
		{
			const auto drawOption = [&](const char* label, OperandType type, unsigned int parentDepth)
			{
				const bool selected = operand.type == type
					&& (type != OperandType::ParentBinding || operand.parentDepth == parentDepth);
				if (ImGui::Selectable(label, selected))
				{
					operand.type = type;
					if (type == OperandType::ParentBinding)
						operand.parentDepth = parentDepth;
					if (type != OperandType::Constant)
						selectMemberInScope();
				}
				if (selected)
					ImGui::SetItemDefaultFocus();
			};
			for (const auto& [name, type] : standardSources)
				drawOption(name, type, 0);
			unsigned int previousDepth = 0;
			for (const auto& candidate : sources)
			{
				if (!candidate.parent || candidate.parentDepth == previousDepth)
					continue;
				previousDepth = candidate.parentDepth;
				const std::string label = std::string(candidate.parent->DisplayName())
					+ "##Ancestor" + std::to_string(previousDepth);
				drawOption(label.c_str(), OperandType::ParentBinding, previousDepth);
			}
			ImGui::EndCombo();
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
	for (const auto& candidate : sources)
		if (candidate.MatchesScope(operand) && candidate.componentName == operand.componentName)
		{
			source = &candidate;
			break;
		}
	EngineGuiWidgets::SetComboWidthToContents(source ? source->label.c_str() : "<select variable>");
	if (ImGui::BeginCombo("##OperandVariable", source ? source->label.c_str() : "<select variable>"))
	{
		for (const auto& candidate : sources)
		{
			if (candidate.MatchesScope(operand) && ImGui::Selectable(candidate.label.c_str(), source == &candidate))
			{
				operand.componentName = candidate.componentName;
				operand.memberName = candidate.members.front().name;
				source = &candidate;
			}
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
	const std::vector<EntityStateBindingSource>& bindingSources, const Entity* owner)
{
	const bool booleanCondition = IsBooleanCondition(condition, bindingSources);
	const auto operandText = [booleanCondition, owner](const EntityStateMachine::Operand& operand)
	{
		if (booleanCondition && operand.type == EntityStateMachine::OperandType::Constant)
		{
			return std::string(operand.constantValue != 0.0f ? "true" : "false");
		}
		return EntityStateMachine::OperandToString(operand, owner);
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
		if (operand.type == EntityStateMachine::OperandType::Constant)
			return false;
		for (const EntityStateBindingSource& source : sources)
		{
			if (!source.MatchesScope(operand) || source.componentName != operand.componentName)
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
	std::size_t conditionIndex, const Entity* owner)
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
	ImGui::TextUnformatted(ConditionToText(condition, bindingSources, owner).c_str());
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
		if (DrawConditionEditor(condition, bindingSources, booleanCondition, ui, conditionIndex, machine.Owner()))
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

bool EntityStateMachineWindow::DrawAnimationSelector(const std::vector<std::string>& animationNames,
	std::string& selectedAnimation, const Animations* animations, std::string* selectedTransform)
{
	const bool hasTransform = selectedTransform && !selectedTransform->empty();
	std::string preview = selectedAnimation.empty() ? "<none>" : AnimationFileName(selectedAnimation);
	if (hasTransform)
	{
		preview = AnimationFileName(*selectedTransform) + " [Transform]";
		if (!selectedAnimation.empty())
			preview += " + " + AnimationFileName(selectedAnimation);
	}
	if (!ImGui::BeginCombo("Animation", preview.c_str()))
		return false;

	bool changed = false;
	const bool noSelection = selectedAnimation.empty() && !hasTransform;
	if (ImGui::Selectable("<none>", noSelection))
	{
		selectedAnimation.clear();
		if (selectedTransform)
			selectedTransform->clear();
		changed = true;
	}
	if (noSelection)
		ImGui::SetItemDefaultFocus();
	for (const std::string& name : animationNames)
	{
		const bool selected = !hasTransform && name == selectedAnimation;
		if (ImGui::Selectable((AnimationFileName(name) + "##Skeletal_" + name).c_str(), selected))
		{
			selectedAnimation = name;
			if (selectedTransform)
				selectedTransform->clear();
			changed = true;
		}
		if (selected)
			ImGui::SetItemDefaultFocus();
	}
	if (animations && selectedTransform)
	{
		for (const auto& clip : animations->PositionClips())
		{
			const bool selected = clip.name == *selectedTransform;
			if (ImGui::Selectable((clip.name + " [Transform]").c_str(), selected))
			{
				selectedAnimation.clear();
				*selectedTransform = clip.name;
				changed = true;
			}
			if (selected)
				ImGui::SetItemDefaultFocus();
		}
	}
	ImGui::EndCombo();
	return changed;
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
		ui.stateEditAnimationSelectionChanged = false;
		if (ui.editingStateIndex >= 0 && static_cast<std::size_t>(ui.editingStateIndex) < states.size())
		{
			const auto& state = states[static_cast<std::size_t>(ui.editingStateIndex)];
			CopyStateName(ui.stateEditName, sizeof(ui.stateEditName), state.name);
			ui.stateEditAnimationName = state.animationName;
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
			ui.stateEditAnimationName.clear();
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
			ui.stateEditError.clear();
		}
		ui.addStatePopupInitialized = true;
	}

	Entity* owner = machine.Owner();
	const Animations* animations = owner ? owner->GetComponent<Animations>() : nullptr;
	ImGui::InputText("State Name", ui.stateEditName, sizeof(ui.stateEditName));
	if ((!animationNames.empty() || ui.stateEditUseAnimationSequence)
		&& ImGui::Checkbox("Sequence", &ui.stateEditUseAnimationSequence)
		&& ui.stateEditUseAnimationSequence)
	{
		ui.stateEditTransformAnimationName.clear();
		ui.stateEditAnimationSelectionChanged = true;
		if (ui.stateEditAnimationSequence.empty() && !ui.stateEditAnimationName.empty())
			ui.stateEditAnimationSequence.emplace_back(ui.stateEditAnimationName);
	}
	if (!ui.stateEditUseAnimationSequence)
	{
		ui.stateEditAnimationSelectionChanged |= DrawAnimationSelector(animationNames,
			ui.stateEditAnimationName, animations, &ui.stateEditTransformAnimationName);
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
		DrawAnimationSelector(animationNames, ui.stateEditAnimationName);
		if (ImGui::Button("Add Animation") && !ui.stateEditAnimationName.empty()
			&& std::find(ui.stateEditAnimationSequence.begin(), ui.stateEditAnimationSequence.end(), ui.stateEditAnimationName)
				== ui.stateEditAnimationSequence.end())
		{
			ui.stateEditAnimationSequence.emplace_back(ui.stateEditAnimationName);
		}
	}
	const Mesh* mesh = owner ? owner->GetMesh() : nullptr;
	const bool transformOnly = !ui.stateEditUseAnimationSequence && ui.stateEditAnimationName.empty()
		&& !ui.stateEditTransformAnimationName.empty();
	if (mesh && mesh->HasSkeleton() && !transformOnly)
		ImGui::Checkbox("Partition animation to bone branch", &ui.stateEditUseAnimationPartition);
	else
		ui.stateEditUseAnimationPartition = false;
	if (ui.stateEditUseAnimationPartition)
	{
		const char* selectedBone = ui.stateEditPartitionBoneName.empty()
			? "<select bone>" : ui.stateEditPartitionBoneName.c_str();
		if (ImGui::BeginCombo("Partition Bone", selectedBone))
		{
			for (const auto& [boneName, boneIndex] : mesh->GetSkeleton().boneMapping)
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
	}
	ImGui::Checkbox("Block Movement", &ui.stateEditBlocksMovement);
	ImGui::Checkbox("Blocks Input", &ui.stateEditBlocksInput);
	ImGui::Checkbox("Wait for animation to finish", &ui.stateEditWaitForCompletion);
	ImGui::Checkbox("Loop", &ui.stateEditLoop);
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
	const bool validPartitionBone = mesh && mesh->GetSkeleton().boneMapping.contains(ui.stateEditPartitionBoneName);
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
				if (ui.stateEditAnimationSelectionChanged)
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
