#include "Engine/UI/GameGUIAssetUtils.h"

#include <unordered_set>
#include <unordered_map>
#include <sstream>
#include <iomanip>
#include <cmath>
#include <algorithm>
#include <iterator>

namespace GameGUIAssetUtils
{
	namespace
	{
		std::pair<float, float> AnchorFactors(GameGUIAnchor anchor)
		{
			switch (anchor)
			{
			case GameGUIAnchor::TopCenter: return { 0.5f, 0.0f };
			case GameGUIAnchor::TopRight: return { 1.0f, 0.0f };
			case GameGUIAnchor::CenterLeft: return { 0.0f, 0.5f };
			case GameGUIAnchor::Center: return { 0.5f, 0.5f };
			case GameGUIAnchor::CenterRight: return { 1.0f, 0.5f };
			case GameGUIAnchor::BottomLeft: return { 0.0f, 1.0f };
			case GameGUIAnchor::BottomCenter: return { 0.5f, 1.0f };
			case GameGUIAnchor::BottomRight: return { 1.0f, 1.0f };
			case GameGUIAnchor::TopLeft:
			default: return { 0.0f, 0.0f };
			}
		}
	}

	const char* AnchorToString(GameGUIAnchor anchor)
	{
		switch (anchor)
		{
		case GameGUIAnchor::TopCenter: return "TopCenter";
		case GameGUIAnchor::TopRight: return "TopRight";
		case GameGUIAnchor::CenterLeft: return "CenterLeft";
		case GameGUIAnchor::Center: return "Center";
		case GameGUIAnchor::CenterRight: return "CenterRight";
		case GameGUIAnchor::BottomLeft: return "BottomLeft";
		case GameGUIAnchor::BottomCenter: return "BottomCenter";
		case GameGUIAnchor::BottomRight: return "BottomRight";
		case GameGUIAnchor::TopLeft:
		default: return "TopLeft";
		}
	}

	GameGUIAnchor AnchorFromString(const std::string& value, GameGUIAnchor fallback)
	{
		static constexpr GameGUIAnchor anchors[] = {
			GameGUIAnchor::TopLeft, GameGUIAnchor::TopCenter, GameGUIAnchor::TopRight,
			GameGUIAnchor::CenterLeft, GameGUIAnchor::Center, GameGUIAnchor::CenterRight,
			GameGUIAnchor::BottomLeft, GameGUIAnchor::BottomCenter, GameGUIAnchor::BottomRight
		};
		for (GameGUIAnchor anchor : anchors)
			if (value == AnchorToString(anchor)) return anchor;
		return fallback;
	}

	const char* InputDeviceToString(GameGUIInputDevice device)
	{
		switch (device)
		{
		case GameGUIInputDevice::KeyboardMouse: return "KeyboardMouse";
		case GameGUIInputDevice::PlayStationController: return "PlayStationController";
		case GameGUIInputDevice::Any:
		default: return "Any";
		}
	}

	GameGUIInputDevice InputDeviceFromString(const std::string& value)
	{
		if (value == "KeyboardMouse") return GameGUIInputDevice::KeyboardMouse;
		if (value == "PlayStationController") return GameGUIInputDevice::PlayStationController;
		return GameGUIInputDevice::Any;
	}

	const GameGUIWidgetDef& WidgetRoot(const GameGUIAsset& asset, const GameGUIWidgetDef& widget)
	{
		const GameGUIWidgetDef* root = &widget;
		for (std::size_t depth = 0; !root->parentName.empty() && depth < asset.widgets.size(); ++depth)
		{
			const GameGUIWidgetDef* parent = FindWidget(asset, root->parentName);
			if (!parent)
				break;
			root = parent;
		}
		return *root;
	}

	const std::string& DeviceGroupName(const GameGUIWidgetDef& root)
	{
		return root.inputDeviceVariantSource.empty() ? root.id : root.inputDeviceVariantSource;
	}

