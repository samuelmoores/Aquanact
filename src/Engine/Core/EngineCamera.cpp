#include <glm/ext/matrix_transform.hpp>
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/gtc/constants.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>

#include "Engine/Core/EngineCamera.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Window.h"
#include "Engine/Core/Input.h"

void EngineCamera::startUp()
{
	m_window = Root::Current().WindowRef().GLFW();

	int width = 1;
	int height = 1;
	glfwGetWindowSize(m_window, &width, &height);
	if (height <= 0)
		height = 1;

	m_projection_matrix = glm::perspective(glm::radians(m_fieldOfView), static_cast<float>(width) / static_cast<float>(height), m_nearPlane, m_farPlane);
	m_position = glm::vec3(200.0f, 300.0f, 450.0f);
	m_front = glm::normalize(glm::vec3(0.0f) - m_position);
	m_up = glm::vec3(0.0f, 1.0f, 0.0f);
	m_right = glm::normalize(glm::cross(m_front, m_up));
	m_flyVelocity = glm::vec3(0.0f);
	m_view_matrix = glm::lookAt(m_position, m_position + m_front, m_up);
	SyncFlyOrientationFromFacing();
	m_lastFlyTime = static_cast<float>(glfwGetTime());
}

void EngineCamera::shutDown()
{
}

glm::mat4 EngineCamera::GetProjectionMatrix() const
{
	int width = 1;
	int height = 1;
	glfwGetWindowSize(m_window, &width, &height);
	if (height <= 0)
		height = 1;

	return glm::perspective(glm::radians(m_fieldOfView), static_cast<float>(width) / static_cast<float>(height), m_nearPlane, m_farPlane);
}

glm::mat4 EngineCamera::GetViewMatrix() const
{
	return m_view_matrix;
}

glm::vec3 EngineCamera::GetPosition() const
{
	return m_position;
}

glm::vec3 EngineCamera::GetFacing() const
{
	return m_front;
}

void EngineCamera::PrintPosition()
{
	Root::Current().Debugger().LogMessage(
		"Camera position: " + std::to_string(m_position.x) + ", " +
		std::to_string(m_position.y) + ", " +
		std::to_string(m_position.z));
}

void EngineCamera::FlyControl(glm::vec2 mouseDiff, glm::vec3 moveInput, float dt)
{
	m_yaw += mouseDiff.x * m_mouseSensitivity;
	m_pitch += mouseDiff.y * m_mouseSensitivity;
	m_pitch = glm::clamp(m_pitch, -89.0f, 89.0f);

	float yawRad = glm::radians(m_yaw);
	float pitchRad = glm::radians(m_pitch);

	glm::vec3 front;
	front.x = cos(pitchRad) * cos(yawRad);
	front.y = sin(pitchRad);
	front.z = cos(pitchRad) * sin(yawRad);
	m_front = glm::normalize(front);
	m_right = glm::normalize(glm::cross(m_front, glm::vec3(0.0f, 1.0f, 0.0f)));
	m_up = glm::normalize(glm::cross(m_right, m_front));

	glm::vec3 targetVelocity(0.0f);
	if (glm::length(moveInput) > 0.0001f)
	{
		const glm::vec3 movement = glm::normalize(moveInput);
		targetVelocity =
			m_right * (movement.x * m_moveSpeed) +
			m_up * (movement.y * m_moveSpeed) +
			m_front * (movement.z * m_moveSpeed);
	}

	// Exponential response gives the same acceleration and braking feel at
	// different frame rates while avoiding abrupt keyboard-driven velocity steps.
	const float safeDt = glm::clamp(dt, 0.0f, 1.0f / 15.0f);
	const float response = 1.0f - std::exp(-m_moveResponse * safeDt);
	m_flyVelocity = glm::mix(m_flyVelocity, targetVelocity, response);
	if (glm::length(m_flyVelocity) < 0.01f && glm::length(targetVelocity) < 0.01f)
		m_flyVelocity = glm::vec3(0.0f);
	m_position += m_flyVelocity * safeDt;

	m_view_matrix = glm::lookAt(m_position, m_position + m_front, m_up);
}

void EngineCamera::UpdateFly(const Input& input)
{
	const Input::InputFrame& frame = input.Frame();
	const float dt = frame.deltaTime;

	if (frame.lookBecameActive)
	{
		m_flyVelocity = glm::vec3(0.0f);
		SyncFlyOrientationFromFacing();
		return;
	}

	if (frame.lookActive || glm::length(frame.moveInput) > 0.0f)
	{
		FlyControl(frame.mouseDelta, frame.moveInput, dt);
	}
}

void EngineCamera::SetPose(const glm::vec3& position, const glm::vec3& facing)
{
	if (!std::isfinite(position.x) || !std::isfinite(position.y) || !std::isfinite(position.z) ||
		!std::isfinite(facing.x) || !std::isfinite(facing.y) || !std::isfinite(facing.z) ||
		glm::dot(facing, facing) <= 1e-8f)
	{
		return;
	}
	m_position = position;
	m_front = glm::normalize(facing);
	m_flyVelocity = glm::vec3(0.0f);
	SyncFlyOrientationFromFacing();
}

void EngineCamera::SyncFlyOrientationFromFacing()
{
	glm::vec3 facing = glm::normalize(m_front);
	m_yaw = glm::degrees(atan2f(facing.z, facing.x));
	m_pitch = glm::degrees(asinf(glm::clamp(facing.y, -1.0f, 1.0f)));
	const glm::vec3 right = glm::cross(m_front, glm::vec3(0.0f, 1.0f, 0.0f));
	m_right = glm::dot(right, right) > 1e-8f
		? glm::normalize(right)
		: glm::vec3(1.0f, 0.0f, 0.0f);
	m_up = glm::normalize(glm::cross(m_right, m_front));
	m_view_matrix = glm::lookAt(m_position, m_position + m_front, m_up);
}

glm::vec3 EngineCamera::Forward() const
{
	return m_front;
}

glm::vec3 EngineCamera::Right() const
{
	return m_right;
}

void EngineCamera::SetMoveSpeed(float moveSpeed)
{
	if (moveSpeed < 0.0f)
	{
		moveSpeed = 0.0f;
	}

	m_moveSpeed = moveSpeed;
}

float EngineCamera::MoveSpeed() const
{
	return m_moveSpeed;
}

void EngineCamera::SetLookSensitivity(float sensitivity)
{
	m_mouseSensitivity = std::max(0.0f, sensitivity);
}

float EngineCamera::LookSensitivity() const
{
	return m_mouseSensitivity;
}


