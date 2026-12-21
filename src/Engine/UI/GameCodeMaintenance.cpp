#include "Engine/UI/GameCodeMaintenance.h"

#include "Engine/Core/FileSystem.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/Root.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <system_error>
#include <vector>

namespace
{
	bool IsComponentClassName(const std::string& name)
	{
		return !name.empty() && std::isalpha(static_cast<unsigned char>(name.front()))
			&& std::all_of(name.begin(), name.end(), [](unsigned char c)
				{ return std::isalnum(c) || c == '_'; });
	}

	std::vector<std::filesystem::path> CollectGameSourceFiles(const std::filesystem::path& gameSourceRoot)
	{
		std::vector<std::filesystem::path> files;
		for (const auto& entry : Root::Current().FileSystemRef().ReadDirectory(gameSourceRoot))
		{
			if (entry.is_regular_file() && entry.path().extension() == ".cpp")
			{
				files.push_back(entry.path());
			}
		}
		std::sort(files.begin(), files.end());
		files.erase(std::unique(files.begin(), files.end()), files.end());
		return files;
	}
}

std::filesystem::path GameCodeMaintenance::SourceRoot()
{
#ifdef AQUANACT_SOURCE_ROOT
	return std::filesystem::path(AQUANACT_SOURCE_ROOT);
#else
	return std::filesystem::current_path();
#endif
}

std::filesystem::path GameCodeMaintenance::ProjectRoot()
{
	if (Root::HasCurrent())
	{
		const std::filesystem::path projectFile = Root::Current().Projects().CurrentProjectPath();
		if (!projectFile.empty())
		{
			return projectFile.parent_path();
		}
	}
	return SourceRoot();
}

std::filesystem::path GameCodeMaintenance::GameIncludeRoot()
{
	return ProjectRoot() / "include";
}

std::filesystem::path GameCodeMaintenance::GameSourceRoot()
{
	return ProjectRoot() / "src";
}

std::filesystem::path GameCodeMaintenance::GeneratedRoot()
{
	return ProjectRoot() / "generated";
}

std::string GameCodeMaintenance::MakeHeaderTemplate(const std::string& className,
	const std::string& starterProperty)
{
	std::string label;
	for (const char character : starterProperty)
	{
		if (character == '\\' || character == '"')
			label += '\\';
		label += character;
	}
	std::string header =
		"#pragma once\n\n"
		"#include \"Engine/Core/Component.h\"\n\n"
		"class Entity;\n"
		"class EntityStateMachine;\n"
		"class Input;\n"
		"class InputManager;\n"
		"class Root;\n\n"
		"// Generated gameplay component scaffold.\n"
		"// Keep the binding lists as the single source of truth for exposed data.\n"
		"// Add bindable values and events here when the component needs editor metadata.\n"
		"class " + className + " final : public Component\n"
		"{\n"
		"public:\n"
		"\t" + className + "() = default;\n\n"
		"\tconst char* Name() const override { return \"" + className + "\"; }\n"
		"\tvoid startUp(Entity&) override;\n"
		"\tvoid Update(Entity&, float) override {}\n"
		"\tvoid FirstFrame(Entity&) override {}\n"
		"\n"
		"\t// Use Properties() and EditableProperty to expose authored settings.\n"
		"\t// Keep property keys stable when renaming C++ fields.\n";
	if (!label.empty())
	{
		header +=
			"\tstd::vector<ComponentProperty> Properties() const override\n"
			"\t{\n"
			"\t\treturn { EditableProperty(\"value\", \"" + label + "\", &" + className + "::m_value) };\n"
			"\t}\n"
			"\nprivate:\n"
			"\tfloat m_value = 0.0f;\n";
	}
	return header + "};\n";
}

