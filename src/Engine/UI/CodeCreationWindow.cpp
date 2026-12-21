#include "Engine/UI/CodeCreationWindow.h"

#include "Engine/Core/Entity.h"
#include "Engine/Core/FileSystem.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/SpawnManager.h"
#include "Engine/Core/Window.h"
#include "Engine/UI/EngineGuiWidgets.h"
#include "Engine/UI/GameCodeMaintenance.h"

#include <GLFW/glfw3.h>
#include <imgui.h>

#include <cctype>
#include <fstream>
#include <vector>

std::string CodeCreationWindow::NormalizeClassName(const std::string& input)
{
	std::string output;
	bool capitalizeNext = true;
	for (unsigned char ch : input)
	{
		if (std::isalnum(ch))
		{
			output.push_back(capitalizeNext ? static_cast<char>(std::toupper(ch)) : static_cast<char>(ch));
			capitalizeNext = false;
		}
		else capitalizeNext = true;
	}
	return output;
}

bool CodeCreationWindow::SaveNewClassConfiguration(const std::string& className, bool attachToExistingEntity,
	const std::string& targetEntityName, bool attachToExistingInstance, const std::string& targetInstanceName)
{
	std::ofstream outFile(Root::Current().Projects().PendingClassConfigurationPath());
	if (!outFile) return false;
	outFile << "ClassName: " << className << "\n"
		<< "AttachToExistingEntity: " << std::boolalpha << attachToExistingEntity << "\n"
		<< "CreateNewEntity: " << std::boolalpha << (!attachToExistingEntity && !attachToExistingInstance) << "\n"
		<< "TargetEntityName: " << targetEntityName << "\n"
		<< "AttachToExistingInstance: " << std::boolalpha << attachToExistingInstance << "\n"
		<< "TargetInstanceName: " << targetInstanceName << "\n";
	outFile.close();
	return static_cast<bool>(outFile);
}

void CodeCreationWindow::Draw(Window* window, bool& popupRequested, ProjectManager& projectManager)
{
	if (popupRequested)
	{
		m_newCodeFileName[0] = '\0';
		m_starterProperty[0] = '\0';
		m_statusMessage.clear();
		m_createAndBuildClassName.clear();
		m_selectedEntityIndex = 0;
		m_selectedInstanceIndex = 0;
		m_targetKind = 0;
	}
	EngineGuiWidgets::ConsumePopupRequest("Add Code File##AquanactAddCodeFile", popupRequested);

	if (!ImGui::BeginPopupModal("Add Code File##AquanactAddCodeFile", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) return;
	ImGui::TextUnformatted("Create a new gameplay class:");
	ImGui::InputText("Class Name", m_newCodeFileName, sizeof(m_newCodeFileName));
	ImGui::InputTextWithHint("Starter Float Property", "Optional label",
		m_starterProperty, sizeof(m_starterProperty));
	if (m_starterProperty[0] != '\0')
	{
		float preview = 0.0f;
		ImGui::BeginDisabled();
		ImGui::PushID("Inspector preview");
		ImGui::InputFloat(m_starterProperty, &preview);
		ImGui::PopID();
		ImGui::EndDisabled();
	}

	Scene* activeScene = Root::Current().Scenes().ActiveLevel();
	static const std::vector<std::unique_ptr<Entity>> emptyEntities;
	const auto& entities = activeScene ? activeScene->Objects() : emptyEntities;
	std::vector<std::string> entityNames{ "none" };
	for (const auto& entity : entities) entityNames.push_back(entity ? entity->Name() : "<unnamed>");
	if (m_selectedEntityIndex < 0 || m_selectedEntityIndex >= static_cast<int>(entityNames.size())) m_selectedEntityIndex = 0;
	const std::vector<std::string> targetKinds{ "New Entity", "Level Entity", "Instance" };
	EngineGuiWidgets::StringCombo("Attach To", m_targetKind, targetKinds, "New Entity");

	const auto& instances = Root::Current().Spawns().Definitions();
	std::vector<std::string> instanceNames{ "none" };
	for (const auto& entry : instances) instanceNames.push_back(entry.first);
	if (m_selectedInstanceIndex < 0 || m_selectedInstanceIndex >= static_cast<int>(instanceNames.size())) m_selectedInstanceIndex = 0;
	if (m_targetKind == 1)
		EngineGuiWidgets::StringCombo("Entity", m_selectedEntityIndex, entityNames, "none");
	else if (m_targetKind == 2)
		EngineGuiWidgets::StringCombo("Instance", m_selectedInstanceIndex, instanceNames, "none");

	Entity* selectedEntity = (m_targetKind == 1 && m_selectedEntityIndex > 0 && static_cast<std::size_t>(m_selectedEntityIndex - 1) < entities.size())
		? entities[static_cast<std::size_t>(m_selectedEntityIndex - 1)].get() : nullptr;
	const std::string selectedInstance = (m_targetKind == 2 && m_selectedInstanceIndex > 0
		&& static_cast<std::size_t>(m_selectedInstanceIndex - 1) < instanceNames.size())
		? instanceNames[static_cast<std::size_t>(m_selectedInstanceIndex - 1)] : "";
	if (ImGui::Button("Create and Build"))
	{
		m_createAndBuildClassName = NormalizeClassName(m_newCodeFileName);
		if (m_createAndBuildClassName.empty()) m_statusMessage = "Enter a valid class name.";
		else { ImGui::OpenPopup("Create and Build##AquanactCreateAndBuild"); m_createAndBuildPopupRequested = false; }
	}
	if (ImGui::BeginPopupModal("Create and Build##AquanactCreateAndBuild", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::Text("Create a new component type: %s", m_createAndBuildClassName.c_str());
		ImGui::Text("Selected target: %s", selectedEntity ? selectedEntity->Name().c_str()
			: (!selectedInstance.empty() ? selectedInstance.c_str() : "none"));
		ImGui::TextWrapped("The editor will generate the new class, save the project, and then shut down so you can rebuild the game.");
		ImGui::TextWrapped("Please rebuild after the editor closes to compile the new type into the project.");
		const EngineGuiWidgets::DialogAction action = EngineGuiWidgets::ConfirmationButtons("Create and Exit");
		if (action == EngineGuiWidgets::DialogAction::Confirm)
		{
			const auto result = GameCodeMaintenance::CreateComponent(m_createAndBuildClassName, m_starterProperty);
			m_statusMessage = result.statusMessage;
			if (result.success)
			{
				const auto projectPath = projectManager.CurrentProjectPath();
				if (projectPath.empty() || !projectManager.SaveProject(projectPath, Root::Current().Scenes()))
					m_statusMessage = "Component files were created, but the project could not be saved.";
				else if (!SaveNewClassConfiguration(m_createAndBuildClassName, selectedEntity != nullptr,
					selectedEntity ? selectedEntity->Name() : "", !selectedInstance.empty(), selectedInstance))
					m_statusMessage = "Component files were created, but the pending attachment could not be saved.";
				else if (window)
					glfwSetWindowShouldClose(window->GLFW(), GLFW_TRUE);
			}
			ImGui::CloseCurrentPopup();
		}
		else if (action == EngineGuiWidgets::DialogAction::Cancel)
		{
			ImGui::CloseCurrentPopup();
		}
		ImGui::EndPopup();
	}
	ImGui::SameLine();
	if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
	EngineGuiWidgets::StatusMessage(m_statusMessage);
	ImGui::EndPopup();
}
