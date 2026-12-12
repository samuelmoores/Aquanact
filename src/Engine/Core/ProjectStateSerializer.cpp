#include "Engine/Core/ProjectStateSerializer.h"
#include "Engine/Core/BootLog.h"
#include "Engine/Core/TriggerSphere.h"
#include "Engine/Core/Pickup.h"
#include "Engine/Core/ProjectStateFormat.h"

#include "Engine/Core/EntityStateMachine.h"
#include "Engine/Core/Hitbox.h"
#include "Health.h"
#include "Engine/Core/Controller.h"
#include "Engine/Core/Entity.h"
#include "Engine/Core/FrontEndManager.h"
#include "Engine/Core/FrameProfiler.h"
#include "Engine/Core/Debug.h"
#include "Engine/Core/Root.h"
#include "Engine/UI/EngineGUI.h"
#include "Engine/Core/SceneManager.h"
#include "PlayerController.h"
#include "PlayerAttack.h"
#include "CharacterEditor.h"
#include "Engine/Core/RenderManager.h"
#include "AIController.h"
#include "Engine/Core/ParticleSystem.h"

#include <glm/glm.hpp>
#include <algorithm>
#include <istream>
#include <sstream>

namespace ProjectStateSerializer {
	using ProjectStateData::PendingComponent;
	using ProjectStateData::PendingController;
	using ProjectStateData::PendingLevel;
	using ProjectStateData::RenderStateData;

	namespace {
		bool DeserializeInputBinding(const std::vector<std::string>& fields, std::size_t& index, ProjectStateData::PendingInputAction::InputBindingData& binding)
		{
			if (index + 6 >= fields.size())
			{
				return false;
			}
			binding.type = std::stoi(fields[index++]);
			binding.code = std::stoi(fields[index++]);
			binding.joystick = std::stoi(fields[index++]);
			binding.scale = std::stof(fields[index++]);
			binding.vector.x = std::stof(fields[index++]);
			binding.vector.y = std::stof(fields[index++]);
			binding.stick = std::stoi(fields[index++]);
			return true;
		}

		bool IsIntegerField(const std::vector<std::string>& fields, std::size_t index)
		{
			if (index >= fields.size())
			{
				return false;
			}
			const std::string& value = fields[index];
			if (value.empty())
			{
				return false;
			}
			std::size_t start = (value[0] == '-' || value[0] == '+') ? 1 : 0;
			if (start >= value.size())
			{
				return false;
			}
			for (std::size_t i = start; i < value.size(); ++i)
			{
				if (!std::isdigit(static_cast<unsigned char>(value[i])))
				{
					return false;
				}
			}
			return true;
		}

		struct EntityStateParseResult
		{
			std::vector<PendingComponent::EntityStateData> states;
			std::vector<PendingComponent::EntityStateTransitionData> transitions;
			std::size_t nextIndex = 0;
			bool valid = false;
		};

		bool ParseEntityStateTransitionCurrent(
			const std::vector<std::string>& fields,
			std::size_t& index,
			PendingComponent::EntityStateTransitionData& transition)
		{
			try
			{
				transition.from = ProjectStateFormat::UnescapeField(fields.at(index++));
				transition.to = ProjectStateFormat::UnescapeField(fields.at(index++));
				transition.blendSeconds = std::stof(fields.at(index++));

				if (index >= fields.size())
				{
					return false;
				}

				const auto isBoolField = [](const std::string& value)
				{
					return value == "0" || value == "1" || value == "true" || value == "false" || value == "True" || value == "False";
				};

				if (!isBoolField(fields.at(index)))
				{
					return false;
				}

				transition.waitForCurrentStateComplete = fields.at(index) == "1" || fields.at(index) == "true" || fields.at(index) == "True";
				++index;

				if (index >= fields.size())
				{
					return false;
				}

				const std::size_t conditionCount = static_cast<std::size_t>(std::stoul(fields.at(index++)));

				for (std::size_t conditionIndex = 0; conditionIndex < conditionCount; ++conditionIndex)
				{
					PendingComponent::EntityStateConditionData condition;
					condition.left.type = std::stoi(fields.at(index++));
					condition.left.constantValue = std::stof(fields.at(index++));
					condition.left.componentName = ProjectStateFormat::UnescapeField(fields.at(index++));
					condition.left.memberName = ProjectStateFormat::UnescapeField(fields.at(index++));
					condition.comparator = std::stoi(fields.at(index++));
					condition.right.type = std::stoi(fields.at(index++));
					condition.right.constantValue = std::stof(fields.at(index++));
					condition.right.componentName = ProjectStateFormat::UnescapeField(fields.at(index++));
					condition.right.memberName = ProjectStateFormat::UnescapeField(fields.at(index++));
					transition.conditions.push_back(std::move(condition));
				}

				return true;
			}
			catch (...)
			{
				return false;
			}
		}

		bool ParseEntityStateTransitionLegacy(
			const std::vector<std::string>& fields,
			std::size_t& index,
			PendingComponent::EntityStateTransitionData& transition)
		{
			try
			{
				transition.from = ProjectStateFormat::UnescapeField(fields.at(index++));
				transition.to = ProjectStateFormat::UnescapeField(fields.at(index++));
				transition.blendSeconds = std::stof(fields.at(index++));
				const std::size_t conditionCount = static_cast<std::size_t>(std::stoul(fields.at(index++)));
				for (std::size_t conditionIndex = 0; conditionIndex < conditionCount; ++conditionIndex)
				{
					PendingComponent::EntityStateConditionData condition;
					condition.left.type = std::stoi(fields.at(index++));
					condition.left.constantValue = std::stof(fields.at(index++));
					condition.left.componentName = ProjectStateFormat::UnescapeField(fields.at(index++));
					condition.left.memberName = ProjectStateFormat::UnescapeField(fields.at(index++));
					condition.comparator = std::stoi(fields.at(index++));
					condition.right.type = std::stoi(fields.at(index++));
					condition.right.constantValue = std::stof(fields.at(index++));
					condition.right.componentName = ProjectStateFormat::UnescapeField(fields.at(index++));
					condition.right.memberName = ProjectStateFormat::UnescapeField(fields.at(index++));
					transition.conditions.push_back(std::move(condition));
				}
				return true;
			}
			catch (...)
			{
				return false;
			}
		}

		EntityStateParseResult ParseEntityStateComponent(const std::vector<std::string>& fields, std::size_t startIndex)
		{
			EntityStateParseResult result;
			std::size_t index = startIndex;
			try
			{
				int stateCount = std::stoi(fields.at(index++));
				if (stateCount < 0)
				{
					return result;
				}
				for (int i = 0; i < stateCount; ++i)
				{
					PendingComponent::EntityStateData state;
					state.name = ProjectStateFormat::UnescapeField(fields.at(index++));
					// SplitFields has already unescaped separators, so preserve path backslashes here.
					state.animationName = fields.at(index++);
					state.blocksMovement = fields.at(index++) == "1" || fields.at(index - 1) == "true" || fields.at(index - 1) == "True";
					state.blocksInput = fields.at(index++) == "1" || fields.at(index - 1) == "true" || fields.at(index - 1) == "True";
					// Optional sequence data follows the legacy four state fields.
					// Older project files go straight to the sound-events marker.
					if (index < fields.size() && fields[index] == "sequence2")
					{
						++index;
						const int sequenceCount = std::stoi(fields.at(index++));
						state.useAnimationSequence = sequenceCount > 0;
						for (int sequenceIndex = 0; sequenceIndex < sequenceCount; ++sequenceIndex)
							state.animationSequence.push_back(fields.at(index++));
					}
					if (index < fields.size() && fields[index] == "waitforcompletion")
					{
						++index;
						state.waitForCompletion = fields.at(index++) == "1";
					}
					if (index < fields.size() && fields[index] == "loop")
					{
						++index;
						state.loop = fields.at(index++) == "1";
					}
					if (index < fields.size() && fields[index] == "transform2")
					{
						++index;
						state.useTransformAnimation = fields.at(index++) == "1";
						glm::vec3* values[] = { &state.transformStartPosition, &state.transformEndPosition, &state.transformStartRotation, &state.transformEndRotation, &state.transformStartScale, &state.transformEndScale };
						for (glm::vec3* value : values) { value->x = std::stof(fields.at(index++)); value->y = std::stof(fields.at(index++)); value->z = std::stof(fields.at(index++)); }
						state.transformDuration = std::stof(fields.at(index++));
					if (index < fields.size() && fields[index] == "transformclip")
					{
						++index;
						state.transformAnimationName = fields.at(index++);
					}
					}
					if (index < fields.size() && fields[index] == "partition1")
					{
						++index;
						state.useAnimationPartition = fields.at(index++) == "1";
						state.partitionBoneName = ProjectStateFormat::UnescapeField(fields.at(index++));
						state.partitionBelow = fields.at(index++) == "1";
					}
					if (index < fields.size() && fields[index] == "category1")
					{
						++index;
						state.category = ProjectStateFormat::UnescapeField(fields.at(index++));
						state.categoryOrder = std::max(0, std::stoi(fields.at(index++)));
					}
					result.states.push_back(std::move(state));
				}

				// Optional section added after the original state fields. Older project
				// files omit this marker and continue directly with transitionCount.
				if (index < fields.size() && (fields[index] == "soundevents" || fields[index] == "soundevents2"))
				{
					const bool hasRandomSample = fields[index] == "soundevents2";
					++index;
					for (auto& state : result.states)
					{
						const int eventCount = std::stoi(fields.at(index++));
						for (int eventIndex = 0; eventIndex < eventCount; ++eventIndex)
						{
							PendingComponent::EntityStateData::SoundEventData event;
							event.soundName = ProjectStateFormat::UnescapeField(fields.at(index++));
							event.frame = std::stof(fields.at(index++));
							event.volume = std::stof(fields.at(index++));
							if (hasRandomSample)
								event.randomSample = fields.at(index++) == "1";
							state.soundEvents.push_back(std::move(event));
						}
					}
				}

				int transitionCount = std::stoi(fields.at(index++));
				if (transitionCount < 0)
				{
					return result;
				}
				for (int i = 0; i < transitionCount; ++i)
				{
					PendingComponent::EntityStateTransitionData transition;
					const std::size_t transitionStartIndex = index;
					if (!ParseEntityStateTransitionCurrent(fields, index, transition))
					{
						index = transitionStartIndex;
						transition = {};
						if (!ParseEntityStateTransitionLegacy(fields, index, transition))
						{
							return result;
						}
					}
					result.transitions.push_back(std::move(transition));
				}
				result.nextIndex = index;
				result.valid = true;
			}
			catch (...)
			{
			}
			return result;
		}

		void AppendComponentLine(std::string& contents, const std::filesystem::path& projectPath, const Entity* object, const char* componentType)
		{
			contents += "component;";
			contents += ProjectStateFormat::EscapeField(ProjectStateFormat::MakePortableSourcePath(projectPath, object->SourcePath()).string());
			contents += ";";
			contents += std::to_string(object->Id());
			contents += ";";
			contents += componentType;
		}

		bool IsComponentType(const std::string& type)
		{
			return type == "controller" || type == "playercontroller" || type == "aicontroller" || type == "enemy" || type == "entitystate" || type == "gamecomponent";
		}

		struct ComponentRecordLayout
		{
			std::size_t typeIndex = 2;
			std::size_t dataIndex = 3;
			unsigned int entityId = 0;
		};

		bool ReadComponentRecordLayout(const std::vector<std::string>& fields, ComponentRecordLayout& layout)
		{
			if (fields.size() < 3 || fields[0] != "component")
			{
				return false;
			}

			if (IsComponentType(fields[2]))
			{
				return true;
			}

			if (fields.size() < 4 || !IsComponentType(fields[3]))
			{
				return false;
			}

			try
			{
				layout.entityId = static_cast<unsigned int>(std::stoul(fields[2]));
			}
			catch (...)
			{
				return false;
			}
			layout.typeIndex = 3;
			layout.dataIndex = 4;
			return true;
		}

