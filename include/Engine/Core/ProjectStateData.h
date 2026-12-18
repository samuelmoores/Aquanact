#pragma once

#include <filesystem>
#include <glm/glm.hpp>
#include <string>
#include <vector>
#include "Engine/Core/CameraPathData.h"
#include "Engine/Core/CutsceneTimeline.h"
#include "Engine/Core/WeatherSystem.h"

namespace ProjectStateData {
	struct DirectionalLightData {
		std::string name = "Directional Light";
		glm::vec3 direction{ 0.0f, -1.0f, 0.0f };
		glm::vec3 color{ 1.0f };
		float intensity = 1.0f;
		float ambient = 0.2f;
		bool shadowsEnabled = true;
		bool castsShadows = true;
	};

	struct PointLightData {
		std::string name;
		glm::vec3 position{ 0.0f };
		glm::vec3 color{ 1.0f };
		float intensity = 1.0f;
		float ambient = 0.2f;
		float radius = 1.0f;
		float radiusFade = 1.0f;
		float constant = 1.0f;
		float linear = 0.0f;
		float quadratic = 0.0f;
		bool castsShadows = false;
	};

	struct SpotLightData {
		std::string name;
		glm::vec3 position{ 0.0f, 2.0f, 0.0f };
		glm::vec3 direction{ 0.0f, -1.0f, 0.0f };
		glm::vec3 color{ 1.0f };
		float intensity = 1.0f;
		float ambient = 0.0f;
		float radius = 500.0f;
		float radiusFade = 0.75f;
		float innerAngle = 12.5f;
		float outerAngle = 17.5f;
		float constant = 1.0f;
		float linear = 0.004f;
		float quadratic = 0.000004f;
		bool castsShadows = false;
	};

	struct PendingController {
		std::filesystem::path sourcePath;
		unsigned int entityId = 0;
		float moveSpeed = 50.0f;
		float turnSpeed = 8.0f;
		float detectionRange = 1200.0f;
		float attackRange = 150.0f;
		float attackCooldown = 1.0f;
		std::string levelName;
		bool playerControlled = false;
		bool aiControlled = false;
	};

