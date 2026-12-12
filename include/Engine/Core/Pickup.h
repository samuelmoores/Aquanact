#pragma once

#include "Engine/Core/Component.h"

#include <glm/glm.hpp>
#include <string>
#include <utility>

// Marks a regular entity as pickable and describes how it should attach to a
// holder. The socket is resolved on the holder's skeletal mesh.
class Pickup final : public Component
{
public:
	const char* Name() const override { return "Pickup"; }
	bool Enabled() const { return m_enabled; }
	void SetEnabled(bool enabled) { m_enabled = enabled; }
	const std::string& AttachmentSocketName() const { return m_attachmentSocketName; }
	void SetAttachmentSocketName(std::string name) { m_attachmentSocketName = std::move(name); }
	const glm::vec3& AttachmentPositionOffset() const { return m_attachmentPositionOffset; }
	void SetAttachmentPositionOffset(const glm::vec3& offset) { m_attachmentPositionOffset = offset; }
	const glm::vec3& AttachmentRotationOffset() const { return m_attachmentRotationOffset; }
	void SetAttachmentRotationOffset(const glm::vec3& offset) { m_attachmentRotationOffset = offset; }

private:
	bool m_enabled = true;
	std::string m_attachmentSocketName = "RightHandSocket";
	glm::vec3 m_attachmentPositionOffset{0.0f};
	glm::vec3 m_attachmentRotationOffset{0.0f};
};
