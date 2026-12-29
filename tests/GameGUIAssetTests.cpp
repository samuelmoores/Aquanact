#include "Engine/UI/GameGUIAssetUtils.h"

#include <cassert>

namespace
{
	GameGUIWidgetDef Panel(const char* name)
	{
		GameGUIWidgetDef panel;
		panel.type = "Panel";
		panel.name = name;
		return panel;
	}

	GameGUIWidgetDef SubPanelButton(const char* name, const char* parent, const char* target)
	{
		GameGUIWidgetDef button;
		button.type = "Button";
		button.name = name;
		button.parentName = parent;
		button.action = GameGUIActionType::SubPanel;
		button.targetPanel = target;
		return button;
	}
}

int main()
{
	GameGUIAsset asset;
	asset.widgets.push_back(Panel("Main"));
	asset.widgets.push_back(Panel("Options"));
	asset.widgets.push_back(SubPanelButton("Open Options", "Main", "Options"));
	asset.widgets.push_back(SubPanelButton("Back", "Options", "Main"));

	assert(GameGUIAssetUtils::AnchorFromString("BottomRight") == GameGUIAnchor::BottomRight);
	assert(GameGUIAssetUtils::AnchorToString(GameGUIAnchor::Center) == std::string("Center"));
	assert(GameGUIAssetUtils::LegacyAnchorForWidget(false) == GameGUIAnchor::TopLeft);
	assert(GameGUIAssetUtils::LegacyAnchorForWidget(true) == GameGUIAnchor::Center);
	assert(GameGUIAssetUtils::CalculateLayoutScale(1280, 720, 1280, 720) == 1.0f);
	assert(GameGUIAssetUtils::CalculateLayoutScale(1280, 720, 1920, 1080) == 1.5f);
	assert(GameGUIAssetUtils::CalculateLayoutScale(1280, 720, 2560, 1440) == 2.0f);
	assert(GameGUIAssetUtils::CalculateLayoutScale(1280, 720, 3840, 2160) == 3.0f);
	assert(GameGUIAssetUtils::CalculateLayoutScale(1280, 720, 2560, 1080) == 1.5f);
	assert(GameGUIAssetUtils::CalculateLayoutScale(1280, 720, 1024, 768) == 0.8f);
	assert(GameGUIAssetUtils::ScaleLayoutValue(40, 2.0f) == 80);
	assert(GameGUIAssetUtils::ScaleLayoutValue(40, 1.5f) == 60);
	const std::vector<GameGUIWindowLayout> windowLayouts = {
		{ "WidgetList", 24, 48, 360, 280 }, { "WidgetDetails", 520, 72, 480, 820 }
	};
	const auto decodedWindowLayouts = GameGUIAssetUtils::DecodeCreatorWindowLayouts(
		GameGUIAssetUtils::EncodeCreatorWindowLayouts(windowLayouts));
	assert(decodedWindowLayouts.size() == windowLayouts.size());
	assert(decodedWindowLayouts[0].key == "WidgetList");
	assert(decodedWindowLayouts[0].x == 24 && decodedWindowLayouts[0].width == 360);
	assert(decodedWindowLayouts[1].key == "WidgetDetails");
	assert(decodedWindowLayouts[1].y == 72 && decodedWindowLayouts[1].height == 820);

	// Edge anchors keep their authored pixel inset at common 16:9, ultrawide,
	// 4:3, and portrait frame sizes.
	for (const auto [screenWidth, screenHeight] : {
		std::pair{ 1280, 720 }, std::pair{ 1920, 1080 }, std::pair{ 2560, 1080 },
		std::pair{ 1024, 768 }, std::pair{ 1080, 1920 } })
	{
		const auto bottomRight = GameGUIAssetUtils::ResolveAnchoredPosition(
			GameGUIAnchor::BottomRight, 24, 18, 200, 80, screenWidth, screenHeight);
		assert(bottomRight.first == screenWidth - 224);
		assert(bottomRight.second == screenHeight - 98);
		const auto topCenter = GameGUIAssetUtils::ResolveAnchoredPosition(
			GameGUIAnchor::TopCenter, 0, 12, 200, 80, screenWidth, screenHeight);
		assert(topCenter.first == (screenWidth - 200) / 2);
		assert(topCenter.second == 12);
	}

	GameGUIWidgetDef anchoredWidget;
	anchoredWidget.width = 200;
	anchoredWidget.height = 80;
	anchoredWidget.anchor = GameGUIAnchor::TopLeft;
	anchoredWidget.x = 36;
	anchoredWidget.y = 52;
	GameGUIAssetUtils::SetAnchorPreservingPosition(anchoredWidget, GameGUIAnchor::BottomRight, 1920, 1080);
	assert(anchoredWidget.x == 1684);
	assert(anchoredWidget.y == 948);
	const auto preserved = GameGUIAssetUtils::ResolveAnchoredPosition(anchoredWidget.anchor,
		anchoredWidget.x, anchoredWidget.y, anchoredWidget.width, anchoredWidget.height, 1920, 1080);
	assert(preserved.first == 36 && preserved.second == 52);

	const GameGUIPanelTransition forward = GameGUIAssetUtils::ResolveSubPanelTransition(asset, "Open Options");
	assert(forward);
	assert(forward.sourcePanel->name == "Main");
	assert(forward.targetPanel->name == "Options");

	const GameGUIPanelTransition back = GameGUIAssetUtils::ResolveSubPanelTransition(asset, "Back");
	assert(back);
	assert(back.sourcePanel->name == "Options");
	assert(back.targetPanel->name == "Main");

	asset.widgets.push_back(SubPanelButton("Missing", "Main", "Credits"));
	assert(!GameGUIAssetUtils::ResolveSubPanelTransition(asset, "Missing"));

	asset.widgets.push_back(SubPanelButton("Self", "Main", "Main"));
	assert(!GameGUIAssetUtils::ResolveSubPanelTransition(asset, "Self"));

	asset.widgets.push_back(SubPanelButton("Standalone", "", "Options"));
	assert(!GameGUIAssetUtils::ResolveSubPanelTransition(asset, "Standalone"));
	return 0;
}