	struct PendingComponent {
		std::filesystem::path sourcePath;
		unsigned int entityId = 0;
		std::string levelName;
		std::string type;
		std::string componentClassName;
		float triggerRadius = 90.0f;
		bool triggerEnabled = true;
		std::string triggerPromptWidgetName = "interact";
		int triggerModes = 0;
		std::string triggerAttachSocketName;
		glm::vec3 triggerPositionOffset{0.0f};
		bool triggerActorFilterEnabled = false;
		std::vector<std::string> triggerActorNames;
		bool pickupEnabled = true;
		std::string pickupSocketName = "RightHandSocket";
		glm::vec3 pickupPositionOffset{0.0f};
		glm::vec3 pickupRotationOffset{0.0f};
		int hitboxShape = 3;
		float hitboxRadius = 25.0f;
		std::string hitboxBoneName;
		bool hitboxDrawEnabled = false;
		float hitboxDamage = 10.0f;
		float hitboxActiveStart = 0.2f;
		float hitboxActiveEnd = 0.65f;
		float healthMax = 100.0f;
		glm::vec2 characterEditorPlayerOffset{0.0f, 160.0f};
		glm::vec3 characterEditorCameraPosition{-2650.0f, 290.0f, 403.0f};
		glm::vec3 characterEditorCameraRotation{0.0f, -90.0f, 0.0f};
		bool characterEditorShowPositionSphere = false;
		bool characterEditorShowCameraSphere = false;
		bool characterEditorPreviewEnabled = false;
		std::string attackInstanceName;
		float attackInstanceSpeed = 120.0f;
		int attackLaunchFrame = 0;
		glm::vec3 attackInstanceOffset{0.0f, 0.0f, -35.0f};
		std::string attackInstanceBoneName;
		bool attackDrawInstance = false;
		std::string attackTargetInstanceName;
		std::string attackTargetBoneName;
		float particleEmissionRate = 12.0f;
		int particleMaxParticles = 128;
		float particleLifetime = 1.0f;
		float particleSize = 12.5f;
		glm::vec3 particleInitialVelocity{0.0f, 1.0f, 0.0f};
		glm::vec3 particleGravity{0.0f, -1.5f, 0.0f};
		glm::vec4 particleStartColor{1.0f, 0.55f, 0.1f, 1.0f};
		glm::vec4 particleEndColor{1.0f, 0.05f, 0.0f, 0.0f};
		bool particleLooping = true;
		float particleEndSize = 12.5f;
		float particleVelocitySpread = 0.35f;
		float particleRadialSpeed = 0.0f;
		int particleEmissionShape = 0;
		float particleEmissionRadius = 1.0f;
		glm::vec3 particleEmissionBoxExtents{1.0f};
		int particleBlendMode = 0;
		int particleSimulationSpace = 0;
		int particlePreset = 0;
		std::string initialState;
		struct EntityStateData {
			struct SoundEventData {
				std::string soundName;
				float frame = 0.0f;
				float volume = 100.0f;
				bool randomSample = false;
			};
			std::string name;
			std::string category;
			int categoryOrder = 0;
			std::string animationName;
			bool useAnimationSequence = false;
			std::vector<std::string> animationSequence;
			bool blocksMovement = false;
			bool blocksInput = false;
			bool waitForCompletion = false;
			bool loop = true;
			bool useAnimationPartition = false;
			std::string partitionBoneName;
			bool partitionBelow = true;
			std::string transformAnimationName;
			bool useTransformAnimation = false;
			glm::vec3 transformStartPosition{0.0f};
			glm::vec3 transformEndPosition{0.0f};
			glm::vec3 transformStartRotation{0.0f};
			glm::vec3 transformEndRotation{0.0f};
			glm::vec3 transformStartScale{1.0f};
			glm::vec3 transformEndScale{1.0f};
			float transformDuration = 1.0f;
			float soundVolume = 100.0f;
			std::vector<SoundEventData> soundEvents;
		};
		struct EntityStateConditionData {
			struct OperandData {
				int type = 0;
				float constantValue = 0.0f;
				std::string componentName;
				std::string memberName;
			};
			OperandData left;
			int comparator = 0;
			OperandData right;
		};
			struct EntityStateTransitionData {
				struct OperandData {
					int type = 0;
					float constantValue = 0.0f;
					std::string componentName;
					std::string memberName;
				};
				std::string from;
				std::string to;
				float blendSeconds = 0.33f;
				bool waitForCurrentStateComplete = false;
				OperandData left;
				int comparator = 0;
				OperandData right;
				std::vector<EntityStateConditionData> conditions;
			};
		std::vector<EntityStateData> entityStateStates;
		std::vector<EntityStateTransitionData> entityStateTransitions;
		bool keepEmptyEntityStateMachine = false;
		bool hasSeparateMedia = false;
		std::vector<std::pair<std::string, EntityStateData::SoundEventData>> soundEvents;
		int value1 = 0;
		int value2 = 0;
		bool hasValue1 = false;
		bool hasValue2 = false;
	};

