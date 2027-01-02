#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <algorithm>
#include <vector>
#include <glm/vec3.hpp>

enum class GameGUIActionType
{
	None,
	NewGame,
	LoadScene,
	Pause,
	Resume,
	SubPanel,
	Quit,
};

enum class GameGUIMenuNavigationMode
{
	Button,
	Pointer,
	TextHighlight,
	Boxed,
};

enum class GameGUIAnchor
{
	TopLeft,
	TopCenter,
	TopRight,
	CenterLeft,
	Center,
	CenterRight,
	BottomLeft,
	BottomCenter,
	BottomRight,
};

enum class GameGUIInputDevice
{
	Any,
	KeyboardMouse,
	PlayStationController
};

struct GameGUIWindowLayout
{
	std::string key;
	int x = 0;
	int y = 0;
	int width = 0;
	int height = 0;
	bool operator==(const GameGUIWindowLayout&) const = default;
};

struct GameGUIWidgetDef
{
	struct Binding
	{
		struct Value
		{
			std::string name;
			std::string operation = "Equals";
			std::string expected;
			bool output = false;
			bool operator==(const Value&) const = default;
		};
		struct Component
		{
			std::string name;
			std::vector<Value> values;
			bool operator==(const Component&) const = default;
		};
		std::string target = "Visibility"; // Visibility, Text, Image, or Progress
		std::string entity; // Empty means any matching entity.
		std::vector<Component> components;
		bool operator==(const Binding&) const = default;
	};
	static constexpr int DefaultPanelButtonGap = 10;

	struct WorldAnchorOffset
	{
		std::string entityName;
		glm::vec3 offset{ 0.0f };
		bool operator==(const WorldAnchorOffset& other) const
		{
			return entityName == other.entityName && offset.x == other.offset.x
				&& offset.y == other.offset.y && offset.z == other.offset.z;
		}
	};
	// Identity and hierarchy
	// These fields identify the widget and define how it is nested under other widgets.
	std::string type;
	std::string id;
	std::string name;
	std::string parentName;
	GameGUIInputDevice inputDevice = GameGUIInputDevice::Any;
	std::string inputDeviceVariantSource;
	// Stored on the base root. Older assets infer the mode from their variants.
	std::optional<bool> useAnyInputDevice;

	// Base skinning
	// These fields control the widget's primary skin and whether skin-specific styling is enabled.
	std::string skin;
	bool useSkin = true;
	bool fitToScreen = false;
	int fitRestoreWidth = 0;
	int fitRestoreHeight = 0;

	// Text and imagery
	// Widgets can display text, a texture, or both depending on their type.
	std::string text;
	bool showButtonText = true;
	std::string textColor = "0 0 0";
	std::string texture;
	bool solidWhiteBox = false;

	// Placement and geometry
	// These values describe where the widget lives and how large it is.
	std::string layer = "Main";
	// Pixel offsets from the selected anchor on the screen or parent widget.
	GameGUIAnchor anchor = GameGUIAnchor::TopLeft;
	int x = 0;
	int y = 0;
	int defaultWidth = 0;
	int defaultHeight = 0;
	int width = 0;
	int height = 0;
	int textureWidth = 0;
	int textureHeight = 0;
	bool worldAnchored = false;
	bool worldAnchorFollowTrigger = false;
	bool worldAnchorOffsetsConfigured = false;
	std::string worldAnchorEntity;
	std::vector<WorldAnchorOffset> worldAnchorOffsets;
	bool worldAnchorUseSubmesh = false;
	int worldAnchorSubmeshIndex = 0;
	float worldX = 0.0f;
	float worldY = 0.0f;
	float worldZ = 0.0f;

	// Generic visibility and opacity
	// These apply to every widget regardless of type.
	int fontSize = 0;
	std::string fontName;
	bool visible = true;
	bool editorVisible = true;
	float alpha = 1.0f;

	// Specialized panel-button layout
	// These fields only matter for panel widgets and their child buttons.
	bool uniformButtonSpacing = false;
	bool panelButtonUseSkin = true;
	std::string panelButtonSkin = "MultiListButtonSkin";
	float panelButtonScale = 1.0f;
	bool horizontalButtonLayout = false;
	int panelButtonGap = DefaultPanelButtonGap;
	int panelButtonWidth = 100;
	int panelButtonHeight = 30;
	GameGUIAnchor panelButtonArrayAnchor = GameGUIAnchor::Center;
	int panelButtonArrayX = 0;
	int panelButtonArrayY = 0;
	std::string panelButtonTextColor = "0 0 0";
	std::string panelButtonFontName;
	int panelButtonFontSize = 10;
	std::string panelButtonFocusSound;

