#include "Engine/Core/BootLog.h"

#include <array>
#include <atomic>
#include <csignal>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <initializer_list>
#include <iterator>
#include <mutex>
#include <functional>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#else
#include <csignal>
#include <fcntl.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#if defined(__APPLE__) || defined(__linux__)
#include <execinfo.h>
#endif
#endif

namespace
{
	std::filesystem::path g_logPath;
	std::chrono::steady_clock::time_point g_bootStart;
	std::atomic<double> g_elapsedMilliseconds = 0.0;
	std::atomic<bool> g_displayRefreshRequested = false;
	std::jthread g_timerThread;
	std::thread::id g_mainThreadId;
	std::chrono::steady_clock::time_point g_lastProfilerDisplayUpdate;
	std::mutex g_logMutex;
	std::mutex g_profilerDisplayMutex;
	std::mutex g_profilerLinesMutex;
	int g_logFd = -1;
	constexpr std::array<const char*, 39> g_stages = {
		"process entry", "Root construction", "owned systems initialized", "window startup",
		"audio startup", "RenderManager startup", "FrontEndManager startup", "EngineGUI startup",
		"GameGUICreator startup", "GameGUI startup", "input startup", "debug startup",
		"file manager startup", "component registration", "scene startup", "gameplay startup",
		"project loading", "project file read", "project state parsing", "project assets loading",
		"scene materialization", "scene components", "project UI state", "application running",
		"application shutdown", "shutdown complete", "run loop entered", "first frame begin",
		"first frame input", "first frame gameplay", "first frame render",
		"first frame pacing", "first frame complete", "startup frame begin",
		"startup frame input", "startup frame gameplay", "startup frame render",
		"startup frame pacing", "startup frame complete"
	};
	volatile std::sig_atomic_t g_stageIndex = 0;
	std::vector<std::string> g_recentLines;
	std::vector<std::string> g_profilerLines;
	std::function<void()> g_displayCallback;
	std::mutex g_displayMutex;
	constexpr std::size_t MaximumRecentLines = 12;
	constexpr std::size_t MaximumProfilerLines = 4096;
	void AppendLine(const char* line, bool notifyDisplay = true) noexcept;

	void AppendTimedLine(const char* statement, bool notifyDisplay = true) noexcept
	{
		if (!statement)
			return;
		const double elapsedMs = std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now() - g_bootStart).count();
		char line[1200] = {};
		std::snprintf(line, sizeof(line), "%s [%.3f ms]", statement, elapsedMs);
		AppendLine(line, notifyDisplay);
	}

	void AppendTimedProfilerLine(const char* statement, bool notifyDisplay) noexcept
	{
		if (!statement)
			return;
		const double elapsedMs = std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now() - g_bootStart).count();
		char line[1200] = {};
		std::snprintf(line, sizeof(line), "%s [%.3f ms]", statement, elapsedMs);
		try
		{
			std::lock_guard<std::mutex> lock(g_profilerLinesMutex);
			g_profilerLines.emplace_back(line);
			if (g_profilerLines.size() > MaximumProfilerLines)
				g_profilerLines.erase(g_profilerLines.begin());
		}
		catch (...)
		{
		}
		AppendLine(line, notifyDisplay);
	}

	void NotifyDisplay()
	{
		std::function<void()> callback;
		{
			std::lock_guard<std::mutex> lock(g_displayMutex);
			callback = g_displayCallback;
		}
		if (callback)
		{
			try
			{
				callback();
			}
			catch (...)
			{
			}
		}
	}

	void AppendLine(const char* line, bool notifyDisplay) noexcept
	{
		if (g_logPath.empty() || !line)
		{
			return;
		}
		try
		{
			std::lock_guard<std::mutex> lock(g_logMutex);
			g_recentLines.emplace_back(line);
			if (g_recentLines.size() > MaximumRecentLines)
				g_recentLines.erase(g_recentLines.begin());
			std::FILE* file = std::fopen(g_logPath.string().c_str(), "ab");
			if (file)
			{
				std::fputs(line, file);
				std::fputc('\n', file);
				std::fflush(file);
				std::fclose(file);
			}
		}
		catch (...)
		{
		}
		if (notifyDisplay)
			NotifyDisplay();
	}

