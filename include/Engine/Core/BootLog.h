#pragma once

#include <string>
#include <functional>
#include <vector>

class BootLog
{
public:
	static void Initialize(const char* executablePath);
	static void SetStage(const char* stage);
	static void Write(const std::string& message);
	static void WriteException(const char* context, const char* message);
	static std::vector<std::string> RecentLines();
	static void SetDisplayCallback(std::function<void()> callback);
};
