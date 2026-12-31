#include "Engine/Core/AquanactBuildSystem.h"
#include "Engine/Core/GameBuildSettings.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <Windows.h>
#include <algorithm>
#include <array>
#include <iterator>
#include <memory>

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include <stb_image.h>
#define STB_IMAGE_RESIZE_STATIC
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include <stb_image_resize.h>
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>
#endif

namespace
{
#ifdef _WIN32
	BOOL CALLBACK FindIconLanguage(HMODULE, LPCWSTR, LPCWSTR, WORD language, LONG_PTR result)
	{
		*reinterpret_cast<WORD*>(result) = language;
		return FALSE;
	}

	void SetExecutableIcon(const std::filesystem::path& executable, const std::filesystem::path& icon)
	{
		if (std::filesystem::file_size(icon) > 32 * 1024 * 1024)
			throw std::runtime_error("The game icon PNG must be 32 MB or smaller.");
		std::ifstream file(icon, std::ios::binary);
		const std::vector<unsigned char> png((std::istreambuf_iterator<char>(file)), {});
		int width = 0, height = 0, channels = 0;
		if (!stbi_info_from_memory(png.data(), static_cast<int>(png.size()), &width, &height, &channels)
			|| width > 4096 || height > 4096)
			throw std::runtime_error("The game icon must be a valid PNG up to 4096 pixels on each side.");
		const std::unique_ptr<unsigned char, decltype(&stbi_image_free)> pixels(
			stbi_load_from_memory(png.data(), static_cast<int>(png.size()), &width, &height, &channels, 4),
			stbi_image_free);
		if (!pixels)
			throw std::runtime_error("Could not read the game icon PNG.");

		constexpr std::array sizes{16, 24, 32, 48, 64, 128, 256};
		// An icon group is the ICO directory with resource IDs in place of offsets.
		std::vector<unsigned char> group{0, 0, 1, 0, static_cast<unsigned char>(sizes.size()), 0};
		std::array<std::vector<unsigned char>, sizes.size()> images;
		constexpr WORD firstResourceId = 0x7000;
		for (std::size_t i = 0; i < sizes.size(); ++i)
		{
			const int size = sizes[i];
			const int longestSide = std::max(width, height);
			const int w = std::max(1, width * size / longestSide);
			const int h = std::max(1, height * size / longestSide);
			std::vector<unsigned char> square(size * size * 4, 0);
			unsigned char* destination = square.data() + (((size - h) / 2) * size + (size - w) / 2) * 4;
			auto write = [](void* context, void* data, int count)
			{
				auto& output = *static_cast<std::vector<unsigned char>*>(context);
				const auto* bytes = static_cast<const unsigned char*>(data);
				output.insert(output.end(), bytes, bytes + count);
			};
			if (!stbir_resize_uint8_srgb(pixels.get(), width, height, 0, destination, w, h, size * 4, 4, 3, 0)
				|| !stbi_write_png_to_func(write, &images[i], size, size, 4, square.data(), size * 4))
				throw std::runtime_error("Could not resize the game icon.");

			const auto dimension = static_cast<unsigned char>(size == 256 ? 0 : size);
			group.insert(group.end(), {dimension, dimension, 0, 0, 1, 0, 32, 0});
			for (unsigned shift = 0; shift < 32; shift += 8)
				group.push_back(static_cast<unsigned char>(images[i].size() >> shift));
			const auto resourceId = firstResourceId + i;
			group.push_back(static_cast<unsigned char>(resourceId));
			group.push_back(static_cast<unsigned char>(resourceId >> 8));
		}

		const auto groupType = MAKEINTRESOURCEW(14);
		const auto imageType = MAKEINTRESOURCEW(3);
		WORD language = MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL);
		if (const HMODULE module = LoadLibraryExW(executable.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE))
		{
			EnumResourceLanguagesW(module, groupType, L"GLFW_ICON", FindIconLanguage, reinterpret_cast<LONG_PTR>(&language));
			FreeLibrary(module);
		}
		const HANDLE update = BeginUpdateResourceW(executable.c_str(), FALSE);
		if (!update)
			throw std::runtime_error("Could not open the packaged executable to set its icon.");
		bool updated = true;
		for (std::size_t i = 0; i < images.size() && updated; ++i)
			updated = UpdateResourceW(update, imageType, MAKEINTRESOURCEW(firstResourceId + i), language,
				images[i].data(), static_cast<DWORD>(images[i].size())) != FALSE;
		if (updated)
			updated = UpdateResourceW(update, groupType, L"GLFW_ICON", language,
				group.data(), static_cast<DWORD>(group.size())) != FALSE;
		if (!EndUpdateResourceW(update, updated ? FALSE : TRUE) || !updated)
			throw std::runtime_error("Could not write the packaged executable icon.");
	}
