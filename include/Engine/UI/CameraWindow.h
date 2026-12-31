#pragma once

#include <glm/glm.hpp>
#include <array>

class CameraPathCreator;
class EngineCamera;
class Scene;

class CameraWindow
{
public:
	void Draw(CameraPathCreator& cameraPath, bool& open, bool& showCameraPath);
	void StopEngineCameraFollow() { m_engineCameraFollow = false; }
	bool UpdateEngineCameraFollow(const CameraPathCreator& cameraPath, const Scene* scene, EngineCamera& camera);

private:
	bool m_engineCameraFollow = false;
	float m_followPathPosition = 0.0f;
	int m_followSelectedPoint = -1;
	int m_nameEditPoint = -1;
	std::array<char, 128> m_pointNameBuffer{};
};