		void AppendComponentState(std::string& contents, const std::filesystem::path& projectPath, const Entity* object)
		{
			for (const Component* component : object->Components())
			{
				if (!component)
				{
					continue;
				}

					if (const PlayerController* playerController = dynamic_cast<const PlayerController*>(component))
					{
						AppendComponentLine(contents, projectPath, object, "playercontroller");
						contents += ";" + std::to_string(playerController->MoveSpeed());
						contents += ";" + std::to_string(playerController->TurnSpeed()) + "\n";
					}
					else if (const AIController* ai = dynamic_cast<const AIController*>(component))
					{
						AppendComponentLine(contents, projectPath, object, "aicontroller");
						contents += ";" + std::to_string(ai->MoveSpeed());
						contents += ";" + std::to_string(ai->DetectionRange());
						contents += ";" + std::to_string(ai->AttackRange());
						contents += ";" + std::to_string(ai->AttackCooldown());
						contents += ";" + std::to_string(ai->TurnSpeed()) + "\n";
					}
					else if (const PlayerAttack* attack = dynamic_cast<const PlayerAttack*>(component))
					{
						AppendComponentLine(contents, projectPath, object, "gamecomponent");
						contents += ";PlayerAttack;" + ProjectStateFormat::EscapeField(attack->AttackInstanceName());
						contents += ";" + std::to_string(attack->AttackInstanceSpeed());
						contents += ";" + std::to_string(attack->AttackInstanceOffset().x);
						contents += ";" + std::to_string(attack->AttackInstanceOffset().y);
						contents += ";" + std::to_string(attack->AttackInstanceOffset().z);
						contents += ";" + ProjectStateFormat::EscapeField(attack->AttackInstanceBoneName());
						contents += ";" + std::to_string(attack->DrawAttackInstance() ? 1 : 0);
						contents += ";launchframe;" + std::to_string(attack->AttackLaunchFrame());
						contents += ";targetinstance;" + ProjectStateFormat::EscapeField(attack->AttackTargetInstanceName());
						contents += ";" + ProjectStateFormat::EscapeField(attack->AttackTargetBoneName()) + "\n";
					}
					else if (const ParticleSystem* particles = dynamic_cast<const ParticleSystem*>(component))
					{
						AppendComponentLine(contents, projectPath, object, "gamecomponent");
						contents += ";ParticleSystem;" + std::to_string(particles->EmissionRate());
						contents += ";" + std::to_string(particles->MaxParticles()) + ";" + std::to_string(particles->Lifetime());
						contents += ";" + std::to_string(particles->ParticleSize());
						for (const glm::vec3& value : { particles->InitialVelocity(), particles->Gravity() })
							contents += ";" + std::to_string(value.x) + ";" + std::to_string(value.y) + ";" + std::to_string(value.z);
						for (const glm::vec4& value : { particles->StartColor(), particles->EndColor() })
							contents += ";" + std::to_string(value.r) + ";" + std::to_string(value.g) + ";" + std::to_string(value.b) + ";" + std::to_string(value.a);
						contents += ";" + std::to_string(particles->Looping() ? 1 : 0);
						contents += ";" + std::to_string(particles->EndParticleSize());
						contents += ";" + std::to_string(particles->VelocitySpread());
						contents += ";" + std::to_string(particles->RadialSpeed());
						contents += ";" + std::to_string(static_cast<int>(particles->EmissionShape()));
						contents += ";" + std::to_string(particles->EmissionRadius());
						const glm::vec3 boxExtents = particles->EmissionBoxExtents();
						contents += ";" + std::to_string(boxExtents.x) + ";" + std::to_string(boxExtents.y) + ";" + std::to_string(boxExtents.z);
						contents += ";" + std::to_string(static_cast<int>(particles->BlendMode()));
						contents += ";" + std::to_string(static_cast<int>(particles->SimulationSpace()));
						contents += ";" + std::to_string(static_cast<int>(particles->Preset())) + "\n";
					}
					else if (const Controller* controller = dynamic_cast<const Controller*>(component))
					{
						AppendComponentLine(contents, projectPath, object, "controller");
						contents += ";" + std::to_string(controller->MoveSpeed()) + "\n";
					}
				else if (const EntityStateMachine* animator = dynamic_cast<const EntityStateMachine*>(component))
				{
					AppendComponentLine(contents, projectPath, object, "entitystate");
					contents += ";" + ProjectStateFormat::EscapeField(animator->InitialState());
					contents += ";" + std::to_string(animator->States().size());
					for (const auto& state : animator->States())
					{
						contents += ";" + ProjectStateFormat::EscapeField(state.name);
						const std::filesystem::path portableAnimationPath =
							ProjectStateFormat::MakePortableSourcePath(projectPath, state.animationName);
						contents += ";" + ProjectStateFormat::EscapeField(portableAnimationPath.string());
						contents += ";" + std::to_string(state.blocksMovement ? 1 : 0);
						contents += ";" + std::to_string(state.blocksInput ? 1 : 0);
						contents += ";sequence2;" + std::to_string(state.useAnimationSequence ? state.animationSequence.size() : 0);
						if (state.useAnimationSequence)
							for (const std::string& animation : state.animationSequence)
								contents += ";" + ProjectStateFormat::EscapeField(
									ProjectStateFormat::MakePortableSourcePath(projectPath, animation).string());
						contents += ";waitforcompletion;" + std::to_string(state.waitForCompletion ? 1 : 0);
						contents += ";loop;" + std::to_string(state.loop ? 1 : 0);
						contents += ";transform2;" + std::to_string(state.useTransformAnimation ? 1 : 0);
						for (const glm::vec3& value : { state.transformStartPosition, state.transformEndPosition, state.transformStartRotation, state.transformEndRotation, state.transformStartScale, state.transformEndScale })
							contents += ";" + std::to_string(value.x) + ";" + std::to_string(value.y) + ";" + std::to_string(value.z);
						contents += ";" + std::to_string(state.transformDuration);
						contents += ";transformclip;" + ProjectStateFormat::EscapeField(
							state.transformAnimationName);
						contents += ";partition1;" + std::to_string(state.useAnimationPartition ? 1 : 0)
							+ ";" + ProjectStateFormat::EscapeField(state.partitionBoneName)
							+ ";" + std::to_string(state.partitionBelow ? 1 : 0);
						contents += ";category1;" + ProjectStateFormat::EscapeField(state.category)
							+ ";" + std::to_string(state.categoryOrder);
					}
					contents += ";" + std::to_string(animator->Transitions().size());
					for (const auto& transition : animator->Transitions())
					{
						const auto appendOperand = [&contents](const EntityStateMachine::Operand& operand)
						{
							contents += ";" + std::to_string(static_cast<int>(operand.type));
							contents += ";" + std::to_string(operand.constantValue);
							contents += ";" + ProjectStateFormat::EscapeField(operand.componentName);
							contents += ";" + ProjectStateFormat::EscapeField(operand.memberName);
						};

						contents += ";" + ProjectStateFormat::EscapeField(transition.from);
						contents += ";" + ProjectStateFormat::EscapeField(transition.to);
						contents += ";" + std::to_string(transition.blendSeconds);
						contents += ";0";
						const auto& conditions = transition.conditions.empty()
							? std::vector<EntityStateMachine::Condition>{ transition.condition }
							: transition.conditions;
					contents += ";" + std::to_string(conditions.size());
					for (const auto& condition : conditions)
					{
						appendOperand(condition.left);
						contents += ";" + std::to_string(static_cast<int>(condition.comparator));
						appendOperand(condition.right);
					}
					}
					if (animator->States().empty() && animator->Transitions().empty())
						contents += ";keepempty";
					contents += ";separatemedia\n";
				}
				else if (dynamic_cast<const Animations*>(component))
				{
					AppendComponentLine(contents, projectPath, object, "gamecomponent");
					contents += ";Animations\n";
				}
				else if (const Sounds* sounds = dynamic_cast<const Sounds*>(component))
				{
					AppendComponentLine(contents, projectPath, object, "gamecomponent");
					contents += ";Sounds;" + std::to_string(sounds->Events().size());
					for (const auto& [state, events] : sounds->Events())
					{
						contents += ";" + ProjectStateFormat::EscapeField(state)
							+ ";" + std::to_string(events.size());
						for (const auto& event : events)
						{
							contents += ";" + ProjectStateFormat::EscapeField(event.soundName)
								+ ";" + std::to_string(event.frame)
								+ ";" + std::to_string(event.volume)
								+ ";" + std::to_string(event.randomSample ? 1 : 0);
						}
					}
					contents += "\n";
				}
				else if (const Hitbox* hitbox = dynamic_cast<const Hitbox*>(component))
				{
					AppendComponentLine(contents, projectPath, object, "gamecomponent");
					contents += ";Hitbox;" + std::to_string(static_cast<int>(hitbox->Shape()));
					contents += ";" + std::to_string(hitbox->Radius());
					contents += ";" + ProjectStateFormat::EscapeField(hitbox->BoneName());
					contents += ";" + std::to_string(hitbox->DrawEnabled() ? 1 : 0);
					contents += ";" + std::to_string(hitbox->Damage());
					contents += ";" + std::to_string(hitbox->ActiveStart());
					contents += ";" + std::to_string(hitbox->ActiveEnd()) + "\n";
				}
				else if (const Health* health = dynamic_cast<const Health*>(component))
				{
					AppendComponentLine(contents, projectPath, object, "gamecomponent");
					contents += ";Health;" + std::to_string(health->MaxHealth()) + "\n";
				}
				else if (const CharacterEditor* characterEditor = dynamic_cast<const CharacterEditor*>(component))
				{
					AppendComponentLine(contents, projectPath, object, "gamecomponent");
					const glm::vec2 playerOffset = characterEditor->PlayerPositionOffset();
					const glm::vec3 cameraPosition = characterEditor->CameraPosition();
					const glm::vec3 cameraRotation = characterEditor->CameraRotation();
					contents += ";CharacterEditor;offset;" + std::to_string(playerOffset.x);
					contents += ";" + std::to_string(playerOffset.y);
					contents += ";camera;" + std::to_string(cameraPosition.x) + ";" + std::to_string(cameraPosition.y);
					contents += ";" + std::to_string(cameraPosition.z) + ";rotation;" + std::to_string(cameraRotation.x);
					contents += ";" + std::to_string(cameraRotation.y) + ";" + std::to_string(cameraRotation.z);
					contents += ";" + std::to_string(characterEditor->ShowPositionDebugSphere() ? 1 : 0);
					contents += ";" + std::to_string(characterEditor->ShowCameraDebugSphere() ? 1 : 0);
					contents += ";" + std::to_string(characterEditor->PreviewEnabled() ? 1 : 0) + "\n";
				}
				else if (const Pickup* pickup = dynamic_cast<const Pickup*>(component))
				{
					AppendComponentLine(contents, projectPath, object, "gamecomponent");
					contents += ";Pickup;" + std::to_string(pickup->Enabled() ? 1 : 0);
					contents += ";socket;" + ProjectStateFormat::EscapeField(pickup->AttachmentSocketName());
					contents += ";offset;" + std::to_string(pickup->AttachmentPositionOffset().x);
					contents += ";" + std::to_string(pickup->AttachmentPositionOffset().y);
					contents += ";" + std::to_string(pickup->AttachmentPositionOffset().z);
					contents += ";rotation;" + std::to_string(pickup->AttachmentRotationOffset().x);
					contents += ";" + std::to_string(pickup->AttachmentRotationOffset().y);
					contents += ";" + std::to_string(pickup->AttachmentRotationOffset().z) + "\n";
				}
				else if (const TriggerSphere* trigger = dynamic_cast<const TriggerSphere*>(component))
				{
					AppendComponentLine(contents, projectPath, object, "gamecomponent");
					contents += ";" + ProjectStateFormat::EscapeField(component->Name());
					if (std::string(component->Name()) == "TriggerSphere")
						contents += ";" + std::to_string(trigger->Radius()) + ";" + std::to_string(trigger->Enabled() ? 1 : 0);
					else
						contents += ";triggersphere;" + std::to_string(trigger->Radius())
							+ ";" + std::to_string(trigger->Enabled() ? 1 : 0);
					contents += ";offset;" + std::to_string(trigger->PositionOffset().x);
					contents += ";" + std::to_string(trigger->PositionOffset().y);
					contents += ";" + std::to_string(trigger->PositionOffset().z);
					contents += ";promptwidget;" + ProjectStateFormat::EscapeField(trigger->PromptWidgetName());
					int triggerModes = 0;
					for (TriggerSphereMode mode : trigger->Modes())
						triggerModes |= 1 << static_cast<int>(mode);
					contents += ";triggermodes;" + std::to_string(triggerModes);
					contents += ";triggerattachsocket;" + ProjectStateFormat::EscapeField(trigger->AttachSocketName());
					contents += ";triggerfilter;" + std::to_string(trigger->TriggeringActorFilterEnabled() ? 1 : 0);
					for (const std::string& actorName : trigger->TriggeringActorNames())
						contents += ";triggeractor;" + ProjectStateFormat::EscapeField(actorName);
					contents += "\n";
				}
				else if (const char* componentName = component->Name(); componentName && componentName[0] != '\0')
				{
					// Game-defined components are reconstructed by their registered factory name.
					AppendComponentLine(contents, projectPath, object, "gamecomponent");
					contents += ";" + ProjectStateFormat::EscapeField(componentName) + "\n";
				}
			}
		}
	}

