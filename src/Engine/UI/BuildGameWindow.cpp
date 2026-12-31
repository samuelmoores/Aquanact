#include "Engine/UI/BuildGameWindow.h"

#include "Engine/Core/AquanactBuildSystem.h"
#include "Engine/Core/FileSystem.h"
#include "Engine/Core/GameBuildSettings.h"
#include "Engine/Core/FrontEndManager.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/UI/EngineGuiWidgets.h"

#include <imgui.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>
#include <chrono>
#include <algorithm>

#if defined(__APPLE__)
std::filesystem::path PickOutputDirectory(const std::filesystem::path& initialDirectory);
#endif

#ifndef AQUANACT_GAME_EXECUTABLE_NAME
#if defined(_WIN32)
#define AQUANACT_GAME_EXECUTABLE_NAME "AquanactGame.exe"
#else
#define AQUANACT_GAME_EXECUTABLE_NAME "AquanactGame"
#endif
#endif

namespace
{
	std::filesystem::path SourceRoot()
	{
#ifdef AQUANACT_SOURCE_ROOT
		return std::filesystem::path(AQUANACT_SOURCE_ROOT);
#else
		return std::filesystem::current_path();
#endif
	}

	std::string LatestDependencyLog(const std::filesystem::path& buildRoot)
	{
		const std::filesystem::path logsRoot = buildRoot / "vcpkg_installed" / "vcpkg" / "buildtrees";
		std::error_code error;
		if (!std::filesystem::is_directory(logsRoot, error)) return {};
		std::filesystem::path latest;
		std::filesystem::file_time_type latestTime{};
		for (std::filesystem::recursive_directory_iterator it(logsRoot,
			std::filesystem::directory_options::skip_permission_denied, error), end;
			it != end; it.increment(error))
		{
			if (error) { error.clear(); continue; }
			if (!it->is_regular_file(error) || it->path().extension() != ".log") continue;
			const auto modified = it->last_write_time(error);
			if (!error && (latest.empty() || modified > latestTime))
			{
				latest = it->path();
				latestTime = modified;
			}
			error.clear();
		}
		if (latest.empty()) return {};
		const std::filesystem::path relative = latest.lexically_relative(logsRoot);
		const auto component = relative.begin();
		const std::string dependency = component == relative.end() ? "unknown" : component->string();
		const auto size = std::filesystem::file_size(latest, error);
		return "Compiling dependency '" + dependency + "'" +
			(error ? std::string(" (its build log was updated).") :
				" (" + std::to_string(size) + " bytes of build output so far).");
	}
}

BuildGameWindow::~BuildGameWindow()
{
	if (m_buildThread.joinable()) m_buildThread.join();
}

void BuildGameWindow::AddLogLine(std::string line)
{
	std::lock_guard<std::mutex> lock(m_logMutex);
	m_logLines.push_back(std::move(line));
}

