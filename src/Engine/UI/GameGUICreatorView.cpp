#include "Engine/UI/GameGUICreatorView.h"
#include "Engine/UI/GameGUICreator.h"

#include "Engine/Core/Camera.h"
#include "Engine/Core/CameraPathData.h"
#include "Engine/Core/EngineCamera.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/FrontEndManager.h"
#include "Engine/Core/RenderManager.h"
#include "Engine/Core/Root.h"
#include "Engine/Core/Scene.h"
#include "Engine/Core/SceneManager.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/Input.h"
#include "Engine/Core/GameplayManager.h"
#include "Engine/Core/InteractionCapabilities.h"
#include "Engine/Core/ProjectManager.h"
#include "Engine/Core/TriggerSphere.h"
#include "Engine/UI/GameGUIAssetUtils.h"
#include "Engine/UI/GameGUICreatorHelpers.h"

#include <imgui.h>
#include <algorithm>
#include <cstdio>
#include <functional>

namespace
{
	struct EditorCameraPoseChoice
	{
		std::string key;
		std::string label;
		glm::vec3 position{0.0f};
		glm::vec3 facing{0.0f, 0.0f, 1.0f};
		glm::vec3 up{0.0f, 1.0f, 0.0f};
	};
}

void GameGUICreatorView::DrawWidgetList(GameGUICreator& creator)
{
	if (!creator.m_showWidgetListWindow)
		return;
	creator.ApplyCreatorWindowLayout("WidgetList");
	const bool windowContentsVisible = ImGui::Begin("Widgets###GameGUIWidgetList", &creator.m_showWidgetListWindow);
	creator.CaptureCreatorWindowLayout("WidgetList");
	if (!windowContentsVisible)
	{
		ImGui::End();
		return;
	}

	static constexpr std::pair<const char*, const char*> gameGUIs[] = {
		{"Main Menu", "MainMenu"},
		{"HUD", "HUD"},
		{"Pause Menu", "PauseMenu"},
		{"Player UI", "PlayerUI"}
	};
	const std::string selectedGUIName = creator.SelectedGUIAssetName();
	const char* selectedGUILabel = selectedGUIName.c_str();
	for (const auto& [label, assetName] : gameGUIs)
		if (selectedGUIName == assetName)
			selectedGUILabel = label;
	bool changedGUI = false;
	if (ImGui::BeginCombo("##GameGUISelector", selectedGUILabel))
	{
		for (const auto& [label, assetName] : gameGUIs)
		{
			const bool selected = selectedGUIName == assetName;
			if (ImGui::Selectable(label, selected) && !selected)
				changedGUI = creator.SelectGUIAsset(assetName);
			if (selected)
				ImGui::SetItemDefaultFocus();
		}
		ImGui::EndCombo();
	}
	if (changedGUI)
	{
		creator.PreviewSelectedGUI();
		ImGui::End();
		return;
	}

	GameGUIAsset& asset = creator.CurrentGameGUI();
	SceneManager& scenes = Root::Current().Scenes();
	const bool testsMainMenu = asset.name == "MainMenu";
	std::string testLevel = asset.testLevel;
	if (!testsMainMenu)
	{
		std::vector<std::string> testLevels = scenes.SceneNames(SceneManager::SceneKind::Level);
		std::erase_if(testLevels, [&scenes](const std::string& name) { return scenes.IsMainMenuScene(name); });
		if (testLevel.empty())
		{
			if (const Scene* activeLevel = scenes.ActiveLevel(); activeLevel && !scenes.IsMainMenuScene(activeLevel->Name()) &&
				scenes.SceneKindFor(activeLevel->Name()) == SceneManager::SceneKind::Level)
				testLevel = activeLevel->Name();
		}

		const char* testLevelLabel = testLevel.empty() ? "<Select level>" : testLevel.c_str();
		if (ImGui::BeginCombo("##TestLevelSelector", testLevelLabel))
		{
			for (const std::string& levelName : testLevels)
			{
				const bool selected = testLevel == levelName;
				if (ImGui::Selectable(levelName.c_str(), selected))
				{
					testLevel = levelName;
					asset.testLevel = levelName;
				}
				if (selected)
					ImGui::SetItemDefaultFocus();
			}
			ImGui::EndCombo();
		}
	}

	const bool testLevelAvailable = testsMainMenu ||
		(!testLevel.empty() && scenes.FindLevel(testLevel) &&
			scenes.SceneKindFor(testLevel) == SceneManager::SceneKind::Level);
	ImGui::BeginDisabled(!testLevelAvailable || Root::Current().State().IsGameMode());
	if (ImGui::Button("Play"))
	{
		GameGUICreator& currentCreator = creator;
		currentCreator.SaveSelectedRoleGUI();
		ProjectManager& projects = Root::Current().Projects();
		if (!projects.CurrentProjectPath().empty() &&
			projects.SaveProject(projects.CurrentProjectPath(), scenes))
		{
			if (!testsMainMenu && !scenes.SetActiveLevel(testLevel))
			{
				Root::Current().Debugger().LogMessage("GameGUI test aborted: selected test level could not be opened.");
			}
			else
			{
				FrontEndManager& frontEnd = Root::Current().FrontEnd();
				frontEnd.RuntimeGUI().ReloadAssetsFromDisk();
				frontEnd.RestoreRuntimeLayout();
				Root::Current().State().SetMode(EngineMode::Game);
				Root::Current().EditorLaunchedGameSession() = true;
				Root::Current().Render().SetGameMode();
				Root::Current().Gameplay().startUp(scenes, frontEnd, Root::Current().Debugger(), Root::Current().State());
				if (testsMainMenu)
				{
					Root::Current().Gameplay().BootMainMenu(frontEnd, Root::Current().Debugger());
				}
				else
				{
					Root::Current().Gameplay().StartGameSession(frontEnd, Root::Current().Debugger(), Root::Current().State());
					if (asset.name == "PauseMenu")
						Root::Current().Gameplay().TogglePaused(frontEnd, Root::Current().Debugger());
					else if (asset.name == "PlayerUI")
					{
						frontEnd.RuntimeGUI().SetUIMode(GameGUIManager::UIMode::PlayerUI);
						frontEnd.RuntimeGUI().RefreshUIMode();
					}
				}
				const Scene* startScene = scenes.ActiveLevel();
				Root::Current().SetEditorSessionStartLocation(
					startScene ? startScene->Name() : std::string{}, scenes.StartupLevelName());
			}
		}
		else
		{
			Root::Current().Debugger().LogMessage("GameGUI test aborted because the project could not be saved.");
		}
	}
	ImGui::EndDisabled();

	ImGui::Separator();

	creator.RefreshActiveEditingPanel();
	const bool hasPreviewWidgets = std::any_of(asset.widgets.begin(), asset.widgets.end(), [&creator, &asset](const GameGUIWidgetDef& widget)
	{
		return creator.IsWidgetInPreview(asset, widget);
	});
	if (hasPreviewWidgets)
	{
		std::string draggedWidget;
		std::string dropTarget;
		bool insertAfter = false;
		const auto hasChildren = [&asset, &creator](const GameGUIWidgetDef& widget)
		{
			return std::any_of(asset.widgets.begin(), asset.widgets.end(), [&widget, &creator, &asset](const GameGUIWidgetDef& child)
			{
				return child.parentName == widget.id &&
					creator.IsWidgetInPreview(asset, child);
			});
		};

		std::function<void(const std::string&)> drawChildren;
		drawChildren = [&](const std::string& parentName)
		{
			for (std::size_t i = 0; i < asset.widgets.size(); ++i)
			{
				GameGUIWidgetDef& widget = asset.widgets[i];
				if (widget.parentName != parentName ||
					!creator.IsWidgetInPreview(asset, widget))
				{
					continue;
				}

				const bool selected = creator.m_selectedWidgetIndex == static_cast<int>(i);
				const bool widgetHasChildren = hasChildren(widget);
				ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
				if (selected)
				{
					flags |= ImGuiTreeNodeFlags_Selected;
				}
				if (!widgetHasChildren)
				{
					flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
				}

				std::string label = widget.name;
				if (widget.type == "Button" && widget.action == GameGUIActionType::SubPanel)
					{
					const auto* panel = GameGUIAssetUtils::FindWidget(asset, widget.targetPanel);
					label += " -> " + (panel ? panel->name : "<missing panel>");
				}
				ImGui::PushID(widget.id.c_str());
				const bool open = ImGui::TreeNodeEx("WidgetRow", flags, "%s", label.c_str());
				const ImVec2 rowMin = ImGui::GetItemRectMin();
				const ImVec2 rowMax = ImGui::GetItemRectMax();
				if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
				{
					creator.m_selectedWidgetIndex = static_cast<int>(i);
					const std::string panelName = creator.OwningPanelName(asset, widget);
					if (!panelName.empty() && panelName != creator.m_activeEditingPanel)
					{
						creator.m_activeEditingPanel = panelName;
						creator.SyncRuntimePreview();
					}
				}

				if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers))
				{
					ImGui::SetDragDropPayload("AQUANACT_GUI_WIDGET", widget.id.c_str(), widget.id.size() + 1);
					ImGui::TextUnformatted(widget.name.c_str());
					ImGui::EndDragDropSource();
				}
				if (const ImGuiPayload* payload = ImGui::GetDragDropPayload();
					payload && payload->IsDataType("AQUANACT_GUI_WIDGET"))
				{
					const auto* source = GameGUIAssetUtils::FindWidget(asset, static_cast<const char*>(payload->Data));
					if (source && source != &widget && source->parentName == widget.parentName && ImGui::BeginDragDropTarget())
					{
						const auto flags = ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect;
						if (const ImGuiPayload* drop = ImGui::AcceptDragDropPayload("AQUANACT_GUI_WIDGET", flags))
						{
							const bool after = ImGui::GetMousePos().y >= (rowMin.y + rowMax.y) * 0.5f;
							const float y = after ? rowMax.y : rowMin.y;
							ImGui::GetWindowDrawList()->AddLine(ImVec2(rowMin.x, y), ImVec2(rowMax.x, y),
								ImGui::GetColorU32(ImGuiCol_DragDropTarget), 2.0f);
							if (drop->IsDelivery())
							{
								draggedWidget = source->id;
								dropTarget = widget.id;
								insertAfter = after;
							}
						}
						ImGui::EndDragDropTarget();
					}
				}

				if (widgetHasChildren && open)
				{
					drawChildren(widget.id);
					ImGui::TreePop();
				}
				ImGui::PopID();
			}
		};

		drawChildren("");
		if (!draggedWidget.empty())
			creator.ReorderWidget(draggedWidget, dropTarget, insertAfter);
	}
	else
	{
		ImGui::TextUnformatted("No widgets in this preview variant.");
	}
	ImGui::End();
}