	const GameGUIWidgetDef* FindDeviceRoot(const GameGUIAsset& asset, const std::string& group, GameGUIInputDevice device)
	{
		const auto root = std::find_if(asset.widgets.begin(), asset.widgets.end(), [&](const GameGUIWidgetDef& widget)
		{
			return widget.parentName.empty() && widget.inputDevice == device && DeviceGroupName(widget) == group;
		});
		return root == asset.widgets.end() ? nullptr : &*root;
	}

	bool UsesAnyInputDevice(const GameGUIAsset& asset, const GameGUIWidgetDef& root)
	{
		const std::string& group = DeviceGroupName(root);
		const auto* base = root.inputDevice == GameGUIInputDevice::Any
			? &root : FindDeviceRoot(asset, group, GameGUIInputDevice::Any);
		if (!base)
			return false;
		if (base->useAnyInputDevice.has_value())
			return *base->useAnyInputDevice;
		return !FindDeviceRoot(asset, group, GameGUIInputDevice::KeyboardMouse)
			&& !FindDeviceRoot(asset, group, GameGUIInputDevice::PlayStationController);
	}

	void RemoveInactiveDeviceTrees(GameGUIAsset& asset)
	{
		std::unordered_set<std::string> inactiveRoots;
		for (const auto& widget : asset.widgets)
			if (widget.parentName.empty() && UsesAnyInputDevice(asset, widget) != (widget.inputDevice == GameGUIInputDevice::Any))
				inactiveRoots.insert(widget.id);
		if (inactiveRoots.empty())
			return;

		// Collect names before erasing so parent lookups see the complete hierarchy.
		std::unordered_set<std::string> removed;
		for (const auto& widget : asset.widgets)
			if (inactiveRoots.contains(WidgetRoot(asset, widget).id))
				removed.insert(widget.id);
		for (auto& widget : asset.widgets)
		{
			if (!removed.contains(widget.targetPanel) || removed.contains(widget.id))
				continue;
			const auto* target = FindWidget(asset, widget.targetPanel);
			if (!target || !target->parentName.empty())
				continue;
			const auto replacement = std::find_if(asset.widgets.begin(), asset.widgets.end(), [&](const auto& candidate)
			{
				return candidate.type == "Panel" && candidate.parentName.empty() && !removed.contains(candidate.id)
					&& DeviceGroupName(candidate) == DeviceGroupName(*target);
			});
			if (replacement != asset.widgets.end())
				widget.targetPanel = replacement->id;
		}
		std::erase_if(asset.widgets, [&removed](const auto& widget) { return removed.contains(widget.id); });
	}

	std::string CopyMissingDeviceTree(GameGUIAsset& asset, const std::string& sourceRootName, GameGUIInputDevice device)
	{
		const GameGUIWidgetDef* root = FindWidget(asset, sourceRootName);
		if (!root || !root->parentName.empty())
			return {};
		const std::string group = DeviceGroupName(*root);
		if (const auto* existing = FindDeviceRoot(asset, group, device))
			return existing->id;

		const bool copyToAny = device == GameGUIInputDevice::Any;
		const char* suffix = device == GameGUIInputDevice::KeyboardMouse ? "__KeyboardMouse" : "__PlayStation";
		std::unordered_set<std::string> reserved;
		for (const auto& widget : asset.widgets)
			reserved.insert(widget.id);

		std::unordered_map<std::string, std::string> names;
		std::vector<GameGUIWidgetDef> copies;
		for (const auto& widget : asset.widgets)
		{
			if (&WidgetRoot(asset, widget) != root)
				continue;
			const std::string& sourceName = DeviceGroupName(widget);
			const std::string proposedName = copyToAny ? sourceName : sourceName + suffix;
			std::string name = proposedName;
			for (int ordinal = 2; !reserved.insert(name).second; ++ordinal)
				name = proposedName + "_" + std::to_string(ordinal);
			names.emplace(widget.id, name);
			auto& copy = copies.emplace_back(widget);
			copy.id = name;
			copy.name = widget.name;
			copy.inputDevice = &widget == root ? device : GameGUIInputDevice::Any;
			copy.inputDeviceVariantSource = copyToAny ? std::string{} : sourceName;
			copy.useAnyInputDevice.reset();
		}
		for (auto& copy : copies)
		{
			if (const auto parent = names.find(copy.parentName); parent != names.end())
				copy.parentName = parent->second;
			if (const auto target = names.find(copy.targetPanel); target != names.end())
				copy.targetPanel = target->second;
		}
		const std::string result = names.at(sourceRootName);
		if (copyToAny && result != group)
		{
			// A legacy variant can have no base or share its group name with an unrelated widget.
			for (auto& widget : asset.widgets)
				if (widget.parentName.empty() && widget.inputDevice != GameGUIInputDevice::Any && DeviceGroupName(widget) == group)
					widget.inputDeviceVariantSource = result;
		}
		asset.widgets.insert(asset.widgets.end(), std::make_move_iterator(copies.begin()), std::make_move_iterator(copies.end()));
		return result;
	}

