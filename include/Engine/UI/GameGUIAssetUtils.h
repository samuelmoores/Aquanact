#pragma once

#include "Engine/UI/GameGUIAsset.h"

#include <cstddef>
#include <string>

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
	void RestoreLegacyPanelButtonGaps(GameGUIAsset& asset);
	void MigrateLegacyVisibilityBindings(GameGUIAsset& asset);
	void NormalizeBindings(GameGUIAsset& asset);
	std::string EncodeBindings(const std::vector<GameGUIWidgetDef::Binding>& bindings);
	std::vector<GameGUIWidgetDef::Binding> DecodeBindings(const std::string& encoded);
	std::vector<GameGUIWidgetDef::WorldAnchorOffset> DecodeWorldAnchorOffsets(const std::string& encoded);
	std::size_t NormalizeParentHierarchy(GameGUIAsset& asset);
	const GameGUIWidgetDef* FindWidget(const GameGUIAsset& asset, const std::string& name);
	const GameGUIWidgetDef* FindOwningPanel(const GameGUIAsset& asset, const GameGUIWidgetDef& widget);
	GameGUIPanelTransition ResolveSubPanelTransition(const GameGUIAsset& asset, const std::string& buttonName);
}