#ifdef _WIN32
	LONG WINAPI CrashExceptionHandler(EXCEPTION_POINTERS* exceptionInfo)
	{
		char line[256] = {};
		const DWORD code = exceptionInfo && exceptionInfo->ExceptionRecord
			? exceptionInfo->ExceptionRecord->ExceptionCode : 0;
		std::snprintf(line, sizeof(line), "FATAL: unhandled Windows exception 0x%08lx at boot stage '%s'",
			static_cast<unsigned long>(code), g_stages[static_cast<std::size_t>(g_stageIndex)]);
		AppendLine(line, false);

		void* frames[64] = {};
		const USHORT frameCount = CaptureStackBackTrace(0, 64, frames, nullptr);
		for (USHORT index = 0; index < frameCount; ++index)
		{
			std::snprintf(line, sizeof(line), "  frame %u: %p", static_cast<unsigned>(index), frames[index]);
			AppendLine(line);
		}
		return EXCEPTION_EXECUTE_HANDLER;
	}
#else
	void CrashSignalHandler(int signalNumber) noexcept
	{
		const char* signalName = "unknown signal";
		switch (signalNumber)
		{
		case SIGSEGV: signalName = "SIGSEGV (segmentation fault)"; break;
		case SIGABRT: signalName = "SIGABRT (abort)"; break;
		case SIGBUS: signalName = "SIGBUS (bus error)"; break;
		case SIGILL: signalName = "SIGILL (illegal instruction)"; break;
		case SIGFPE: signalName = "SIGFPE (arithmetic fault)"; break;
		}

		char line[256] = {};
		std::snprintf(line, sizeof(line), "FATAL: %s (%d) at boot stage '%s'",
			signalName, signalNumber, g_stages[static_cast<std::size_t>(g_stageIndex)]);

#if defined(__APPLE__) || defined(__linux__)
		if (g_logFd >= 0)
		{
			write(g_logFd, line, std::strlen(line));
			constexpr char stackHeader[] = "\nNative stack trace:\n";
			write(g_logFd, stackHeader, sizeof(stackHeader) - 1);
		}
		void* frames[64] = {};
		const int frameCount = backtrace(frames, 64);
		if (g_logFd >= 0)
		{
			backtrace_symbols_fd(frames, frameCount, g_logFd);
			fsync(g_logFd);
		}
#endif
		std::signal(signalNumber, SIG_DFL);
		std::raise(signalNumber);
		std::_Exit(128 + signalNumber);
	}
#endif
}

