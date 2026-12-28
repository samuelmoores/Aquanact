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
#include "Engine/Core/InteractionCapabilities.h"
#include "Engine/Core/TriggerSphere.h"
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
	if (!ImGui::Begin("Widget List", &creator.m_showWidgetListWindow, ImGuiWindowFlags_AlwaysAutoResize))
	{
		ImGui::End();
		return;
	}
	GameGUIAsset& asset = creator.CurrentGameGUI();
	creator.RefreshActiveEditingPanel();
	if (!creator.CurrentGameGUI().widgets.empty())
	{
		const auto hasChildren = [&asset](const GameGUIWidgetDef& widget)
		{
			return std::any_of(asset.widgets.begin(), asset.widgets.end(), [&widget](const GameGUIWidgetDef& child)
			{
				return child.parentName == widget.name;
			});
		};

		std::function<void(const std::string&)> drawChildren;
		drawChildren = [&](const std::string& parentName)
		{
			for (std::size_t i = 0; i < asset.widgets.size(); ++i)
			{
				GameGUIWidgetDef& widget = asset.widgets[i];
				if (widget.parentName != parentName)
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

				std::string annotation;
				annotation = widget.editorVisible ? " [editor visible]" : " [editor hidden]";
				if (widget.type == "Button" && widget.action == GameGUIActionType::SubPanel)
				{
					annotation = " -> " + (widget.targetPanel.empty() ? std::string("<missing panel>") : widget.targetPanel);
				}
				const std::string label = widget.name + " (" + widget.type + ")" + annotation + "##WidgetTree" + std::to_string(i);
				const bool open = ImGui::TreeNodeEx(label.c_str(), flags);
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

				if (widgetHasChildren && open)
				{
					drawChildren(widget.name);
					ImGui::TreePop();
				}
			}
		};

		drawChildren("");
	}
	else
	{
		ImGui::TextUnformatted("No widgets.");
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
	if (!ImGui::Begin(windowTitle.c_str(), &creator.m_showWidgetDetailsWindow, ImGuiWindowFlags_AlwaysAutoResize))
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

	if (widget.type == "Button")
	{
		creator.DrawButtonWidgetDetails(asset, widget);
	}
	else if (widget.type == "Panel")
	{
		creator.DrawPanelWidgetDetails(asset, widget);
	}
	else if (widget.type == "ImageBox" || widget.type == "Image")
	{
		creator.DrawImageWidgetDetails(asset, widget);
	}
	else if (widget.type == "Icon")
	{
		creator.DrawIconWidgetDetails(asset, widget);
	}
	else if (widget.type == "ProgressBar")
	{
		DrawProgressBarWidgetDetails(creator, asset, widget);
	}
	else if (widget.type == "TextBox" || widget.type == "Text")
	{
		creator.DrawTextWidgetDetails(asset, widget);
	}

	if (ImGui::CollapsingHeader("Bindings"))
	{
		ImGui::Indent();
		if (widget.type == "Image" || widget.type == "ImageBox")
			creator.DrawImageSpriteField(widget);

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
			if (ImGui::Button("Add Component"))
				binding.components.emplace_back();
			for (std::size_t ci = 0; ci < binding.components.size(); ++ci)
			{
				auto& requirement = binding.components[ci];
				ImGui::PushID(static_cast<int>(ci));
				std::vector<std::string> componentNames;
				if (scene) for (const auto& entity : scene->Objects()) if (entity && (binding.entity.empty() || entity->Name() == binding.entity))
					for (const Component* component : entity->Components()) if (component && std::find(componentNames.begin(), componentNames.end(), component->Name()) == componentNames.end()) componentNames.emplace_back(component->Name());
				if (componentNames.empty()) componentNames.push_back("TriggerSphere");
				if (ImGui::BeginCombo("Component", requirement.name.empty() ? "Select component" : requirement.name.c_str()))
				{
					for (const std::string& name : componentNames)
					{
						if (ImGui::Selectable(name.c_str(), requirement.name == name) && requirement.name != name)
							requirement.name = name;
					}
					ImGui::EndCombo();
				}
				ImGui::Indent();
				if (ImGui::Button("Add Value"))
					requirement.values.emplace_back();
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
				ImGui::Unindent();
				ImGui::PopID();
			}
			ImGui::Unindent();
			ImGui::PopID();
		}
		ImGui::Unindent();
	}

	if (widget.type != "Image" && widget.type != "ImageBox")
	{
		ImGui::Separator();
		if (ImGui::Checkbox("Visible in editor", &widget.editorVisible))
		{
			creator.SyncRuntimePreview();
		}
		ImGui::Separator();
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
			if (ImGui::BeginMenu("Navigation Mode"))
			{
				const bool pointerSelected = creator.m_menuNavigationMode == GameGUICreator::MenuNavigationMode::Pointer;
				const bool textSelected = creator.m_menuNavigationMode == GameGUICreator::MenuNavigationMode::TextHighlight;
				const bool boxedSelected = creator.m_menuNavigationMode == GameGUICreator::MenuNavigationMode::Boxed;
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
				Root::Current().Render().SetActiveCamera(Root::Current().Render().GetEngineCamera());
				Root::Current().Debugger().LogMessage("Leave Creator requested");
			}
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu("File"))
		{
			if (ImGui::MenuItem("Save Current GUI"))
			{
				creator.SaveSelectedRoleGUI();
				Root::Current().Debugger().LogMessage("Save Current GUI requested");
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
			ImGui::MenuItem("Widget List", nullptr, &creator.m_showWidgetListWindow);
			ImGui::MenuItem("Widget Details", nullptr, &creator.m_showWidgetDetailsWindow);
			ImGui::MenuItem("Navigation Mode", nullptr, &creator.m_showNavigationModeWindow);
			ImGui::MenuItem("Camera View", nullptr, &creator.m_showCameraViewWindow);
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
				if (ImGui::MenuItem("Create Icon"))
				{
					creator.OpenCreateWidgetPopup(GameGUICreator::NewWidgetType::Icon);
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
		ImGui::SetNextWindowSize(ImVec2(0.0f, 0.0f), ImGuiCond_Always);
		if (ImGui::Begin("Navigation Mode", &creator.m_showNavigationModeWindow, ImGuiWindowFlags_AlwaysAutoResize))
		{
			ImGui::TextUnformatted("Choose how the active menu button is shown.");
			ImGui::Separator();

		int mode = static_cast<int>(creator.m_menuNavigationMode);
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
		else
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

	Scene* activeScene = Root::Current().Scenes().ActiveLevel();
	const CameraPathData& cameraPath = activeScene
		? activeScene->CameraSystem().Path()
		: Root::Current().FrontEnd().EditorGUI().CameraPath().Data();
	if (creator.m_showCameraViewWindow)
	{
		if (ImGui::Begin("Camera View", &creator.m_showCameraViewWindow, ImGuiWindowFlags_AlwaysAutoResize))
		{
			PathedCamera& previewCamera = Root::Current().Render().GetPathedCamera();
			EngineCamera& orientationCamera = Root::Current().Render().GetEngineCamera();
			const bool moveEngineCameraToPreview = ImGui::Button("Move Engine Camera to Position");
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
							creator.m_sceneCameraPathPlaying = false;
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
				ImGui::TextDisabled("Hold right mouse and drag to rotate the camera.");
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
				ImGui::Checkbox("Travel path", &creator.m_sceneCameraPathPlaying);
				const Input::InputFrame& inputFrame = Root::Current().InputRef().Frame();
				if (creator.m_sceneCameraPathPlaying)
				{
					creator.m_sceneCameraPathMode = true;
					previewCamera.SetPlayerProgress(previewCamera.PlayerProgress() + inputFrame.deltaTime * 0.15f);
					if (previewCamera.PlayerProgress() >= 1.0f)
						previewCamera.SetPlayerProgress(0.0f);
				}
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
			if (creator.m_cameraPreviewOrientationKey != orientationKey)
			{
				creator.m_cameraPreviewOrientationKey = orientationKey;
				creator.m_cameraPreviewFacing = cameraFacing;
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
			if (moveEngineCameraToPreview)
			{
				orientationCamera.SetPose(cameraPosition, cameraFacing);
				creator.m_cameraPreviewFacing = cameraFacing;
			}
			previewCamera.ClearOverridePosition();
			previewCamera.SetPose(cameraPosition, cameraFacing, selectedUp);
		}
		ImGui::End();
	}

	creator.DrawCreateWidgetPopup();
	creator.DrawBindingPopup();
	DrawWidgetList(creator);
	DrawWidgetDetails(creator);
}
