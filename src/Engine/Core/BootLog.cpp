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

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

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
	std::atomic<std::int64_t> g_projectTimerStartTicks = 0;
	std::atomic<bool> g_displayRefreshRequested = false;
#ifndef __EMSCRIPTEN__
	std::jthread g_timerThread;
#endif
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
#ifndef AQUANACT_GAME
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
#else
		// Keep the splash responsive without collecting startup diagnostics.
		AppendLine(statement, notifyDisplay);
#endif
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
		if (!line)
		{
			return;
		}
		if (!g_logPath.empty())
		{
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
	g_projectTimerStartTicks.store(g_bootStart.time_since_epoch().count(), std::memory_order_relaxed);
	g_mainThreadId = std::this_thread::get_id();
	g_displayRefreshRequested.store(false, std::memory_order_relaxed);
#ifndef __EMSCRIPTEN__
	g_timerThread = std::jthread([](std::stop_token stopToken)
	{
		using namespace std::chrono_literals;
		auto nextTick = std::chrono::steady_clock::now();
		while (!stopToken.stop_requested())
		{
			nextTick += 16ms;
			g_displayRefreshRequested.store(true, std::memory_order_release);
			std::this_thread::sleep_until(nextTick);
		}
	});
#endif
	{
		std::lock_guard<std::mutex> lock(g_profilerDisplayMutex);
		g_lastProfilerDisplayUpdate = {};
	}
	{
		std::lock_guard<std::mutex> lock(g_profilerLinesMutex);
		g_profilerLines.clear();
	}
	(void)executablePath;
#ifndef AQUANACT_GAME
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
#endif // AQUANACT_GAME
	SetStage("process entry");
}

void BootLog::StartProjectTimer()
{
	const auto now = std::chrono::steady_clock::now();
	g_projectTimerStartTicks.store(now.time_since_epoch().count(), std::memory_order_relaxed);
	g_displayRefreshRequested.store(true, std::memory_order_release);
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
	if (message == "Aquanact boot log") return "Starting Aquanact.";
	if (message.rfind("Executable directory:", 0) == 0) return "Checking application files.";
	if (message.rfind("Working directory:", 0) == 0) return "Checking project files.";
	if (const std::size_t stage = message.find(" (boot stage '"); stage != std::string::npos)
		message.resize(stage);
	if (const std::size_t stage = message.find(" at boot stage '"); stage != std::string::npos)
		message.resize(stage);
	if (message.compare(0, 6, "BOOT: ") == 0) message.erase(0, 6);

	for (const char* prefix : { "Project boot profiler: ", "Physics boot profiler: ", "Model import: " })
	{
		if (message.rfind(prefix, 0) == 0)
		{
			message.erase(0, std::strlen(prefix));
			break;
		}
	}

	const std::size_t detailStart = message.find(" model='");
	const std::size_t entityStart = message.find(" entity='");
	const std::size_t sceneStart = message.find(" scene='");
	const std::size_t nameStart = message.find(" name='");
	const std::size_t objectStart = message.find(" object='");
	const std::size_t timingStart = message.find(" durationMs=");
	const std::size_t nanosecondTimingStart = message.find(" durationNs=");
	const std::size_t elapsedTimingStart = message.find(" elapsedMs=");
	const std::size_t byteCountStart = message.find(" bytes=");
	for (const std::size_t position : { detailStart, entityStart, sceneStart, nameStart, objectStart,
		timingStart, nanosecondTimingStart, elapsedTimingStart, byteCountStart })
	{
		if (position != std::string::npos && position < message.size())
			message.resize(position);
	}
	if (const std::size_t quote = message.find(" '"); quote != std::string::npos)
		message.resize(quote);
	while (!message.empty() && (message.back() == ' ' || message.back() == ',' || message.back() == ':'))
		message.pop_back();
	while (!message.empty() && message.front() == ' ')
		message.erase(message.begin());
	if (message.empty()) return "Starting project.";
	if (message.front() >= 'a' && message.front() <= 'z')
		message.front() = static_cast<char>(message.front() - 'a' + 'A');
	if (message.back() != '.' && message.back() != '!' && message.back() != '?')
		message.push_back('.');
	if (message.size() > 84)
		message = message.substr(0, 81) + "...";
	return message;
}

double BootLog::ElapsedMilliseconds()
{
	const auto startTicks = g_projectTimerStartTicks.load(std::memory_order_relaxed);
	const auto elapsedTicks = std::chrono::steady_clock::now().time_since_epoch()
		- std::chrono::steady_clock::duration(startTicks);
	return std::chrono::duration<double, std::milli>(elapsedTicks).count();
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
#ifdef __EMSCRIPTEN__
	std::fprintf(stderr, "%s\n", line);
	EM_ASM({ if (Module['onBootFailure']) Module['onBootFailure'](); });
#endif
	AppendTimedLine(line, false);
}
