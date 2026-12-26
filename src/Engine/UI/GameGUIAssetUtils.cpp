#include "Engine/UI/GameGUIAssetUtils.h"

#include <unordered_set>

namespace GameGUIAssetUtils
{
	std::size_t NormalizeParentHierarchy(GameGUIAsset& asset)
	{
		std::size_t repairedLinks = 0;
		for (GameGUIWidgetDef& widget : asset.widgets)
		{
			if (!widget.parentName.empty() && !FindWidget(asset, widget.parentName))
			{
				widget.parentName.clear();
				++repairedLinks;
			}
		}

		for (GameGUIWidgetDef& widget : asset.widgets)
		{
			std::unordered_set<std::string> visited{ widget.name };
			std::string parentName = widget.parentName;
			while (!parentName.empty())
			{
				if (!visited.insert(parentName).second)
				{
					widget.parentName.clear();
					++repairedLinks;
					break;
				}
				const GameGUIWidgetDef* parent = FindWidget(asset, parentName);
				if (!parent)
					break;
				parentName = parent->parentName;
			}
		}
		return repairedLinks;
	}

	void RestoreLegacyPanelButtonGaps(GameGUIAsset& asset)
	{
		for (GameGUIWidgetDef& panel : asset.widgets)
		{
			if (panel.type != "Panel" || panel.panelButtonGap >= 0)
				continue;

			panel.panelButtonGap = GameGUIWidgetDef::DefaultPanelButtonGap;
			if (!panel.uniformButtonSpacing)
				continue;

			// Legacy assets already store the resulting positions. Recover their
			// edge-to-edge gap without moving any widgets during load.
			const GameGUIWidgetDef* firstButton = nullptr;
			for (const GameGUIWidgetDef& button : asset.widgets)
			{
				if (button.type != "Button" || button.parentName != panel.name)
					continue;
				if (!firstButton)
				{
					firstButton = &button;
					continue;
				}

				const bool horizontal = panel.horizontalButtonLayout;
				const int panelExtent = horizontal ? panel.width : panel.height;
				const int firstExtent = horizontal ? firstButton->width : firstButton->height;
				const int nextExtent = horizontal ? button.width : button.height;
				const int firstStart = (horizontal ? firstButton->x : firstButton->y) + (panelExtent - firstExtent) / 2;
				const int nextStart = (horizontal ? button.x : button.y) + (panelExtent - nextExtent) / 2;
				panel.panelButtonGap = std::max(0, nextStart - firstStart - firstExtent);
				break;
			}
		}
	}

	const GameGUIWidgetDef* FindWidget(const GameGUIAsset& asset, const std::string& name)
	{
		for (const GameGUIWidgetDef& widget : asset.widgets)
		{
			if (widget.name == name)
			{
				return &widget;
			}
		}
		return nullptr;
	}

	const GameGUIWidgetDef* FindOwningPanel(const GameGUIAsset& asset, const GameGUIWidgetDef& widget)
	{
		if (widget.type == "Panel")
		{
			return &widget;
		}

		std::string parentName = widget.parentName;
		for (std::size_t depth = 0; !parentName.empty() && depth < asset.widgets.size(); ++depth)
		{
			const GameGUIWidgetDef* parent = FindWidget(asset, parentName);
			if (!parent)
			{
				return nullptr;
			}
			if (parent->type == "Panel")
			{
				return parent;
			}
			parentName = parent->parentName;
		}
		return nullptr;
	}

	GameGUIPanelTransition ResolveSubPanelTransition(const GameGUIAsset& asset, const std::string& buttonName)
	{
		GameGUIPanelTransition result;
		result.button = FindWidget(asset, buttonName);
		if (!result.button || result.button->type != "Button")
		{
			result.error = "button is missing or is not a Button";
			return result;
		}
		if (result.button->action != GameGUIActionType::SubPanel)
		{
			result.error = "button action is not SubPanel";
			return result;
		}

		result.sourcePanel = FindOwningPanel(asset, *result.button);
		if (!result.sourcePanel)
		{
			result.error = "button has no owning Panel";
			return result;
		}

		result.targetPanel = FindWidget(asset, result.button->targetPanel);
		if (!result.targetPanel || result.targetPanel->type != "Panel")
		{
			result.error = "target Panel is missing";
			return result;
		}
		if (result.sourcePanel == result.targetPanel)
		{
			result.error = "source and target Panels match";
			return result;
		}
		return result;
	}
}