	std::string EscapeField(const std::string& value) { return ProjectStateFormat::EscapeField(value); }
	std::string UnescapeField(const std::string& value) { return ProjectStateFormat::UnescapeField(value); }
	std::vector<std::string> SplitFields(const std::string& line) { return ProjectStateFormat::SplitFields(line); }
	std::string HexEncode(const char* data, std::size_t size) { return ProjectStateFormat::HexEncode(data, size); }
	std::string HexDecode(const std::string& text) { return ProjectStateFormat::HexDecode(text); }
	std::filesystem::path MakePortableSourcePath(const std::filesystem::path& projectPath, const std::filesystem::path& sourcePath) { return ProjectStateFormat::MakePortableSourcePath(projectPath, sourcePath); }
	std::filesystem::path ResolveSourcePath(const std::filesystem::path& projectPath, const std::filesystem::path& sourcePath) { return ProjectStateFormat::ResolveSourcePath(projectPath, sourcePath); }
	void AppendLevelState(std::string& contents, const std::filesystem::path& projectPath, const SceneManager& SceneManager)
	{
		ProjectStateFormat::AppendLevelState(contents, projectPath, SceneManager);

		// Transform data is written by ProjectStateFormat. Component behavior is
		// written here so the serializer owns the complete entity reconstruction
		// record for the component types currently supported by the engine.
		for (const auto& scene : SceneManager.Levels())
		{
			if (!scene)
			{
				continue;
			}
			contents += "scenecontext;" + ProjectStateFormat::EscapeField(scene->Name()) + "\n";
			const WeatherSettings& weather = scene->Weather().Settings();
			contents += "sceneweather;" + ProjectStateFormat::EscapeField(scene->Name());
			contents += ";" + std::to_string(weather.enabled ? 1 : 0);
			contents += ";" + std::to_string(static_cast<int>(weather.type));
			contents += ";" + std::to_string(weather.density);
			contents += ";" + std::to_string(weather.fallSpeed);
			contents += ";" + std::to_string(weather.windVelocity.x) + ";" + std::to_string(weather.windVelocity.y);
			contents += ";" + std::to_string(weather.velocitySpread);
			contents += ";" + std::to_string(weather.gravity.x) + ";" + std::to_string(weather.gravity.y) + ";" + std::to_string(weather.gravity.z);
			contents += ";" + std::to_string(weather.spawnHeightAboveCamera);
			contents += ";" + std::to_string(weather.fallDistanceBelowCamera);
			contents += ";" + std::to_string(weather.coverageDepth);
			contents += ";" + std::to_string(weather.minimumNearWidth);
			contents += ";" + std::to_string(weather.startSize) + ";" + std::to_string(weather.endSize);
			contents += ";" + std::to_string(weather.splashesEnabled ? 1 : 0);
			contents += ";" + std::to_string(weather.groundHeight);
			contents += ";" + std::to_string(weather.splashSize);
			contents += ";" + std::to_string(weather.splashDensity);
			contents += ";" + std::to_string(weather.startColor.r) + ";" + std::to_string(weather.startColor.g) + ";" + std::to_string(weather.startColor.b) + ";" + std::to_string(weather.startColor.a);
			contents += ";" + std::to_string(weather.endColor.r) + ";" + std::to_string(weather.endColor.g) + ";" + std::to_string(weather.endColor.b) + ";" + std::to_string(weather.endColor.a);
			contents += ";" + std::to_string(weather.splashBrightness);
			contents += ";" + std::to_string(weather.splashOpacity);
			contents += ";" + std::to_string(weather.splashFrameDuration);
			contents += ";" + ProjectStateFormat::EscapeField(weather.splashTexturePath) + "\n";
			contents += "sceneweatherground;" + ProjectStateFormat::EscapeField(scene->Name());
			for (const unsigned int entityId : weather.groundEntityIds)
				contents += ";" + std::to_string(entityId);
			contents += "\n";
			const LightingManager& lighting = scene->Lights();
			const DirectionalLight& sunLight = lighting.SunLight();
			contents += "scenesunlight;" + ProjectStateFormat::EscapeField(scene->Name()) + ";";
			contents += std::to_string(sunLight.direction.x) + ";" + std::to_string(sunLight.direction.y) + ";" + std::to_string(sunLight.direction.z) + ";";
			contents += std::to_string(sunLight.color.x) + ";" + std::to_string(sunLight.color.y) + ";" + std::to_string(sunLight.color.z) + ";";
			contents += std::to_string(sunLight.intensity) + ";" + std::to_string(sunLight.ambient) + ";";
			contents += (lighting.ShadowsEnabled() ? "1;" : "0;");
			contents += (sunLight.castsShadows ? "1;" : "0;");
			contents += ProjectStateFormat::EscapeField(sunLight.name) + "\n";
			for (const PointLight& pointLight : lighting.PointLights())
			{
				contents += "scenepointlight;" + ProjectStateFormat::EscapeField(scene->Name()) + ";";
				contents += std::to_string(pointLight.position.x) + ";" + std::to_string(pointLight.position.y) + ";" + std::to_string(pointLight.position.z) + ";";
				contents += std::to_string(pointLight.color.x) + ";" + std::to_string(pointLight.color.y) + ";" + std::to_string(pointLight.color.z) + ";";
				contents += std::to_string(pointLight.intensity) + ";" + std::to_string(pointLight.ambient) + ";";
				contents += std::to_string(pointLight.radius) + ";" + std::to_string(pointLight.radiusFade) + ";";
				contents += std::to_string(pointLight.constant) + ";" + std::to_string(pointLight.linear) + ";" + std::to_string(pointLight.quadratic) + ";";
				contents += (pointLight.castsShadows ? "1;" : "0;");
				contents += ProjectStateFormat::EscapeField(pointLight.name) + "\n";
			}
			for (const SpotLight& spotLight : lighting.SpotLights())
			{
				contents += "scenespotlight;" + ProjectStateFormat::EscapeField(scene->Name()) + ";";
				contents += std::to_string(spotLight.position.x) + ";" + std::to_string(spotLight.position.y) + ";" + std::to_string(spotLight.position.z) + ";";
				contents += std::to_string(spotLight.direction.x) + ";" + std::to_string(spotLight.direction.y) + ";" + std::to_string(spotLight.direction.z) + ";";
				contents += std::to_string(spotLight.color.x) + ";" + std::to_string(spotLight.color.y) + ";" + std::to_string(spotLight.color.z) + ";";
				contents += std::to_string(spotLight.intensity) + ";" + std::to_string(spotLight.ambient) + ";";
				contents += std::to_string(spotLight.radius) + ";" + std::to_string(spotLight.radiusFade) + ";";
				contents += std::to_string(spotLight.innerAngle) + ";" + std::to_string(spotLight.outerAngle) + ";";
				contents += std::to_string(spotLight.constant) + ";" + std::to_string(spotLight.linear) + ";" + std::to_string(spotLight.quadratic) + ";";
				contents += spotLight.castsShadows ? "1;" : "0;";
				contents += ProjectStateFormat::EscapeField(spotLight.name) + "\n";
			}
			contents += "cutscene;" + ProjectStateFormat::EscapeField(scene->Name()) + ";" + std::to_string(scene->Cutscene().duration) + "\n";
			for (const CutsceneAnimationTrack& track : scene->Cutscene().animationTracks)
			{
				// Animation names are also asset references. Store them relative to
				// the project so a package can be moved to another machine.
				const std::filesystem::path portableAnimationPath =
					ProjectStateFormat::MakePortableSourcePath(projectPath, track.animationName);
				contents += "cutsceneanim;" + ProjectStateFormat::EscapeField(scene->Name()) + ";" +
					std::to_string(track.entityId) + ";" + ProjectStateFormat::EscapeField(portableAnimationPath.string()) + ";" +
					std::to_string(track.startTime) + ";" + std::to_string(track.duration) + ";" +
					std::to_string(track.speed) + ";" + std::to_string(track.blendIn) + ";" +
					std::to_string(track.blendOut) + ";" + (track.loop ? "1" : "0") + "\n";
			}
			for (const CutsceneSoundEvent& event : scene->Cutscene().soundEvents)
			{
				if (event.soundPath.empty())
					continue;
				const std::filesystem::path portableSoundPath =
					ProjectStateFormat::MakePortableSourcePath(projectPath, event.soundPath);
				contents += "cutscenesound;" + ProjectStateFormat::EscapeField(scene->Name()) + ";" +
					ProjectStateFormat::EscapeField(portableSoundPath.string()) + ";" +
					std::to_string(event.startTime) + ";" + std::to_string(event.volume) + "\n";
			}
			for (const auto& object : scene->Objects())
			{
				if (object)
				{
					AppendComponentState(contents, projectPath, object.get());
				}
			}
		}
	}