#endif

	const char* PackagedGameExecutableName()
	{
#ifdef _WIN32
		return "game.exe";
#else
		return "game";
#endif
	}

	const char* RuntimeLibraryExtension()
	{
#ifdef _WIN32
		return ".dll";
#elif defined(__APPLE__)
		return ".dylib";
#else
		return ".so";
#endif
	}

	bool IsWithin(const std::filesystem::path& child, const std::filesystem::path& parent)
	{
		const std::string childText = child.lexically_normal().generic_string();
		const std::string parentText = parent.lexically_normal().generic_string();
		return childText == parentText ||
			(childText.size() > parentText.size() && childText.rfind(parentText + "/", 0) == 0);
	}

	void CopyDirectory(const std::filesystem::path& source, const std::filesystem::path& destination)
	{
		std::filesystem::create_directories(destination);
		std::filesystem::copy(source, destination,
			std::filesystem::copy_options::recursive |
			std::filesystem::copy_options::overwrite_existing);
	}

	std::vector<std::string> CopyRuntimeLibrariesFromDirectory(const std::filesystem::path& sourceDir,
		const std::filesystem::path& destinationDir)
	{
		std::vector<std::string> copiedLibraries;
		if (sourceDir.empty() || !std::filesystem::is_directory(sourceDir))
			return copiedLibraries;

		std::filesystem::create_directories(destinationDir);
		for (const auto& entry : std::filesystem::directory_iterator(sourceDir))
		{
			if (!entry.is_regular_file() || entry.path().extension() != RuntimeLibraryExtension())
				continue;

			const std::filesystem::path destination = destinationDir / entry.path().filename();
			if (std::filesystem::exists(destination))
				throw std::runtime_error("Duplicate runtime library: " + entry.path().filename().string());

			std::filesystem::copy_file(entry.path(), destination);
			copiedLibraries.push_back(entry.path().filename().string());
		}
		return copiedLibraries;
	}
}

