#pragma once

#include <filesystem>
#include <string>

struct GameBuildSettings
{
	// Blank values inherit the project folder name and the application icon.
	std::string name;
	std::string icon;

	static GameBuildSettings Load(const std::filesystem::path& projectFile);
	bool Save(const std::filesystem::path& projectFile) const;
	std::string DisplayName(const std::filesystem::path& projectFile) const;
	std::filesystem::path IconPath(const std::filesystem::path& projectFile) const;
};