	bool LoadLevelState(
		const std::filesystem::path& projectPath,
		std::istream& file,
		std::vector<PendingLevel>& pendingLevels,
		std::vector<PendingController>& pendingControllers,
		std::vector<PendingComponent>& pendingComponents,
		std::vector<ProjectStateData::PendingInputAction>& pendingInputActions,
	std::vector<std::string>& pendingGameGUIAssets,
	std::vector<ProjectStateData::PendingGameGUIAction>& pendingGameGUIActions,
	std::string& pendingActiveGameGUIAsset,
	std::string& pendingGameGUINavigationMode,
		RenderStateData& renderState,
		std::string& startupLevelName)
	{
		PendingLevel* currentLevel = nullptr;
		std::string line;

		while (std::getline(file, line))
		{
			BootLog::PumpDisplay();
			if (line.empty())
			{
				continue;
			}

			try
			{
				const std::vector<std::string> fields = ProjectStateFormat::SplitFields(line);
				if (fields.size() >= 12 && fields[0] == "scenesunlight")
				{
					for (PendingLevel& pendingLevel : pendingLevels)
					{
						if (pendingLevel.name != fields[1]) continue;
						pendingLevel.hasSunLight = true;
						pendingLevel.sunLight.direction = glm::vec3(std::stof(fields[2]), std::stof(fields[3]), std::stof(fields[4]));
						pendingLevel.sunLight.color = glm::vec3(std::stof(fields[5]), std::stof(fields[6]), std::stof(fields[7]));
						pendingLevel.sunLight.intensity = std::stof(fields[8]);
						pendingLevel.sunLight.ambient = std::stof(fields[9]);
						pendingLevel.sunLight.shadowsEnabled = fields[10] == "1" || fields[10] == "true" || fields[10] == "True";
						pendingLevel.sunLight.castsShadows = fields[11] == "1" || fields[11] == "true" || fields[11] == "True";
						if (fields.size() >= 13)
							pendingLevel.sunLight.name = fields[12];
						renderState.hasSceneLighting = true;
						break;
					}
					continue;
				}
				if (fields.size() >= 16 && fields[0] == "scenepointlight")
				{
					for (PendingLevel& pendingLevel : pendingLevels)
					{
						if (pendingLevel.name != fields[1]) continue;
						ProjectStateData::PointLightData pointLight;
						pointLight.position = glm::vec3(std::stof(fields[2]), std::stof(fields[3]), std::stof(fields[4]));
						pointLight.color = glm::vec3(std::stof(fields[5]), std::stof(fields[6]), std::stof(fields[7]));
						pointLight.intensity = std::stof(fields[8]);
						pointLight.ambient = std::stof(fields[9]);
						pointLight.radius = std::stof(fields[10]);
						pointLight.radiusFade = std::stof(fields[11]);
						pointLight.constant = std::stof(fields[12]);
						pointLight.linear = std::stof(fields[13]);
						pointLight.quadratic = std::stof(fields[14]);
						pointLight.castsShadows = fields[15] == "1" || fields[15] == "true" || fields[15] == "True";
						if (fields.size() >= 17)
							pointLight.name = fields[16];
						if (pendingLevel.pointLights.size() < static_cast<std::size_t>(LightingManager::MaxPointLights))
						{
							pendingLevel.pointLights.push_back(std::move(pointLight));
						}
						renderState.hasSceneLighting = true;
						break;
					}
					continue;
				}
				if (fields.size() >= 20 && fields[0] == "scenespotlight")
				{
					for (PendingLevel& pendingLevel : pendingLevels)
					{
						if (pendingLevel.name != fields[1]) continue;
						ProjectStateData::SpotLightData spotLight;
						spotLight.position = glm::vec3(std::stof(fields[2]), std::stof(fields[3]), std::stof(fields[4]));
						spotLight.direction = glm::vec3(std::stof(fields[5]), std::stof(fields[6]), std::stof(fields[7]));
						spotLight.color = glm::vec3(std::stof(fields[8]), std::stof(fields[9]), std::stof(fields[10]));
						spotLight.intensity = std::stof(fields[11]);
						spotLight.ambient = std::stof(fields[12]);
						spotLight.radius = std::stof(fields[13]);
						spotLight.radiusFade = std::stof(fields[14]);
						spotLight.innerAngle = std::stof(fields[15]);
						spotLight.outerAngle = std::stof(fields[16]);
						spotLight.constant = std::stof(fields[17]);
						spotLight.linear = std::stof(fields[18]);
						spotLight.quadratic = std::stof(fields[19]);
						if (fields.size() >= 21)
							spotLight.castsShadows = fields[20] == "1" || fields[20] == "true" || fields[20] == "True";
						if (fields.size() >= 22)
							spotLight.name = fields[21];
						if (pendingLevel.spotLights.size() < static_cast<std::size_t>(LightingManager::MaxSpotLights))
							pendingLevel.spotLights.push_back(std::move(spotLight));
						renderState.hasSceneLighting = true;
						break;
					}
					continue;
				}
				if ((fields.size() == 3 && fields[0] == "enginecamera") || (fields.size() >= 7 && fields[0] == "gamecamera") || (fields.size() >= 11 && fields[0] == "scenecamera") || (fields.size() >= 2 && fields[0] == "camerapath") || (fields.size() >= 4 && fields[0] == "camerapathsettings") || (fields.size() == 3 && fields[0] == "editorview") || (fields.size() >= 3 && fields[0] == "debugwindows") || ((fields.size() >= 8 && fields.size() <= 11) && fields[0] == "sunlight") || ((fields.size() >= 12 && fields.size() <= 16) && fields[0] == "pointlight") || ((fields.size() >= 19 && fields.size() <= 21) && fields[0] == "spotlight") || (fields.size() == 2 && fields[0] == "imguilayout"))
				{
					if (fields.size() == 3 && fields[0] == "enginecamera")
					{
						renderState.engineCameraMoveSpeed = std::stof(fields[1]);
						renderState.engineCameraLookSensitivity = std::stof(fields[2]);
					}
					else if (fields.size() >= 7 && fields[0] == "gamecamera")
					{
						renderState.gameCameraPosition = glm::vec3(std::stof(fields[1]), std::stof(fields[2]), std::stof(fields[3]));
						renderState.gameCameraFacing = glm::vec3(std::stof(fields[4]), std::stof(fields[5]), std::stof(fields[6]));
						if (fields.size() >= 8)
						{
							renderState.gameCameraRadius = std::stof(fields[7]);
						}
						if (fields.size() >= 9)
						{
							renderState.gameCameraYaw = std::stof(fields[8]);
						}
						if (fields.size() >= 10)
						{
							renderState.gameCameraPitch = std::stof(fields[9]);
						}
						if (fields.size() >= 11)
						{
							try
							{
								renderState.gameCameraTargetId = static_cast<unsigned int>(std::stoul(fields[10]));
								renderState.gameCameraHasTarget = renderState.gameCameraTargetId != 0;
							}
							catch (...)
							{
								renderState.gameCameraTargetId = 0;
								renderState.gameCameraHasTarget = false;
							}
						}
						if (fields.size() >= 12)
						{
							renderState.gameCameraColliderRadius = std::stof(fields[11]);
						}
					}
					else if (fields.size() >= 11 && fields[0] == "scenecamera")
					{
						ProjectStateData::RenderStateData::SceneCameraData camera;
						camera.sceneName = UnescapeField(fields[1]);
						camera.position = glm::vec3(std::stof(fields[2]), std::stof(fields[3]), std::stof(fields[4]));
						camera.facing = glm::vec3(std::stof(fields[5]), std::stof(fields[6]), std::stof(fields[7]));
						camera.followSharpness = std::stof(fields[8]);
						camera.samplesPerSegment = std::stoi(fields[9]);
						const std::size_t count = std::min<std::size_t>(std::stoul(fields[10]), 1000);
						const std::size_t stride = fields.size() >= 11 + count * 14 ? 14 : 12;
						if (fields.size() >= 11 + count * stride)
						{
							for (std::size_t i = 0; i < count; ++i)
							{
								const std::size_t offset = 11 + i * stride;
								CameraPathPoint point;
								point.position = glm::vec3(std::stof(fields[offset]), std::stof(fields[offset + 1]), std::stof(fields[offset + 2]));
								point.island = fields[offset + 3] == "1";
								point.triggerRadius = std::stof(fields[offset + 4]);
								point.triggerPosition = glm::vec3(std::stof(fields[offset + 5]), std::stof(fields[offset + 6]), std::stof(fields[offset + 7]));
								point.lookAtPlayer = fields[offset + 8] == "1";
								point.facing = glm::vec3(std::stof(fields[offset + 9]), std::stof(fields[offset + 10]), std::stof(fields[offset + 11]));
								if (stride >= 14)
								{
									point.timeSeconds = std::stof(fields[offset + 12]);
									const int interpolation = std::stoi(fields[offset + 13]);
									point.interpolation = interpolation == 1 ? CameraPathInterpolation::Linear : interpolation == 2 ? CameraPathInterpolation::Hold : CameraPathInterpolation::Smooth;
								}
								if (std::isfinite(point.position.x) && std::isfinite(point.position.y) && std::isfinite(point.position.z))
									camera.path.points.push_back(point);
							}
						}
						renderState.sceneCameras.push_back(std::move(camera));
					}
					else if (fields.size() >= 2 && fields[0] == "camerapath")
					{
						const std::size_t count = std::min<std::size_t>(std::stoul(fields[1]), 1000);
						const std::size_t stride = fields.size() >= 2 + count * 12
							? 12
							: (fields.size() >= 2 + count * 8
								? 8
							: (fields.size() >= 2 + count * 5
								? 5
								: (fields.size() >= 2 + count * 4 ? 4 : 3)));
						if (fields.size() >= 2 + count * stride)
						{
							renderState.cameraPath.points.clear();
							for (std::size_t i = 0; i < count; ++i)
							{
								const std::size_t offset = 2 + i * stride;
								CameraPathPoint point;
								point.position = glm::vec3(std::stof(fields[offset]), std::stof(fields[offset + 1]), std::stof(fields[offset + 2]));
								if (stride == 4)
								{
									point.island = fields[offset + 3] == "1" || fields[offset + 3] == "true" || fields[offset + 3] == "True";
								}
								else if (stride == 5)
								{
									point.island = fields[offset + 3] == "1" || fields[offset + 3] == "true" || fields[offset + 3] == "True";
									point.triggerRadius = std::stof(fields[offset + 4]);
									if (!std::isfinite(point.triggerRadius) || point.triggerRadius < 0.0f)
										point.triggerRadius = 90.0f;
									point.triggerPosition = point.position;
								}
								else if (stride == 8)
								{
									point.island = fields[offset + 3] == "1" || fields[offset + 3] == "true" || fields[offset + 3] == "True";
									point.triggerRadius = std::stof(fields[offset + 4]);
									point.triggerPosition = glm::vec3(
										std::stof(fields[offset + 5]),
										std::stof(fields[offset + 6]),
										std::stof(fields[offset + 7]));
									if (!std::isfinite(point.triggerRadius) || point.triggerRadius < 0.0f)
										point.triggerRadius = 90.0f;
									if (!std::isfinite(point.triggerPosition.x) || !std::isfinite(point.triggerPosition.y) || !std::isfinite(point.triggerPosition.z))
										point.triggerPosition = point.position;
								}
								else if (stride == 12)
								{
									point.island = fields[offset + 3] == "1" || fields[offset + 3] == "true" || fields[offset + 3] == "True";
									point.triggerRadius = std::stof(fields[offset + 4]);
									point.triggerPosition = glm::vec3(std::stof(fields[offset + 5]), std::stof(fields[offset + 6]), std::stof(fields[offset + 7]));
									point.lookAtPlayer = fields[offset + 8] == "1" || fields[offset + 8] == "true" || fields[offset + 8] == "True";
									point.facing = glm::vec3(std::stof(fields[offset + 9]), std::stof(fields[offset + 10]), std::stof(fields[offset + 11]));
								}
								else
								{
									point.triggerPosition = point.position;
								}
								if (std::isfinite(point.position.x) && std::isfinite(point.position.y) && std::isfinite(point.position.z))
									renderState.cameraPath.points.push_back(point);
							}
						}
					}
					else if (fields.size() >= 4 && fields[0] == "camerapathsettings")
					{
						renderState.pathedCameraFollowSharpness = std::stof(fields[1]);
						renderState.pathedCameraSamplesPerSegment = std::stoi(fields[2]);
						renderState.showCameraPath = fields[3] == "1" || fields[3] == "true" || fields[3] == "True";
					}
					else if (fields.size() == 3 && fields[0] == "editorview")
					{
						renderState.editorShowAxis = fields[1] == "1" || fields[1] == "true" || fields[1] == "True";
						renderState.editorShowGrid = fields[2] == "1" || fields[2] == "true" || fields[2] == "True";
					}
					else if (fields.size() >= 3 && fields[0] == "debugwindows")
					{
						renderState.debugShowLogWindow = fields[1] == "1" || fields[1] == "true" || fields[1] == "True";
						renderState.debugShowStatsWindow = fields[2] == "1" || fields[2] == "true" || fields[2] == "True";
						const auto readBool = [&fields](std::size_t index, bool fallback)
						{
							if (index >= fields.size()) return fallback;
							return fields[index] == "1" || fields[index] == "true" || fields[index] == "True";
						};
						renderState.showFileExplorer = readBool(3, renderState.showFileExplorer);
						renderState.showLevelWindow = readBool(4, renderState.showLevelWindow);
						renderState.showEntityWindow = readBool(5, renderState.showEntityWindow);
						renderState.showInputMapWindow = readBool(7, renderState.showInputMapWindow);
						renderState.showCameraWindow = readBool(8, renderState.showCameraWindow);
						renderState.showGameInputWindow = readBool(9, renderState.showGameInputWindow);
						renderState.showGameplayDiagnosticsWindow = readBool(10, renderState.showGameplayDiagnosticsWindow);
						renderState.showAnimationDiagnosticsWindow = readBool(11, renderState.showAnimationDiagnosticsWindow);
						renderState.showGameGUIDiagnosticsWindow = readBool(12, renderState.showGameGUIDiagnosticsWindow);
						renderState.profilerEnabled = readBool(13, renderState.profilerEnabled);
						renderState.showCameraCollisionDebug = readBool(14, renderState.showCameraCollisionDebug);
						renderState.showPhysicsDiagnosticsWindow = readBool(15, renderState.showPhysicsDiagnosticsWindow);
					}
					else if (fields.size() >= 8 && fields.size() <= 11 && fields[0] == "sunlight")
					{
						renderState.hasLegacyLighting = true;
						renderState.sunLight.direction = glm::vec3(std::stof(fields[1]), std::stof(fields[2]), std::stof(fields[3]));
						renderState.sunLight.color = glm::vec3(std::stof(fields[4]), std::stof(fields[5]), std::stof(fields[6]));
						renderState.sunLight.intensity = std::stof(fields[7]);
						if (fields.size() >= 9)
						{
							renderState.sunLight.ambient = std::stof(fields[8]);
						}
						if (fields.size() >= 10)
						{
							renderState.sunLight.shadowsEnabled = fields[9] == "1" || fields[9] == "true" || fields[9] == "True";
						}
						if (fields.size() >= 11)
						{
							renderState.sunLight.castsShadows = fields[10] == "1" || fields[10] == "true" || fields[10] == "True";
						}
					}
					else if (fields.size() >= 12 && fields.size() <= 16 && fields[0] == "pointlight")
					{
						renderState.hasLegacyLighting = true;
						RenderStateData::PointLightData pointLight;
						pointLight.position = glm::vec3(std::stof(fields[1]), std::stof(fields[2]), std::stof(fields[3]));
						pointLight.color = glm::vec3(std::stof(fields[4]), std::stof(fields[5]), std::stof(fields[6]));
						pointLight.intensity = std::stof(fields[7]);
						if (fields.size() >= 14)
						{
							pointLight.ambient = std::stof(fields[8]);
							pointLight.radius = std::stof(fields[9]);
							pointLight.radiusFade = std::stof(fields[10]);
							pointLight.constant = std::stof(fields[11]);
							pointLight.linear = std::stof(fields[12]);
							pointLight.quadratic = std::stof(fields[13]);
							if (fields.size() >= 15)
							{
								pointLight.castsShadows = fields[14] == "1" || fields[14] == "true" || fields[14] == "True";
							}
							if (fields.size() >= 16)
								pointLight.name = fields[15];
						}
						else
						{
							pointLight.radius = std::stof(fields[8]);
							if (fields.size() == 13)
							{
								pointLight.radiusFade = std::stof(fields[9]);
								pointLight.constant = std::stof(fields[10]);
								pointLight.linear = std::stof(fields[11]);
								pointLight.quadratic = std::stof(fields[12]);
							}
							else
							{
								pointLight.constant = std::stof(fields[9]);
								pointLight.linear = std::stof(fields[10]);
								pointLight.quadratic = std::stof(fields[11]);
							}
						}
						renderState.pointLights.push_back(std::move(pointLight));
					}
					else if (fields.size() >= 19 && fields.size() <= 21 && fields[0] == "spotlight")
					{
						renderState.hasLegacyLighting = true;
						RenderStateData::SpotLightData spotLight;
						spotLight.position = glm::vec3(std::stof(fields[1]), std::stof(fields[2]), std::stof(fields[3]));
						spotLight.direction = glm::vec3(std::stof(fields[4]), std::stof(fields[5]), std::stof(fields[6]));
						spotLight.color = glm::vec3(std::stof(fields[7]), std::stof(fields[8]), std::stof(fields[9]));
						spotLight.intensity = std::stof(fields[10]);
						spotLight.ambient = std::stof(fields[11]);
						spotLight.radius = std::stof(fields[12]);
						spotLight.radiusFade = std::stof(fields[13]);
						spotLight.innerAngle = std::stof(fields[14]);
						spotLight.outerAngle = std::stof(fields[15]);
						spotLight.constant = std::stof(fields[16]);
						spotLight.linear = std::stof(fields[17]);
						spotLight.quadratic = std::stof(fields[18]);
						if (fields.size() >= 20)
							spotLight.castsShadows = fields[19] == "1" || fields[19] == "true" || fields[19] == "True";
						if (fields.size() >= 21)
							spotLight.name = fields[20];
						if (renderState.spotLights.size() < static_cast<std::size_t>(LightingManager::MaxSpotLights))
							renderState.spotLights.push_back(std::move(spotLight));
					}
					else if (fields.size() == 2 && fields[0] == "imguilayout")
					{
						renderState.imguiLayout = ProjectStateFormat::HexDecode(fields[1]);
					}
					continue;
				}

		if (fields.size() == 2 && fields[0] == "startuplevel")
		{
			startupLevelName = ProjectStateFormat::UnescapeField(fields[1]);
			continue;
		}

		if (fields.size() >= 3 && fields[0] == "inputaction")
		{
			try
			{
				ProjectStateData::PendingInputAction action;
				action.name = ProjectStateFormat::UnescapeField(fields[1]);
				const std::size_t bindingCount = static_cast<std::size_t>(std::stoul(fields[2]));
				std::size_t index = 3;
				for (std::size_t i = 0; i < bindingCount; ++i)
				{
					ProjectStateData::PendingInputAction::InputBindingData binding;
					if (!DeserializeInputBinding(fields, index, binding))
					{
						break;
					}
					action.bindings.push_back(binding);
				}
				pendingInputActions.push_back(std::move(action));
			}
			catch (...)
			{
			}
			continue;
		}

		if (fields.size() == 2 && fields[0] == "scenecontext")
		{
			const std::string sceneName = ProjectStateFormat::UnescapeField(fields[1]);
			currentLevel = nullptr;
			for (auto& pendingLevel : pendingLevels)
			{
				if (pendingLevel.name == sceneName)
				{
					currentLevel = &pendingLevel;
					break;
				}
			}
			continue;
		}

		if (fields.size() >= 3 && fields[0] == "cutscene")
		{
			const std::string sceneName = ProjectStateFormat::UnescapeField(fields[1]);
			for (auto& pendingLevel : pendingLevels)
			{
				if (pendingLevel.name == sceneName)
				{
					pendingLevel.cutscene.duration = std::max(0.1f, std::stof(fields[2]));
					break;
				}
			}
			continue;
		}

		if (fields.size() >= 10 && fields[0] == "cutsceneanim")
		{
			const std::string sceneName = ProjectStateFormat::UnescapeField(fields[1]);
			for (auto& pendingLevel : pendingLevels)
			{
				if (pendingLevel.name != sceneName)
				{
					continue;
				}
				CutsceneAnimationTrack track;
				track.entityId = static_cast<unsigned int>(std::stoul(fields[2]));
				// Resolve legacy absolute paths as well as the portable paths written
				// by the serializer. CutsceneAnimator compares this to the model's
				// animation source names.
				track.animationName = ProjectStateFormat::ResolveSourcePath(projectPath, fields[3]).string();
				track.startTime = std::max(0.0f, std::stof(fields[4]));
				track.duration = std::max(0.01f, std::stof(fields[5]));
				track.speed = std::max(0.01f, std::stof(fields[6]));
				track.blendIn = std::max(0.0f, std::stof(fields[7]));
				track.blendOut = std::max(0.0f, std::stof(fields[8]));
				track.loop = fields[9] == "1" || fields[9] == "true";
				pendingLevel.cutscene.animationTracks.push_back(std::move(track));
				break;
			}
			continue;
		}

		if (fields.size() >= 26 && fields[0] == "sceneweather")
		{
			const std::string sceneName = ProjectStateFormat::UnescapeField(fields[1]);
			for (PendingLevel& pendingLevel : pendingLevels)
			{
				if (pendingLevel.name != sceneName) continue;
				WeatherSettings& weather = pendingLevel.weather;
				weather.enabled = fields[2] == "1";
				weather.type = static_cast<WeatherType>(std::clamp(
					std::stoi(fields[3]), 0, static_cast<int>(WeatherType::Count) - 1));
				weather.density = std::stof(fields[4]);
				weather.fallSpeed = std::stof(fields[5]);
				weather.windVelocity = {std::stof(fields[6]), std::stof(fields[7])};
				weather.velocitySpread = std::stof(fields[8]);
				weather.gravity = {std::stof(fields[9]), std::stof(fields[10]), std::stof(fields[11])};
				weather.spawnHeightAboveCamera = std::stof(fields[12]);
				weather.fallDistanceBelowCamera = std::stof(fields[13]);
				weather.coverageDepth = std::stof(fields[14]);
				weather.minimumNearWidth = std::stof(fields[15]);
				weather.startSize = std::stof(fields[16]);
				weather.endSize = std::stof(fields[17]);
				const std::size_t colorOffset = fields.size() >= 30 ? 4u : (fields.size() >= 29 ? 3u : 0u);
				if (colorOffset != 0u)
				{
					weather.splashesEnabled = fields[18] == "1";
					weather.groundHeight = std::stof(fields[19]);
					weather.splashSize = std::stof(fields[20]);
					if (colorOffset == 4u)
						weather.splashDensity = std::stof(fields[21]);
				}
				weather.startColor = {std::stof(fields[18 + colorOffset]), std::stof(fields[19 + colorOffset]), std::stof(fields[20 + colorOffset]), std::stof(fields[21 + colorOffset])};
				weather.endColor = {std::stof(fields[22 + colorOffset]), std::stof(fields[23 + colorOffset]), std::stof(fields[24 + colorOffset]), std::stof(fields[25 + colorOffset])};
				if (fields.size() >= 32)
				{
					weather.splashBrightness = std::stof(fields[30]);
					weather.splashOpacity = std::stof(fields[31]);
				}
				else if (fields.size() >= 31)
					weather.splashOpacity = std::stof(fields[30]);
				if (fields.size() >= 33)
					weather.splashFrameDuration = std::stof(fields[32]);
				if (fields.size() >= 34)
					weather.splashTexturePath = ProjectStateFormat::UnescapeField(fields[33]);
				break;
			}
			continue;
		}

		if (fields.size() >= 2 && fields[0] == "sceneweatherground")
		{
			const std::string sceneName = ProjectStateFormat::UnescapeField(fields[1]);
			for (PendingLevel& pendingLevel : pendingLevels)
			{
				if (pendingLevel.name != sceneName) continue;
				pendingLevel.weather.groundEntityIds.clear();
				for (std::size_t index = 2; index < fields.size(); ++index)
					pendingLevel.weather.groundEntityIds.push_back(static_cast<unsigned int>(std::stoul(fields[index])));
				break;
			}
			continue;
		}

		if (fields.size() >= 5 && fields[0] == "cutscenesound")
		{
			const std::string sceneName = ProjectStateFormat::UnescapeField(fields[1]);
			for (auto& pendingLevel : pendingLevels)
			{
				if (pendingLevel.name != sceneName)
					continue;
				CutsceneSoundEvent event;
				event.soundPath = ProjectStateFormat::ResolveSourcePath(projectPath, fields[2]).string();
				event.startTime = std::max(0.0f, std::stof(fields[3]));
				event.volume = std::clamp(std::stof(fields[4]), 0.0f, 100.0f);
				pendingLevel.cutscene.soundEvents.push_back(std::move(event));
				break;
			}
			continue;
		}

		if (fields.size() >= 18 && fields[0] == "levelcollider")
		{
			if (!currentLevel) return false;
			try
			{
				PendingLevel::PendingLevelCollider collider;
				collider.name = ProjectStateFormat::UnescapeField(fields[1]);
				collider.shape = std::stoi(fields[2]);
				collider.position = glm::vec3(std::stof(fields[3]), std::stof(fields[4]), std::stof(fields[5]));
				collider.rotation = glm::vec3(std::stof(fields[6]), std::stof(fields[7]), std::stof(fields[8]));
				collider.scale = glm::vec3(std::stof(fields[9]), std::stof(fields[10]), std::stof(fields[11]));
				collider.radius = std::stof(fields[12]);
				collider.height = std::stof(fields[13]);
				collider.layer = static_cast<unsigned int>(std::stoul(fields[14]));
				collider.mask = static_cast<unsigned int>(std::stoul(fields[15]));
				collider.trigger = fields[16] == "1" || fields[16] == "true";
				collider.debugVisible = fields[17] == "1" || fields[17] == "true";
				currentLevel->levelColliders.push_back(std::move(collider));
			}
			catch (...)
			{
				return false;
			}
			continue;
		}

		if (fields.size() == 2 && fields[0] == "gameguiasset")
		{
			pendingGameGUIAssets.push_back(ProjectStateFormat::UnescapeField(fields[1]));
			continue;
		}

		if (fields.size() == 4 && fields[0] == "gameguinewgame")
		{
			// SplitFields has already removed field escaping at this point.
			ProjectStateData::PendingGameGUIAction action;
			action.assetName = fields[1];
			action.widgetName = fields[2];
			action.launchLevel = fields[3];
			pendingGameGUIActions.push_back(std::move(action));
			continue;
		}

		if (fields.size() == 2 && fields[0] == "gameguiactive")
		{
			pendingActiveGameGUIAsset = ProjectStateFormat::UnescapeField(fields[1]);
			continue;
		}

		if (fields.size() == 2 && fields[0] == "gameguinavigationmode")
		{
			pendingGameGUINavigationMode = ProjectStateFormat::UnescapeField(fields[1]);
			continue;
		}

		ComponentRecordLayout componentLayout;
		if (ReadComponentRecordLayout(fields, componentLayout))
		{
			if (!currentLevel)
			{
				return false;
			}

					const std::string& componentType = fields[componentLayout.typeIndex];
					const std::filesystem::path sourcePath = ProjectStateFormat::ResolveSourcePath(projectPath, fields[1]);
					if (componentType == "controller" || componentType == "playercontroller" || componentType == "aicontroller")
					{
						if (fields.size() <= componentLayout.dataIndex)
						{
							return false;
						}

						PendingController controller;
						controller.sourcePath = sourcePath;
						controller.entityId = componentLayout.entityId;
						controller.moveSpeed = std::stof(fields[componentLayout.dataIndex]);
						controller.levelName = currentLevel->name;
						controller.playerControlled = componentType == "playercontroller";
						controller.aiControlled = componentType == "aicontroller" || componentType == "enemy";
						if (componentLayout.entityId != 0)
						{
							if (controller.playerControlled && fields.size() > componentLayout.dataIndex + 1)
							{
								controller.turnSpeed = std::stof(fields[componentLayout.dataIndex + 1]);
							}
							if (controller.aiControlled)
							{
								if (fields.size() > componentLayout.dataIndex + 1) controller.detectionRange = std::stof(fields[componentLayout.dataIndex + 1]);
								if (fields.size() > componentLayout.dataIndex + 2) controller.attackRange = std::stof(fields[componentLayout.dataIndex + 2]);
								if (fields.size() > componentLayout.dataIndex + 3) controller.attackCooldown = std::stof(fields[componentLayout.dataIndex + 3]);
								if (fields.size() > componentLayout.dataIndex + 4) controller.turnSpeed = std::stof(fields[componentLayout.dataIndex + 4]);
							}
						}
						pendingControllers.push_back(std::move(controller));
						continue;
					}

					PendingComponent component;
					component.sourcePath = sourcePath;
					component.entityId = componentLayout.entityId;
					component.levelName = currentLevel->name;
					component.type = componentType;

					if (componentType == "enemy" || componentType == "aicontroller")
					{
						pendingComponents.push_back(std::move(component));
						continue;
					}

					if (componentType == "gamecomponent")
					{
						if (fields.size() <= componentLayout.dataIndex)
						{
							return false;
						}
						component.componentClassName = ProjectStateFormat::UnescapeField(fields[componentLayout.dataIndex]);
						const bool baseTriggerSphere = component.componentClassName == "TriggerSphere";
						const std::size_t triggerDataIndex = baseTriggerSphere
							? componentLayout.dataIndex + 1 : componentLayout.dataIndex + 2;
						const bool customTriggerSphere = !baseTriggerSphere
							&& fields.size() > componentLayout.dataIndex + 1
							&& fields[componentLayout.dataIndex + 1] == "triggersphere";
						if (baseTriggerSphere || customTriggerSphere)
						{
							if (fields.size() > triggerDataIndex) component.triggerRadius = std::stof(fields[triggerDataIndex]);
							if (fields.size() > triggerDataIndex + 1) component.triggerEnabled = fields[triggerDataIndex + 1] == "1";
							if (fields.size() > triggerDataIndex + 5
								&& fields[triggerDataIndex + 2] == "offset")
							{
								component.triggerPositionOffset.x = std::stof(fields[triggerDataIndex + 3]);
								component.triggerPositionOffset.y = std::stof(fields[triggerDataIndex + 4]);
								component.triggerPositionOffset.z = std::stof(fields[triggerDataIndex + 5]);
							}
							for (std::size_t marker = triggerDataIndex + 2; marker + 1 < fields.size(); ++marker)
								if (fields[marker] == "promptwidget")
								{
									component.triggerPromptWidgetName = ProjectStateFormat::UnescapeField(fields[marker + 1]);
									break;
								}
							bool hasTriggerModes = false;
							for (std::size_t marker = triggerDataIndex + 2; marker + 1 < fields.size(); ++marker)
								if (fields[marker] == "triggermodes")
								{
									try { component.triggerModes = std::max(0, std::stoi(fields[marker + 1])); }
									catch (...) { component.triggerModes = 0; }
									hasTriggerModes = true;
									break;
								}
							if (!hasTriggerModes)
								for (std::size_t marker = triggerDataIndex + 2; marker + 1 < fields.size(); ++marker)
									if (fields[marker] == "triggermode")
									{
										try
										{
											const int legacyMode = std::clamp(std::stoi(fields[marker + 1]), 0, 2);
											component.triggerModes = 1 << legacyMode;
										}
										catch (...) { component.triggerModes = 1; }
										break;
									}
							for (std::size_t marker = triggerDataIndex + 2; marker + 1 < fields.size(); ++marker)
								if (fields[marker] == "triggerattachsocket")
								{
									component.triggerAttachSocketName = ProjectStateFormat::UnescapeField(fields[marker + 1]);
									break;
								}
				for (std::size_t marker = triggerDataIndex + 2; marker + 1 < fields.size(); ++marker)
				{
					if (fields[marker] == "triggerfilter")
						component.triggerActorFilterEnabled = fields[marker + 1] == "1";
					else if (fields[marker] == "triggeractor")
						component.triggerActorNames.push_back(
							ProjectStateFormat::UnescapeField(fields[marker + 1]));
				}
						}
						else if (component.componentClassName == "Sounds")
						{
							std::size_t index = componentLayout.dataIndex + 1;
							const auto stateCount = std::stoul(fields.at(index++));
							for (std::size_t i = 0; i < stateCount; ++i)
							{
								const std::string state = ProjectStateFormat::UnescapeField(fields.at(index++));
								const auto eventCount = std::stoul(fields.at(index++));
								for (std::size_t j = 0; j < eventCount; ++j)
								{
									PendingComponent::EntityStateData::SoundEventData event;
									event.soundName = ProjectStateFormat::UnescapeField(fields.at(index++));
									event.frame = std::stof(fields.at(index++));
									event.volume = std::stof(fields.at(index++));
									event.randomSample = fields.at(index++) == "1";
									component.soundEvents.emplace_back(state, std::move(event));
								}
							}
						}
						else if (component.componentClassName == "Hitbox")
						{
							if (fields.size() > componentLayout.dataIndex + 1) component.hitboxShape = std::stoi(fields[componentLayout.dataIndex + 1]);
							if (fields.size() > componentLayout.dataIndex + 2) component.hitboxRadius = std::stof(fields[componentLayout.dataIndex + 2]);
							if (fields.size() > componentLayout.dataIndex + 3) component.hitboxBoneName = ProjectStateFormat::UnescapeField(fields[componentLayout.dataIndex + 3]);
							if (fields.size() > componentLayout.dataIndex + 4) component.hitboxDrawEnabled = fields[componentLayout.dataIndex + 4] == "1";
							if (fields.size() > componentLayout.dataIndex + 5) component.hitboxDamage = std::stof(fields[componentLayout.dataIndex + 5]);
							if (fields.size() > componentLayout.dataIndex + 6) component.hitboxActiveStart = std::stof(fields[componentLayout.dataIndex + 6]);
							if (fields.size() > componentLayout.dataIndex + 7) component.hitboxActiveEnd = std::stof(fields[componentLayout.dataIndex + 7]);
						}
						else if (component.componentClassName == "Pickup")
						{
							if (fields.size() > componentLayout.dataIndex + 1)
								component.pickupEnabled = fields[componentLayout.dataIndex + 1] == "1";
							for (std::size_t marker = componentLayout.dataIndex + 2; marker + 1 < fields.size(); ++marker)
							{
								if (fields[marker] == "socket")
									component.pickupSocketName = ProjectStateFormat::UnescapeField(fields[marker + 1]);
								else if (fields[marker] == "offset" && marker + 3 < fields.size())
									component.pickupPositionOffset = glm::vec3(std::stof(fields[marker + 1]),
										std::stof(fields[marker + 2]), std::stof(fields[marker + 3]));
								else if (fields[marker] == "rotation" && marker + 3 < fields.size())
									component.pickupRotationOffset = glm::vec3(std::stof(fields[marker + 1]),
										std::stof(fields[marker + 2]), std::stof(fields[marker + 3]));
							}
						}
						else if (component.componentClassName == "Health")
						{
							if (fields.size() > componentLayout.dataIndex + 1) component.healthMax = std::stof(fields[componentLayout.dataIndex + 1]);
						}
						else if (component.componentClassName == "CharacterEditor")
						{
							const std::size_t data = componentLayout.dataIndex + 1;
			if (fields.size() > data + 2 && fields[data] == "offset")
				component.characterEditorPlayerOffset = { std::stof(fields[data + 1]), std::stof(fields[data + 2]) };
			if (fields.size() > data + 6 && fields[data + 3] == "camera")
				component.characterEditorCameraPosition = { std::stof(fields[data + 4]), std::stof(fields[data + 5]), std::stof(fields[data + 6]) };
			if (fields.size() > data + 10 && fields[data + 7] == "rotation")
				component.characterEditorCameraRotation = { std::stof(fields[data + 8]), std::stof(fields[data + 9]), std::stof(fields[data + 10]) };
			if (fields.size() > data + 11) component.characterEditorShowPositionSphere = fields[data + 11] == "1";
			if (fields.size() > data + 12) component.characterEditorShowCameraSphere = fields[data + 12] == "1";
			if (fields.size() > data + 13) component.characterEditorPreviewEnabled = fields[data + 13] == "1";
						}
						else if (component.componentClassName == "PlayerAttack")
						{
							if (fields.size() > componentLayout.dataIndex + 1) component.attackInstanceName = ProjectStateFormat::UnescapeField(fields[componentLayout.dataIndex + 1]);
							if (fields.size() > componentLayout.dataIndex + 2) component.attackInstanceSpeed = std::stof(fields[componentLayout.dataIndex + 2]);
							if (fields.size() > componentLayout.dataIndex + 5)
							{
								component.attackInstanceOffset.x = std::stof(fields[componentLayout.dataIndex + 3]);
								component.attackInstanceOffset.y = std::stof(fields[componentLayout.dataIndex + 4]);
								component.attackInstanceOffset.z = std::stof(fields[componentLayout.dataIndex + 5]);
							}
							if (fields.size() > componentLayout.dataIndex + 6) component.attackInstanceBoneName = ProjectStateFormat::UnescapeField(fields[componentLayout.dataIndex + 6]);
							if (fields.size() > componentLayout.dataIndex + 7) component.attackDrawInstance = fields[componentLayout.dataIndex + 7] == "1";
							if (fields.size() > componentLayout.dataIndex + 9
								&& fields[componentLayout.dataIndex + 8] == "launchframe")
								component.attackLaunchFrame = std::max(0, std::stoi(fields[componentLayout.dataIndex + 9]));
							if (fields.size() > componentLayout.dataIndex + 11
								&& fields[componentLayout.dataIndex + 10] == "targetinstance")
							{
								component.attackTargetInstanceName = ProjectStateFormat::UnescapeField(fields[componentLayout.dataIndex + 11]);
								if (fields.size() > componentLayout.dataIndex + 12)
									component.attackTargetBoneName = ProjectStateFormat::UnescapeField(fields[componentLayout.dataIndex + 12]);
							}
						}
						else if (component.componentClassName == "ParticleSystem")
						{
							const std::size_t index = componentLayout.dataIndex + 1;
							if (fields.size() > index) component.particleEmissionRate = std::stof(fields[index]);
							if (fields.size() > index + 1) component.particleMaxParticles = std::stoi(fields[index + 1]);
							if (fields.size() > index + 2) component.particleLifetime = std::stof(fields[index + 2]);
							if (fields.size() > index + 3) component.particleSize = std::stof(fields[index + 3]);
							if (fields.size() > index + 6) component.particleInitialVelocity = glm::vec3(std::stof(fields[index + 4]), std::stof(fields[index + 5]), std::stof(fields[index + 6]));
							if (fields.size() > index + 9) component.particleGravity = glm::vec3(std::stof(fields[index + 7]), std::stof(fields[index + 8]), std::stof(fields[index + 9]));
							if (fields.size() > index + 13) component.particleStartColor = glm::vec4(std::stof(fields[index + 10]), std::stof(fields[index + 11]), std::stof(fields[index + 12]), std::stof(fields[index + 13]));
							if (fields.size() > index + 17) component.particleEndColor = glm::vec4(std::stof(fields[index + 14]), std::stof(fields[index + 15]), std::stof(fields[index + 16]), std::stof(fields[index + 17]));
							if (fields.size() > index + 18) component.particleLooping = fields[index + 18] == "1";
							component.particleEndSize = component.particleSize;
							if (fields.size() > index + 19) component.particleEndSize = std::stof(fields[index + 19]);
							if (fields.size() > index + 20) component.particleVelocitySpread = std::stof(fields[index + 20]);
							if (fields.size() > index + 21) component.particleRadialSpeed = std::stof(fields[index + 21]);
							if (fields.size() > index + 22) component.particleEmissionShape = std::clamp(std::stoi(fields[index + 22]), 0, 2);
							if (fields.size() > index + 23) component.particleEmissionRadius = std::stof(fields[index + 23]);
							if (fields.size() > index + 26) component.particleEmissionBoxExtents = glm::vec3(std::stof(fields[index + 24]), std::stof(fields[index + 25]), std::stof(fields[index + 26]));
							if (fields.size() > index + 27) component.particleBlendMode = std::clamp(std::stoi(fields[index + 27]), 0, 1);
							if (fields.size() > index + 28) component.particleSimulationSpace = std::clamp(std::stoi(fields[index + 28]), 0, 1);
							if (fields.size() > index + 29) component.particlePreset = std::clamp(
								std::stoi(fields[index + 29]), 0, static_cast<int>(ParticlePreset::Count) - 1);
						}
						if (component.componentClassName.empty())
						{
							return false;
						}
						pendingComponents.push_back(std::move(component));
						continue;
					}

					if (componentType == "entitystate")
					{
						if (fields.size() < componentLayout.dataIndex + 2)
						{
							return false;
						}

						component.initialState = ProjectStateFormat::UnescapeField(fields[componentLayout.dataIndex]);
						const std::size_t dataStart = componentLayout.dataIndex + 1;
						EntityStateParseResult parsed = ParseEntityStateComponent(fields, dataStart);
						if (!parsed.valid)
						{
							Root::Current().Debugger().LogTagged(Debug::Severity::Warning, "ProjectLoad", "Skipping malformed entitystate component on entity id " + std::to_string(componentLayout.entityId));
							continue;
						}

						component.entityStateStates = std::move(parsed.states);
						component.entityStateTransitions = std::move(parsed.transitions);
						for (std::size_t i = parsed.nextIndex; i < fields.size(); ++i)
						{
							if (fields[i] == "keepempty") component.keepEmptyEntityStateMachine = true;
							if (fields[i] == "separatemedia") component.hasSeparateMedia = true;
						}
						pendingComponents.push_back(std::move(component));
						continue;
					}
				}

				if (fields.size() >= 2 && fields[0] == "Scene")
				{
					PendingLevel Scene;
					Scene.name = ProjectStateFormat::UnescapeField(fields[1]);
					if (Scene.name.empty())
					{
						Scene.name = "Scene";
					}
					if (fields.size() >= 3)
					{
						Scene.active = fields[2] == "1" || fields[2] == "true" || fields[2] == "True";
					}
					if (fields.size() >= 4)
					{
						Scene.isCutscene = fields[3] == "cutscene";
					}
					if (fields.size() >= 5)
					{
						Scene.isMainMenu = fields[4] == "1" || fields[4] == "true" || fields[4] == "True";
					}
					if (fields.size() >= 6)
						Scene.musicPath = ProjectStateFormat::UnescapeField(fields[5]);
					if (fields.size() >= 7)
						Scene.musicVolume = std::stof(fields[6]);
					pendingLevels.push_back(std::move(Scene));
					currentLevel = &pendingLevels.back();
					continue;
				}

				if (fields.size() < 11 || fields[0] != "object")
				{
					continue;
				}

				if (!currentLevel)
				{
					return false;
				}

				PendingLevel::PendingObject object;
				object.sourcePath = ProjectStateFormat::ResolveSourcePath(projectPath, fields[1]);
				if (fields.size() >= 18)
					object.name = ProjectStateFormat::UnescapeField(fields[17]);
				if (fields.size() >= 19)
					object.rigidBody = fields[18] == "1" || fields[18] == "true" || fields[18] == "True";
				bool hasRigidBodyPreset = false;
				for (std::size_t marker = 0; marker + 1 < fields.size(); ++marker)
					if (fields[marker] == "rigidbodypreset")
					{
						try { object.rigidBodyPreset = std::clamp(std::stoi(fields[marker + 1]), 0, 4); }
						catch (...) { object.rigidBodyPreset = 0; }
						hasRigidBodyPreset = true;
						break;
					}
				// Older project files stored an unconstrained damping/friction value.
				// Convert it to the nearest useful preset when no preset is present.
				if (!hasRigidBodyPreset)
					for (std::size_t marker = 0; marker + 1 < fields.size(); ++marker)
						if (fields[marker] == "friction" || fields[marker] == "lineardamping")
						{
							float legacyFriction = 0.0f;
							try { legacyFriction = std::max(0.0f, std::stof(fields[marker + 1])); }
							catch (...) {}
							object.rigidBodyPreset = legacyFriction <= 0.001f ? 3
								: legacyFriction <= 1.0f ? 0 : 2;
							break;
						}
				for (std::size_t marker = 0; marker + 1 < fields.size(); ++marker)
					if (fields[marker] == "rollingpreset")
					{
						try { object.rollingPreset = std::clamp(std::stoi(fields[marker + 1]), 0, 3); }
						catch (...) { object.rollingPreset = 0; }
						break;
					}
				for (std::size_t marker = 0; marker + 1 < fields.size(); ++marker)
					if (fields[marker] == "basecollider")
					{
						object.useBaseMeshCollider = fields[marker + 1] == "1" || fields[marker + 1] == "true" || fields[marker + 1] == "True";
						break;
					}
				for (std::size_t marker = 0; marker + 1 < fields.size(); ++marker)
					if (fields[marker] == "capsuleradius")
					{
						try { object.capsuleRadiusOverride = std::max(0.0f, std::stof(fields[marker + 1])); }
						catch (...) { object.capsuleRadiusOverride = 0.0f; }
						break;
					}
				for (std::size_t marker = 0; marker + 1 < fields.size(); ++marker)
					if (fields[marker] == "sphereradius")
					{
						try { object.sphereRadiusOverride = std::max(0.0f, std::stof(fields[marker + 1])); }
						catch (...) { object.sphereRadiusOverride = 0.0f; }
						break;
					}
				object.position = glm::vec3(std::stof(fields[2]), std::stof(fields[3]), std::stof(fields[4]));
				object.rotation = glm::vec3(std::stof(fields[5]), std::stof(fields[6]), std::stof(fields[7]));
				object.scale = glm::vec3(std::stof(fields[8]), std::stof(fields[9]), std::stof(fields[10]));
				if (fields.size() >= 12)
				{
					try
					{
						object.id = static_cast<unsigned int>(std::stoul(fields[11]));
					}
					catch (...)
					{
						object.id = 0;
					}
				}
				if (fields.size() >= 13)
				{
					const std::size_t physicsOffset = fields.size() >= 17 ? 1 : 0;
					object.blocksCollision = physicsOffset == 1
						? fields[12] == "1" || fields[12] == "true" || fields[12] == "True" : true;
					object.ignoreCameraCollision = fields[12 + physicsOffset] == "1" || fields[12 + physicsOffset] == "true" || fields[12 + physicsOffset] == "True";
				}
				if (fields.size() >= 13 + (fields.size() >= 17 ? 1 : 0))
				{
					const std::size_t physicsOffset = fields.size() >= 17 ? 1 : 0;
					object.showPhysicsBoundingBox = fields[13 + physicsOffset] == "1" || fields[13 + physicsOffset] == "true" || fields[13 + physicsOffset] == "True";
				}
				if (fields.size() >= 14 + (fields.size() >= 17 ? 1 : 0))
				{
					try
					{
						const std::size_t physicsOffset = fields.size() >= 17 ? 1 : 0;
						const int colliderShape = std::stoi(fields[14 + physicsOffset]);
						object.physicsColliderShape = std::clamp(colliderShape, 0, 3);
					}
					catch (...)
					{
						object.physicsColliderShape = 0;
					}
				}
				if (fields.size() >= 15 + (fields.size() >= 17 ? 1 : 0))
				{
					const std::size_t physicsOffset = fields.size() >= 17 ? 1 : 0;
					object.blocksCameraView =
						fields[15 + physicsOffset] == "1" ||
						fields[15 + physicsOffset] == "true" ||
						fields[15 + physicsOffset] == "True";
				}
				for (std::size_t marker = 0; marker + 2 < fields.size(); ++marker)
				{
					if (fields[marker] == "skeletalsockets" || fields[marker] == "skeletalsocketsv2"
						|| fields[marker] == "skeletalsocketsv3")
					{
						try
						{
							const std::size_t savedCount = std::stoul(fields[marker + 1]);
							const std::size_t availableFields = fields.size() - marker - 2;
							const bool hasWorldAndLocalOffsets = fields[marker] == "skeletalsocketsv2" || fields[marker] == "skeletalsocketsv3";
							const bool hasRotationGizmo = fields[marker] == "skeletalsocketsv3";
							const std::size_t stride = hasRotationGizmo ? 19 : hasWorldAndLocalOffsets ? 18
								: savedCount > 0 && availableFields >= savedCount * 12 ? 12
								: savedCount > 0 && availableFields >= savedCount * 10 ? 10 : 9;
							const std::size_t count = std::min<std::size_t>(savedCount, availableFields / stride);
							for (std::size_t index = 0; index < count; ++index)
							{
								const std::size_t offset = marker + 2 + index * stride;
								ProjectStateData::PendingLevel::PendingObject::SkeletalSocketData socket;
								socket.name = ProjectStateFormat::UnescapeField(fields[offset]);
								socket.boneName = ProjectStateFormat::UnescapeField(fields[offset + 1]);
								const glm::vec3 legacyPosition(std::stof(fields[offset + 2]), std::stof(fields[offset + 3]), std::stof(fields[offset + 4]));
								const glm::vec3 legacyRotation(std::stof(fields[offset + 5]), std::stof(fields[offset + 6]), std::stof(fields[offset + 7]));
								if (stride == 18)
								{
									socket.localPosition = legacyPosition;
									socket.localRotation = legacyRotation;
									socket.worldPosition = glm::vec3(std::stof(fields[offset + 8]), std::stof(fields[offset + 9]), std::stof(fields[offset + 10]));
									socket.worldRotation = glm::vec3(std::stof(fields[offset + 11]), std::stof(fields[offset + 12]), std::stof(fields[offset + 13]));
									socket.previewAssetPath = ProjectStateFormat::UnescapeField(fields[offset + 14]);
									socket.previewPickupEntityId = static_cast<unsigned int>(std::stoul(fields[offset + 15]));
									socket.gizmoEnabled = std::stoi(fields[offset + 16]) != 0;
									socket.worldSpace = std::stoi(fields[offset + 17]) != 0;
									if (stride == 19)
										socket.rotationGizmoEnabled = std::stoi(fields[offset + 18]) != 0;
								}
								else
								{
									socket.previewAssetPath = ProjectStateFormat::UnescapeField(fields[offset + 8]);
									if (stride == 10)
										socket.previewPickupEntityId = static_cast<unsigned int>(std::stoul(fields[offset + 9]));
									if (stride == 12)
									{
										socket.previewPickupEntityId = static_cast<unsigned int>(std::stoul(fields[offset + 9]));
										socket.gizmoEnabled = std::stoi(fields[offset + 10]) != 0;
										socket.worldSpace = std::stoi(fields[offset + 11]) != 0;
									}
									if (socket.worldSpace)
									{
										socket.worldPosition = legacyPosition;
										socket.worldRotation = legacyRotation;
									}
									else
									{
										socket.localPosition = legacyPosition;
										socket.localRotation = legacyRotation;
									}
								}
								object.skeletalSockets.push_back(std::move(socket));
							}
						}
						catch (...) { object.skeletalSockets.clear(); }
						continue;
					}
					if (fields[marker] == "submeshcomponent")
					{
						try
						{
							object.isSubmeshComponentEntity = true;
							object.submeshComponentParentId = static_cast<unsigned int>(std::stoul(fields[marker + 1]));
							object.submeshComponentIndex = std::stoi(fields[marker + 2]);
						}
						catch (...)
						{
							object.isSubmeshComponentEntity = false;
							object.submeshComponentParentId = 0;
							object.submeshComponentIndex = -1;
						}
						continue;
					}
					if (fields[marker] == "submeshmaterials" || fields[marker] == "submeshmaterials2")
					{
						try
						{
							const bool simplified = fields[marker] == "submeshmaterials2";
							const std::size_t recordSize = simplified ? 9 : 12;
							const std::size_t count = std::min<std::size_t>(std::stoul(fields[marker + 1]), (fields.size() - marker - 2) / recordSize);
							for (std::size_t i = 0; i < count; ++i)
							{
								const std::size_t offset = marker + 2 + i * recordSize;
								PendingLevel::PendingObject::SubmeshMaterialData setting;
								const auto isTrue = [&fields](std::size_t index)
								{
									return fields[index] == "1" || fields[index] == "true" || fields[index] == "True";
								};
								setting.emissiveEnabled = isTrue(offset);
								setting.emissiveColor = glm::vec3(std::stof(fields[offset + 1]), std::stof(fields[offset + 2]), std::stof(fields[offset + 3]));
								setting.emissiveBlendFactor = std::stof(fields[offset + 4]);
								setting.castsShadow = isTrue(offset + 5);
								setting.colorTextureEnabled = isTrue(offset + 6);
								if (simplified)
								{
									setting.roughnessTextureEnabled = isTrue(offset + 7);
									setting.name = ProjectStateFormat::UnescapeField(fields[offset + 8]);
								}
								else
								{
									setting.specularTextureEnabled = isTrue(offset + 7);
									setting.normalTextureEnabled = isTrue(offset + 8);
									setting.roughnessTextureEnabled = isTrue(offset + 9);
									setting.heightTextureEnabled = isTrue(offset + 10);
									setting.name = ProjectStateFormat::UnescapeField(fields[offset + 11]);
								}
								object.submeshMaterialSettings.push_back(std::move(setting));
							}
						}
						catch (...) { object.submeshMaterialSettings.clear(); }
						continue;
					}
					if (fields[marker] == "submeshtexturepaths")
					{
						try
						{
							const std::size_t count = std::min<std::size_t>(std::stoul(fields[marker + 1]), (fields.size() - marker - 2) / 3);
							for (std::size_t i = 0; i < count; ++i)
							{
								const std::size_t offset = marker + 2 + i * 3;
								auto setting = std::find_if(object.submeshMaterialSettings.begin(), object.submeshMaterialSettings.end(),
									[&fields, offset](const auto& candidate)
									{ return candidate.name == ProjectStateFormat::UnescapeField(fields[offset]); });
								if (setting == object.submeshMaterialSettings.end())
								{
									PendingLevel::PendingObject::SubmeshMaterialData data;
									data.name = ProjectStateFormat::UnescapeField(fields[offset]);
									data.baseColorTexturePath = ProjectStateFormat::UnescapeField(fields[offset + 1]);
									data.roughnessTexturePath = ProjectStateFormat::UnescapeField(fields[offset + 2]);
									object.submeshMaterialSettings.push_back(std::move(data));
								}
								else
								{
									setting->baseColorTexturePath = ProjectStateFormat::UnescapeField(fields[offset + 1]);
									setting->roughnessTexturePath = ProjectStateFormat::UnescapeField(fields[offset + 2]);
								}
							}
						}
						catch (...) { object.submeshMaterialSettings.clear(); }
						continue;
					}
					if (fields[marker] == "submeshroughnessvalues")
					{
						try
						{
							const std::size_t count = std::min<std::size_t>(std::stoul(fields[marker + 1]), (fields.size() - marker - 2) / 2);
							for (std::size_t i = 0; i < count; ++i)
							{
								const std::size_t offset = marker + 2 + i * 2;
								const std::string name = ProjectStateFormat::UnescapeField(fields[offset]);
								auto setting = std::find_if(object.submeshMaterialSettings.begin(), object.submeshMaterialSettings.end(),
									[&name](const auto& candidate) { return candidate.name == name; });
								if (setting == object.submeshMaterialSettings.end())
								{
									PendingLevel::PendingObject::SubmeshMaterialData data;
									data.name = name;
									data.roughnessValue = std::stof(fields[offset + 1]);
									object.submeshMaterialSettings.push_back(std::move(data));
								}
								else
									setting->roughnessValue = std::stof(fields[offset + 1]);
							}
						}
						catch (...) { object.submeshMaterialSettings.clear(); }
						continue;
					}
					if (fields[marker] != "submeshcolliders") continue;
					try
					{
						const std::size_t count = std::min<std::size_t>(std::stoul(fields[marker + 1]), (fields.size() - marker - 2) / 4);
						for (std::size_t i = 0; i < count; ++i)
						{
							const std::size_t offset = marker + 2 + i * 4;
							PendingLevel::PendingObject::SubmeshColliderData setting;
							setting.enabled = fields[offset] == "1" || fields[offset] == "true" || fields[offset] == "True";
							const int shape = std::stoi(fields[offset + 1]);
							setting.shape = shape >= 0 && shape <= 3 ? shape : 0;
							setting.useEntityDefaultShape = fields[offset + 2] == "1" || fields[offset + 2] == "true" || fields[offset + 2] == "True";
							setting.name = ProjectStateFormat::UnescapeField(fields[offset + 3]);
							object.submeshColliderSettings.push_back(setting);
						}
					}
					catch (...) { object.submeshColliderSettings.clear(); }
					continue;
				}
				currentLevel->objects.push_back(std::move(object));
			}
			catch (const std::exception& ex)
			{
				Root::Current().Debugger().LogTagged(Debug::Severity::Warning, "ProjectLoad", std::string("Skipping malformed project line: ") + ex.what());
				continue;
			}
		}

		return true;
	}

