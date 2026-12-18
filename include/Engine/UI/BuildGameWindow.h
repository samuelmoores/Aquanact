#pragma once

#include <string>
#include <atomic>
#include <filesystem>
#include <mutex>
#include <thread>
#include <vector>
#include <cstdint>
#include <chrono>

class BuildGameWindow
{
public:
	~BuildGameWindow();
	void Draw(bool& popupRequested);

private:
	char m_buildPath[512] = {};
	bool m_initializedPath = false;
	bool m_requestedBuild = false;
	bool m_requestedWebBuild = false;
	bool m_showLog = false;
	std::atomic_bool m_buildRunning = false;
	std::atomic_bool m_buildFailed = false;
	std::mutex m_logMutex;
	std::vector<std::string> m_logLines;
	std::thread m_buildThread;
	std::filesystem::path m_externalLogPath;
	std::uintmax_t m_externalLogPosition = 0;
	std::chrono::steady_clock::time_point m_lastActivityCheck{};
	std::chrono::steady_clock::time_point m_buildStartedAt{};
	std::chrono::steady_clock::time_point m_buildFinishedAt{};
	std::filesystem::path m_webBuildPath;
	std::string m_lastDependencyActivity;
	void AddLogLine(std::string line);
	void AddToolOutputLine(const std::string& line);
};