void BootLog::Initialize(const char* executablePath)
{
	g_bootStart = std::chrono::steady_clock::now();
	g_mainThreadId = std::this_thread::get_id();
	g_elapsedMilliseconds.store(0.0, std::memory_order_relaxed);
	g_displayRefreshRequested.store(false, std::memory_order_relaxed);
	g_timerThread = std::jthread([](std::stop_token stopToken)
	{
		using namespace std::chrono_literals;
		auto nextTick = std::chrono::steady_clock::now();
		while (!stopToken.stop_requested())
		{
			nextTick += 16ms;
			const double elapsed = std::chrono::duration<double, std::milli>(
				std::chrono::steady_clock::now() - g_bootStart).count();
			g_elapsedMilliseconds.store(elapsed, std::memory_order_relaxed);
			g_displayRefreshRequested.store(true, std::memory_order_release);
			std::this_thread::sleep_until(nextTick);
		}
	});
	{
		std::lock_guard<std::mutex> lock(g_profilerDisplayMutex);
		g_lastProfilerDisplayUpdate = {};
	}
	{
		std::lock_guard<std::mutex> lock(g_profilerLinesMutex);
		g_profilerLines.clear();
	}
	(void)executablePath;
	std::filesystem::path executableDirectory = std::filesystem::current_path();
#ifdef _WIN32
	wchar_t pathBuffer[32768] = {};
	const DWORD pathLength = GetModuleFileNameW(nullptr, pathBuffer, static_cast<DWORD>(std::size(pathBuffer)));
	if (pathLength > 0 && pathLength < std::size(pathBuffer))
		executableDirectory = std::filesystem::path(pathBuffer).parent_path();
#elif defined(__APPLE__)
	std::vector<char> pathBuffer(1024);
	for (;;)
	{
		std::uint32_t pathSize = static_cast<std::uint32_t>(pathBuffer.size());
		if (_NSGetExecutablePath(pathBuffer.data(), &pathSize) == 0)
		{
			executableDirectory = std::filesystem::path(pathBuffer.data()).parent_path();
			break;
		}
		if (pathSize <= pathBuffer.size())
			break;
		pathBuffer.resize(pathSize);
	}
#else
	if (executablePath && *executablePath)
	{
		std::error_code error;
		const auto absolutePath = std::filesystem::absolute(executablePath, error);
		if (!error)
			executableDirectory = absolutePath.parent_path();
	}
#endif
	{
		std::error_code error;
		const auto absoluteDirectory = std::filesystem::absolute(executableDirectory, error);
		if (!error)
			executableDirectory = absoluteDirectory;
	}

	try
	{
		const auto logDirectory = executableDirectory / "logs";
		std::filesystem::create_directories(logDirectory);
		g_logPath = logDirectory / "aquanact-boot.txt";
		{
			std::lock_guard<std::mutex> lock(g_logMutex);
			g_recentLines.clear();
			std::FILE* file = std::fopen(g_logPath.string().c_str(), "wb");
			if (file)
				std::fclose(file);
		}
#ifndef _WIN32
		if (g_logFd >= 0)
			close(g_logFd);
		g_logFd = open(g_logPath.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_APPEND, 0644);
#endif
		AppendTimedLine("Aquanact boot log");
		AppendTimedLine((std::string("Executable directory: ") + executableDirectory.string()).c_str());
		AppendTimedLine((std::string("Working directory: ") + std::filesystem::current_path().string()).c_str());
	}
	catch (...)
	{
		g_logPath.clear();
	}

#ifdef _WIN32
	SetUnhandledExceptionFilter(CrashExceptionHandler);
#else
	struct sigaction action {};
	action.sa_handler = CrashSignalHandler;
	sigemptyset(&action.sa_mask);
	action.sa_flags = SA_RESETHAND;
	for (const int signalNumber : { SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE })
		sigaction(signalNumber, &action, nullptr);
#endif
	SetStage("process entry");
}

void BootLog::SetStage(const char* stage)
{
	std::size_t index = 0;
	for (; index < g_stages.size(); ++index)
	{
		if (stage && std::strcmp(stage, g_stages[index]) == 0)
			break;
	}
	if (index >= g_stages.size())
		index = 0;
	g_stageIndex = static_cast<std::sig_atomic_t>(index);
	char line[192] = {};
	std::snprintf(line, sizeof(line), "BOOT: %s", g_stages[index]);
	AppendTimedLine(line);
}

void BootLog::Write(const std::string& message)
{
	AppendTimedLine(message.c_str());
}

void BootLog::WriteProfiler(const std::string& message)
{
	const auto now = std::chrono::steady_clock::now();
	bool notifyDisplay = false;
	{
		std::lock_guard<std::mutex> lock(g_profilerDisplayMutex);
		// Keep per-mesh diagnostics visible without presenting a frame for every line.
		if (g_lastProfilerDisplayUpdate.time_since_epoch().count() == 0
			|| now - g_lastProfilerDisplayUpdate >= std::chrono::milliseconds(250))
		{
			g_lastProfilerDisplayUpdate = now;
			notifyDisplay = true;
		}
	}
	AppendTimedProfilerLine(message.c_str(), notifyDisplay);
}

void BootLog::ClearProfilerLines()
{
	std::lock_guard<std::mutex> lock(g_profilerLinesMutex);
	g_profilerLines.clear();
}

std::vector<std::string> BootLog::RecentProfilerLines()
{
	std::lock_guard<std::mutex> lock(g_profilerLinesMutex);
	return g_profilerLines;
}

std::vector<std::string> BootLog::RecentLines()
{
	std::lock_guard<std::mutex> lock(g_logMutex);
	return g_recentLines;
}