	GameGUIAnchor LegacyAnchorForWidget(bool hasParent)
	{
		// Older nested widgets were positioned from their parent's center.
		return hasParent ? GameGUIAnchor::Center : GameGUIAnchor::TopLeft;
	}

	std::pair<int, int> ResolveAnchoredPosition(GameGUIAnchor anchor, int offsetX, int offsetY,
		int widgetWidth, int widgetHeight, int containerWidth, int containerHeight)
	{
		const auto [factorX, factorY] = AnchorFactors(anchor);
		const int originX = static_cast<int>(std::lround((containerWidth - widgetWidth) * factorX));
		const int originY = static_cast<int>(std::lround((containerHeight - widgetHeight) * factorY));
		return { originX + (factorX >= 1.0f ? -offsetX : offsetX),
			originY + (factorY >= 1.0f ? -offsetY : offsetY) };
	}

	std::pair<int, int> OffsetForAnchoredPosition(GameGUIAnchor anchor, int left, int top,
		int widgetWidth, int widgetHeight, int containerWidth, int containerHeight)
	{
		const auto [factorX, factorY] = AnchorFactors(anchor);
		const int originX = static_cast<int>(std::lround((containerWidth - widgetWidth) * factorX));
		const int originY = static_cast<int>(std::lround((containerHeight - widgetHeight) * factorY));
		return { (factorX >= 1.0f ? originX - left : left - originX),
			(factorY >= 1.0f ? originY - top : top - originY) };
	}

	float CalculateLayoutScale(int designWidth, int designHeight, int screenWidth, int screenHeight)
	{
		if (designWidth <= 0 || designHeight <= 0 || screenWidth <= 0 || screenHeight <= 0)
			return 1.0f;
		return std::min(static_cast<float>(screenWidth) / static_cast<float>(designWidth),
			static_cast<float>(screenHeight) / static_cast<float>(designHeight));
	}

	int ScaleLayoutValue(int value, float scale)
	{
		return static_cast<int>(std::lround(static_cast<float>(value) * std::max(0.0f, scale)));
	}

	std::string EncodeCreatorWindowLayouts(const std::vector<GameGUIWindowLayout>& layouts)
	{
		std::ostringstream encoded;
		for (const GameGUIWindowLayout& layout : layouts)
		{
			if (layout.key.empty() || layout.width <= 0 || layout.height <= 0)
				continue;
			encoded << layout.key << ',' << layout.x << ',' << layout.y << ','
				<< layout.width << ',' << layout.height << ';';
		}
		return encoded.str();
	}

