#include "Engine/UI/SceneListWindow.h"

#include "Engine/Core/FrontEndManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/UI/EngineGuiWidgets.h"

#include <imgui.h>
#include <cstdio>

namespace
{
	constexpr char RenamePopup[] = "Rename Scene";
	constexpr char DeletePopup[] = "Delete Scene";

	void UpdateLaunchDestinations(const std::string& previous, const std::string& replacement)
	{
		FrontEndManager& frontEnd = Root::Current().FrontEnd();
		frontEnd.Creator().ReplaceSceneDestination(previous, replacement);
		frontEnd.RuntimeGUI().ReplaceSceneDestination(previous, replacement);
	}
}

bool SceneListWindow::Draw(SceneManager& scenes, bool& open)
{
	if (!open)
		return false;

	ImGui::SetNextWindowSize(ImVec2(440.0f, 320.0f), ImGuiCond_FirstUseEver);
	EngineGuiWidgets::WindowScope window("Scene List", &open);
	if (!window)
		return false;

	const char* requestedPopup = nullptr;
	const auto drawScenes = [&](const char* label, SceneManager::SceneKind kind)
	{
		ImGui::SeparatorText(label);
		const auto names = scenes.SceneNames(kind);
		if (names.empty())
		{
			ImGui::TextDisabled(kind == SceneManager::SceneKind::Level ? "No levels" : "No cutscenes");
			return;
		}
		if (!ImGui::BeginTable(label, 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp))
			return;

		ImGui::TableSetupColumn("Scene", ImGuiTableColumnFlags_WidthStretch);
		const ImGuiStyle& style = ImGui::GetStyle();
		const float actionsWidth = ImGui::CalcTextSize("Rename").x + ImGui::CalcTextSize("Delete").x
			+ style.FramePadding.x * 4.0f + style.ItemSpacing.x;
		ImGui::TableSetupColumn("Actions", ImGuiTableColumnFlags_WidthFixed, actionsWidth);

		for (const std::string& name : names)
		{
			ImGui::PushID(name.c_str());
			ImGui::TableNextRow();
			ImGui::TableSetColumnIndex(0);
			ImGui::AlignTextToFramePadding();
			ImGui::TextWrapped("%s", name.c_str());
			const bool builtIn = scenes.IsMainMenuScene(name);
			if (builtIn || (scenes.ActiveLevel() && scenes.ActiveLevel()->Name() == name))
				ImGui::TextDisabled("%s", builtIn ? "Built-in" : "Active");

			ImGui::TableSetColumnIndex(1);
			ImGui::BeginDisabled(builtIn);
			if (ImGui::Button("Rename"))
			{
				m_sceneToEdit = name;
				std::snprintf(m_sceneNameInput, sizeof(m_sceneNameInput), "%s", name.c_str());
				requestedPopup = RenamePopup;
			}
			ImGui::SameLine();
			if (ImGui::Button("Delete"))
			{
				m_sceneToEdit = name;
				requestedPopup = DeletePopup;
			}
			ImGui::EndDisabled();
			ImGui::PopID();
		}
		ImGui::EndTable();
	};

	drawScenes("Levels", SceneManager::SceneKind::Level);
	drawScenes("Cutscenes", SceneManager::SceneKind::Cutscene);

	if (requestedPopup)
	{
		m_editError.clear();
		ImGui::OpenPopup(requestedPopup);
	}
	DrawRenameDialog(scenes);
	return DrawDeleteDialog(scenes);
}

void SceneListWindow::DrawRenameDialog(SceneManager& scenes)
{
	EngineGuiWidgets::ModalScope popup(RenamePopup);
	if (!popup)
		return;

	ImGui::TextUnformatted(m_sceneToEdit.c_str());
	if (ImGui::IsWindowAppearing())
		ImGui::SetKeyboardFocusHere();
	const bool entered = ImGui::InputText("New name", m_sceneNameInput, sizeof(m_sceneNameInput),
		ImGuiInputTextFlags_EnterReturnsTrue);
	if (ImGui::Button("Rename") || entered)
	{
		std::string name = m_sceneNameInput;
		const std::size_t first = name.find_first_not_of(' ');
		if (first == std::string::npos)
			name.clear();
		else
			name = name.substr(first, name.find_last_not_of(' ') - first + 1);

		if (name == m_sceneToEdit)
			ImGui::CloseCurrentPopup();
		else if (scenes.RenameLevel(m_sceneToEdit, name))
		{
			UpdateLaunchDestinations(m_sceneToEdit, name);
			ImGui::CloseCurrentPopup();
		}
		else
			m_editError = "Enter an unused name with letters, numbers, spaces, hyphens, or underscores.";
	}
	ImGui::SameLine();
	EngineGuiWidgets::CloseButton("Cancel");
	EngineGuiWidgets::StatusMessage(m_editError);
}

bool SceneListWindow::DrawDeleteDialog(SceneManager& scenes)
{
	EngineGuiWidgets::ModalScope popup(DeletePopup);
	if (!popup)
		return false;

	ImGui::Text("Delete %s from this project?", m_sceneToEdit.c_str());
	ImGui::TextUnformatted("This removes its entities, camera path, and timeline.");
	EngineGuiWidgets::CloseButton("Cancel");
	ImGui::SetItemDefaultFocus();
	ImGui::SameLine();
	if (ImGui::Button("Delete"))
	{
		const bool wasActive = scenes.ActiveLevel() && scenes.ActiveLevel()->Name() == m_sceneToEdit;
		if (scenes.RemoveLevel(m_sceneToEdit))
		{
			UpdateLaunchDestinations(m_sceneToEdit, {});
			ImGui::CloseCurrentPopup();
			return wasActive;
		}
		m_editError = "This scene could not be deleted.";
	}
	EngineGuiWidgets::StatusMessage(m_editError);
	return false;
}
