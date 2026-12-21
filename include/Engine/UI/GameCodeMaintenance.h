#pragma once

#include <filesystem>
#include <string>

struct GameCodeGenerationResult
{
	bool success = false;
	std::string statusMessage;
};

class GameCodeMaintenance
{
public:
	static GameCodeGenerationResult CreateComponent(const std::string& className,
		const std::string& starterProperty = {});
	static GameCodeGenerationResult CreateTriggerSphereSubclass(const std::string& className);
	static bool SavePendingComponentAttachment(const std::string& className, unsigned int entityId);
	static bool DeleteComponentFiles(const std::string& componentName);
	static bool RegenerateBuildFiles();

private:
	static std::filesystem::path ProjectRoot();
	static std::filesystem::path SourceRoot();
	static std::filesystem::path GameIncludeRoot();
	static std::filesystem::path GameSourceRoot();
	static std::filesystem::path GeneratedRoot();
	static std::string MakeHeaderTemplate(const std::string& className, const std::string& starterProperty);
	static std::string MakeSourceTemplate(const std::string& className);
	static std::string MakeGameSourcesList();
};