	std::vector<GameGUIWindowLayout> DecodeCreatorWindowLayouts(const std::string& encoded)
	{
		std::vector<GameGUIWindowLayout> layouts;
		std::size_t recordStart = 0;
		while (recordStart < encoded.size())
		{
			const std::size_t recordEnd = encoded.find(';', recordStart);
			const std::string record = encoded.substr(recordStart,
				recordEnd == std::string::npos ? std::string::npos : recordEnd - recordStart);
			recordStart = recordEnd == std::string::npos ? encoded.size() : recordEnd + 1;
			std::istringstream fields(record);
			GameGUIWindowLayout layout;
			std::string x, y, width, height;
			if (!std::getline(fields, layout.key, ',') || !std::getline(fields, x, ',')
				|| !std::getline(fields, y, ',') || !std::getline(fields, width, ',')
				|| !std::getline(fields, height, ',') || layout.key.empty())
				continue;
			try
			{
				layout.x = std::stoi(x);
				layout.y = std::stoi(y);
				layout.width = std::stoi(width);
				layout.height = std::stoi(height);
			}
			catch (...)
			{
				continue;
			}
			if (layout.width > 0 && layout.height > 0)
				layouts.push_back(std::move(layout));
		}
		return layouts;
	}

	void SetAnchorPreservingPosition(GameGUIWidgetDef& widget, GameGUIAnchor anchor,
		int containerWidth, int containerHeight)
	{
		const int width = std::max(1, widget.width);
		const int height = std::max(1, widget.height);
		const auto [left, top] = ResolveAnchoredPosition(widget.anchor, widget.x, widget.y,
			width, height, containerWidth, containerHeight);
		const auto [offsetX, offsetY] = OffsetForAnchoredPosition(anchor, left, top,
			width, height, containerWidth, containerHeight);
		widget.anchor = anchor;
		widget.x = offsetX;
		widget.y = offsetY;
	}

	namespace
	{
		std::string HexEncode(const std::string& value)
		{
			std::ostringstream out;
			out << std::hex << std::setfill('0');
			for (unsigned char c : value) out << std::setw(2) << static_cast<int>(c);
			return out.str();
		}
		std::string HexDecode(const std::string& value)
		{
			std::string result;
			for (std::size_t i = 0; i + 1 < value.size(); i += 2)
			{
				unsigned int byte = 0;
				std::istringstream in(value.substr(i, 2));
				if (!(in >> std::hex >> byte)) return {};
				result.push_back(static_cast<char>(byte));
			}
			return result;
		}
	}

	std::vector<GameGUIWidgetDef::WorldAnchorOffset> DecodeWorldAnchorOffsets(const std::string& encoded)
	{
		auto hexValue = [](char value) -> int
		{
			if (value >= '0' && value <= '9') return value - '0';
			if (value >= 'A' && value <= 'F') return value - 'A' + 10;
			if (value >= 'a' && value <= 'f') return value - 'a' + 10;
			return -1;
		};
		std::vector<GameGUIWidgetDef::WorldAnchorOffset> offsets;
		std::size_t recordStart = 0;
		while (recordStart < encoded.size())
		{
			const std::size_t recordEnd = encoded.find(';', recordStart);
			const std::string record = encoded.substr(recordStart,
				recordEnd == std::string::npos ? std::string::npos : recordEnd - recordStart);
			recordStart = recordEnd == std::string::npos ? encoded.size() : recordEnd + 1;
			const std::size_t comma1 = record.find(',');
			const std::size_t comma2 = comma1 == std::string::npos ? comma1 : record.find(',', comma1 + 1);
			const std::size_t comma3 = comma2 == std::string::npos ? comma2 : record.find(',', comma2 + 1);
			if (comma1 == std::string::npos || comma2 == std::string::npos || comma3 == std::string::npos)
				continue;
			const std::string encodedName = record.substr(0, comma1);
			if (encodedName.size() % 2 != 0)
				continue;
			std::string name;
			bool valid = true;
			for (std::size_t index = 0; index < encodedName.size(); index += 2)
			{
				const int high = hexValue(encodedName[index]);
				const int low = hexValue(encodedName[index + 1]);
				if (high < 0 || low < 0) { valid = false; break; }
				name.push_back(static_cast<char>((high << 4) | low));
			}
			if (!valid || name.empty())
				continue;
			try
			{
				offsets.push_back({ name, glm::vec3(
					std::stof(record.substr(comma1 + 1, comma2 - comma1 - 1)),
					std::stof(record.substr(comma2 + 1, comma3 - comma2 - 1)),
					std::stof(record.substr(comma3 + 1))) });
			}
			catch (...) {}
		}
		return offsets;
	}

