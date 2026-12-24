#pragma once

#include "Engine/Core/ColliderDimensions.h"

#include <filesystem>
#include <string>
#include <vector>

class SceneManager;

namespace ProjectStateFormat {
	inline constexpr std::size_t ColliderDimensionFieldCount = 6;
	void AppendColliderDimensions(std::string& contents, const ColliderDimensions& dimensions);
	ColliderDimensions ReadColliderDimensions(const std::vector<std::string>& fields, std::size_t offset);
	inline constexpr std::size_t ColliderOffsetFieldCount = 3;
	void AppendColliderOffset(std::string& contents, const glm::vec3& offset);
	glm::vec3 ReadColliderOffset(const std::vector<std::string>& fields, std::size_t offset);
	std::string EscapeField(const std::string& value);
	std::string UnescapeField(const std::string& value);
	std::vector<std::string> SplitFields(const std::string& line);
	std::string HexEncode(const char* data, std::size_t size);
	std::string HexDecode(const std::string& text);
	std::filesystem::path MakePortableSourcePath(const std::filesystem::path& projectPath, const std::filesystem::path& sourcePath);
	std::filesystem::path ResolveSourcePath(const std::filesystem::path& projectPath, const std::filesystem::path& sourcePath);
	void AppendLevelState(std::string& contents, const std::filesystem::path& projectPath, const SceneManager& SceneManager);
}