AquanactBuildSystem::Result AquanactBuildSystem::Build(
	const std::filesystem::path& sourceRoot,
	const std::filesystem::path& buildRoot,
	const std::filesystem::path& projectFile,
	const std::filesystem::path& executablePath,
	const std::filesystem::path& dependencyDirectory) const
{
	Result result;
	std::filesystem::path stagingRoot;
	std::filesystem::path backupRoot;
	std::filesystem::path output;

	try
	{
		const auto absolute = [](const std::filesystem::path& path)
		{
			return std::filesystem::absolute(path).lexically_normal();
		};

		const std::filesystem::path source = absolute(sourceRoot);
		output = absolute(buildRoot);
		const std::filesystem::path project = absolute(projectFile);
		const std::filesystem::path executable = absolute(executablePath);

		if (!std::filesystem::is_directory(source))
			throw std::runtime_error("Source root does not exist: " + source.string());
		if (output == source || IsWithin(output, source))
			throw std::runtime_error("Output directory cannot be the source directory or one of its children: " + output.string());
		if (!std::filesystem::is_regular_file(project))
			throw std::runtime_error("Project file does not exist: " + project.string());
		const std::filesystem::path projectAssets = project.parent_path() / "assets";
		const auto settings = GameBuildSettings::Load(project);
		const auto gameTitle = settings.DisplayName(project);
		const auto gameIcon = settings.IconPath(project);
#ifdef __APPLE__
		// The selected output is a folder in the build UI. Place a Finder-launchable
		// app bundle inside it unless the user supplied an explicit .app path.
		if (output.extension() != ".app")
			output /= gameTitle + ".app";
#endif
		if (!std::filesystem::is_regular_file(executable))
			throw std::runtime_error("Game executable does not exist: " + executable.string());
		auto identityPath = executable;
		identityPath += ".project-root";
		std::ifstream identity(identityPath);
		std::string builtProjectRoot;
		std::getline(identity, builtProjectRoot);
		std::error_code identityError;
		if (builtProjectRoot.empty()
			|| !std::filesystem::equivalent(std::filesystem::u8path(builtProjectRoot), project.parent_path(), identityError))
			throw std::runtime_error("Rebuild AquanactGame for the selected project before exporting.");
		if (!std::filesystem::is_directory(source / "resources"))
			throw std::runtime_error("Engine resources directory does not exist: " + (source / "resources").string());
		if (!std::filesystem::is_directory(source / "shaders"))
			throw std::runtime_error("Shaders directory does not exist: " + (source / "shaders").string());

		const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
		stagingRoot = output.parent_path() /
			(output.filename().string() + ".staging-" + std::to_string(stamp));
		std::filesystem::path runtimeRoot = stagingRoot;
#ifdef __APPLE__
		const auto contentsRoot = stagingRoot / "Contents";
		runtimeRoot = contentsRoot / "MacOS";
		std::filesystem::create_directories(runtimeRoot);
		std::ofstream bundleInfo(contentsRoot / "Info.plist", std::ios::binary);
		bundleInfo << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
			"<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
			"\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
			"<plist version=\"1.0\"><dict>\n"
			"<key>CFBundleExecutable</key><string>game</string>\n"
			"<key>CFBundleIdentifier</key><string>com.aquanact.game</string>\n"
			"<key>CFBundleName</key><string>AquanactGame</string>\n"
			"<key>CFBundlePackageType</key><string>APPL</string>\n"
			"<key>CFBundleVersion</key><string>1</string>\n"
			"<key>NSHighResolutionCapable</key><true/>\n"
			"</dict></plist>\n";
		if (!bundleInfo)
			throw std::runtime_error("Could not write macOS app bundle metadata");
#else
		std::filesystem::create_directories(runtimeRoot);
#endif

		CopyDirectory(source / "shaders", runtimeRoot / "shaders");
		if (std::filesystem::is_directory(source / "spritesheets"))
			CopyDirectory(source / "spritesheets", runtimeRoot / "spritesheets");
		CopyDirectory(source / "resources", runtimeRoot / "resources");
		// Overlay the selected project's assets on top of engine runtime assets.
		// Project-relative references therefore resolve inside the packaged game.
		if (std::filesystem::is_directory(projectAssets))
			CopyDirectory(projectAssets, runtimeRoot / "assets");
		#ifdef AQUANACT_MYGUI_MEDIA_DIR
		const std::filesystem::path myGuiMedia(AQUANACT_MYGUI_MEDIA_DIR);
		#else
		const std::filesystem::path myGuiMedia =
			source / "external" / "mygui-upstream" / "Media" / "MyGUI_Media";
		#endif
		if (!std::filesystem::is_directory(myGuiMedia))
			throw std::runtime_error("MyGUI media directory does not exist: " + myGuiMedia.string());
		CopyDirectory(myGuiMedia, runtimeRoot / "resources");
		const std::vector<std::string> requiredMyGuiResources = {
			"MyGUI_Core.xml",
			"MyGUI_CommonSkins.xml",
			"MyGUI_BlueWhiteSkins.xml",
			"MyGUI_BlueWhiteTemplates.xml",
			"MyGUI_BlueWhiteImages.xml",
			"MyGUI_Layers.xml",
			"MyGUI_Fonts.xml",
			"MyGUI_BlueWhiteSkins.png"
		};
		for (const std::string& resource : requiredMyGuiResources)
		{
			if (!std::filesystem::is_regular_file(runtimeRoot / "resources" / resource))
				throw std::runtime_error("Required MyGUI resource was not staged: " + resource);
		}

		std::filesystem::copy_file(project, runtimeRoot / "project.aqua");
		// The package renames the project file and can be moved to another
		// directory, so keep the original project folder name with the game.
		std::ofstream titleFile(runtimeRoot / "game-title.txt", std::ios::binary);
		titleFile << gameTitle;
		titleFile.close();
		if (!titleFile)
			throw std::runtime_error("Could not write the game window title");

		const std::string packagedExecutableName = PackagedGameExecutableName();
		std::filesystem::copy_file(executable, runtimeRoot / packagedExecutableName);
		if (!gameIcon.empty())
		{
			const auto stagedIcon = runtimeRoot / "game-icon.png";
			std::filesystem::copy_file(gameIcon, stagedIcon);
#ifdef _WIN32
			SetExecutableIcon(runtimeRoot / packagedExecutableName, stagedIcon);
#endif
		}
		std::vector<std::string> runtimeLibraries =
				CopyRuntimeLibrariesFromDirectory(executable.parent_path(), runtimeRoot);
		if (!dependencyDirectory.empty())
		{
			const std::vector<std::string> dependencyLibraries =
				CopyRuntimeLibrariesFromDirectory(absolute(dependencyDirectory), runtimeRoot);
			runtimeLibraries.insert(runtimeLibraries.end(), dependencyLibraries.begin(), dependencyLibraries.end());
		}

		std::ofstream manifest(runtimeRoot / "build.manifest", std::ios::trunc);
		if (!manifest.is_open())
			throw std::runtime_error("Could not write build manifest");
		manifest << "AquanactBuild 1\n";
		// Keep the package manifest relocatable too. Absolute source/build paths
		// belong in the editor log, not in files shipped with the game.
		manifest << "sourceRoot=.\n";
		manifest << "projectFile=project.aqua\n";
		manifest << "executablePath=" << packagedExecutableName << "\n";
#ifdef _WIN32
		manifest << "runtimeDllCount=" << runtimeLibraries.size() << "\n";
		for (const std::string& runtimeLibrary : runtimeLibraries)
			manifest << "runtimeDll=" << runtimeLibrary << "\n";
#else
		manifest << "runtimeLibraryCount=" << runtimeLibraries.size() << "\n";
		for (const std::string& runtimeLibrary : runtimeLibraries)
			manifest << "runtimeLibrary=" << runtimeLibrary << "\n";
#endif
		manifest.close();

		if (!std::filesystem::is_regular_file(runtimeRoot / packagedExecutableName) ||
			!std::filesystem::is_regular_file(runtimeRoot / "project.aqua"))
			throw std::runtime_error("Staged package is incomplete");

		if (std::filesystem::exists(output))
		{
			const auto backupStamp = std::chrono::steady_clock::now().time_since_epoch().count();
			backupRoot = output.parent_path() /
				(output.filename().string() + ".previous-" + std::to_string(backupStamp));
			std::filesystem::rename(output, backupRoot);
		}
		std::filesystem::rename(stagingRoot, output);
		stagingRoot.clear();
		if (!backupRoot.empty())
		{
			std::error_code error;
			std::filesystem::remove_all(backupRoot, error);
			backupRoot.clear();
		}
		result.succeeded = true;
		result.message = "Build succeeded: " + output.string();
	}
	catch (const std::exception& exception)
	{
		result.message = exception.what();
		if (!backupRoot.empty() && !std::filesystem::exists(output))
		{
			std::error_code error;
			std::filesystem::rename(backupRoot, output, error);
		}
	}

	if (!stagingRoot.empty())
	{
		std::error_code error;
		std::filesystem::remove_all(stagingRoot, error);
	}
	return result;
}
