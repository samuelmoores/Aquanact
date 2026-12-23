#include "Engine/UI/FileExplorerWindow.h"

#include "Engine/Core/FileManager.h"
#include "Engine/UI/EngineGuiWidgets.h"

#include <imgui.h>

#include <filesystem>
#include <string>

void FileExplorerWindow::Draw(FileManager& fileManager, bool& open)
{
	if (!open)
	{
		m_wasOpen = false;
		return;
	}
	if (!m_wasOpen)
	{
		fileManager.Refresh();
		m_wasOpen = true;
	}

	EngineGuiWidgets::WindowScope window(
		"File Explorer",
		&open,
		ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_AlwaysAutoResize);
	if (!window) return;

	if (ImGui::Button("Models"))
	{
		fileManager.SetRootDirectory(fileManager.RootDirectory());
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(fileManager.CurrentDirectory() == fileManager.RootDirectory());
	if (ImGui::Button("Up"))
	{
		fileManager.GoUpOneDirectory();
	}
	ImGui::EndDisabled();

	ImGui::TextWrapped("%s", fileManager.CurrentDirectory().string().c_str());

	if (fileManager.CanImportSelection() && ImGui::Button("Import Selected"))
	{
		fileManager.ImportSelected();
	}

	ImGui::Separator();
	for (const std::filesystem::directory_entry& entry : fileManager.Entries())
	{
		const std::filesystem::path entryPath = entry.path();
		const std::string label = entryPath.filename().string();
		std::error_code error;
		const bool isDirectory = entry.is_directory(error);
		if (error) continue;
		if (isDirectory)
		{
			const std::string folderLabel = "[Folder] " + label;
			if (ImGui::Selectable(folderLabel.c_str()))
			{
				fileManager.SetCurrentDirectory(entryPath);
				break;
			}
			continue;
		}

		const bool selected = fileManager.HasSelection() && fileManager.SelectedPath() == entryPath;
		if (ImGui::Selectable(label.c_str(), selected))
		{
			fileManager.SelectPath(entryPath);
		}
	}
}