void BuildGameWindow::AddToolOutputLine(const std::string& line)
{
	std::string summary;
	if (!line.empty() && line.front() == '[')
	{
		const std::size_t close = line.find(']');
		if (close != std::string::npos && close + 1 < line.size())
		{
			const std::string progress = line.substr(1, close - 1);
			const std::string task = line.substr(close + 1);
			const std::size_t taskStart = task.find_first_not_of(" \t");
			const std::string action = taskStart == std::string::npos ? std::string() : task.substr(taskStart);
			if (action.find("Building CXX object ") == 0 || action.find("Building C object ") == 0)
			{
				const std::size_t objectStart = action.find("object ") + 7;
				std::string sourceName = std::filesystem::path(action.substr(objectStart)).filename().string();
				if (sourceName.size() > 2 && sourceName.substr(sourceName.size() - 2) == ".o")
					sourceName.resize(sourceName.size() - 2);
				const std::size_t projectMarker = progress.find('/');
				const std::string step = projectMarker == std::string::npos
					? progress : progress.substr(0, projectMarker) + " of " + progress.substr(projectMarker + 1);
				summary = "Compiling " + sourceName + " (step " + step + ").";
			}
			else if (action.find("Linking CXX executable ") == 0)
				summary = "Linking the browser game executable.";
			else if (action.find("syncing ") == 0)
			{
				const std::string resource = action.substr(8);
				const std::size_t destination = resource.find(" to ");
				summary = "Preparing " + resource.substr(0, destination) + " for the browser package.";
			}
			else if (action.find("Building ") == 0)
				summary = "Building a required web dependency (step " + progress + ").";
		}
	}
	if (summary.empty() && (line.find("error: ISO C99 requires whitespace after the macro name") != std::string::npos ||
		line.find("LOAD_[PNG]") != std::string::npos))
		summary = "MyGUI's PNG image dependency is passing an invalid setting to the web compiler.";
	else if (summary.empty() && (line.find("error: building mygui:wasm32-emscripten failed") != std::string::npos ||
		line.find("building mygui:wasm32-emscripten failed") != std::string::npos))
		summary = "The MyGUI dependency failed to compile for WebAssembly.";
	else if (summary.empty() && line.find("Building mygui[") != std::string::npos)
		summary = "Compiling the MyGUI interface library for WebAssembly.";
	else if (summary.empty() && line.find("-- Running vcpkg install") != std::string::npos)
		summary = "Checking and installing the libraries needed for the web build.";
	else if (summary.empty() && line.find("All requested installations completed successfully") != std::string::npos)
		summary = "All required dependency libraries are ready.";
	else if (summary.empty() && line.find("-- Configuring done") != std::string::npos)
		summary = "Web build setup is complete.";
	else if (summary.empty() && line.find("-- Generating done") != std::string::npos)
		summary = "The web build files are ready.";
	else if (summary.empty() && (line.find("CMake Error") != std::string::npos || line.find("vcpkg install failed") != std::string::npos))
		summary = "Web build setup failed while preparing a required library.";
	else if (summary.empty() && line.find("Emscripten CMake configuration failed") != std::string::npos)
		summary = "Web build setup failed before Aquanact source compilation began.";
	else if (summary.empty() && line.find("Emscripten web build failed") != std::string::npos)
		summary = "Aquanact failed to compile for the web target.";
	else if (summary.empty() && (line.find("ninja: build stopped") != std::string::npos || line.find("ninja: error:") != std::string::npos))
		summary = "The current compilation step stopped because a compiler command failed.";
	else if (summary.empty() && line.find("Configuring the WebAssembly build") != std::string::npos)
		summary = "Setting up the web build.";
	else if (summary.empty() && line.find("Compiling the game for the web") != std::string::npos)
		summary = "Aquanact setup is complete; compiling its source files.";
	if (summary.empty()) return;
	std::lock_guard<std::mutex> lock(m_logMutex);
	if (std::find(m_logLines.begin(), m_logLines.end(), summary) == m_logLines.end())
		m_logLines.push_back(std::move(summary));
}

void BuildGameWindow::DrawSettings(bool& popupRequested, const std::filesystem::path& projectFile)
{
	constexpr const char* popup = "Settings##AquanactGameSettings";
	if (popupRequested)
	{
		const auto settings = GameBuildSettings::Load(projectFile);
		const std::string defaultName = settings.DisplayName(projectFile);
		std::snprintf(m_gameName, sizeof(m_gameName), "%s", defaultName.c_str());
		m_gameIcon = settings.icon;
		m_settingsError.clear();
	}
	EngineGuiWidgets::ConsumePopupRequest(popup, popupRequested);
	if (!ImGui::BeginPopupModal(popup, nullptr, ImGuiWindowFlags_AlwaysAutoResize))
		return;

	ImGui::TextUnformatted("Built game");
	const auto defaultName = GameBuildSettings{}.DisplayName(projectFile);
	ImGui::SetNextItemWidth(300.0f);
	ImGui::InputTextWithHint("Name", defaultName.c_str(), m_gameName, sizeof(m_gameName));

	ImGui::SetNextItemWidth(300.0f);
	if (ImGui::BeginCombo("Icon", m_gameIcon.empty() ? "Application icon" : m_gameIcon.c_str()))
	{
		if (ImGui::Selectable("Application icon", m_gameIcon.empty()))
			m_gameIcon.clear();

		const auto assets = projectFile.parent_path() / "assets";
		std::vector<std::string> icons;
		std::error_code error;
		for (std::filesystem::recursive_directory_iterator it(assets, std::filesystem::directory_options::skip_permission_denied, error), end;
			!error && it != end; it.increment(error))
		{
			const auto extension = it->path().extension();
			if ((extension == ".png" || extension == ".PNG") && it->is_regular_file(error))
			{
				const auto relative = it->path().lexically_relative(assets).generic_u8string();
				icons.emplace_back(relative.begin(), relative.end());
			}
		}
		std::sort(icons.begin(), icons.end());
		for (const auto& icon : icons)
		{
			if (ImGui::Selectable(icon.c_str(), icon == m_gameIcon))
				m_gameIcon = icon;
		}
		ImGui::EndCombo();
	}
	ImGui::TextDisabled("Custom icons use PNG files from the project's assets folder.");

	if (ImGui::Button("Save"))
	{
		try
		{
			const GameBuildSettings settings{m_gameName, m_gameIcon};
			settings.IconPath(projectFile);
			if (settings.Save(projectFile))
				ImGui::CloseCurrentPopup();
			else
				m_settingsError = "Could not save the game settings.";
		}
		catch (const std::exception& exception)
		{
			m_settingsError = exception.what();
		}
	}
	ImGui::SameLine();
	if (ImGui::Button("Cancel"))
		ImGui::CloseCurrentPopup();
	if (!m_settingsError.empty())
		ImGui::TextWrapped("%s", m_settingsError.c_str());
	ImGui::EndPopup();
}