void GameGUICreatorView::DrawWidgetDetails(GameGUICreator& creator)
{
	if (!creator.m_showWidgetDetailsWindow)
		return;
	std::string windowTitle = "Widget";
	GameGUIAsset& asset = creator.CurrentGameGUI();
	if (creator.m_selectedWidgetIndex >= 0
		&& creator.m_selectedWidgetIndex < static_cast<int>(asset.widgets.size()))
		windowTitle = asset.widgets[static_cast<std::size_t>(creator.m_selectedWidgetIndex)].type + " Widget";
	windowTitle += "###GameGUIWidgetDetails_" + asset.name;
	creator.ApplyCreatorWindowLayout("WidgetDetails");
	const bool windowContentsVisible = ImGui::Begin(windowTitle.c_str(), &creator.m_showWidgetDetailsWindow);
	creator.CaptureCreatorWindowLayout("WidgetDetails");
	if (!windowContentsVisible)
	{
		ImGui::End();
		return;
	}
	if (asset.widgets.empty())
	{
		ImGui::TextUnformatted("No widget selected.");
		ImGui::End();
		return;
	}

	if (creator.m_selectedWidgetIndex < 0 || creator.m_selectedWidgetIndex >= static_cast<int>(asset.widgets.size()))
	{
		ImGui::TextUnformatted("No widget selected.");
		ImGui::End();
		return;
	}

	GameGUIWidgetDef& widget = asset.widgets[static_cast<std::size_t>(creator.m_selectedWidgetIndex)];
	char nameBuffer[256] = {};
	std::snprintf(nameBuffer, sizeof(nameBuffer), "%s", widget.name.c_str());
	if (ImGui::InputText("Name", nameBuffer, sizeof(nameBuffer)) && nameBuffer[0] != '\0')
	{
		widget.name = nameBuffer;
		asset.savedOnDisk = false;
	}
	if (widget.parentName.empty())
	{
		bool anyDevice = GameGUIAssetUtils::UsesAnyInputDevice(asset, widget);
		if (ImGui::Checkbox("Any device", &anyDevice))
		{
			creator.ShowWidgetDeviceVersion(widget.id,
				anyDevice ? GameGUIInputDevice::Any : GameGUIInputDevice::KeyboardMouse, true);
			ImGui::End();
			return;
		}
		if (!anyDevice)
		{
			ImGui::Indent();
			const bool keyboard = ImGui::RadioButton("Keyboard / Mouse", widget.inputDevice == GameGUIInputDevice::KeyboardMouse);
			const bool playStation = ImGui::RadioButton("PlayStation", widget.inputDevice == GameGUIInputDevice::PlayStationController);
			ImGui::Unindent();
			if (keyboard || playStation)
			{
				if ((keyboard && widget.inputDevice != GameGUIInputDevice::KeyboardMouse)
					|| (playStation && widget.inputDevice != GameGUIInputDevice::PlayStationController))
					creator.ShowWidgetDeviceVersion(widget.id, keyboard
						? GameGUIInputDevice::KeyboardMouse : GameGUIInputDevice::PlayStationController, false);
				ImGui::End();
				return;
			}
		}
	}

	if (widget.type == "Button")
	{
		creator.DrawButtonWidgetDetails(asset, widget);
	}
	else if (widget.type == "Panel")
	{
		creator.DrawPanelWidgetDetails(asset, widget);
	}
	else if (widget.type == "ImageBox" || widget.type == "Image" || widget.type == "Icon")
	{
		creator.DrawImageWidgetDetails(asset, widget);
	}
	else if (widget.type == "ProgressBar")
	{
		DrawProgressBarWidgetDetails(creator, asset, widget);
	}
	else if (widget.type == "TextBox" || widget.type == "Text")
	{
		creator.DrawTextWidgetDetails(asset, widget);
	}

	if (widget.type != "Panel" && widget.type != "Button"
		&& widget.type != "Image" && widget.type != "ImageBox")
	{
	static constexpr const char* anchorNames[] = {
		"Top Left", "Top Center", "Top Right",
		"Center Left", "Center", "Center Right",
		"Bottom Left", "Bottom Center", "Bottom Right"
	};
	int anchorIndex = static_cast<int>(widget.anchor);
	if (ImGui::Combo("Anchor", &anchorIndex, anchorNames, IM_ARRAYSIZE(anchorNames)))
	{
		int containerWidth = 0;
		int containerHeight = 0;
		if (widget.parentName.empty())
		{
			containerWidth = asset.designWidth;
			containerHeight = asset.designHeight;
		}
		else
		{
			const auto parent = std::find_if(asset.widgets.begin(), asset.widgets.end(), [&widget](const GameGUIWidgetDef& candidate)
			{
				return candidate.id == widget.parentName;
			});
			if (parent != asset.widgets.end())
			{
				containerWidth = parent->width;
				containerHeight = parent->height;
			}
		}
		GameGUIAssetUtils::SetAnchorPreservingPosition(widget,
			static_cast<GameGUIAnchor>(anchorIndex), containerWidth, containerHeight);
		creator.SyncRuntimePreview();
	}
	}

	if (ImGui::CollapsingHeader("Bindings"))
	{
		ImGui::Indent();
		Scene* scene = Root::Current().Scenes().ActiveLevel();
		if (ImGui::Button("Add Binding"))
			widget.bindings.emplace_back();
		for (std::size_t bi = 0; bi < widget.bindings.size(); ++bi)
		{
			auto& binding = widget.bindings[bi];
			ImGui::PushID(static_cast<int>(bi));
			const char* targets[] = { "Visibility", "Text", "Image", "Progress" };
			int target = 0;
			for (int i = 0; i < 4; ++i) if (binding.target == targets[i]) target = i;
			if (ImGui::Combo("Binding target", &target, targets, 4))
				binding.target = targets[target];
			const bool visibility = binding.target == "Visibility";
			std::vector<std::string> entities{ "Any entity" };
			if (scene) for (const auto& entity : scene->Objects()) if (entity) entities.push_back(entity->Name());
			std::vector<const char*> entityLabels;
			for (const std::string& name : entities) entityLabels.push_back(name.c_str());
			int entityIndex = 0;
			for (std::size_t i = 1; i < entities.size(); ++i) if (binding.entity == entities[i]) entityIndex = static_cast<int>(i);
			if (ImGui::Combo("Entity", &entityIndex, entityLabels.data(), static_cast<int>(entityLabels.size())))
				binding.entity = entityIndex == 0 ? std::string{} : entities[static_cast<std::size_t>(entityIndex)];
			ImGui::Indent();
			std::vector<std::string> availableComponents;
			if (scene) for (const auto& entity : scene->Objects()) if (entity && (binding.entity.empty() || entity->Name() == binding.entity))
				for (const Component* component : entity->Components()) if (component && std::find(availableComponents.begin(), availableComponents.end(), component->Name()) == availableComponents.end()) availableComponents.emplace_back(component->Name());
			for (std::size_t ci = 0; ci < binding.components.size(); ++ci)
			{
				auto& requirement = binding.components[ci];
				ImGui::PushID(static_cast<int>(ci));
				if (ImGui::BeginCombo("Component", requirement.name.empty() ? "Select component" : requirement.name.c_str()))
				{
					for (const std::string& name : availableComponents)
						if (ImGui::Selectable(name.c_str(), requirement.name == name))
							requirement.name = name;
					ImGui::EndCombo();
				}
				ImGui::Indent();
				const bool triggerValueChoices = visibility && requirement.name == "TriggerSphere";
				std::vector<std::string> availableValues;
				if (triggerValueChoices)
					availableValues = { "Modes", "Triggered" };
				else if (scene)
				{
					for (const auto& entity : scene->Objects())
					{
						if (!entity || (!binding.entity.empty() && entity->Name() != binding.entity)) continue;
						const Component* component = entity->GetComponentByName(requirement.name);
						if (!component) continue;
						for (const BindableMember& member : component->GetBindableMembers())
							if ((!visibility || member.typeName == "bool") && std::find(availableValues.begin(), availableValues.end(), member.name) == availableValues.end()) availableValues.push_back(member.name);
					}
				}
				if (!visibility && requirement.name == "TriggerSphere") availableValues.push_back("Modes");
				for (std::size_t vi = 0; vi < requirement.values.size(); ++vi)
				{
					auto& value = requirement.values[vi];
					ImGui::PushID(static_cast<int>(vi));
					const bool triggerVisibility = visibility && requirement.name == "TriggerSphere";
					std::vector<std::string> memberNames;
					if (triggerVisibility)
						memberNames = { "Modes", "Triggered" };
					else if (scene)
					{
						for (const auto& entity : scene->Objects())
						{
							if (!entity || (!binding.entity.empty() && entity->Name() != binding.entity))
								continue;
							const Component* component = entity->GetComponentByName(requirement.name);
							if (!component)
								continue;
							for (const BindableMember& member : component->GetBindableMembers())
							{
								if (visibility && member.typeName != "bool")
									continue;
								if (std::find(memberNames.begin(), memberNames.end(), member.name) == memberNames.end())
									memberNames.push_back(member.name);
							}
						}
					}
					if (!visibility && requirement.name == "TriggerSphere") memberNames.push_back("Modes");
					std::string valueLabel = value.name.empty() ? "Select value" : value.name;
					if (triggerVisibility && value.name == "Modes")
						valueLabel = "Mode";
					if (ImGui::BeginCombo("Value", valueLabel.c_str()))
					{
						for (const std::string& name : memberNames)
						{
							const char* label = triggerVisibility && name == "Modes" ? "Mode" : name.c_str();
							if (ImGui::Selectable(label, value.name == name) && value.name != name)
							{
								value.name = name;
								if (visibility)
								{
									value.operation.clear();
									value.expected.clear();
									value.output = false;
								}
							}
						}
						ImGui::EndCombo();
					}
					if (visibility)
					{
						if (triggerVisibility && value.name == "Modes"
							&& ImGui::BeginCombo("Mode", value.expected.empty() ? "Select mode" : value.expected.c_str()))
						{
							std::vector<std::string> modes{ "Interact", "Attach" };
							if (scene)
							{
								for (const auto& entity : scene->Objects())
								{
									if (!entity || (!binding.entity.empty() && entity->Name() != binding.entity))
										continue;
									if (const auto* trigger = entity->GetComponent<TriggerSphere>())
									{
										for (const std::string& mode : trigger->Modes())
										{
											if (std::find(modes.begin(), modes.end(), mode) == modes.end())
												modes.push_back(mode);
										}
									}
								}
							}
							for (const std::string& mode : modes)
							{
								if (ImGui::Selectable(mode.c_str(), value.expected == mode) && value.expected != mode)
									value.expected = mode;
							}
							ImGui::EndCombo();
						}
						ImGui::PopID();
						continue;
					}
					if (value.name == "Modes")
					{
						const char* ops[] = { "Contains", "NotContains" }; int op = value.operation == "NotContains" ? 1 : 0;
						if (ImGui::Combo("Check", &op, ops, 2))
							value.operation = ops[op];
						char text[128]{}; std::snprintf(text, sizeof(text), "%s", value.expected.c_str());
						if (ImGui::InputText("Mode", text, sizeof(text)))
							value.expected = text;
					}
					else
					{
						const char* ops[] = { "Equals", "NotEquals", "GreaterThan", "LessThan" }; int op = 0;
						for (int oi = 0; oi < 4; ++oi) if (value.operation == ops[oi]) op = oi;
						if (ImGui::Combo("Check", &op, ops, 4))
							value.operation = ops[op];
						char text[128]{}; std::snprintf(text, sizeof(text), "%s", value.expected.c_str());
						if (ImGui::InputText("Expected", text, sizeof(text)))
							value.expected = text;
					}
					ImGui::Checkbox("Use as output", &value.output);
					ImGui::PopID();
				}
				if (ImGui::BeginCombo("Value", "Select value"))
				{
					for (const std::string& name : availableValues)
					{
						const bool alreadySelected = std::any_of(requirement.values.begin(), requirement.values.end(), [&name](const auto& item) { return item.name == name; });
						if (!alreadySelected && ImGui::Selectable(name.c_str()))
						{
							GameGUIWidgetDef::Binding::Value selected;
							selected.name = name;
							if (visibility && name != "Modes") selected.output = false;
							if (name == "Modes") selected.operation = "Contains";
							requirement.values.push_back(std::move(selected));
						}
					}
					ImGui::EndCombo();
				}
				ImGui::Unindent();
				ImGui::PopID();
			}
			if (ImGui::BeginCombo("Component", "Select component"))
			{
				for (const std::string& name : availableComponents)
				{
					const bool alreadySelected = std::any_of(binding.components.begin(), binding.components.end(), [&name](const auto& item) { return item.name == name; });
					if (!alreadySelected && ImGui::Selectable(name.c_str()))
					{
						GameGUIWidgetDef::Binding::Component selected;
						selected.name = name;
						binding.components.push_back(std::move(selected));
					}
				}
				ImGui::EndCombo();
			}
			ImGui::Unindent();
			ImGui::PopID();
		}
		ImGui::Unindent();
	}

	if (widget.type != "Image" && widget.type != "ImageBox" && widget.type != "Icon"
		&& widget.type != "Panel" && widget.type != "Button")
	{
		ImGui::Separator();
		if (ImGui::Checkbox("Visible in editor", &widget.editorVisible))
			creator.SyncRuntimePreview();
		ImGui::Separator();
	}
	if (widget.type == "Image" || widget.type == "ImageBox" || widget.type == "Icon")
	{
		if (ImGui::Checkbox("Visible in editor", &widget.editorVisible))
			creator.SyncRuntimePreview();
	}
	bool widgetMoved = false;
	ImGui::SetNextItemWidth(180.0f);
	if (ImGui::BeginCombo("Move to", "Select GameGUI"))
	{
		for (std::size_t i = 0; i < creator.m_assets.size(); ++i)
		{
			if (i == creator.GUIIndex(creator.m_selectedGUI))
				continue;
			if (ImGui::Selectable(creator.GUIName(static_cast<GameGUICreator::GUIRole>(i))))
			{
				widgetMoved = creator.MoveSelectedWidgetTo(creator.m_assets[i].name);
				break;
			}
		}
		ImGui::EndCombo();
	}
	if (widgetMoved)
	{
		ImGui::End();
		return;
	}
	if (ImGui::Button("Delete Widget"))
	{
		creator.DeleteSelectedWidget();
	}

	ImGui::End();
}

