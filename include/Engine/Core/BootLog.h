#pragma once

#include <string>
#include <functional>
#include <vector>

class BootLog
{
public:
	static void Initialize(const char* executablePath);
	static void StartProjectTimer();
	static void SetStage(const char* stage);
	static void Write(const std::string& message);
	static void WriteProfiler(const std::string& message);
	static void ClearProfilerLines();
	static std::vector<std::string> RecentProfilerLines();
	static void WriteException(const char* context, const char* message);
	static std::vector<std::string> RecentLines();
	static std::string FormatDisplayLine(const std::string& line);
	static double ElapsedMilliseconds();
	static const char* CurrentStage();
	static void PumpDisplay();
	static void SetDisplayCallback(std::function<void()> callback);
};
