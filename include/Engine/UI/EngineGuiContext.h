#pragma once

class Camera;
class FileManager;
class ProjectManager;
class SceneManager;
class Window;
class CameraPathCreator;

struct EngineGuiSelection
{
	// Entity IDs remain stable when the scene vector is reordered or an earlier
	// object is removed. Zero is reserved for no selection.
	unsigned int entityId = 0;
	int skeletalSocketIndex = -1;
	// Imported mesh child selected in the scene hierarchy; -1 selects the entity.
	int submeshIndex = -1;
	// Runtime entity that owns components for the selected submesh child.
	unsigned int submeshComponentEntityId = 0;
	// Point lights are stored in a fixed-capacity vector and are currently only
	// appended, so their index is sufficient for editor selection. -1 is none.
	int pointLightIndex = -1;
	int spotLightIndex = -1;
	bool directionalLightSelected = false;
	// Index into the active scene's independent level-collider collection.
	int levelColliderIndex = -1;
};

// Visibility owned by EngineGUI and shared with the menu and window dispatch.
struct EngineGuiWindowState
{
	bool showSceneWindow = true;
	bool showSceneListWindow = false;
	bool showLevelColliderWindow = false;
	bool showEntityWindow = false;
	bool showFileExplorer = false;
	bool showInputMapWindow = false;
	bool showCameraWindow = false;
	bool showAudioWindow = false;
	bool showCutsceneWindow = true;
	bool showInstanceManagerWindow = false;
	bool showSpawnManagerWindow = false;
	bool showParticleSystemWindow = false;
	bool showShaderWindow = false;
};

// One-frame requests emitted by the menu and consumed by popup owners.
struct EngineGuiPopupRequests
{
	bool keybinds = false;
	bool buildGame = false;
	bool gameSettings = false;
	bool addCodeFile = false;
	bool newScene = false;
	bool deleteComponent = false;
};

// Non-owning dependencies valid for the duration of one EngineGUI frame.
struct EngineGuiFrameContext
{
	Window* window = nullptr;
	const Camera* camera = nullptr;
	FileManager* fileManager = nullptr;
	SceneManager* sceneManager = nullptr;
	ProjectManager* projectManager = nullptr;
	EngineGuiSelection* selection = nullptr;
	bool* gizmoTranslate = nullptr;
	bool* gizmoRotate = nullptr;
	bool* gizmoScale = nullptr;
	bool* boxFaceDragMode = nullptr;
	CameraPathCreator* cameraPath = nullptr;
	bool* showCameraPath = nullptr;
	bool* entityWindowOpen = nullptr;
};