	struct PendingLevel {
		std::string name;
		bool active = false;
		bool isCutscene = false;
		bool isMainMenu = false;
		std::string musicPath;
		float musicVolume = 50.0f;
		WeatherSettings weather;
		CutsceneTimeline cutscene;
		bool hasSunLight = false;
		DirectionalLightData sunLight;
		std::vector<PointLightData> pointLights;
		std::vector<SpotLightData> spotLights;
		struct PendingObject {
			struct SubmeshColliderData { bool enabled = true; int shape = 0; bool useEntityDefaultShape = true; std::string name; };
			struct SkeletalSocketData {
				std::string name;
				std::string boneName;
				glm::vec3 localPosition{ 0.0f };
				glm::vec3 localRotation{ 0.0f };
				glm::vec3 worldPosition{ 0.0f };
				glm::vec3 worldRotation{ 0.0f };
				std::string previewAssetPath;
				unsigned int previewPickupEntityId = 0;
				bool gizmoEnabled = false;
				bool rotationGizmoEnabled = false;
				bool worldSpace = false;
			};
			struct SubmeshMaterialData {
				bool emissiveEnabled = false;
				glm::vec3 emissiveColor{ 0.0f };
				float emissiveBlendFactor = 0.5f;
				bool castsShadow = true;
				bool colorTextureEnabled = true;
				bool specularTextureEnabled = true;
				bool normalTextureEnabled = true;
				bool roughnessTextureEnabled = true;
				bool heightTextureEnabled = true;
				std::string baseColorTexturePath;
				std::string roughnessTexturePath;
				float roughnessValue = -1.0f;
				std::string name;
			};
			std::filesystem::path sourcePath;
			std::string name;
			glm::vec3 position{ 0.0f };
			glm::vec3 rotation{ 0.0f };
			glm::vec3 scale{ 1.0f };
			unsigned int id = 0;
			bool blocksCollision = true;
			bool ignoreCameraCollision = false;
			bool blocksCameraView = true;
			bool showPhysicsBoundingBox = false;
			bool rigidBody = false;
			int rigidBodyPreset = 0;
			int rollingPreset = 0;
			int physicsColliderShape = 0;
			float capsuleRadiusOverride = 0.0f;
			float sphereRadiusOverride = 0.0f;
			bool useBaseMeshCollider = false;
			bool isSubmeshComponentEntity = false;
			unsigned int submeshComponentParentId = 0;
			int submeshComponentIndex = -1;
			std::vector<SubmeshColliderData> submeshColliderSettings;
			std::vector<SubmeshMaterialData> submeshMaterialSettings;
			std::vector<SkeletalSocketData> skeletalSockets;
		};
		std::vector<PendingObject> objects;
		struct PendingLevelCollider {
			std::string name;
			int shape = 0;
			glm::vec3 position{ 0.0f };
			glm::vec3 rotation{ 0.0f };
			glm::vec3 scale{ 1.0f };
			float radius = 50.0f;
			float height = 100.0f;
			unsigned int layer = 1u;
			unsigned int mask = 0xFFFFFFFFu;
			bool trigger = false;
			bool debugVisible = true;
		};
		std::vector<PendingLevelCollider> levelColliders;
	};

	struct RenderStateData {
		struct SceneCameraData {
			std::string sceneName;
			glm::vec3 position{ 0.0f };
			glm::vec3 facing{ 0.0f, 0.0f, 1.0f };
			CameraPathData path;
			float followSharpness = 8.0f;
			int samplesPerSegment = 16;
		};
		float engineCameraMoveSpeed = 300.0f;
		float engineCameraLookSensitivity = 0.08f;
		CameraPathData cameraPath;
		float pathedCameraFollowSharpness = 8.0f;
		int pathedCameraSamplesPerSegment = 16;
		bool showCameraPath = false;
		glm::vec3 gameCameraPosition{ 0.0f };
		glm::vec3 gameCameraFacing{ 0.0f };
		unsigned int gameCameraTargetId = 0;
		std::string gameCameraTarget;
		float gameCameraRadius = 10.0f;
		float gameCameraYaw = 0.0f;
		float gameCameraPitch = 15.0f;
		float gameCameraColliderRadius = 25.0f;
		bool gameCameraHasTarget = false;
		std::vector<SceneCameraData> sceneCameras;
		bool editorShowAxis = true;
		bool editorShowGrid = true;
		bool debugShowLogWindow = false;
		bool debugShowStatsWindow = false;
		bool showFileExplorer = false;
		bool showLevelWindow = true;
		bool showEntityWindow = false;
		bool showInputMapWindow = false;
		bool showCameraWindow = false;
		bool showGameInputWindow = false;
		bool showGameplayDiagnosticsWindow = false;
		bool showAnimationDiagnosticsWindow = false;
		bool showGameGUIDiagnosticsWindow = false;
		bool profilerEnabled = false;
		bool showCameraCollisionDebug = false;
		bool showPhysicsDiagnosticsWindow = false;
		using DirectionalLightData = ProjectStateData::DirectionalLightData;
		using PointLightData = ProjectStateData::PointLightData;
		using SpotLightData = ProjectStateData::SpotLightData;
		DirectionalLightData sunLight;
		std::vector<PointLightData> pointLights;
		std::vector<SpotLightData> spotLights;
		bool hasLegacyLighting = false;
		bool hasSceneLighting = false;
		std::string imguiLayout;
	};

	struct PendingInputAction {
		std::string name;
		struct InputBindingData {
			int type = 0;
			int code = 0;
			int joystick = 0;
			float scale = 1.0f;
			glm::vec2 vector{ 0.0f };
			int stick = 0;
		};
		std::vector<InputBindingData> bindings;
	};

	struct PendingGameGUIAction {
		std::string assetName;
		std::string widgetName;
		std::string launchLevel;
	};
}


