#pragma once

#include "Engine/UI/GameGUIAsset.h"

#include <cstddef>
#include <string>
#include <utility>

struct GameGUIPanelTransition
{
	const GameGUIWidgetDef* button = nullptr;
	const GameGUIWidgetDef* sourcePanel = nullptr;
	const GameGUIWidgetDef* targetPanel = nullptr;
	std::string error;

	explicit operator bool() const
	{
		return button && sourcePanel && targetPanel && error.empty();
	}
};

namespace GameGUIAssetUtils
{
	const char* AnchorToString(GameGUIAnchor anchor);
	GameGUIAnchor AnchorFromString(const std::string& value, GameGUIAnchor fallback = GameGUIAnchor::TopLeft);
	const char* InputDeviceToString(GameGUIInputDevice device);
	GameGUIInputDevice InputDeviceFromString(const std::string& value);
	const GameGUIWidgetDef& WidgetRoot(const GameGUIAsset& asset, const GameGUIWidgetDef& widget);
	const std::string& DeviceGroupName(const GameGUIWidgetDef& root);
	const GameGUIWidgetDef* FindDeviceRoot(const GameGUIAsset& asset, const std::string& group, GameGUIInputDevice device);
	bool UsesAnyInputDevice(const GameGUIAsset& asset, const GameGUIWidgetDef& root);
	void RemoveInactiveDeviceTrees(GameGUIAsset& asset);
	std::string CopyMissingDeviceTree(GameGUIAsset& asset, const std::string& sourceRootName, GameGUIInputDevice device);
	GameGUIAnchor LegacyAnchorForWidget(bool hasParent);
	std::pair<int, int> ResolveAnchoredPosition(GameGUIAnchor anchor, int offsetX, int offsetY,
		int widgetWidth, int widgetHeight, int containerWidth, int containerHeight);
	std::pair<int, int> OffsetForAnchoredPosition(GameGUIAnchor anchor, int left, int top,
		int widgetWidth, int widgetHeight, int containerWidth, int containerHeight);
	void SetAnchorPreservingPosition(GameGUIWidgetDef& widget, GameGUIAnchor anchor,
		int containerWidth, int containerHeight);
	float CalculateLayoutScale(int designWidth, int designHeight, int screenWidth, int screenHeight);
	int ScaleLayoutValue(int value, float scale);
	std::string EncodeCreatorWindowLayouts(const std::vector<GameGUIWindowLayout>& layouts);
	std::vector<GameGUIWindowLayout> DecodeCreatorWindowLayouts(const std::string& encoded);
	void RestoreLegacyPanelButtonGaps(GameGUIAsset& asset);
	void MigrateLegacyVisibilityBindings(GameGUIAsset& asset);
	void NormalizeBindings(GameGUIAsset& asset);
	std::string EncodeBindings(const std::vector<GameGUIWidgetDef::Binding>& bindings);
	std::vector<GameGUIWidgetDef::Binding> DecodeBindings(const std::string& encoded);
	std::vector<GameGUIWidgetDef::WorldAnchorOffset> DecodeWorldAnchorOffsets(const std::string& encoded);
	std::size_t NormalizeParentHierarchy(GameGUIAsset& asset);
	const GameGUIWidgetDef* FindWidget(const GameGUIAsset& asset, const std::string& name);
	std::string NewWidgetId(const GameGUIAsset& asset);
	void EnsureWidgetIds(GameGUIAsset& asset);
	const GameGUIWidgetDef* FindOwningPanel(const GameGUIAsset& asset, const GameGUIWidgetDef& widget);
	GameGUIPanelTransition ResolveSubPanelTransition(const GameGUIAsset& asset, const std::string& buttonName,
		GameGUIInputDevice device = GameGUIInputDevice::Any);
}
