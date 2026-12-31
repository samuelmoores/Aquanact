#include "Engine/UI/GameGUIAssetUtils.h"

#include <cassert>

namespace
{
	GameGUIWidgetDef Panel(const char* name)
	{
		GameGUIWidgetDef panel;
		panel.type = "Panel";
		panel.id = panel.name = name;
		return panel;
	}

	GameGUIWidgetDef SubPanelButton(const char* name, const char* parent, const char* target)
	{
		GameGUIWidgetDef button;
		button.type = "Button";
		button.id = button.name = name;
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
	assert(forward.sourcePanel->id == "Main");
	assert(forward.targetPanel->id == "Options");

	const GameGUIPanelTransition back = GameGUIAssetUtils::ResolveSubPanelTransition(asset, "Back");
	assert(back);
	assert(back.sourcePanel->id == "Options");
	assert(back.targetPanel->id == "Main");

	asset.widgets.push_back(SubPanelButton("Missing", "Main", "Credits"));
	assert(!GameGUIAssetUtils::ResolveSubPanelTransition(asset, "Missing"));

	asset.widgets.push_back(SubPanelButton("Self", "Main", "Main"));
	assert(!GameGUIAssetUtils::ResolveSubPanelTransition(asset, "Self"));

	asset.widgets.push_back(SubPanelButton("Standalone", "", "Options"));
	assert(!GameGUIAssetUtils::ResolveSubPanelTransition(asset, "Standalone"));

	// Switching one root to Any must hide its variants and preserve their edits,
	// even while another root in the asset keeps using device-specific widgets.
	using namespace GameGUIAssetUtils;
	using Device = GameGUIInputDevice;
	GameGUIAsset hud;
	hud.widgets = {Panel("Interact"), SubPanelButton("Prompt", "Interact", "CharacterEditor"), Panel("CharacterEditor")};
	const auto keyboard = CopyMissingDeviceTree(hud, "Interact", Device::KeyboardMouse);
	const auto playStation = CopyMissingDeviceTree(hud, "Interact", Device::PlayStationController);
	assert(keyboard == "Interact__KeyboardMouse" && playStation == "Interact__PlayStation");
	assert(FindWidget(hud, keyboard)->name == "Interact" && FindWidget(hud, playStation)->name == "Interact");
	assert(FindWidget(hud, "Prompt__PlayStation")->name == "Prompt");
	hud.widgets.back().text = "[x]";
	const auto characterVariant = CopyMissingDeviceTree(hud, "CharacterEditor", Device::KeyboardMouse);
	hud.widgets[2].useAnyInputDevice = true;
	assert(CopyMissingDeviceTree(hud, "Interact", Device::PlayStationController) == playStation);
	GameGUIAsset runtimeHud = hud;
	RemoveInactiveDeviceTrees(runtimeHud);
	assert(!FindWidget(runtimeHud, "Interact") && !FindWidget(runtimeHud, "Prompt"));
	assert(FindWidget(runtimeHud, keyboard) && FindWidget(runtimeHud, playStation));
	const auto* controllerPrompt = FindWidget(runtimeHud, "Prompt__PlayStation");
	assert(controllerPrompt && controllerPrompt->parentName == playStation && controllerPrompt->text == "[x]");
	assert(FindWidget(runtimeHud, "CharacterEditor") && !FindWidget(runtimeHud, characterVariant));

	hud.widgets[0].useAnyInputDevice = true;
	runtimeHud = hud;
	RemoveInactiveDeviceTrees(runtimeHud);
	assert(FindWidget(runtimeHud, "Interact") && FindWidget(runtimeHud, "Prompt"));
	assert(!FindWidget(runtimeHud, playStation) && !FindWidget(runtimeHud, "Prompt__PlayStation"));
	assert(FindWidget(hud, "Prompt__PlayStation")->text == "[x]");

	GameGUIAsset duplicateLabels;
	duplicateLabels.widgets = {Panel("Legacy Panel"), Panel("Options"),
		SubPanelButton("Open Options", "Legacy Panel", "Options")};
	for (auto& widget : duplicateLabels.widgets)
		widget.id.clear();
	EnsureWidgetIds(duplicateLabels);
	duplicateLabels.widgets[0].name = "Shared label";
	duplicateLabels.widgets[1].name = "Shared label";
	const auto duplicateTransition = ResolveSubPanelTransition(duplicateLabels, "Open Options");
	assert(duplicateTransition && duplicateTransition.sourcePanel->id == "Legacy Panel"
		&& duplicateTransition.targetPanel->id == "Options");
	assert(duplicateTransition.sourcePanel->name == duplicateTransition.targetPanel->name);

	GameGUIAsset legacyNames;
	legacyNames.widgets = { Panel("Interact"), Panel("Interact__PlayStation"), Panel("Interact_controller") };
	legacyNames.widgets[1].inputDevice = Device::PlayStationController;
	legacyNames.widgets[1].inputDeviceVariantSource = "Interact";
	legacyNames.widgets[2].inputDevice = Device::KeyboardMouse;
	legacyNames.widgets[2].inputDeviceVariantSource = "Interact";
	EnsureWidgetIds(legacyNames);
	assert(legacyNames.widgets[1].id == "Interact__PlayStation" && legacyNames.widgets[1].name == "Interact");
	assert(legacyNames.widgets[2].id == "Interact_controller" && legacyNames.widgets[2].name == "Interact");
	return 0;
}