std::string GameCodeMaintenance::MakeSourceTemplate(const std::string& className)
{
	return
		"// AQUA_REGISTER_COMPONENT " + className + " " + className + ".h\n"
		"#include \"" + className + ".h\"\n\n"
		"#include \"Engine/Core/Entity.h\"\n"
		"#include \"Engine/Core/EntityStateMachine.h\"\n"
		"#include \"Engine/Core/Input.h\"\n"
		"#include \"Engine/Core/InputManager.h\"\n"
		"#include \"Engine/Core/Root.h\"\n\n"
		"void " + className + "::startUp(Entity&)\n"
		"{\n"
		"}\n\n"
		"// Keep component metadata in the header with the binding/event list macros.\n"
		"// Add runtime logic here only if the component needs it.\n";
}

std::string GameCodeMaintenance::MakeGameSourcesList()
{
	const auto oldList = GeneratedRoot() / "GameSources.cmake";
	std::ifstream existing(oldList);
	bool requiresDeclarations = !std::filesystem::exists(oldList);
	for (std::string line; std::getline(existing, line);)
		if (line == "set(AQUANACT_EXPLICIT_COMPONENTS TRUE)")
			requiresDeclarations = true;
	std::string result = requiresDeclarations ? "set(AQUANACT_EXPLICIT_COMPONENTS TRUE)\n" : "";
	result += "if(NOT AQUANACT_PROJECT_ROOT)\n"
		"    get_filename_component(AQUANACT_GAME_CODE_ROOT \"${CMAKE_CURRENT_LIST_DIR}/..\" ABSOLUTE)\n"
		"else()\n"
		"    set(AQUANACT_GAME_CODE_ROOT \"${AQUANACT_PROJECT_ROOT}\")\n"
		"endif()\n\n"
		"set(GAME_SOURCES\n";
	for (const auto& path : CollectGameSourceFiles(GameSourceRoot()))
	{
		if (path.stem() != "ComponentRegistry")
			result += "    \"${AQUANACT_GAME_CODE_ROOT}/src/" + path.filename().string() + "\"\n";
	}
	result += ")\n";
	return result;
}

GameCodeGenerationResult GameCodeMaintenance::CreateComponent(const std::string& className,
	const std::string& starterProperty)
{
	if (!IsComponentClassName(className))
		return { false, "Enter a C++ class name beginning with a letter." };
	const auto headerPath = GameIncludeRoot() / (className + ".h");
	const auto sourcePath = GameSourceRoot() / (className + ".cpp");
	if (std::any_of(starterProperty.begin(), starterProperty.end(),
		[](unsigned char character) { return std::iscntrl(character); }))
		return { false, "Use a single line for the property label." };
	if (std::filesystem::exists(headerPath) || std::filesystem::exists(sourcePath))
		return { false, "Component files already exist for " + className };
	const auto generatedPath = GeneratedRoot() / "GameSources.cmake";
	std::error_code error;
	std::filesystem::create_directories(headerPath.parent_path(), error);
	std::filesystem::create_directories(sourcePath.parent_path(), error);
	const bool headerWritten = Root::Current().FileSystemRef().WriteTextFile(headerPath, MakeHeaderTemplate(className, starterProperty));
	const bool sourceWritten = Root::Current().FileSystemRef().WriteTextFile(sourcePath, MakeSourceTemplate(className));
	bool listWritten = false;
	if (headerWritten && sourceWritten)
	{
		std::filesystem::create_directories(GeneratedRoot(), error);
		listWritten = Root::Current().FileSystemRef().WriteTextFile(generatedPath, MakeGameSourcesList());
	}
	return {
		headerWritten && sourceWritten && listWritten,
		headerWritten && sourceWritten && listWritten
			? "Created " + headerPath.string() + ", " + sourcePath.string() + " and updated " + generatedPath.string()
			: "Failed to create one or more files."
	};
}