	std::string EncodeBindings(const std::vector<GameGUIWidgetDef::Binding>& bindings)
	{
		std::ostringstream out;
		out << "v2|";
		bool first = true;
		for (const auto& b : bindings)
		{
			if (!first) out << '|';
			first = false;
			out << HexEncode(b.target) << ':' << HexEncode(b.entity);
			for (const auto& component : b.components)
			{
				out << ":c:" << HexEncode(component.name);
				for (const auto& value : component.values)
					out << ":v:" << HexEncode(value.name) << ':' << HexEncode(value.operation)
						<< ':' << HexEncode(value.expected) << ':' << (value.output ? '1' : '0');
			}
		}
		return out.str();
	}

	std::vector<GameGUIWidgetDef::Binding> DecodeBindings(const std::string& encoded)
	{
		std::vector<GameGUIWidgetDef::Binding> result;
		const bool version2 = encoded.rfind("v2|", 0) == 0;
		if (version2)
		{
			std::istringstream records(encoded.substr(3));
			std::string record;
			while (std::getline(records, record, '|'))
			{
				std::istringstream fields(record);
				std::vector<std::string> tokens;
				std::string token;
				while (std::getline(fields, token, ':')) tokens.push_back(token);
				// An unfinished binding can end with an empty entity or component.
				if (record.ends_with(':')) tokens.emplace_back();
				if (tokens.size() < 2) continue;
				GameGUIWidgetDef::Binding binding;
				binding.target = HexDecode(tokens[0]);
				binding.entity = HexDecode(tokens[1]);
				GameGUIWidgetDef::Binding::Component* component = nullptr;
				for (std::size_t i = 2; i < tokens.size();)
				{
					if (tokens[i] == "c" && i + 1 < tokens.size())
					{
						binding.components.push_back({ HexDecode(tokens[i + 1]), {} });
						component = &binding.components.back(); i += 2;
					}
					else if (tokens[i] == "v" && i + 4 < tokens.size() && component)
					{
						component->values.push_back({ HexDecode(tokens[i + 1]), HexDecode(tokens[i + 2]), HexDecode(tokens[i + 3]), tokens[i + 4] == "1" });
						i += 5;
					}
					else break;
				}
				if (!binding.target.empty()) result.push_back(std::move(binding));
			}
			return result;
		}
		std::istringstream entries(encoded);
		std::string entry;
		while (std::getline(entries, entry, ';'))
		{
			std::istringstream fields(entry);
			std::string field;
			std::vector<std::string> values;
			while (std::getline(fields, field, ',')) values.push_back(HexDecode(field));
			// Legacy value bindings leave the last field (event) empty.
			if (entry.ends_with(',')) values.emplace_back();
			if (values.size() == 5 && !values[0].empty())
			{
				GameGUIWidgetDef::Binding binding;
				binding.target = values[0]; binding.entity = values[1];
				binding.components.push_back({ values[2], {} });
				if (!values[3].empty()) binding.components.back().values.push_back({ values[3], "Equals", {}, true });
				result.push_back(std::move(binding));
			}
		}
		return result;
	}

