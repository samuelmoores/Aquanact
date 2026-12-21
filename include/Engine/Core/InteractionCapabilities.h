#pragma once
#include <string_view>
#include <glm/vec3.hpp>

class IKeyAccess
{
public:
	virtual ~IKeyAccess() = default;
	virtual bool HasKey(std::string_view key) const = 0;
};

class IPlayerControlled
{
public:
	virtual ~IPlayerControlled() = default;
	virtual void PreserveCameraDirection(const glm::vec3& direction) = 0;
};
