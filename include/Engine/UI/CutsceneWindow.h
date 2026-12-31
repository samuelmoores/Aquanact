#pragma once

class ProjectManager;
class SceneManager;

class CutsceneWindow
{
public:
	void Draw(SceneManager& scenes, ProjectManager& projects, bool& open);
	void UseEngineCamera() { m_engineCamera = true; }

private:
	float m_time = 0.0f;
	bool m_playing = false;
	bool m_engineCamera = true;
	int m_selectedTrack = -1;
	int m_selectedSoundEvent = -1;
	int m_selectedCameraPoint = -1;
	float m_lastEvaluatedTime = -1.0f;
	bool m_wasOpen = false;
};
