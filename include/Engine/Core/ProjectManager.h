#pragma once

#include <filesystem>
#include <chrono>
#include <cstdint>
#include <string>
#include <vector>
#include <optional>
#include <glm/vec3.hpp>

class SceneManager;
class FileSystem;
class Entity;

class ProjectManager {
public:
	explicit ProjectManager(FileSystem& fileSystem);

	bool SaveProject(const std::filesystem::path& path, const SceneManager& SceneManager, bool includeGuiPreview = true);
	bool LoadProject(const std::filesystem::path& path, SceneManager& SceneManager);
	bool CreateNewProject(const std::filesystem::path& path, SceneManager& SceneManager);
	struct EntityTransform
	{
		glm::vec3 position, rotation, scale;
	};
	void RecordEntityTransform(const Entity& entity, const EntityTransform& before, std::uint32_t controlId, bool continuous);
	void CaptureSavedState(const SceneManager& scenes);
	bool HasUnsavedChanges(const SceneManager& scenes) const;
	void ObserveEditorState(const SceneManager& SceneManager);
	void RequestEditorUndo() { m_editorUndoRequested = true; }
	void ProcessEditorUndo(SceneManager& scenes);
	const std::filesystem::path& CurrentProjectPath() const;
	std::filesystem::path PendingClassConfigurationPath() const;
	std::filesystem::path ProjectsRoot() const;
	std::filesystem::path ProjectDirectory() const;
	std::filesystem::path ProjectAssetsDirectory() const;

private:
	struct TransformUndo
	{
		unsigned int entityId;
		EntityTransform before;
	};
	struct UndoEntry
	{
		std::string snapshot;
		std::optional<TransformUndo> transform;
	};
	void ResetUndoHistory();
	void PushUndoEntry(UndoEntry entry);
	bool RestoreEditorSnapshot(SceneManager& scenes, const std::string& snapshot);
	bool RestoreEntityTransform(SceneManager& scenes, const TransformUndo& edit);
	bool ApplyProjectContents(const std::filesystem::path& path, std::string contents, SceneManager& scenes, bool undo);
	bool m_editorUndoRequested = false;
	FileSystem* m_fileSystem = nullptr;
	std::filesystem::path m_currentProjectPath;
	std::filesystem::path m_undoHistoryProjectPath;
	std::string m_savedEditorState;
	std::string m_lastObservedEditorState;
	std::vector<UndoEntry> m_editorUndoHistory;
	bool m_rebaseAfterTransform = false;
	unsigned int m_transformGestureEntityId = 0;
	std::uint32_t m_transformGestureControlId = 0;
	std::chrono::steady_clock::time_point m_lastEditorActionTime{};
};


