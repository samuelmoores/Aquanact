#include "Engine/Core/GameBuildSettings.h"

#include <array>
#include <chrono>
#include <fstream>
#include <stdexcept>

namespace
{
	std::filesystem::path SettingsPath(std::filesystem::path projectFile)
	{
		return projectFile += ".build-settings";
	}
}

GameBuildSettings GameBuildSettings::Load(const std::filesystem::path& projectFile)
{
	GameBuildSettings settings;
	std::ifstream file(SettingsPath(projectFile));
	for (std::string line; std::getline(file, line);)
	{
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		if (line.starts_with("name="))
			settings.name = line.substr(5);
		else if (line.starts_with("icon="))
			settings.icon = line.substr(5);
	}
	return settings;
}

bool GameBuildSettings::Save(const std::filesystem::path& projectFile) const
{
	if (projectFile.empty() || name.find_first_of("\r\n") != std::string::npos
		|| icon.find_first_of("\r\n") != std::string::npos)
		return false;
	const auto destination = SettingsPath(projectFile);
	auto temporary = destination;
	temporary += ".tmp-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
	std::ofstream file(temporary, std::ios::binary);
	file << "name=" << name << "\nicon=" << icon << '\n';
	file.close();
	std::error_code error;
	if (file)
	{
		std::filesystem::rename(temporary, destination, error);
		if (!error)
			return true;
	}
	std::filesystem::remove(temporary, error);
	return false;
}

std::string GameBuildSettings::DisplayName(const std::filesystem::path& projectFile) const
{
	const auto first = name.find_first_not_of(" \t");
	if (first != std::string::npos)
		return name.substr(first, name.find_last_not_of(" \t") - first + 1);

	const auto folderName = std::filesystem::absolute(projectFile).parent_path().filename().u8string();
	return folderName.empty() ? "Aquanact Game" : std::string(folderName.begin(), folderName.end());
}

std::filesystem::path GameBuildSettings::IconPath(const std::filesystem::path& projectFile) const
{
	if (icon.empty())
		return {};
	const std::filesystem::path relative(std::u8string(icon.begin(), icon.end()));
	const auto extension = relative.extension().wstring();
	if (relative.has_root_path() || (extension != L".png" && extension != L".PNG"))
		throw std::runtime_error("Choose a PNG from the project's assets folder.");
	const auto assets = std::filesystem::weakly_canonical(projectFile.parent_path() / "assets");
	const auto image = std::filesystem::canonical(assets / relative);
	const auto local = image.lexically_relative(assets);
	if (local.empty() || *local.begin() == ".." || !std::filesystem::is_regular_file(image))
		throw std::runtime_error("The game icon must be a file inside the project's assets folder.");
	constexpr std::array<unsigned char, 8> pngSignature{0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
	std::array<unsigned char, 8> header{};
	std::ifstream file(image, std::ios::binary);
	if (!file.read(reinterpret_cast<char*>(header.data()), header.size()) || header != pngSignature)
		throw std::runtime_error("The selected game icon is not a PNG.");
	return image;
}
