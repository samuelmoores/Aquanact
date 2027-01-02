#include "Engine/UI/GameGUICreatorHelpers.h"
#include "Engine/UI/GameGUIAssetUtils.h"

#include "Engine/Core/Root.h"
#include "Engine/Core/FileSystem.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/Component.h"
#include "Engine/Core/StbImage.h"
#include "Engine/Core/GLHeaders.h"
#include "Engine/Core/ProjectManager.h"

#include <imgui.h>
#include <MYGUI/MyGUI_Colour.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace GameGUICreatorHelpers {
	float ReadFloatField(const std::string& value, float fallback)
	{
		if (value.empty())
		{
			return fallback;
		}

		try
		{
			return std::stof(value);
		}
		catch (...)
		{
			return fallback;
		}
	}

	int ReadIntField(const std::string& value, int fallback)
	{
		if (value.empty())
		{
			return fallback;
		}

		try
		{
			return std::stoi(value);
		}
		catch (...)
		{
			return fallback;
		}
	}

	std::filesystem::path SourceRoot()
	{
		if (Root::HasCurrent() && !Root::Current().Projects().CurrentProjectPath().empty())
			return Root::Current().Projects().ProjectDirectory();
#ifdef AQUANACT_SOURCE_ROOT
		return std::filesystem::path(AQUANACT_SOURCE_ROOT);
#else
		return std::filesystem::current_path();
#endif
	}

	std::filesystem::path AssetDirectory()
	{
		if (Root::HasCurrent() && !Root::Current().Projects().CurrentProjectPath().empty())
			return Root::Current().Projects().ProjectAssetsDirectory() / "gameGUI";
#ifdef AQUANACT_SOURCE_ROOT
		return std::filesystem::path(AQUANACT_SOURCE_ROOT) / "projects" / "project" / "assets" / "gameGUI";
#else
		return std::filesystem::current_path() / "assets" / "gameGUI";
#endif
	}

	std::filesystem::path TextureDirectory()
	{
		return SourceRoot() / "assets" / "textures";
	}

	const char* GUIName(std::size_t index)
	{
		// These are the user-facing labels shown in the creator's GUI selector.
		static constexpr const char* names[] = { "Main Menu", "HUD", "Pause Menu", "Player UI" };
		return index < std::size(names) ? names[index] : "Unknown";
	}

	const char* GUIAssetName(std::size_t index)
	{
		// These are the file stems used when loading and saving the assets.
		static constexpr const char* names[] = { "MainMenu", "HUD", "PauseMenu", "PlayerUI" };
		return index < std::size(names) ? names[index] : "Unknown";
	}

	const char* ActionLabel(GameGUIActionType action)
	{
		switch (action)
		{
		case GameGUIActionType::NewGame:
			return "New Game";
		case GameGUIActionType::LoadScene:
			return "Load Scene";
		case GameGUIActionType::Pause:
			return "Pause";
		case GameGUIActionType::Resume:
			return "Resume";
		case GameGUIActionType::SubPanel:
			return "Sub Panel";
		case GameGUIActionType::Quit:
			return "Quit";
		default:
			return "None";
		}
	}

	std::string ActionToString(GameGUIActionType action)
	{
		switch (action)
		{
		case GameGUIActionType::NewGame:
			return "NewGame";
		case GameGUIActionType::LoadScene:
			return "LoadScene";
		case GameGUIActionType::Pause:
			return "Pause";
		case GameGUIActionType::Resume:
			return "Resume";
		case GameGUIActionType::SubPanel:
			return "SubPanel";
		case GameGUIActionType::Quit:
			return "Quit";
		default:
			return "None";
		}
	}

	bool ParseBoolField(const std::string& value)
	{
		// The asset format stores booleans as textual JSON fragments.
		return value.find("true") != std::string::npos;
	}

	MyGUI::Colour ParseColour(const std::string& value, const MyGUI::Colour& fallback)
	{
		if (value.empty())
		{
			return fallback;
		}

		try
		{
			return MyGUI::Colour(value);
		}
		catch (...)
		{
			return fallback;
		}
	}

	GameGUIActionType StringToAction(const std::string& value)
	{
		if (value == "NewGame")
		{
			return GameGUIActionType::NewGame;
		}
		if (value == "LoadScene") return GameGUIActionType::LoadScene;
		if (value == "Pause")
		{
			return GameGUIActionType::Pause;
		}
		if (value == "Resume")
		{
			return GameGUIActionType::Resume;
		}
		if (value == "SubPanel")
		{
			return GameGUIActionType::SubPanel;
		}
		if (value == "Quit")
		{
			return GameGUIActionType::Quit;
		}
		return GameGUIActionType::None;
	}

	bool WouldCreateParentCycle(const GameGUIAsset& asset, const std::string& childName, const std::string& parentName)
	{
		// Empty names cannot form a cycle.
		if (childName.empty() || parentName.empty())
		{
			return false;
		}

		// A widget cannot parent itself.
		if (childName == parentName)
		{
			return true;
		}

		// Walk upward through the parent chain and stop if we encounter the child.
		std::unordered_set<std::string> visited;
		std::string currentParent = parentName;
		while (!currentParent.empty())
		{
			if (currentParent == childName || !visited.insert(currentParent).second)
			{
				return true;
			}

			const auto it = std::find_if(asset.widgets.begin(), asset.widgets.end(), [&currentParent](const GameGUIWidgetDef& widget)
			{
				return widget.id == currentParent;
			});
			if (it == asset.widgets.end())
			{
				return false;
			}

			currentParent = it->parentName;
		}

		return false;
	}

	Entity* FindEntity(Scene* scene, const std::string& name)
	{
		if (!scene)
		{
			return nullptr;
		}

		for (const auto& entity : scene->Entities())
		{
			if (entity && entity->Name() == name)
			{
				return entity.get();
			}
		}

		return nullptr;
	}

	bool IsSupportedTextureFile(const std::filesystem::path& path)
	{
		std::string extension = path.extension().string();
		std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c)
		{
			return static_cast<char>(std::tolower(c));
		});

		return extension == ".png" ||
			extension == ".jpg" ||
			extension == ".jpeg" ||
			extension == ".bmp" ||
			extension == ".tga";
	}

	std::filesystem::path ResolveTexturePath(const std::string& texturePath)
	{
		if (texturePath.empty())
		{
			return {};
		}

		std::filesystem::path path(texturePath);
		if (path.is_absolute())
		{
			return path;
		}

		const std::filesystem::path sourceRoot = SourceRoot();
		const std::filesystem::path assetsRoot = sourceRoot / "assets";
		const std::string normalized = path.generic_string();
		const std::string sourceRootName = sourceRoot.filename().generic_string();

		// Older asset files may already include the project folder name.
		if (!sourceRootName.empty() && normalized.rfind(sourceRootName, 0) == 0)
		{
			std::string remainder = normalized.substr(sourceRootName.size());
			while (!remainder.empty() && (remainder.front() == '/' || remainder.front() == '\\'))
			{
				remainder.erase(remainder.begin());
			}

			if (!remainder.empty())
			{
				return (sourceRoot / std::filesystem::path(remainder)).lexically_normal();
			}
		}

		// Paths rooted at assets/ are resolved from the project root.
		if (normalized.rfind("assets/", 0) == 0 || normalized.rfind("assets\\", 0) == 0 || normalized == "assets")
		{
			return (sourceRoot / path).lexically_normal();
		}

		// Bare textures/ paths are interpreted relative to assets/.
		if (normalized.rfind("textures/", 0) == 0 || normalized.rfind("textures\\", 0) == 0 || normalized == "textures")
		{
			return (assetsRoot / path).lexically_normal();
		}

		return (sourceRoot / path).lexically_normal();
	}

	bool GetTextureDimensions(const std::filesystem::path& path, int& width, int& height)
	{
		try
		{
			// Use the shared image loader so the editor follows the same decode path as runtime.
			StbImage image;
			image.loadFromFile(path.generic_string());
			width = std::max(1, image.getWidth());
			height = std::max(1, image.getHeight());
			return true;
		}
		catch (...)
		{
			return false;
		}
	}

	bool RefreshTextureBaseline(GameGUIWidgetDef& widget, const std::string& texturePath, bool useProgressTexture)
	{
		if (texturePath.empty())
		{
			return false;
		}

		const std::filesystem::path resolvedPath = ResolveTexturePath(texturePath);
		int width = 0;
		int height = 0;
		if (!GetTextureDimensions(resolvedPath, width, height))
		{
			return false;
		}

		// Keep the widget sizing fields aligned with the selected texture dimensions.
		widget.textureWidth = width;
		widget.textureHeight = height;
		widget.defaultWidth = width;
		widget.defaultHeight = height;
		if (!useProgressTexture)
		{
			widget.texture = texturePath;
		}
		return true;
	}

	std::string MakePortableTexturePath(const std::filesystem::path& absolutePath)
	{
		// Prefer a project-relative path when possible so assets stay portable.
		std::error_code ec;
		const std::filesystem::path assetsRoot = SourceRoot() / "assets";
		const std::filesystem::path relativeToAssets = Root::Current().FileSystemRef().Relative(absolutePath, assetsRoot, ec);

		if (!ec && !relativeToAssets.empty())
		{
			return relativeToAssets.generic_string();
		}

		// Fall back to the absolute path when the file sits outside the project tree.
		return absolutePath.generic_string();
	}

	namespace
	{
		std::string Lowercase(std::string value)
		{
			std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c)
			{
				return static_cast<char>(std::tolower(c));
			});
			return value;
		}

		struct TexturePickerPreview
		{
			std::filesystem::path path;
			GLuint texture = 0;
			int width = 0;
			int height = 0;
			bool fileChanged = false;

			void Clear()
			{
				if (texture != 0)
					glDeleteTextures(1, &texture);
				*this = {};
			}

			void Load(std::filesystem::path file)
			{
				Clear();
				path = std::move(file);
				std::error_code error;
				if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(path, error)))
					return;
				StbImage image;
				try
				{
					image.loadFromFile(path.string());
				}
				catch (const std::exception&)
				{
					return;
				}

				GLint maxSize = 0;
				glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxSize);
				if (image.getWidth() > maxSize || image.getHeight() > maxSize)
					return;
				width = image.getWidth();
				height = image.getHeight();
				GLint previousTexture = 0;
				GLint previousAlignment = 0;
				glGetIntegerv(GL_TEXTURE_BINDING_2D, &previousTexture);
				glGetIntegerv(GL_UNPACK_ALIGNMENT, &previousAlignment);
				glGenTextures(1, &texture);
				if (!texture)
					return;
				glBindTexture(GL_TEXTURE_2D, texture);
				glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
				glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
				glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, image.getData());
				glPixelStorei(GL_UNPACK_ALIGNMENT, previousAlignment);
				glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(previousTexture));
			}
		};

		TexturePickerPreview texturePreview;

		void DrawTexturePreview(float footerHeight)
		{
			if (ImGui::BeginChild("TexturePreview", ImVec2(0, -footerHeight), ImGuiChildFlags_Border))
			{
				if (texturePreview.path.empty())
					ImGui::TextDisabled("Select an image to preview it.");
				else
				{
					ImGui::TextWrapped("%s", texturePreview.path.filename().string().c_str());
					if (texturePreview.fileChanged)
						ImGui::TextDisabled("Image changed or is unavailable. Refresh to try again.");
					else if (texturePreview.texture)
					{
						ImGui::TextDisabled("%d x %d", texturePreview.width, texturePreview.height);
						const ImVec2 space = ImGui::GetContentRegionAvail();
						const float scale = std::min(space.x / texturePreview.width, space.y / texturePreview.height);
						if (scale > 0.0f)
						{
							const ImVec2 size(texturePreview.width * scale, texturePreview.height * scale);
							ImGui::Image(reinterpret_cast<ImTextureID>(static_cast<std::intptr_t>(texturePreview.texture)), size);
						}
					}
					else
						ImGui::TextDisabled("Image preview unavailable.");
				}
			}
			ImGui::EndChild();
		}

		bool ApplyTexturePreview(const char* label, std::string& texturePath)
		{
			ImGui::BeginDisabled(texturePreview.texture == 0 || texturePreview.fileChanged);
			const bool apply = ImGui::Button(label);
			ImGui::EndDisabled();
			if (!apply)
				return false;

			std::error_code error;
			int width = 0;
			int height = 0;
			if (!std::filesystem::is_regular_file(std::filesystem::symlink_status(texturePreview.path, error))
				|| !GetTextureDimensions(texturePreview.path, width, height)
				|| width != texturePreview.width || height != texturePreview.height)
			{
				texturePreview.fileChanged = true;
				return false;
			}
			texturePath = MakePortableTexturePath(texturePreview.path);
			return true;
		}

		bool BeginTexturePicker(const char* label, const std::string& value, const char* title)
		{
			const std::string id = std::to_string(ImGui::GetID(label));
			const std::string popup = std::string(title) + "###GameGUITexturePicker" + id;
			const std::string button = value + "###TexturePickerButton" + id;
			if (ImGui::Button(button.c_str(), ImVec2(ImGui::CalcItemWidth(), 0)))
				ImGui::OpenPopup(popup.c_str());
			ImGui::SetItemTooltip("%s", value.c_str());
			if (std::string_view(label).find("##") != 0)
			{
				ImGui::SameLine();
				ImGui::TextUnformatted(label);
			}

			if (!ImGui::IsPopupOpen(popup.c_str()))
				return false;
			ImGui::SetNextWindowSize(ImVec2(730, 460), ImGuiCond_FirstUseEver);
			ImGui::SetNextWindowSizeConstraints(ImVec2(450, 280), ImVec2(FLT_MAX, FLT_MAX));
			return ImGui::BeginPopupModal(popup.c_str());
		}

		void DrawTextureBrowser(ImGuiID pickerId, const std::string& texturePath, float footerHeight)
		{
			struct Entry
			{
				std::string name;
				std::filesystem::path path;
				bool folder;
			};
			struct BrowserState
			{
				ImGuiID pickerId = 0;
				std::filesystem::path root;
				std::filesystem::path directory;
				std::array<char, 128> filter{};
				std::vector<Entry> entries;
				bool needsRefresh = true;
				bool readFailed = false;
				bool resetScroll = false;
			};
			static BrowserState browser;
			std::error_code error;
			const auto root = std::filesystem::weakly_canonical(TextureDirectory(), error);
			if (error || !std::filesystem::is_directory(root, error))
			{
				texturePreview.Clear();
				if (ImGui::BeginChild("TextureFiles", ImVec2(0, -footerHeight), ImGuiChildFlags_Border))
					ImGui::TextDisabled("Texture folder unavailable.");
				ImGui::EndChild();
				return;
			}

			if (ImGui::IsWindowAppearing() || browser.pickerId != pickerId || browser.root != root)
			{
				browser = {pickerId, root, root};
				texturePreview.Clear();
				if (!texturePath.empty())
				{
					const auto selectedDirectory = std::filesystem::weakly_canonical(
						ResolveTexturePath(texturePath).parent_path(), error);
					const auto relative = selectedDirectory.lexically_relative(root);
					if (!error && !relative.empty() && *relative.begin() != ".."
						&& std::filesystem::is_directory(selectedDirectory, error))
					{
						browser.directory = selectedDirectory;
						texturePreview.Load(selectedDirectory / std::filesystem::path(texturePath).filename());
					}
				}
			}

			auto openDirectory = [&](const std::filesystem::path& directory)
			{
				browser.directory = directory;
				texturePreview.Clear();
				browser.filter.fill(0);
				browser.needsRefresh = true;
				browser.resetScroll = true;
			};

			ImGui::BeginDisabled(browser.directory == root);
			if (ImGui::Button("Up"))
				openDirectory(browser.directory.parent_path());
			ImGui::SameLine();
			if (ImGui::Button("Textures"))
				openDirectory(root);
			ImGui::EndDisabled();
			ImGui::SameLine();
			if (ImGui::Button("Refresh"))
			{
				browser.needsRefresh = true;
				if (!texturePreview.path.empty())
					texturePreview.Load(texturePreview.path);
			}

			const auto relative = browser.directory.lexically_relative(root);
			const std::string folderLabel = relative == "." ? "textures" : "textures/" + relative.generic_string();
			ImGui::TextWrapped("%s", folderLabel.c_str());
			ImGui::SetNextItemWidth(-1.0f);
			if (ImGui::InputTextWithHint("##TextureFilter", "Filter images", browser.filter.data(), browser.filter.size()))
				browser.resetScroll = true;

			if (browser.needsRefresh)
			{
				browser.entries.clear();
				error.clear();
				for (std::filesystem::directory_iterator it(browser.directory, error), end;
					!error && it != end; it.increment(error))
				{
					const auto& entry = *it;
					const auto name = entry.path().filename().string();
					if (name.empty() || name.front() == '.')
						continue;
					std::error_code entryError;
					const auto status = entry.symlink_status(entryError);
					if (std::filesystem::is_directory(status))
						browser.entries.push_back({name, entry.path(), true});
					else if (std::filesystem::is_regular_file(status) && IsSupportedTextureFile(entry.path()))
					{
						// Decode with the same loader the widget uses. Cache the list until navigation or refresh.
						int width = 0;
						int height = 0;
						if (GetTextureDimensions(entry.path(), width, height))
							browser.entries.push_back({name, entry.path(), false});
					}
				}
				std::sort(browser.entries.begin(), browser.entries.end(), [](const Entry& left, const Entry& right)
				{
					if (left.folder != right.folder)
						return left.folder;
					return left.name < right.name;
				});
				browser.readFailed = static_cast<bool>(error);
				browser.needsRefresh = false;
			}

			const float fileListWidth = ImGui::GetContentRegionAvail().x * 0.54f;
			if (ImGui::BeginChild("TextureFiles", ImVec2(fileListWidth, -footerHeight), ImGuiChildFlags_Border))
			{
				if (browser.resetScroll)
				{
					ImGui::SetScrollY(0);
					browser.resetScroll = false;
				}
				if (browser.readFailed)
					ImGui::TextDisabled("Could not read this folder.");
				const std::string filter = Lowercase(browser.filter.data());
				bool hasVisibleEntries = false;
				for (const auto& entry : browser.entries)
				{
					if (!entry.folder && Lowercase(entry.name).find(filter) == std::string::npos)
						continue;
					hasVisibleEntries = true;
					if (entry.folder)
					{
						const std::string label = entry.name + "/";
						if (ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_DontClosePopups))
						{
							openDirectory(entry.path);
							break;
						}
					}
					else if (ImGui::Selectable(entry.name.c_str(), texturePreview.path == entry.path, ImGuiSelectableFlags_DontClosePopups))
					{
						texturePreview.Load(entry.path);
						break;
					}
				}
				if (!hasVisibleEntries && !browser.readFailed)
					ImGui::TextDisabled(filter.empty() ? "No usable images or folders." : "No matching images.");
			}
			ImGui::EndChild();
			ImGui::SameLine();
			DrawTexturePreview(footerHeight);
		}

		std::string ReadJsonStringField(const std::string& contents, const std::string& key, std::size_t start, std::size_t end)
		{
			const std::size_t keyPos = contents.find(key, start);
			if (keyPos >= end)
			{
				return {};
			}

			std::size_t valueStart = contents.find_first_not_of(" \t", keyPos + key.size());
			if (valueStart == std::string::npos)
			{
				return {};
			}

			if (contents[valueStart] == '"')
			{
				const std::size_t valueEnd = contents.find('"', valueStart + 1);
				return valueEnd == std::string::npos ? std::string{} : contents.substr(valueStart + 1, valueEnd - valueStart - 1);
			}

			const std::size_t valueEnd = contents.find_first_of(",\n}", valueStart);
			return contents.substr(valueStart, valueEnd - valueStart);
		}

	}

	void ReleaseTexturePickerPreview()
	{
		texturePreview.Clear();
	}

	bool DrawTexturePicker(const char* label, std::string& texturePath, bool allowEmpty, const char* emptyLabel)
	{
		const std::string currentLabel = texturePath.empty() ? emptyLabel : texturePath;
		const ImGuiID pickerId = ImGui::GetID(label);
		if (!BeginTexturePicker(label, currentLabel, "Choose Texture"))
			return false;

		DrawTextureBrowser(pickerId, texturePath, ImGui::GetFrameHeightWithSpacing());
		bool changed = ApplyTexturePreview("Use Texture", texturePath);
		ImGui::SameLine();
		if (allowEmpty)
		{
			if (ImGui::Button(emptyLabel))
			{
				texturePath.clear();
				changed = true;
			}
			ImGui::SameLine();
		}
		if (ImGui::Button("Cancel") || changed)
			ImGui::CloseCurrentPopup();

		ImGui::EndPopup();
		return changed;
	}

	bool DrawImageSpritePicker(GameGUIWidgetDef& widget)
	{
		static constexpr const char* skinNames[] = {
			"WhiteSkin", "ButtonRightSkin", "ButtonLeftSkin", "ButtonUpSkin", "ButtonDownSkin"
		};
		static constexpr const char* skinLabels[] = {
			"White Box", "Arrow Right", "Arrow Left", "Arrow Up", "Arrow Down"
		};

		int selectedSkin = widget.solidWhiteBox ? 0 : -1;
		if (!widget.solidWhiteBox && widget.texture.empty())
			for (std::size_t i = 1; i < std::size(skinNames); ++i)
				if (widget.skin == skinNames[i])
					selectedSkin = static_cast<int>(i);

		std::string currentLabel = widget.texture.empty() ? "<MyGUI Default>" : widget.texture;
		if (selectedSkin >= 0)
			currentLabel = std::string("MyGUI: ") + skinLabels[selectedSkin];

		const ImGuiID pickerId = ImGui::GetID("Sprite");
		if (!BeginTexturePicker("Sprite", currentLabel, "Choose Sprite"))
			return false;

		const float footerHeight = ImGui::GetFrameHeightWithSpacing() * 2.0f;
		DrawTextureBrowser(pickerId, widget.texture, footerHeight);
		bool changed = ApplyTexturePreview("Use Sprite", widget.texture);
		if (changed)
		{
			widget.skin = "ImageBox";
			widget.solidWhiteBox = false;
		}
		ImGui::SameLine();
		const bool cancel = ImGui::Button("Cancel");

		const char* skinLabel = selectedSkin >= 0 ? skinLabels[selectedSkin] : "<Select a skin>";
		if (ImGui::BeginCombo("MyGUI Skins", skinLabel))
		{
			for (std::size_t i = 0; i < std::size(skinNames); ++i)
			{
				const bool selected = static_cast<int>(i) == selectedSkin;
				if (ImGui::Selectable(skinLabels[i], selected))
				{
					widget.texture.clear();
					widget.skin = skinNames[i];
					widget.solidWhiteBox = i == 0;
					changed = true;
				}
				if (selected)
					ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
		if (cancel || changed)
			ImGui::CloseCurrentPopup();

		ImGui::EndPopup();
		return changed;
	}

	bool DrawValueBindingControls(GameGUIWidgetDef& widget, Scene* scene)
	{
		bool changed = false;

		// Check if scene is invalid
		if (!scene)
		{
			ImGui::TextDisabled("No active Scene is available.");
			return false;
		}

		// Entity selection is the root of the binding chain.
		const char* entityLabel = widget.bindEntity.empty() ? "<Select Entity>" : widget.bindEntity.c_str();

		// ******** Entity select combo box *********
		// set widgets bound entity
		if (ImGui::BeginCombo("Entity", entityLabel))
		{
			for (const auto& entity : scene->Entities())
			{
				if (!entity)
				{
					continue;
				}

				const bool selected = widget.bindEntity == entity->Name();

				if (ImGui::Selectable(entity->Name().c_str(), selected))
				{
					// Switching the entity invalidates any component or member selection
					// that was attached to the previous entity.
					widget.bindEntity = entity->Name();
					widget.bindComponent.clear();
					widget.bindMember.clear();
					widget.bindEvent.clear();
					changed = true;
				}

				// Keep the currently selected entity visible when the combo opens.
				if (selected)
				{
					ImGui::SetItemDefaultFocus();
				}
			}
			ImGui::EndCombo();
		}

		// Resolve the current entity and component after any entity change above.
		Entity* boundEntity = FindEntity(scene, widget.bindEntity);
		Component* boundComponent = boundEntity ? boundEntity->GetComponentByName(widget.bindComponent) : nullptr;

		// The component picker is only meaningful once an entity is chosen.
		ImGui::BeginDisabled(!boundEntity);

		const char* componentLabel = widget.bindComponent.empty() ? "<Select Component>" : widget.bindComponent.c_str();

		// ******** Entity's component select combo box *********
		// Show every component here so the user can see what is attached to the
		// entity. The value dropdown below will explain whether that component
		// actually exposes any numeric bindable data.
		if (ImGui::BeginCombo("Component", componentLabel))
		{
			for (Component* component : boundEntity ? boundEntity->Components() : std::vector<Component*>{})
			{
				if (!component)
				{
					continue;
				}

				const bool selected = widget.bindComponent == component->Name();
				if (ImGui::Selectable(component->Name(), selected))
				{
					// Changing component invalidates the selected member and event.
					widget.bindComponent = component->Name();
					widget.bindMember.clear();
					widget.bindEvent.clear();
					changed = true;
				}

				// Keep the chosen component highlighted when the combo opens.
				if (selected)
				{
					ImGui::SetItemDefaultFocus();
				}
			}
			ImGui::EndCombo();
		}
		ImGui::EndDisabled();

		// The value picker only unlocks when a concrete component is selected.
		ImGui::BeginDisabled(!boundComponent);
		const char* memberLabel = widget.bindMember.empty() ? "<Select Value>" : widget.bindMember.c_str();
		std::vector<BindableMember> bindableMembers = boundComponent ? boundComponent->GetBindableMembers() : std::vector<BindableMember>{};
		bool hasSupportedBindableValue = false;
		for (const BindableMember& member : bindableMembers)
		{
			if (member.typeName == "int" || member.typeName == "float" || member.typeName == "bool")
			{
				hasSupportedBindableValue = true;
				break;
			}
		}

		// ******** Components's value select combo box *********
		// If the component has no numeric bindable values, show a disabled
		// placeholder instead of leaving the user wondering why the list is empty.
		if (ImGui::BeginCombo("Value", memberLabel))
		{
			if (!hasSupportedBindableValue)
			{
				ImGui::BeginDisabled(true);
				ImGui::Selectable("No bindable values available", false);
				ImGui::EndDisabled();
			}
			else
			{
				for (const BindableMember& member : bindableMembers)
				{
					if (member.typeName != "int" && member.typeName != "float" && member.typeName != "bool")
					{
						continue;
					}

					const bool selected = widget.bindMember == member.name;
					const char* label = member.displayName.empty() ? member.name.c_str() : member.displayName.c_str();
					if (ImGui::Selectable(label, selected))
					{
						// Selecting the member completes the binding chain.
						widget.bindMember = member.name;
						changed = true;
					}

					// Keep the active member visible when the list opens.
					if (selected)
					{
						ImGui::SetItemDefaultFocus();
					}
				}
			}
			ImGui::EndCombo();
		}
		ImGui::EndDisabled();

		return changed;
	}

	GameGUIAsset LoadAssetFile(const std::filesystem::path& assetPath)
	{
		GameGUIAsset asset;
		asset.name = assetPath.stem().string();
		asset.savedOnDisk = true;

		std::ifstream file(assetPath);
		if (!file.is_open())
		{
			asset.savedOnDisk = false;
			return asset;
		}

		std::string contents((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());

		// Small helper for the hand-rolled JSON-ish asset format.
		std::size_t fieldLimit = std::string::npos;
		const auto readField = [&contents, &fieldLimit](const std::string& key, std::size_t start) -> std::string
		{
			return ReadJsonStringField(contents, key, start, fieldLimit);
		};

		// Keep the explicit asset name if it exists in the file.
		const std::size_t namePos = contents.find("\"name\":");
		if (namePos != std::string::npos)
		{
			const std::size_t firstQuote = contents.find('"', namePos + 7);
			const std::size_t secondQuote = firstQuote == std::string::npos ? std::string::npos : contents.find('"', firstQuote + 1);
			if (firstQuote != std::string::npos && secondQuote != std::string::npos)
			{
				asset.name = contents.substr(firstQuote + 1, secondQuote - firstQuote - 1);
			}
		}

		// Navigation mode is stored as a text label in the asset file.
		if (contents.find("\"navigationMode\": \"Button\"") != std::string::npos)
			asset.navigationMode = GameGUIMenuNavigationMode::Button;
		else if (contents.find("\"navigationMode\": \"TextHighlight\"") != std::string::npos)
		{
			asset.navigationMode = GameGUIMenuNavigationMode::TextHighlight;
		}
		else if (contents.find("\"navigationMode\": \"Boxed\"") != std::string::npos)
		{
			asset.navigationMode = GameGUIMenuNavigationMode::Boxed;
		}

		// Pull the fixed top-level asset settings first.
		const char* skins[] = { "WindowFrameSkin", "PanelSkin", "ButtonSkin", "ButtonEmptySkin", "TabPanelSkin", "ClientDefaultSkin" };
		for (const char* skin : skins)
		{
			if (contents.find(std::string("\"boxSkin\": \"") + skin + "\"") != std::string::npos)
			{
				asset.boxSkin = skin;
				break;
			}
		}

		const std::string pointerSkin = readField("\"pointerSkin\":", 0);
		if (pointerSkin == "ButtonRightSkin" ||
			pointerSkin == "ButtonLeftSkin" ||
			pointerSkin == "ButtonUpSkin" ||
			pointerSkin == "ButtonDownSkin")
		{
			asset.pointerSkin = pointerSkin;
		}

		asset.boxPadding = ReadIntField(readField("\"boxPadding\":", 0), asset.boxPadding);
		asset.boxOffsetX = ReadIntField(readField("\"boxOffsetX\":", 0), asset.boxOffsetX);
		asset.boxOffsetY = ReadIntField(readField("\"boxOffsetY\":", 0), asset.boxOffsetY);
		asset.pointerWidth = ReadIntField(readField("\"pointerWidth\":", 0), asset.pointerWidth);
		asset.pointerHeight = ReadIntField(readField("\"pointerHeight\":", 0), asset.pointerHeight);
		asset.pointerGap = ReadIntField(readField("\"pointerGap\":", 0), asset.pointerGap);

		asset.highlightR = ReadFloatField(readField("\"highlightR\":", 0), asset.highlightR);
		asset.highlightG = ReadFloatField(readField("\"highlightG\":", 0), asset.highlightG);
		asset.highlightB = ReadFloatField(readField("\"highlightB\":", 0), asset.highlightB);
		asset.selectedR = ReadFloatField(readField("\"selectedR\":", 0), asset.selectedR);
		asset.selectedG = ReadFloatField(readField("\"selectedG\":", 0), asset.selectedG);
		asset.selectedB = ReadFloatField(readField("\"selectedB\":", 0), asset.selectedB);
		asset.designWidth = std::max(1, ReadIntField(readField("\"designWidth\":", 0), asset.designWidth));
		asset.designHeight = std::max(1, ReadIntField(readField("\"designHeight\":", 0), asset.designHeight));
		asset.testLevel = readField("\"testLevel\":", 0);
		asset.creatorWindowLayouts = GameGUIAssetUtils::DecodeCreatorWindowLayouts(
			readField("\"creatorWindowLayouts\":", 0));

		// Each widget block is parsed independently so partially edited files still load.
		std::size_t widgetPos = contents.find("\"type\": \"");
		while (widgetPos != std::string::npos)
		{
			fieldLimit = contents.find("\"type\": \"", widgetPos + 1);
			GameGUIWidgetDef widget;
			widget.type = readField("\"type\":", widgetPos);
			widget.name = readField("\"name\":", widgetPos);
			widget.id = readField("\"id\":", widgetPos);
			widget.parentName = readField("\"parent\":", widgetPos);
			widget.inputDevice = GameGUIAssetUtils::InputDeviceFromString(readField("\"inputDevice\":", widgetPos));
			widget.inputDeviceVariantSource = readField("\"inputDeviceVariantSource\":", widgetPos);
			const std::string useAnyInputDevice = readField("\"useAnyInputDevice\":", widgetPos);
			if (useAnyInputDevice == "true" || useAnyInputDevice == "false")
				widget.useAnyInputDevice = useAnyInputDevice == "true";
			const std::string anchorField = readField("\"anchor\":", widgetPos);
			widget.anchor = anchorField.empty()
				? GameGUIAssetUtils::LegacyAnchorForWidget(!widget.parentName.empty())
				: GameGUIAssetUtils::AnchorFromString(anchorField);
			widget.skin = readField("\"skin\":", widgetPos);
			widget.useSkin = readField("\"useSkin\":", widgetPos).find("false") == std::string::npos;
			widget.fitToScreen = readField("\"fitToScreen\":", widgetPos).find("true") != std::string::npos;
			widget.fitRestoreWidth = ReadIntField(readField("\"fitRestoreWidth\":", widgetPos), 0);
			widget.fitRestoreHeight = ReadIntField(readField("\"fitRestoreHeight\":", widgetPos), 0);
			widget.uniformButtonSpacing = readField("\"uniformButtonSpacing\":", widgetPos).find("true") != std::string::npos;
			widget.panelButtonUseSkin = readField("\"panelButtonUseSkin\":", widgetPos).find("false") == std::string::npos;
			widget.panelButtonSkin = readField("\"panelButtonSkin\":", widgetPos);
			if (widget.panelButtonSkin.empty()) widget.panelButtonSkin = "MultiListButtonSkin";
			widget.panelButtonScale = ReadFloatField(readField("\"panelButtonScale\":", widgetPos), 1.0f);
			widget.horizontalButtonLayout = readField("\"horizontalButtonLayout\":", widgetPos).find("true") != std::string::npos;
			if (widget.type == "Panel")
				widget.panelButtonGap = ReadIntField(readField("\"panelButtonGap\":", widgetPos), -1);
			widget.panelButtonWidth = ReadIntField(readField("\"panelButtonWidth\":", widgetPos), 100);
			widget.panelButtonHeight = ReadIntField(readField("\"panelButtonHeight\":", widgetPos), 30);
			widget.panelButtonArrayAnchor = GameGUIAssetUtils::AnchorFromString(
				readField("\"panelButtonArrayAnchor\":", widgetPos), GameGUIAnchor::Center);
			widget.panelButtonArrayX = ReadIntField(readField("\"panelButtonArrayX\":", widgetPos), 0);
			widget.panelButtonArrayY = ReadIntField(readField("\"panelButtonArrayY\":", widgetPos), 0);
			widget.panelButtonTextColor = readField("\"panelButtonTextColor\":", widgetPos);
			if (widget.panelButtonTextColor.empty())
			{
				widget.panelButtonTextColor = "0 0 0";
			}
			widget.panelButtonFontName = readField("\"panelButtonFontName\":", widgetPos);
			widget.panelButtonFontSize = ReadIntField(readField("\"panelButtonFontSize\":", widgetPos), 10);
			widget.panelButtonFocusSound = readField("\"panelButtonFocusSound\":", widgetPos);

			widget.text = readField("\"text\":", widgetPos);
			const std::string showButtonTextField = readField("\"showButtonText\":", widgetPos);
			widget.showButtonText = showButtonTextField.empty() || ParseBoolField(showButtonTextField);
			widget.textColor = readField("\"textColor\":", widgetPos);
			if (widget.textColor.empty())
			{
				widget.textColor = "0 0 0";
			}

			widget.texture = readField("\"texture\":", widgetPos);
			widget.solidWhiteBox = ParseBoolField(readField("\"solidWhiteBox\":", widgetPos));
			if (!widget.texture.empty())
			{
				RefreshTextureBaseline(widget, widget.texture, false);
			}

			widget.layer = readField("\"layer\":", widgetPos);
			widget.x = ReadIntField(readField("\"x\":", widgetPos));
			widget.y = ReadIntField(readField("\"y\":", widgetPos));
			widget.width = ReadIntField(readField("\"width\":", widgetPos), widget.defaultWidth);
			widget.height = ReadIntField(readField("\"height\":", widgetPos), widget.defaultHeight);
			widget.textureWidth = ReadIntField(readField("\"textureWidth\":", widgetPos), 0);
			widget.textureHeight = ReadIntField(readField("\"textureHeight\":", widgetPos), 0);
			widget.worldAnchored = ParseBoolField(readField("\"worldAnchored\":", widgetPos));
			widget.worldAnchorFollowTrigger = ParseBoolField(readField("\"worldAnchorFollowTrigger\":", widgetPos));
			widget.worldAnchorEntity = readField("\"worldAnchorEntity\":", widgetPos);
			widget.worldAnchorUseSubmesh = ParseBoolField(readField("\"worldAnchorUseSubmesh\":", widgetPos));
			widget.worldAnchorSubmeshIndex = std::max(0, ReadIntField(readField("\"worldAnchorSubmeshIndex\":", widgetPos), 0));
			widget.worldX = ReadFloatField(readField("\"worldX\":", widgetPos), 0.0f);
			widget.worldY = ReadFloatField(readField("\"worldY\":", widgetPos), 0.0f);
			widget.worldZ = ReadFloatField(readField("\"worldZ\":", widgetPos), 0.0f);
			widget.worldAnchorOffsets = GameGUIAssetUtils::DecodeWorldAnchorOffsets(
				readField("\"worldAnchorOffsets\":", widgetPos));
			widget.worldAnchorOffsetsConfigured = ParseBoolField(readField("\"worldAnchorOffsetsConfigured\":", widgetPos));
			widget.fontSize = ReadIntField(readField("\"fontSize\":", widgetPos), 0);
			widget.fontName = readField("\"fontName\":", widgetPos);
			widget.visible = ParseBoolField(readField("\"visible\":", widgetPos));
			const std::string editorVisibleField = readField("\"editorVisible\":", widgetPos);
			widget.editorVisible = editorVisibleField.empty() || ParseBoolField(editorVisibleField);
			widget.alpha = 1.0f;
			try { widget.alpha = std::stof(readField("\"alpha\":", widgetPos)); } catch (...) {}
			widget.highlightColor = readField("\"highlightColor\":", widgetPos);
			widget.clickedColor = readField("\"clickedColor\":", widgetPos);
			widget.focusSound = readField("\"focusSound\":", widgetPos);
			widget.action = StringToAction(readField("\"action\":", widgetPos));
			widget.launchLevel = readField("\"launchLevel\":", widgetPos);
			widget.targetPanel = readField("\"targetPanel\":", widgetPos);
			widget.bindEntity = readField("\"bindEntity\":", widgetPos);
			widget.bindComponent = readField("\"bindComponent\":", widgetPos);
			widget.bindMember = readField("\"bindMember\":", widgetPos);
			widget.bindEvent = readField("\"bindEvent\":", widgetPos);
			widget.bindings = GameGUIAssetUtils::DecodeBindings(readField("\"bindings\":", widgetPos));
			widget.visibilityBindEntity = readField("\"visibilityBindEntity\":", widgetPos);
			widget.visibilityBindComponent = readField("\"visibilityBindComponent\":", widgetPos);
			widget.visibilityBindMember = readField("\"visibilityBindMember\":", widgetPos);
			widget.visibilityBindingEnabled = ParseBoolField(readField("\"visibilityBindingEnabled\":", widgetPos));
			const std::string bindingEnabledField = readField("\"bindingEnabled\":", widgetPos);
			const bool isTextWidget = widget.type == "Text" || widget.type == "TextBox";
			widget.bindingEnabled = bindingEnabledField.empty()
				? (isTextWidget && (!widget.bindEntity.empty() || !widget.bindComponent.empty()
					|| !widget.bindMember.empty() || !widget.bindEvent.empty()
					|| ParseBoolField(readField("\"bindToggle\":", widgetPos))))
				: ParseBoolField(bindingEnabledField);
			widget.panelButtonFocusSound = readField("\"panelButtonFocusSound\":", widgetPos);

			asset.widgets.push_back(widget);
			widgetPos = fieldLimit;
		}
		GameGUIAssetUtils::EnsureWidgetIds(asset);
		GameGUIAssetUtils::RestoreLegacyPanelButtonGaps(asset);
		GameGUIAssetUtils::NormalizeParentHierarchy(asset);
		GameGUIAssetUtils::NormalizeBindings(asset);

		return asset;
	}

	GameGUIAsset MakeEmptyAsset(const char* name)
	{
		GameGUIAsset asset;
		asset.name = name;
		asset.savedOnDisk = false;
		return asset;
	}
}
