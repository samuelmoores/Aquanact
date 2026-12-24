#pragma once

#include <string>

class SceneManager;

class SceneListWindow
{
public:
	// Returns true when deleting the active scene changes the editor's scene.
	bool Draw(SceneManager& scenes, bool& open);

private:
	void DrawRenameDialog(SceneManager& scenes);
	bool DrawDeleteDialog(SceneManager& scenes);

	std::string m_sceneToEdit;
	char m_sceneNameInput[128]{};
	std::string m_editError;
};