std::string BootLog::FormatDisplayLine(const std::string& line)
{
	const std::size_t timeStart = line.rfind('[');
	std::string message = timeStart == std::string::npos ? line : line.substr(0, timeStart);
	if (message.compare(0, 6, "BOOT: ") == 0) message.erase(0, 6);
	if (message.rfind("Executable directory:", 0) == 0) message = "Checking executable folder";
	else if (message.rfind("Working directory:", 0) == 0) message = "Checking working folder";

	std::string module = "Engine";
	std::string process = message;
	const std::size_t colon = message.find(':');
	if (colon != std::string::npos)
	{
		module = message.substr(0, colon);
		process = message.substr(colon + 1);
		while (!process.empty() && process.front() == ' ') process.erase(process.begin());
		if (module == "Project boot profiler") module = "Project";
		else if (module == "Physics boot profiler") module = "Physics";
		else if (module == "Model import") module = "Model";
	}

	for (const char* timingField : { "durationMs=", "durationNs=", "elapsedMs=" })
	{
		std::size_t timingStart = process.find(timingField);
		while (timingStart != std::string::npos)
		{
			const std::size_t valueEnd = process.find_first_of(" ,|)", timingStart);
			process.erase(timingStart, valueEnd == std::string::npos ? std::string::npos : valueEnd - timingStart);
			timingStart = process.find(timingField);
		}
	}

	std::string data = "-";
	for (const char* key : { "model", "entity", "scene", "name", "object" })
	{
		const std::string marker = std::string(key) + "='";
		const std::size_t valueStart = process.find(marker);
		if (valueStart == std::string::npos) continue;
		const std::size_t contentStart = valueStart + marker.size();
		const std::size_t contentEnd = process.find('\'', contentStart);
		if (contentEnd == std::string::npos) continue;
		data = process.substr(contentStart, contentEnd - contentStart);
		if (std::string(key) == "model") data = std::filesystem::path(data).filename().string();
		process.erase(valueStart);
		while (!process.empty() && (process.back() == ' ' || process.back() == ',')) process.pop_back();
		break;
	}
	if (data == "-")
	{
		const std::size_t quoteStart = process.find('\'');
		if (quoteStart != std::string::npos)
		{
			const std::size_t quoteEnd = process.find('\'', quoteStart + 1);
			if (quoteEnd != std::string::npos)
			{
				data = process.substr(quoteStart + 1, quoteEnd - quoteStart - 1);
				process.erase(quoteStart);
				while (!process.empty() && (process.back() == ' ' || process.back() == ':' || process.back() == ',')) process.pop_back();
			}
		}
	}

	const auto shorten = [](std::string& value, std::size_t maxLength)
	{
		for (char& character : value) if (character == ',' || character == '\n' || character == '\r') character = ' ';
		while (value.find("  ") != std::string::npos) value.replace(value.find("  "), 2, " ");
		if (value.size() > maxLength) value = value.substr(0, maxLength - 3) + "...";
	};
	shorten(module, 16);
	shorten(process, 52);
	shorten(data, 32);
	std::string description = process;
	if (module != "Engine" && !module.empty()) description = module + ": " + description;
	if (data != "-") description += " (" + data + ")";
	shorten(description, 104);
	return description;
}

double BootLog::ElapsedMilliseconds()
{
	return g_elapsedMilliseconds.load(std::memory_order_relaxed);
}

const char* BootLog::CurrentStage()
{
	return g_stages[static_cast<std::size_t>(g_stageIndex)];
}

void BootLog::PumpDisplay()
{
	if (std::this_thread::get_id() != g_mainThreadId
		|| !g_displayRefreshRequested.exchange(false, std::memory_order_acq_rel))
		return;
	NotifyDisplay();
}

void BootLog::SetDisplayCallback(std::function<void()> callback)
{
	std::lock_guard<std::mutex> lock(g_displayMutex);
	g_displayCallback = std::move(callback);
}

void BootLog::WriteException(const char* context, const char* message)
{
	char line[1024] = {};
	std::snprintf(line, sizeof(line), "ERROR: %s: %s (boot stage '%s')",
		context ? context : "unhandled exception",
		message ? message : "no exception detail",
		g_stages[static_cast<std::size_t>(g_stageIndex)]);
	AppendTimedLine(line);
}