	void AppendRenderState(std::string& contents, const FrontEndManager& frontEndManager, const RenderManager& renderManager)
	{
		const auto& engineCamera = renderManager.GetEngineCamera();
		contents += "enginecamera;" + std::to_string(engineCamera.MoveSpeed()) + ";" + std::to_string(engineCamera.LookSensitivity()) + "\n";

		const glm::vec3 gameCameraPosition = renderManager.GetPathedCamera().GetPosition();
		const glm::vec3 gameCameraFacing = renderManager.GetPathedCamera().GetFacing();
		const PathedCamera& gameCamera = renderManager.GetPathedCamera();
		contents += "gamecamera;";
		contents += std::to_string(gameCameraPosition.x) + ";" + std::to_string(gameCameraPosition.y) + ";" + std::to_string(gameCameraPosition.z) + ";";
		contents += std::to_string(gameCameraFacing.x) + ";" + std::to_string(gameCameraFacing.y) + ";" + std::to_string(gameCameraFacing.z) + ";";
		contents += "0;0;0;";
		contents += "0;";
		contents += "0\n";
		const CameraPathData& path = frontEndManager.EditorGUI().CameraPath().Data();
					contents += "camerapath;" + std::to_string(path.points.size());
		for (const CameraPathPoint& point : path.points)
		{
			contents += ";" + std::to_string(point.position.x) + ";" + std::to_string(point.position.y) + ";" + std::to_string(point.position.z);
			contents += ";" + std::to_string(point.island ? 1 : 0);
			contents += ";" + std::to_string(point.triggerRadius);
			contents += ";" + std::to_string(point.triggerPosition.x) + ";" + std::to_string(point.triggerPosition.y) + ";" + std::to_string(point.triggerPosition.z);
			contents += ";" + std::to_string(point.lookAtPlayer ? 1 : 0);
			contents += ";" + std::to_string(point.facing.x) + ";" + std::to_string(point.facing.y) + ";" + std::to_string(point.facing.z);
		}
		contents += "\n";
		contents += "camerapathsettings;" + std::to_string(renderManager.GetPathedCamera().FollowSharpness()) + ";16;" + (frontEndManager.EditorGUI().ShowCameraPath() ? "1" : "0") + "\n";

		// Camera paths belong to their scene. Keep the legacy project-wide camera
		// records above for older project files, then write one independent record
		// for every level and cutscene.
		if (SceneManager* scenes = Root::HasCurrent() ? &Root::Current().Scenes() : nullptr)
		{
			if (Scene* activeScene = scenes->ActiveLevel())
			{
				activeScene->CameraSystem().SetPath(frontEndManager.EditorGUI().CameraPath().Data());
			}
			for (const auto& scene : scenes->Levels())
			{
				if (!scene) continue;
				const PathedCamera& camera = scene->CameraSystem();
				contents += "scenecamera;" + EscapeField(scene->Name()) + ";";
				const glm::vec3 position = camera.GetPosition();
				const glm::vec3 facing = camera.GetFacing();
				contents += std::to_string(position.x) + ";" + std::to_string(position.y) + ";" + std::to_string(position.z) + ";";
				contents += std::to_string(facing.x) + ";" + std::to_string(facing.y) + ";" + std::to_string(facing.z) + ";";
				contents += std::to_string(camera.FollowSharpness()) + ";" + std::to_string(camera.PathSamplesPerSegment()) + ";";
				contents += std::to_string(camera.Path().points.size());
				for (const CameraPathPoint& point : camera.Path().points)
				{
					contents += ";" + std::to_string(point.position.x) + ";" + std::to_string(point.position.y) + ";" + std::to_string(point.position.z);
					contents += ";" + std::to_string(point.island ? 1 : 0) + ";" + std::to_string(point.triggerRadius);
					contents += ";" + std::to_string(point.triggerPosition.x) + ";" + std::to_string(point.triggerPosition.y) + ";" + std::to_string(point.triggerPosition.z);
					contents += ";" + std::to_string(point.lookAtPlayer ? 1 : 0);
					contents += ";" + std::to_string(point.facing.x) + ";" + std::to_string(point.facing.y) + ";" + std::to_string(point.facing.z);
					contents += ";" + std::to_string(point.timeSeconds) + ";" + std::to_string(static_cast<int>(point.interpolation));
				}
				contents += "\n";
			}
		}

		contents += "editorview;";
		contents += frontEndManager.EditorGUI().ShowAxis() ? "1" : "0";
		contents += ";";
		contents += frontEndManager.EditorGUI().ShowGrid() ? "1" : "0";
		contents += "\n";
		contents += "debugwindows;";
		const bool showLogWindow = Root::Current().Debugger().ShowLogWindow();
		const bool showStatsWindow = Root::Current().Debugger().ShowStatsWindow();
		const bool showFileExplorer = Root::Current().FrontEnd().EditorGUI().ShowFileExplorer();
		const bool showLevelWindow = Root::Current().FrontEnd().EditorGUI().ShowLevelWindow();
		const bool showEntityWindow = Root::Current().FrontEnd().EditorGUI().ShowEntityWindow();
		const bool showInputMapWindow = Root::Current().FrontEnd().EditorGUI().ShowInputMapWindow();
		const bool showCameraWindow = Root::Current().FrontEnd().EditorGUI().ShowCameraWindow();
		const bool showGameInputWindow = Root::Current().Debugger().ShowGameInputWindow();
		const bool showGameplayDiagnosticsWindow = Root::Current().Debugger().ShowGameplayDiagnosticsWindow();
		const bool showAnimationDiagnosticsWindow = Root::Current().Debugger().ShowAnimationDiagnosticsWindow();
		const bool showGameGUIDiagnosticsWindow = Root::Current().FrontEnd().RuntimeGUI().ShowDiagnosticsWindow();
		const bool profilerEnabled = Root::Current().Profiler().IsEnabled();
		const bool showCameraCollisionDebug = Root::Current().Debugger().ShowCameraCollisionDebug();
		const bool showPhysicsDiagnosticsWindow = Root::Current().Debugger().ShowPhysicsDiagnosticsWindow();
		contents += showLogWindow ? "1" : "0";
		contents += ";";
		contents += showStatsWindow ? "1" : "0";
		contents += ";";
		contents += showFileExplorer ? "1" : "0";
		contents += ";";
		contents += showLevelWindow ? "1" : "0";
		contents += ";";
		contents += showEntityWindow ? "1" : "0";
		contents += ";";
		// Keep the retired Lighting Window field in place for older layout readers.
		contents += "0";
		contents += ";";
		contents += showInputMapWindow ? "1" : "0";
		contents += ";";
		contents += showCameraWindow ? "1" : "0";
		contents += ";";
		contents += showGameInputWindow ? "1" : "0";
		contents += ";";
		contents += showGameplayDiagnosticsWindow ? "1" : "0";
		contents += ";";
		contents += showAnimationDiagnosticsWindow ? "1" : "0";
		contents += ";";
		contents += showGameGUIDiagnosticsWindow ? "1" : "0";
		contents += ";";
		contents += profilerEnabled ? "1" : "0";
		contents += ";";
		contents += showCameraCollisionDebug ? "1" : "0";
		contents += ";";
		contents += showPhysicsDiagnosticsWindow ? "1" : "0";
		contents += "\n";

	}
}