void BuildGameWindow::Draw(bool& popupRequested)
{
	EngineGuiWidgets::ConsumePopupRequest("Build Game##AquanactBuildGame", popupRequested);
	const std::filesystem::path projectFile = Root::Current().Projects().CurrentProjectPath();
	const std::string projectKey = projectFile.string();
	const std::string gameName = projectFile.empty()
		? "Aquanact Game" : GameBuildSettings::Load(projectFile).DisplayName(projectFile);
	std::filesystem::path defaultOutput = SourceRoot().parent_path() / gameName;
#if defined(__APPLE__)
	defaultOutput += ".app";
#endif
	const std::string defaultBuildPath = defaultOutput.string();
	const bool useProjectDefault = !m_initializedPath ||
		(!m_lastDefaultBuildPath.empty() && std::string(m_buildPath) == m_lastDefaultBuildPath);
	if (!m_initializedPath || m_defaultBuildProjectPath != projectKey ||
		(useProjectDefault && m_lastDefaultBuildPath != defaultBuildPath))
	{
		if (useProjectDefault)
		{
			std::snprintf(m_buildPath, sizeof(m_buildPath), "%s", defaultBuildPath.c_str());
			m_lastDefaultBuildPath = defaultBuildPath;
		}
		m_defaultBuildProjectPath = projectKey;
		m_initializedPath = true;
	}

	if (ImGui::BeginPopupModal("Build Game##AquanactBuildGame", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
	{
	ImGui::TextUnformatted("Build the packaged game to this folder:");
	ImGui::SetNextItemWidth(420.0f);
	if (ImGui::InputText("Output", m_buildPath, sizeof(m_buildPath)) &&
		std::string(m_buildPath) != m_lastDefaultBuildPath)
		m_lastDefaultBuildPath.clear();
#if defined(__APPLE__)
	ImGui::SameLine();
	if (ImGui::Button("Browse..."))
	{
		const std::filesystem::path initialDirectory = std::filesystem::path(m_buildPath).parent_path();
		const auto selectedDirectory = PickOutputDirectory(initialDirectory);
		if (!selectedDirectory.empty())
		{
			std::filesystem::path selectedOutput = selectedDirectory / gameName;
			selectedOutput += ".app";
			std::snprintf(m_buildPath, sizeof(m_buildPath), "%s", selectedOutput.string().c_str());
			m_lastDefaultBuildPath.clear();
		}
	}
#endif
	if (ImGui::Button("Build"))
	{
		m_requestedBuild = true;
		m_showLog = true;
		ImGui::CloseCurrentPopup();
	}
	#if defined(_WIN32)
	ImGui::SameLine();
	if (ImGui::Button("Package for Web"))
	{
		m_requestedWebBuild = true;
		m_showLog = true;
		ImGui::CloseCurrentPopup();
	}
	ImGui::SameLine();
	#endif
	if (ImGui::Button("Close")) ImGui::CloseCurrentPopup();
	ImGui::EndPopup();
	}

	const bool webBuild = m_requestedWebBuild;
	if (m_requestedBuild || webBuild)
	{
		m_requestedBuild = false;
		m_requestedWebBuild = false;
		if (projectFile.empty() || !Root::Current().Projects().SaveProject(projectFile, Root::Current().Scenes()))
		{
			AddLogLine("Build stopped: the current project could not be saved.");
		}
		else
		{
			if (m_buildThread.joinable()) m_buildThread.join();
			{
				std::lock_guard<std::mutex> lock(m_logMutex);
				m_logLines.clear();
			}
			m_externalLogPosition = 0;
			m_lastActivityCheck = std::chrono::steady_clock::now();
			m_buildStartedAt = m_lastActivityCheck;
			m_buildFailed = false;
			m_lastDependencyActivity.clear();
			const std::filesystem::path sourceRoot = std::filesystem::absolute(SourceRoot());
			const std::filesystem::path outputRoot = std::filesystem::absolute(std::filesystem::path(m_buildPath));
			m_buildRunning = true;
			if (webBuild)
			{
				const std::filesystem::path scriptPath = sourceRoot / "scripts" / "package_web.ps1";
				const std::filesystem::path webOutput = outputRoot / "web";
				m_webBuildPath = sourceRoot / "out" / "build" / "web-wasm-final";
				std::filesystem::create_directories(outputRoot);
				m_externalLogPath = outputRoot / "aquanact-web-build.log.txt";
				const std::string command = "powershell.exe -NoProfile -ExecutionPolicy Bypass -File \"" +
					scriptPath.string() + "\" -SourceRoot \"" + sourceRoot.string() +
					"\" -ProjectFile \"" + projectFile.string() + "\" -OutputRoot \"" +
					webOutput.string() + "\" > \"" + m_externalLogPath.string() + "\" 2>&1";
				AddLogLine("Preparing the web build. Technical output is being saved to the text log.");
				AddLogLine("Starting Emscripten CMake configuration with vcpkg dependency resolution.");
				AddLogLine("A complete copy of the web build output will be saved to: " + m_externalLogPath.string());
				m_buildThread = std::thread([this, command]() {
					const int code = std::system(command.c_str());
					m_buildFailed = code != 0;
					AddLogLine(code == 0 ? "Web package completed successfully." :
						"Web package failed (process exit code " + std::to_string(code) +
						"). The detailed CMake/vcpkg/PowerShell output is shown above.");
					m_buildFinishedAt = std::chrono::steady_clock::now();
					m_buildRunning = false;
				});
			}
			else
			{
				m_externalLogPath.clear();
				const std::filesystem::path executablePath =
					Root::Current().FileSystemRef().ExecutableDirectory() / AQUANACT_GAME_EXECUTABLE_NAME;
				AddLogLine("Preparing the game package...");
				AddLogLine("Checking the game executable and required runtime assets.");
				m_buildThread = std::thread([this, sourceRoot, outputRoot, projectFile, executablePath]() {
					AquanactBuildSystem buildSystem;
					const auto result = buildSystem.Build(sourceRoot, outputRoot, projectFile, executablePath);
					AddLogLine(result.succeeded ? "Game package created successfully." :
						"Game package failed: " + result.message);
					m_buildFinishedAt = std::chrono::steady_clock::now();
					m_buildRunning = false;
				});
			}
		}
	}

	if (m_showLog)
	{
		if (m_buildRunning && !m_externalLogPath.empty() &&
			std::chrono::steady_clock::now() - m_lastActivityCheck >= std::chrono::milliseconds(500))
		{
			m_lastActivityCheck = std::chrono::steady_clock::now();
			const std::string activity = LatestDependencyLog(m_webBuildPath);
			if (!activity.empty() && activity != m_lastDependencyActivity)
			{
				AddLogLine(activity);
				m_lastDependencyActivity = activity;
			}
		}
		// Tail the PowerShell output file while the process runs. If Windows
		// temporarily denies a shared read, leave the offset unchanged and retry.
		if (!m_externalLogPath.empty())
		{
			std::error_code fileError;
			const auto currentSize = std::filesystem::file_size(m_externalLogPath, fileError);
			if (!fileError && currentSize > m_externalLogPosition)
			{
				std::ifstream input(m_externalLogPath, std::ios::binary);
				if (input)
				{
					input.seekg(static_cast<std::streamoff>(m_externalLogPosition));
					std::string line;
					while (std::getline(input, line)) AddToolOutputLine(line);
					const auto position = input.tellg();
					if (position >= 0)
						m_externalLogPosition = static_cast<std::uintmax_t>(position);
					else
						m_externalLogPosition = currentSize;
				}
			}
		}
		if (ImGui::Begin("Build Log", &m_showLog))
		{
			if (m_buildRunning)
				ImGui::TextUnformatted("Build in progress");
			else if (m_buildFailed)
				ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.3f, 1.0f), "Build failed. Review the error output below.");
			else
				ImGui::TextColored(ImVec4(0.35f, 0.85f, 0.45f, 1.0f), "Build finished successfully");
			const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
				(m_buildRunning ? std::chrono::steady_clock::now() : m_buildFinishedAt) - m_buildStartedAt).count();
			ImGui::Text("Elapsed: %lld:%02lld", static_cast<long long>(elapsed / 60),
				static_cast<long long>(elapsed % 60));
			ImGui::Separator();
			std::lock_guard<std::mutex> lock(m_logMutex);
			ImGui::BeginChild("BuildLogOutput", ImVec2(0, 0), true);
			for (const std::string& line : m_logLines) ImGui::TextWrapped("%s", line.c_str());
			if (m_buildRunning) ImGui::SetScrollHereY(1.0f);
			ImGui::EndChild();
		}
		ImGui::End();
	}
}