void GameGUICreatorView::Draw(GameGUICreator& creator, const Camera&)
{
	if (!creator.m_initialized)
	{
		return;
	}
	ImGuiIO& creatorIO = ImGui::GetIO();
	const bool commandOrControl = creatorIO.KeyCtrl || creatorIO.KeySuper;
	if (commandOrControl && !creatorIO.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_S, false))
		creator.SaveSelectedRoleGUI();
	if (commandOrControl && !creatorIO.WantTextInput && ImGui::IsKeyPressed(ImGuiKey_Z, false))
	{
		if (creator.UndoLastAction())
			Root::Current().Debugger().LogMessage("Undid the last GameGUI edit.");
	}
	bool saveCurrentGUIRequested = false;

	if (ImGui::BeginMainMenuBar())
	{
		if (ImGui::BeginMenu("UI"))
		{
			if (ImGui::BeginMenu("GameGUIs"))
			{
				for (std::size_t i = 0; i < creator.m_assets.size(); ++i)
				{
					const bool selected = creator.GUIIndex(creator.m_selectedGUI) == i;
					if (ImGui::MenuItem(creator.GUIName(static_cast<GameGUICreator::GUIRole>(i)), nullptr, selected))
					{
						creator.SelectGUIAsset(creator.m_assets[i].name);
						creator.SyncRuntimePreview();
					}
				}
				ImGui::EndMenu();
			}
			if (ImGui::BeginMenu("Design Resolution"))
			{
				GameGUIAsset& asset = creator.CurrentGameGUI();
				int designSize[2] = { asset.designWidth, asset.designHeight };
				if (ImGui::InputInt2("Reference size", designSize))
				{
					asset.designWidth = std::clamp(designSize[0], 1, 16384);
					asset.designHeight = std::clamp(designSize[1], 1, 16384);
					creator.SyncRuntimePreview();
				}
				ImGui::EndMenu();
			}
			if (ImGui::BeginMenu("Navigation Mode"))
			{
				const bool pointerSelected = creator.m_menuNavigationMode == GameGUICreator::MenuNavigationMode::Pointer;
				const bool textSelected = creator.m_menuNavigationMode == GameGUICreator::MenuNavigationMode::TextHighlight;
				const bool boxedSelected = creator.m_menuNavigationMode == GameGUICreator::MenuNavigationMode::Boxed;
				const bool buttonSelected = creator.m_menuNavigationMode == GameGUICreator::MenuNavigationMode::Button;
				if (ImGui::MenuItem("Default", nullptr, buttonSelected))
					creator.SetMenuNavigationMode(GameGUICreator::MenuNavigationMode::Button);
				if (ImGui::MenuItem("Pointer", nullptr, pointerSelected))
				{
					creator.SetMenuNavigationMode(GameGUICreator::MenuNavigationMode::Pointer);
				}
				if (ImGui::MenuItem("Text Highlight", nullptr, textSelected))
				{
					creator.SetMenuNavigationMode(GameGUICreator::MenuNavigationMode::TextHighlight);
				}
				if (ImGui::MenuItem("Boxed", nullptr, boxedSelected))
				{
					creator.SetMenuNavigationMode(GameGUICreator::MenuNavigationMode::Boxed);
				}
				ImGui::EndMenu();
			}
			if (ImGui::MenuItem("Leave Creator"))
			{
				Root::Current().FrontEnd().ReturnToEngineGUIEditor();
				Root::Current().Debugger().LogMessage("Leave Creator requested");
			}
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("File"))
		{
			if (ImGui::MenuItem("Save Current GUI", "Cmd/Ctrl+S"))
			{
				saveCurrentGUIRequested = true;
				Root::Current().Debugger().LogMessage("Save Current GUI requested");
			}
			if (ImGui::MenuItem("Undo", "Cmd/Ctrl+Z"))
			{
				creator.UndoLastAction();
			}
			if (ImGui::MenuItem("Load Current GUI"))
			{
				creator.LoadSelectedRoleGUI();
				creator.SyncRuntimePreview();
				Root::Current().Debugger().LogMessage("Load Current GUI requested");
			}
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("View"))
		{
			const std::string widgetWindowMenuLabel = creator.CurrentGameGUI().name + "##GameGUIWidgetListMenu";
			ImGui::MenuItem(widgetWindowMenuLabel.c_str(), nullptr, &creator.m_showWidgetListWindow);
			ImGui::MenuItem("Widget Details", nullptr, &creator.m_showWidgetDetailsWindow);
			ImGui::MenuItem("Navigation Mode", nullptr, &creator.m_showNavigationModeWindow);
			if (ImGui::MenuItem("Camera View", nullptr, creator.m_showCameraViewWindow))
			{
				creator.m_showCameraViewWindow = !creator.m_showCameraViewWindow;
				if (creator.m_showCameraViewWindow)
				{
					creator.m_selectedCameraPoseKey = "path-point:0";
					creator.m_sceneCameraPathMode = false;
					creator.m_cameraPreviewLookAtPlayer = true;
					creator.m_cameraPreviewOrientationKey.clear();
				}
			}
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("Diagnostics"))
		{
			GameGUIManager& runtimeGUI = Root::Current().FrontEnd().RuntimeGUI();
			bool showDiagnostics = runtimeGUI.ShowCreatorDiagnosticsWindow();
			if (ImGui::MenuItem("GameGUI Platform Window", nullptr, showDiagnostics))
			{
				runtimeGUI.SetShowCreatorDiagnosticsWindow(!showDiagnostics);
			}
			ImGui::EndMenu();
		}
			if (ImGui::BeginMenu("Create"))
			{
				if (ImGui::MenuItem("Create Button"))
				{
					creator.OpenCreateWidgetPopup(GameGUICreator::NewWidgetType::Button);
				}
				if (ImGui::MenuItem("Create Image"))
				{
					creator.OpenCreateWidgetPopup(GameGUICreator::NewWidgetType::Image);
					std::snprintf(creator.m_newWidgetTexture, sizeof(creator.m_newWidgetTexture), "textures/example.png");
				}
				if (ImGui::MenuItem("Create Progress Bar"))
				{
					creator.OpenCreateWidgetPopup(GameGUICreator::NewWidgetType::ProgressBar);
					std::snprintf(creator.m_newWidgetTexture, sizeof(creator.m_newWidgetTexture), "textures/progress_fill.png");
				}
				if (ImGui::MenuItem("Create Panel"))
				{
					creator.OpenCreateWidgetPopup(GameGUICreator::NewWidgetType::Panel);
				}
				if (ImGui::MenuItem("Create Text"))
				{
					creator.OpenCreateWidgetPopup(GameGUICreator::NewWidgetType::Text);
				}
				ImGui::EndMenu();
			}
		ImGui::EndMainMenuBar();
	}

	if (creator.m_showNavigationModeWindow)
	{
		const std::string navigationWindowTitle = "Navigation Mode###GameGUINavigationMode_" + creator.CurrentGameGUI().name;
		creator.ApplyCreatorWindowLayout("NavigationMode");
		const bool navigationWindowContentsVisible = ImGui::Begin(navigationWindowTitle.c_str(), &creator.m_showNavigationModeWindow);
		creator.CaptureCreatorWindowLayout("NavigationMode");
		if (navigationWindowContentsVisible)
		{
			ImGui::TextUnformatted("Choose how the active menu button is shown.");
			ImGui::Separator();

		int mode = static_cast<int>(creator.m_menuNavigationMode);
		if (ImGui::RadioButton("Default", mode == static_cast<int>(GameGUICreator::MenuNavigationMode::Button)))
			mode = static_cast<int>(GameGUICreator::MenuNavigationMode::Button);
		ImGui::SameLine();
		if (ImGui::RadioButton("Pointer", mode == static_cast<int>(GameGUICreator::MenuNavigationMode::Pointer)))
		{
			mode = static_cast<int>(GameGUICreator::MenuNavigationMode::Pointer);
		}
		ImGui::SameLine();
		if (ImGui::RadioButton("Text Highlight", mode == static_cast<int>(GameGUICreator::MenuNavigationMode::TextHighlight)))
		{
			mode = static_cast<int>(GameGUICreator::MenuNavigationMode::TextHighlight);
		}
		ImGui::SameLine();
		if (ImGui::RadioButton("Boxed", mode == static_cast<int>(GameGUICreator::MenuNavigationMode::Boxed)))
		{
			mode = static_cast<int>(GameGUICreator::MenuNavigationMode::Boxed);
		}

		const GameGUICreator::MenuNavigationMode selectedMode = static_cast<GameGUICreator::MenuNavigationMode>(mode);
		if (selectedMode != creator.m_menuNavigationMode)
		{
			creator.SetMenuNavigationMode(selectedMode);
		}
		if (creator.m_menuNavigationMode == GameGUICreator::MenuNavigationMode::Boxed)
		{
			GameGUIAsset& asset = creator.CurrentGameGUI();
			if (ImGui::Checkbox("Preview navigation indicator", &creator.m_previewNavigationIndicator))
			{
				if (creator.m_previewNavigationIndicator) Root::Current().FrontEnd().RuntimeGUI().FocusFirstControllerButton();
				else Root::Current().FrontEnd().RuntimeGUI().ClearControllerFocus();
			}
			ImGui::PushItemWidth(120.0f);
			const bool paddingChanged = ImGui::SliderInt("Box padding", &creator.m_boxPadding, 0, 40);
			const bool offsetXChanged = ImGui::SliderInt("Box offset X", &creator.m_boxOffsetX, -40, 40);
			const bool offsetYChanged = ImGui::SliderInt("Box offset Y", &creator.m_boxOffsetY, -40, 40);
			ImGui::PopItemWidth();
			if (paddingChanged || offsetXChanged || offsetYChanged)
			{
				asset.boxPadding = creator.m_boxPadding;
				asset.boxOffsetX = creator.m_boxOffsetX;
				asset.boxOffsetY = creator.m_boxOffsetY;
				creator.SyncRuntimePreview();
			}
			static constexpr const char* boxSkins[] = { "WindowFrameSkin", "PanelSkin", "ButtonSkin", "ButtonEmptySkin", "TabPanelSkin", "ClientDefaultSkin" };
			const char* skinNames[] = { "WindowFrameSkin", "PanelSkin", "ButtonSkin", "ButtonEmptySkin", "TabPanelSkin", "ClientDefaultSkin" };
			ImGui::PushItemWidth(170.0f);
			const bool boxSkinChanged = ImGui::Combo("Box skin", &creator.m_boxSkinIndex, skinNames, IM_ARRAYSIZE(skinNames));
			ImGui::PopItemWidth();
			if (boxSkinChanged)
			{
				asset.boxSkin = boxSkins[creator.m_boxSkinIndex];
				creator.SyncRuntimePreview();
			}
		}
		else if (creator.m_menuNavigationMode == GameGUICreator::MenuNavigationMode::Pointer)
		{
			GameGUIAsset& asset = creator.CurrentGameGUI();
			if (ImGui::Checkbox("Preview navigation indicator", &creator.m_previewNavigationIndicator))
			{
				if (creator.m_previewNavigationIndicator) Root::Current().FrontEnd().RuntimeGUI().FocusFirstControllerButton();
				else Root::Current().FrontEnd().RuntimeGUI().ClearControllerFocus();
			}
			const bool sizeChanged = ImGui::SliderInt("Pointer size", &creator.m_pointerWidth, 8, 100);
			const bool offsetChanged = ImGui::SliderInt("Pointer offset", &creator.m_pointerGap, 0, 80);
			if (sizeChanged || offsetChanged)
			{
				creator.m_pointerHeight = creator.m_pointerWidth;
				asset.pointerWidth = creator.m_pointerWidth;
				asset.pointerHeight = creator.m_pointerWidth;
				asset.pointerGap = creator.m_pointerGap;
				creator.SyncRuntimePreview();
			}
			const char* pointerSkins[] = { "ButtonRightSkin", "ButtonLeftSkin", "ButtonUpSkin", "ButtonDownSkin" };
			if (ImGui::Combo("Pointer skin", &creator.m_pointerSkinIndex, pointerSkins, IM_ARRAYSIZE(pointerSkins)))
			{
				asset.pointerSkin = pointerSkins[creator.m_pointerSkinIndex];
				creator.SyncRuntimePreview();
			}
		}
		else if (creator.m_menuNavigationMode == GameGUICreator::MenuNavigationMode::TextHighlight)
		{
			GameGUIAsset& asset = creator.CurrentGameGUI();
			float highlightColour[3] = { creator.m_highlightR, creator.m_highlightG, creator.m_highlightB };
			float selectedColour[3] = { creator.m_selectedR, creator.m_selectedG, creator.m_selectedB };
			const bool highlightChanged = ImGui::ColorEdit3("Highlight color", highlightColour);
			const bool selectedChanged = ImGui::ColorEdit3("Selected color", selectedColour);
			if (highlightChanged || selectedChanged)
			{
				creator.m_highlightR = highlightColour[0]; creator.m_highlightG = highlightColour[1]; creator.m_highlightB = highlightColour[2];
				creator.m_selectedR = selectedColour[0]; creator.m_selectedG = selectedColour[1]; creator.m_selectedB = selectedColour[2];
				asset.highlightR = creator.m_highlightR;
				asset.highlightG = creator.m_highlightG;
				asset.highlightB = creator.m_highlightB;
				asset.selectedR = creator.m_selectedR; asset.selectedG = creator.m_selectedG; asset.selectedB = creator.m_selectedB;
				creator.SyncRuntimePreview();
			}
		}
		}
		ImGui::End();
	}
	if (creator.m_previewNavigationIndicator &&
		(creator.m_menuNavigationMode == GameGUICreator::MenuNavigationMode::Pointer ||
		 creator.m_menuNavigationMode == GameGUICreator::MenuNavigationMode::Boxed))
		Root::Current().FrontEnd().RuntimeGUI().FocusFirstControllerButton();

	Scene* activeScene = Root::Current().Scenes().ActiveLevel();
	const CameraPathData& cameraPath = activeScene
		? activeScene->CameraSystem().Path()
		: Root::Current().FrontEnd().EditorGUI().CameraPath().Data();
	if (creator.m_showCameraViewWindow)
	{
		const std::string cameraViewWindowTitle = "Camera View###GameGUICameraView_" + creator.CurrentGameGUI().name;
		creator.ApplyCreatorWindowLayout("CameraView");
		const bool cameraViewContentsVisible = ImGui::Begin(cameraViewWindowTitle.c_str(), &creator.m_showCameraViewWindow);
		creator.CaptureCreatorWindowLayout("CameraView");
		if (cameraViewContentsVisible)
		{
			PathedCamera& previewCamera = Root::Current().Render().GetPathedCamera();
			EngineCamera& orientationCamera = Root::Current().Render().GetEngineCamera();
			if (!creator.m_cameraPreviewSensitivityInitialized)
			{
				creator.m_cameraPreviewLookSensitivity = orientationCamera.LookSensitivity();
				creator.m_cameraPreviewSensitivityInitialized = true;
			}
			std::vector<EditorCameraPoseChoice> cameraPoseChoices;
			if (activeScene)
			{
				const PathedCamera& sceneCamera = activeScene->CameraSystem();
				cameraPoseChoices.push_back({
					"scene-position", "Scene camera position",
					sceneCamera.GetPosition(), sceneCamera.GetFacing() });
				for (std::size_t i = 0; i < cameraPath.points.size(); ++i)
				{
					const CameraPathPoint& point = cameraPath.points[i];
					cameraPoseChoices.push_back({
						"path-point:" + std::to_string(i),
						"Camera path point " + std::to_string(i + 1),
						point.position, point.facing });
				}
				for (std::size_t entityIndex = 0; entityIndex < activeScene->Objects().size(); ++entityIndex)
				{
					const std::unique_ptr<Entity>& entity = activeScene->Objects()[entityIndex];
					if (!entity)
						continue;
					const std::vector<Component*> components = entity->Components();
					for (std::size_t componentIndex = 0; componentIndex < components.size(); ++componentIndex)
					{
						const Component* component = components[componentIndex];
						if (!component)
							continue;
						glm::vec3 position;
						glm::vec3 facing;
						glm::vec3 up;
						if (component->GetEditorCameraPose(position, facing, up))
							cameraPoseChoices.push_back({
								"component:" + std::to_string(entityIndex) + ":" + std::to_string(componentIndex),
								entity->Name() + " / " + component->Name(), position, facing, up });
					}
				}
			}
			glm::vec3 selectedPosition = previewCamera.GetPosition();
			glm::vec3 selectedFacing = previewCamera.GetFacing();
			glm::vec3 selectedUp(0.0f, 1.0f, 0.0f);
			if (cameraPoseChoices.empty())
			{
				ImGui::TextDisabled("No camera transforms are defined in the active scene.");
			}
			else
			{
				auto selectedPose = std::find_if(cameraPoseChoices.begin(), cameraPoseChoices.end(),
					[&creator](const EditorCameraPoseChoice& choice)
					{ return choice.key == creator.m_selectedCameraPoseKey; });
				if (selectedPose == cameraPoseChoices.end())
				{
					creator.m_selectedCameraPoseKey = cameraPoseChoices.front().key;
					selectedPose = cameraPoseChoices.begin();
				}
				if (ImGui::BeginCombo("Scene camera transform", selectedPose->label.c_str()))
				{
					for (const EditorCameraPoseChoice& choice : cameraPoseChoices)
					{
						if (ImGui::Selectable(choice.label.c_str(), choice.key == creator.m_selectedCameraPoseKey))
						{
							creator.m_selectedCameraPoseKey = choice.key;
							creator.m_sceneCameraPathMode = false;
							if (choice.key.rfind("component:", 0) == 0)
								creator.m_cameraPreviewLookAtPlayer = false;
						}
					}
					ImGui::EndCombo();
				}
				selectedPose = std::find_if(cameraPoseChoices.begin(), cameraPoseChoices.end(),
					[&creator](const EditorCameraPoseChoice& choice)
					{ return choice.key == creator.m_selectedCameraPoseKey; });
				if (selectedPose == cameraPoseChoices.end())
					selectedPose = cameraPoseChoices.begin();
				selectedPosition = selectedPose->position;
				selectedFacing = selectedPose->facing;
				selectedUp = selectedPose->up;
			}
			ImGui::Checkbox("Look At Player", &creator.m_cameraPreviewLookAtPlayer);
			if (!creator.m_cameraPreviewLookAtPlayer)
			{
				ImGui::SetNextItemWidth(160.0f);
				ImGui::DragFloat("Look Sensitivity", &creator.m_cameraPreviewLookSensitivity,
					0.001f, 0.001f, 1.0f, "%.3f");
			}
			Entity* playerTarget = nullptr;
			if (activeScene)
			{
				for (const std::unique_ptr<Entity>& object : activeScene->Objects())
					if (object && object->GetCapability<IPlayerControlled>())
					{
						playerTarget = object.get();
						break;
					}
			}
			const bool validScenePath = cameraPath.points.size() >= 2 && IsValidCameraPath(cameraPath);
			if (validScenePath)
			{
				float progress = previewCamera.PlayerProgress();
				if (ImGui::SliderFloat("Path Position", &progress, 0.0f, 1.0f, "%.3f"))
				{
					creator.m_sceneCameraPathMode = true;
					previewCamera.ClearOverridePosition();
					previewCamera.SetPlayerProgress(progress);
				}
			}
			glm::vec3 cameraPosition = selectedPosition;
			glm::vec3 cameraFacing = selectedFacing;
			if (validScenePath && creator.m_sceneCameraPathMode)
			{
				const std::size_t segmentCount = cameraPath.points.size() - 1;
				const float pathCoordinate = glm::clamp(previewCamera.PlayerProgress(), 0.0f, 1.0f)
					* static_cast<float>(segmentCount);
				const std::size_t segment = std::min(
					static_cast<std::size_t>(pathCoordinate), segmentCount - 1);
				const float segmentProgress = glm::clamp(
					pathCoordinate - static_cast<float>(segment), 0.0f, 1.0f);
				cameraPosition = EvaluateCameraPathSegment(cameraPath, segment, segmentProgress);
				const glm::vec3 interpolatedFacing = glm::mix(cameraPath.points[segment].facing,
					cameraPath.points[segment + 1].facing, segmentProgress);
				if (glm::dot(interpolatedFacing, interpolatedFacing) > 1e-8f)
					cameraFacing = glm::normalize(interpolatedFacing);
			}
			const std::string orientationKey = creator.m_selectedCameraPoseKey
				+ (creator.m_sceneCameraPathMode ? "|path" : "|pose")
				+ (creator.m_cameraPreviewLookAtPlayer ? "|look-at" : "|free");
			const std::string poseKeyPrefix = creator.m_selectedCameraPoseKey + "|";
			const bool selectedPoseChanged = creator.m_cameraPreviewOrientationKey.rfind(poseKeyPrefix, 0) != 0;
			if (creator.m_cameraPreviewOrientationKey != orientationKey)
			{
				const bool enteringFreeOrientation = creator.m_cameraPreviewOrientationKey.empty()
					|| (creator.m_cameraPreviewOrientationKey.find("|look-at") != std::string::npos
						&& !creator.m_cameraPreviewLookAtPlayer);
				creator.m_cameraPreviewOrientationKey = orientationKey;
				if (creator.m_cameraPreviewLookAtPlayer)
					creator.m_cameraPreviewFacing = cameraFacing;
				else if (selectedPoseChanged)
					creator.m_cameraPreviewFacing = selectedFacing;
				else if (enteringFreeOrientation)
					creator.m_cameraPreviewFacing = previewCamera.GetFacing();
			}
			if (creator.m_cameraPreviewLookAtPlayer && playerTarget)
			{
				const glm::vec3 toPlayer = playerTarget->WorldCenterPosition() - cameraPosition;
				if (glm::dot(toPlayer, toPlayer) > 1e-8f)
					cameraFacing = glm::normalize(toPlayer);
			}
			else if (!creator.m_cameraPreviewLookAtPlayer)
			{
				orientationCamera.SetPose(cameraPosition, creator.m_cameraPreviewFacing);
				const Input::InputFrame& inputFrame = Root::Current().InputRef().Frame();
				if (inputFrame.lookActive && !inputFrame.lookBecameActive)
				{
					const float engineSensitivity = std::max(orientationCamera.LookSensitivity(), 0.0001f);
					const glm::vec2 scaledMouseDelta = inputFrame.mouseDelta
						* (creator.m_cameraPreviewLookSensitivity / engineSensitivity);
					orientationCamera.FlyControl(scaledMouseDelta, glm::vec3(0.0f), inputFrame.deltaTime);
				}
				creator.m_cameraPreviewFacing = orientationCamera.GetFacing();
				cameraFacing = creator.m_cameraPreviewFacing;
			}
			if (glm::dot(selectedUp, selectedUp) <= 1e-8f)
				selectedUp = glm::vec3(0.0f, 1.0f, 0.0f);
			previewCamera.ClearOverridePosition();
			previewCamera.SetPose(cameraPosition, cameraFacing, selectedUp);
		}
		ImGui::End();
	}

	creator.DrawCreateWidgetPopup();
	creator.DrawBindingPopup();
	DrawWidgetList(creator);
	DrawWidgetDetails(creator);
	if (saveCurrentGUIRequested)
		creator.SaveSelectedRoleGUI();
}
