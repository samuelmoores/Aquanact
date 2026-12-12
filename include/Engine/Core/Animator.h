#pragma once

#include <functional>
#include <memory>
#include <string>
#include <unordered_set>
#include <vector>

#include "Engine/Core/Animation.h"
#include "Engine/Core/Mesh.h"

struct aiNode;

struct AnimEvent {
	int clipIndex;
	float tickTime;
	std::function<void()> callback;
};

// Owns animation clips and evaluates them against a referenced skeleton hierarchy.
// Each Update advances the active clip, blends toward a requested clip when needed,
// writes the resulting bone transforms to the skeleton, and fires crossed timeline events.
class Animator {
public:
	// Construction
	Animator(const aiNode* rootNode, Skeleton* skeleton);

	// Playback
	void Play(int clipIndex, float blendSeconds = 0.33f);
	bool PlayPartition(int clipIndex, const std::string& boneName, bool below,
		float blendSeconds = 0.33f, bool looping = true, float startSeconds = 0.0f);
	void ClearPartition(float blendSeconds = 0.25f);
	void SetLooping(bool looping) { m_looping = looping; }
	void SetPartitionLooping(bool looping) { m_partitionLooping = looping; }
	void SetPaused(bool paused) { m_paused = paused; }
	// Selects a clip immediately and rewinds it to its first pose. This is used
	// at scene/play-session boundaries where playback must not inherit runtime
	// state from the previous session.
	void Restart(int clipIndex);
	void Update(float dt);
	// Evaluates the active clip at an explicit time without advancing runtime
	// state. Used by cutscene scrubbing and deterministic timeline playback.
	void EvaluateClipAt(int clipIndex, float seconds, bool loop = true);
	void EvaluateBindPose();
	bool SampleClipRootTransform(int clipIndex, float seconds, bool loop,
		glm::vec3& position, glm::vec3& rotation, glm::vec3& scale) const;

	// Returns the full clip length in seconds.
	float ClipDuration(int clipIndex) const;
	float ClipDurationTicks(int clipIndex) const;
	float ClipStartTicks(int clipIndex) const;
	float ClipTicksPerSecond(int clipIndex) const;
	int ClipFrameCount(int clipIndex) const;

	// Current playback position, expressed in the active clip's animation ticks.
	int CurrentClipIndex() const;
	int BaseClipIndex() const { return m_currentClip; }
	int PartitionClipIndex() const { return m_partitionClip; }
	bool BaseLooping() const { return m_looping; }
	bool PartitionLooping() const { return m_partitionLooping; }
	const std::string& PartitionBoneName() const { return m_partitionBoneName; }
	bool PartitionBelow() const { return m_partitionBelow; }
	float BaseTimeTicks() const;
	float PartitionTimeTicks() const;
	float CurrentTimeTicks() const;
	float CurrentClipTicksPerSecond() const;
	float CurrentClipStartTicks() const;
	float CurrentClipDurationTicks() const;
	int CurrentClipFrameCount() const;

	// Clip management
	void AddClip(Animation* clip);
	int ClipCount() const;

	// Animation events
	// Register a callback to fire each time the animation cursor crosses tickTime in the given clip.
	// tickTime is in animation ticks (same units as Animation::Duration()).
	void AddEvent(int clipIndex, float tickTime, std::function<void()> callback);

private:
	// Pose evaluation
	void Traverse(float timeTicks, const aiNode* node, const aiMatrix4x4& parent, Animation* anim);
	void TraverseBlend(float ticksA, float ticksB, float blend, const aiNode* node, const aiMatrix4x4& parent, Animation* animA, Animation* animB);
	void TraversePartition(float baseTicksA, float baseTicksB, float baseBlend,
		float sourcePartitionTicks, float targetPartitionTicks,
		float partitionClipBlend, float partitionBlend, const aiNode* node,
		const aiMatrix4x4& parent, Animation* baseA, Animation* baseB,
		Animation* sourcePartition, Animation* targetPartition,
		bool inSourceSubtree, bool inTargetSubtree,
		const std::string& sourceBoneName, const std::unordered_set<std::string>& sourceAncestors,
		bool sourceBelow, bool targetBelow);
	bool FindPartitionPath(const aiNode* node, const std::string& boneName,
		std::vector<std::string>& path) const;

	// Event dispatch
	void FireEvents(int clipIndex, float prevTicks, float currTicks, float duration);

	// Animation dependencies
	const aiNode* m_rootNode;
	Skeleton* m_skeleton;

	// Owned animation data
	std::vector<std::unique_ptr<Animation>> m_clips;
	std::vector<AnimEvent> m_events;

	// Active playback state
	// No clip is active until the state machine applies its saved initial state.
	// Defaulting to zero made the first imported file visible in the editor; for
	// Griff that file is the falling animation.
	int m_currentClip = -1;
	float m_currentTime = 0.0f;

	// Blend target state
	int m_nextClip = -1;
	float m_nextTime = 0.0f;
	float m_blendFactor = 1.0f;
	float m_blendSpeed = 3.0f;
	bool m_looping = true;
	bool m_paused = false;

	// Event cursor state
	float m_prevTicks = 0.0f;
	int m_partitionClip = -1;
	float m_partitionTime = 0.0f;
	float m_partitionPrevTicks = 0.0f;
	int m_partitionSourceClip = -1;
	float m_partitionSourceTime = 0.0f;
	float m_partitionClipBlend = 1.0f;
	float m_partitionClipBlendSpeed = 4.0f;
	bool m_partitionSourceLooping = true;
	bool m_partitionSourceBelow = true;
	std::string m_partitionSourceBoneName;
	std::unordered_set<std::string> m_partitionSourceAncestors;
	float m_partitionBlend = 0.0f;
	float m_partitionTargetBlend = 0.0f;
	float m_partitionBlendSpeed = 4.0f;
	bool m_partitionLooping = true;
	bool m_partitionBelow = true;
	std::string m_partitionBoneName;
	std::unordered_set<std::string> m_partitionAncestors;
};