GameCodeGenerationResult GameCodeMaintenance::CreateTriggerSphereSubclass(const std::string& className)
{
	if (!IsComponentClassName(className))
		return { false, "Enter a C++ class name beginning with a letter." };
	const auto headerPath = GameIncludeRoot() / (className + ".h");
	const auto sourcePath = GameSourceRoot() / (className + ".cpp");
	std::error_code error;
	std::filesystem::create_directories(headerPath.parent_path(), error);
	std::filesystem::create_directories(sourcePath.parent_path(), error);

	if (!std::filesystem::exists(headerPath) && !std::filesystem::exists(sourcePath))
	{
		const std::string header =
			"#pragma once\n\n"
			"#include \"Engine/Core/TriggerSphere.h\"\n\n"
		"class Entity;\n\n"
		"class " + className + " final : public TriggerSphere\n"
		"{\n"
		"public:\n"
		"\tconst char* Name() const override { return \"" + className + "\"; }\n"
		"\tvoid OnEntityEnter(Entity& triggerOwner, Entity& enteringEntity) override;\n"
		"\tvoid OnEntityExit(Entity& triggerOwner, Entity& leavingEntity) override;\n"
		"};\n";
		const std::string source =
			"// AQUA_REGISTER_COMPONENT " + className + " " + className + ".h\n"
			"#include \"" + className + ".h\"\n\n"
			"#include \"Engine/Core/Entity.h\"\n\n"
			"void " + className + "::OnEntityEnter(Entity& triggerOwner, Entity& enteringEntity)\n"
			"{\n"
			"\t// Add this trigger's entry behavior here.\n"
			"\t(void)triggerOwner;\n"
			"\t(void)enteringEntity;\n"
			"}\n\n"
			"void " + className + "::OnEntityExit(Entity& triggerOwner, Entity& leavingEntity)\n"
			"{\n"
			"\t// Add this trigger's exit behavior here.\n"
			"\t(void)triggerOwner;\n"
			"\t(void)leavingEntity;\n"
			"}\n";
		if (!Root::Current().FileSystemRef().WriteTextFile(headerPath, header)
			|| !Root::Current().FileSystemRef().WriteTextFile(sourcePath, source))
			return { false, "Failed to create trigger component files in " + GameSourceRoot().string() };
	}
	else if (!std::filesystem::exists(headerPath) || !std::filesystem::exists(sourcePath))
	{
		return { false, "Only one trigger component file exists for " + className + "; resolve it before adding this trigger." };
	}

	if (!RegenerateBuildFiles())
		return { false, "Created trigger component files, but failed to update generated build files." };
	return { true, "Created or found " + sourcePath.string() };
}

bool GameCodeMaintenance::SavePendingComponentAttachment(const std::string& className, unsigned int entityId)
{
	std::ofstream config(Root::Current().Projects().PendingClassConfigurationPath(), std::ios::trunc);
	if (!config)
		return false;
	config << "ClassName: " << className << "\n"
		<< "AttachToExistingEntity: true\n"
		<< "CreateNewEntity: false\n"
		<< "TargetEntityName: \n"
		<< "TargetEntityId: " << entityId << "\n"
		<< "AttachToExistingInstance: false\n"
		<< "TargetInstanceName: \n";
	return static_cast<bool>(config);
}

bool GameCodeMaintenance::RegenerateBuildFiles()
{
	std::error_code error;
	std::filesystem::create_directories(GeneratedRoot(), error);
	return Root::Current().FileSystemRef().WriteTextFile(
		GeneratedRoot() / "GameSources.cmake", MakeGameSourcesList());
}

bool GameCodeMaintenance::DeleteComponentFiles(const std::string& componentName)
{
	const auto headerPath = GameIncludeRoot() / (componentName + ".h");
	const auto sourcePath = GameSourceRoot() / (componentName + ".cpp");
	bool deletedAny = false;
	if (std::filesystem::exists(headerPath)) deletedAny |= std::filesystem::remove(headerPath);
	if (std::filesystem::exists(sourcePath)) deletedAny |= std::filesystem::remove(sourcePath);
	return deletedAny;
}
