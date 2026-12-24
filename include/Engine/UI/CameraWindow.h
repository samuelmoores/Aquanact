#pragma once

#include <glm/glm.hpp>

class CameraPathCreator;
class EngineCamera;
class Scene;

class CameraWindow
{
public:
	void Draw(CameraPathCreator& cameraPath, bool& open, bool& showCameraPath);
	bool UpdateEngineCameraFollow(const CameraPathCreator& cameraPath, const Scene* scene, EngineCamera& camera);

private:
	glm::vec3 m_curveTranslation{ 0.0f };
	bool m_engineCameraFollow = false;
	float m_followPathPosition = 0.0f;
	int m_followSelectedPoint = -1;
};