	void NormalizeBindings(GameGUIAsset& asset)
	{
		for (GameGUIWidgetDef& w : asset.widgets)
		{
			const auto add = [&w](const char* target, const std::string& entity, const std::string& component,
				const std::string& member, const std::string& event = {})
			{
				if (entity.empty() || component.empty() || (member.empty() && event.empty())) return;
				const auto found = std::find_if(w.bindings.begin(), w.bindings.end(), [target](const auto& b) { return b.target == target; });
				if (found == w.bindings.end())
				{
					GameGUIWidgetDef::Binding binding;
					binding.target = target; binding.entity = entity;
					binding.components.push_back({ component, {} });
					if (!member.empty()) binding.components.back().values.push_back({ member, "Equals", {}, target != std::string("Visibility") });
					w.bindings.push_back(std::move(binding));
				}
			};
			if (w.visibilityBindingEnabled) add("Visibility", w.visibilityBindEntity, w.visibilityBindComponent, w.visibilityBindMember);
			if (w.bindingEnabled)
			{
				const bool content = w.type == "Text" || w.type == "TextBox";
				const bool progress = w.type == "ProgressBar";
				add(content ? "Text" : (progress ? "Progress" : "Visibility"), w.bindEntity, w.bindComponent, w.bindMember, w.bindEvent);
			}
			w.visibilityBindingEnabled = false;
			w.visibilityBindEntity.clear(); w.visibilityBindComponent.clear(); w.visibilityBindMember.clear();
			w.bindingEnabled = false;
			w.bindEntity.clear(); w.bindComponent.clear(); w.bindMember.clear(); w.bindEvent.clear();
		}
	}

	void MigrateLegacyVisibilityBindings(GameGUIAsset& asset)
	{
		for (GameGUIWidgetDef& widget : asset.widgets)
		{
			const bool contentBoundWidget = widget.type == "Text" || widget.type == "TextBox"
				|| widget.type == "ProgressBar";
			if (contentBoundWidget || !widget.bindingEnabled || widget.visibilityBindingEnabled)
				continue;

			widget.visibilityBindEntity = widget.bindEntity;
			widget.visibilityBindComponent = widget.bindComponent;
			widget.visibilityBindMember = widget.bindMember;
			widget.visibilityBindingEnabled = !widget.visibilityBindEntity.empty()
				&& !widget.visibilityBindComponent.empty() && !widget.visibilityBindMember.empty();
			widget.bindingEnabled = false;
			widget.bindEntity.clear();
			widget.bindComponent.clear();
			widget.bindMember.clear();
			widget.bindEvent.clear();
		}
	}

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
			std::unordered_set<std::string> visited{ widget.id };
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
				if (button.type != "Button" || button.parentName != panel.id)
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
			if (widget.id == name)
			{
				return &widget;
			}
		}
		return nullptr;
	}

	std::string NewWidgetId(const GameGUIAsset& asset)
	{
		for (std::size_t ordinal = 1;; ++ordinal)
		{
			const auto id = "widget-" + std::to_string(ordinal);
			if (!FindWidget(asset, id))
				return id;
		}
	}

	void EnsureWidgetIds(GameGUIAsset& asset)
	{
		// Legacy files use their unique names as reference keys. Preserve those keys.
		for (auto& widget : asset.widgets)
			if (widget.id.empty())
				widget.id = widget.name;
		std::unordered_set<std::string> used;
		for (auto& widget : asset.widgets)
		{
			if (widget.id.empty() || !used.insert(widget.id).second)
			{
				widget.id = NewWidgetId(asset);
				used.insert(widget.id);
			}
			if (widget.name.empty())
				widget.name = widget.id;
		}
		// Older device copies used their version suffix as a display name.
		// Keep the reference ID, but show the same name as the source widget.
		for (auto& widget : asset.widgets)
		{
			if (widget.inputDeviceVariantSource.empty())
				continue;
			const auto* source = FindWidget(asset, widget.inputDeviceVariantSource);
			if (!source || source == &widget)
				continue;
			for (const char* suffix : { "__KeyboardMouse", "__PlayStation", "_KeyboardMouse", "_PlayStation", "_controller" })
			{
				if (widget.name == source->name + suffix)
				{
					widget.name = source->name;
					break;
				}
			}
		}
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

	GameGUIPanelTransition ResolveSubPanelTransition(const GameGUIAsset& asset, const std::string& buttonName, GameGUIInputDevice device)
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
		if (result.targetPanel && result.targetPanel->parentName.empty() && device != GameGUIInputDevice::Any)
		{
			if (const auto* variant = FindDeviceRoot(asset, DeviceGroupName(*result.targetPanel), device))
				result.targetPanel = variant;
		}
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