	// Button interaction and progress-bar styling
	// These fields are used by interactive widgets and progress bars.
	std::string highlightColor;
	std::string clickedColor;
	std::string focusSound;
	GameGUIActionType action = GameGUIActionType::None;
	std::string launchLevel;
	std::string targetPanel;
	std::string visibilityBindEntity;
	std::string visibilityBindComponent;
	std::string visibilityBindMember;
	bool visibilityBindingEnabled = false;
	std::vector<Binding> bindings;

	// Runtime binding
	// These fields connect a widget to a live entity/component/member at runtime.
	std::string bindEntity;
	std::string bindComponent;
	std::string bindMember;
	std::string bindEvent;
	bool bindingEnabled = false;

	bool CanFollowWorldAnchor(const std::string& entityName) const
	{
		if (!worldAnchorOffsetsConfigured && worldAnchorOffsets.empty())
			return true;
		return !entityName.empty() && (entityName == worldAnchorEntity
			|| std::any_of(worldAnchorOffsets.begin(), worldAnchorOffsets.end(),
				[&entityName](const auto& entry) { return entry.entityName == entityName; }));
	}

	glm::vec3 WorldOffsetFor(const std::string& entityName) const
	{
		const auto entry = std::find_if(worldAnchorOffsets.begin(), worldAnchorOffsets.end(),
			[&entityName](const WorldAnchorOffset& item) { return item.entityName == entityName; });
		if (entry != worldAnchorOffsets.end())
			return entry->offset;
		return entityName == worldAnchorEntity ? glm::vec3(worldX, worldY, worldZ) : glm::vec3(0.0f);
	}
	void SetWorldOffsetFor(const std::string& entityName, const glm::vec3& offset)
	{
		if (entityName.empty())
			return;
		worldAnchorOffsetsConfigured = true;
		auto entry = std::find_if(worldAnchorOffsets.begin(), worldAnchorOffsets.end(),
			[&entityName](const WorldAnchorOffset& item) { return item.entityName == entityName; });
		if (entry == worldAnchorOffsets.end())
			worldAnchorOffsets.push_back({ entityName, offset });
		else
			entry->offset = offset;
	}
	bool RemoveWorldOffsetFor(const std::string& entityName)
	{
		if (entityName.empty())
			return false;
		const bool removed = std::erase_if(worldAnchorOffsets,
			[&entityName](const auto& entry) { return entry.entityName == entityName; }) != 0;
		if (!removed && worldAnchorEntity != entityName)
			return false;
		worldAnchorOffsetsConfigured = true;
		if (worldAnchorEntity != entityName)
			return true;

		worldAnchorUseSubmesh = false;
		worldAnchorSubmeshIndex = 0;
		glm::vec3 offset(0.0f);
		if (worldAnchorOffsets.empty())
			worldAnchorEntity.clear();
		else
		{
			const auto& first = worldAnchorOffsets.front();
			worldAnchorEntity = first.entityName;
			offset = first.offset;
		}
		worldX = offset.x;
		worldY = offset.y;
		worldZ = offset.z;
		return true;
	}
	bool operator==(const GameGUIWidgetDef&) const = default;
};

struct GameGUIAsset
{
	// Asset identity and creator settings
	std::string name = "UntitledGameGUI";
	std::string testLevel;
	GameGUIMenuNavigationMode navigationMode = GameGUIMenuNavigationMode::Pointer;
	int designWidth = 1280;
	int designHeight = 720;
	std::vector<GameGUIWindowLayout> creatorWindowLayouts;

	// Main frame visuals
	std::string boxSkin = "WindowFrameSkin";
	std::string pointerSkin = "ButtonRightSkin";
	int boxPadding = 8;
	int boxOffsetX = 0;
	int boxOffsetY = 0;
	int pointerWidth = 40;
	int pointerHeight = 40;
	int pointerGap = 24;

	// Editor highlight colors
	float highlightR = 1.0f;
	float highlightG = 1.0f;
	float highlightB = 0.0f;
	float selectedR = 1.0f;
	float selectedG = 1.0f;
	float selectedB = 1.0f;

	// Widget collection and persistence state
	std::vector<GameGUIWidgetDef> widgets;
	bool savedOnDisk = false;
	bool operator==(const GameGUIAsset&) const = default;
};

