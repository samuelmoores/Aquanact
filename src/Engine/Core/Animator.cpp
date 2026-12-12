#include "Engine/Core/Animator.h"
#include <assimp/scene.h>
#include <algorithm>
#include <cmath>
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/quaternion.hpp>
#undef GLM_ENABLE_EXPERIMENTAL

static aiMatrix4x4 MakeScaling(const aiVector3D& s)
{
	aiMatrix4x4 m;
	m.a1 = s.x; m.b2 = s.y; m.c3 = s.z; m.d4 = 1.0f;
	m.a2 = m.a3 = m.a4 = 0.0f;
	m.b1 = m.b3 = m.b4 = 0.0f;
	m.c1 = m.c2 = m.c4 = 0.0f;
	m.d1 = m.d2 = m.d3 = 0.0f;
	return m;
}

static aiMatrix4x4 MakeTranslation(const aiVector3D& t)
{
	aiMatrix4x4 m;
	m.a1 = 1; m.a2 = 0; m.a3 = 0; m.a4 = t.x;
	m.b1 = 0; m.b2 = 1; m.b3 = 0; m.b4 = t.y;
	m.c1 = 0; m.c2 = 0; m.c3 = 1; m.c4 = t.z;
	m.d1 = 0; m.d2 = 0; m.d3 = 0; m.d4 = 1.0f;
	return m;
}

struct LocalAnimationTransform
{
	aiVector3D scale{ 1.0f, 1.0f, 1.0f };
	aiQuaternion rotation;
	aiVector3D translation{ 0.0f, 0.0f, 0.0f };
	bool hasChannel = false;
};

static LocalAnimationTransform SampleLocalTransform(const aiNode* node,
	Animation* animation, float ticks)
{
	LocalAnimationTransform result;
	aiMatrix4x4 bindTransform(node->mTransformation);
	if (std::string(node->mName.C_Str()).find("$AssimpFbx$") != std::string::npos)
		bindTransform = aiMatrix4x4();
	bindTransform.Decompose(result.scale, result.rotation, result.translation);
	if (animation)
	{
		const aiNodeAnim* channel = animation->FindChannel(node->mName.C_Str());
		if (channel)
		{
			animation->CalcScaling(result.scale, ticks, channel);
			animation->CalcRotation(result.rotation, ticks, channel);
			animation->CalcPosition(result.translation, ticks, channel);
			result.hasChannel = true;
		}
	}
	return result;
}

static aiMatrix4x4 ComposeLocalTransform(const LocalAnimationTransform& transform)
{
	return MakeTranslation(transform.translation)
		* aiMatrix4x4(transform.rotation.GetMatrix())
		* MakeScaling(transform.scale);
}

static float LoopTicks(float seconds, const Animation* animation)
{
	if (!animation || animation->Duration() <= 0.0f)
	{
		return 0.0f;
	}
	return fmodf(seconds * animation->TicksPerSecond(), animation->Duration());
}

static float PlaybackTicks(float seconds, const Animation* animation, bool looping)
{
	if (!animation || animation->Duration() <= 0.0f)
	{
		return 0.0f;
	}
	return looping
		? LoopTicks(seconds, animation)
		: std::clamp(seconds * animation->TicksPerSecond(), 0.0f, animation->Duration());
}

Animator::Animator(const aiNode* rootNode, Skeleton* skeleton)
	: m_rootNode(rootNode), m_skeleton(skeleton) {}

void Animator::AddClip(Animation* clip)
{
	m_clips.emplace_back(clip);
}

void Animator::Play(int clipIndex, float blendSeconds)
{
	if (clipIndex < 0 || clipIndex >= static_cast<int>(m_clips.size())) return;
	if (m_currentClip < 0)
	{
		Restart(clipIndex);
		return;
	}
	if (clipIndex == m_currentClip && m_blendFactor >= 1.0f) return;

	// If a transition is interrupted by returning to the clip that was being
	// blended away from, reverse the existing blend. This preserves the pose
	// currently visible on screen instead of restarting from a hard snap.
	if (m_blendFactor < 1.0f && clipIndex == m_currentClip)
	{
		std::swap(m_currentClip, m_nextClip);
		std::swap(m_currentTime, m_nextTime);
		m_blendFactor = 1.0f - m_blendFactor;
		m_blendSpeed = blendSeconds > 0.0f ? (1.0f / blendSeconds) : 9999.0f;
		return;
	}

	m_nextClip    = clipIndex;
	m_blendFactor = 0.0f;
	m_blendSpeed = blendSeconds > 0.0f ? (1.0f / blendSeconds) : 9999.0f;
	m_nextTime = 0.0f;
	m_prevTicks = 0.0f;
}

bool Animator::FindPartitionPath(const aiNode* node, const std::string& boneName,
	std::vector<std::string>& path) const
{
	if (!node)
		return false;
	path.emplace_back(node->mName.C_Str());
	if (path.back() == boneName)
		return true;
	for (unsigned int index = 0; index < node->mNumChildren; ++index)
		if (FindPartitionPath(node->mChildren[index], boneName, path))
			return true;
	path.pop_back();
	return false;
}

bool Animator::PlayPartition(int clipIndex, const std::string& boneName, bool below,
	float blendSeconds, bool looping, float startSeconds)
{
	if (clipIndex < 0 || clipIndex >= static_cast<int>(m_clips.size()) || boneName.empty())
		return false;
	std::vector<std::string> path;
	if (!FindPartitionPath(m_rootNode, boneName, path))
		return false;
	if (m_partitionClip >= 0 && m_partitionBlend > 0.0f)
	{
		m_partitionSourceClip = m_partitionClip;
		m_partitionSourceTime = m_partitionTime;
		m_partitionSourceLooping = m_partitionLooping;
		m_partitionSourceBoneName = m_partitionBoneName;
		m_partitionSourceBelow = m_partitionBelow;
		m_partitionSourceAncestors = m_partitionAncestors;
		m_partitionClipBlend = 0.0f;
		m_partitionClipBlendSpeed = blendSeconds > 0.0f ? 1.0f / blendSeconds : 9999.0f;
	}
	else
	{
		m_partitionSourceClip = -1;
		m_partitionClipBlend = 1.0f;
		m_partitionSourceAncestors.clear();
	}
	m_partitionAncestors.clear();
	for (std::size_t index = 0; index + 1 < path.size(); ++index)
		m_partitionAncestors.insert(path[index]);
	m_partitionClip = clipIndex;
	m_partitionBoneName = boneName;
	m_partitionBelow = below;
	m_partitionLooping = looping;
	m_partitionTime = std::max(0.0f, startSeconds);
	m_partitionPrevTicks = PlaybackTicks(m_partitionTime, m_clips[clipIndex].get(), m_partitionLooping);
	m_partitionTargetBlend = 1.0f;
	m_partitionBlendSpeed = blendSeconds > 0.0f ? 1.0f / blendSeconds : 9999.0f;
	return true;
}

void Animator::ClearPartition(float blendSeconds)
{
	if (m_partitionClip < 0)
		return;
	m_partitionTargetBlend = 0.0f;
	m_partitionBlendSpeed = blendSeconds > 0.0f ? 1.0f / blendSeconds : 9999.0f;
}

void Animator::Restart(int clipIndex)
{
	if (clipIndex < 0 || clipIndex >= static_cast<int>(m_clips.size()))
	{
		return;
	}

	m_currentClip = clipIndex;
	m_nextClip = clipIndex;
	m_currentTime = 0.0f;
	m_nextTime = 0.0f;
	m_blendFactor = 1.0f;
	m_blendSpeed = 3.0f;
	m_prevTicks = 0.0f;
	m_partitionClip = -1;
	m_partitionTime = 0.0f;
	m_partitionPrevTicks = 0.0f;
	m_partitionBlend = 0.0f;
	m_partitionTargetBlend = 0.0f;
	m_partitionSourceClip = -1;
	m_partitionSourceTime = 0.0f;
	m_partitionClipBlend = 1.0f;
	m_partitionSourceBoneName.clear();
	m_partitionSourceAncestors.clear();
	m_partitionBoneName.clear();
	m_partitionAncestors.clear();

	// Apply the first pose now so editor rendering and the first rendered game
	// frame cannot display whichever animation happened to be imported first.
	Traverse(0.0f, m_rootNode, aiMatrix4x4(), m_clips[clipIndex].get());
}

void Animator::AddEvent(int clipIndex, float tickTime, std::function<void()> callback)
{
	m_events.push_back({ clipIndex, tickTime, std::move(callback) });
}

void Animator::FireEvents(int clipIndex, float prevTicks, float currTicks, float duration)
{
	for (auto& e : m_events) {
		if (e.clipIndex != clipIndex) continue;
		// Normal advance: prev < curr
		if (prevTicks <= currTicks) {
			if (e.tickTime > prevTicks && e.tickTime <= currTicks)
				e.callback();
		} else {
			// Loop wrap: fire if in [prev, duration) or [0, curr]
			if (e.tickTime > prevTicks || e.tickTime <= currTicks)
				e.callback();
		}
	}
}

void Animator::Update(float dt)
{
	if (m_paused || m_clips.empty()) return;
	Animation* baseA = nullptr;
	Animation* baseB = nullptr;
	float ticksA = 0.0f;
	float ticksB = 0.0f;
	float baseBlend = 1.0f;
	if (m_currentClip >= 0)
	{
		m_currentTime += dt;
		if (m_blendFactor < 1.0f && m_nextClip >= 0)
		{
			m_nextTime += dt;
			m_blendFactor = std::min(1.0f, m_blendFactor + dt * m_blendSpeed);
			baseA = m_clips[m_currentClip].get();
			baseB = m_clips[m_nextClip].get();
			ticksA = PlaybackTicks(m_currentTime, baseA, m_looping);
			ticksB = PlaybackTicks(m_nextTime, baseB, m_looping);
			FireEvents(m_nextClip, m_prevTicks, ticksB, baseB->Duration());
			m_prevTicks = ticksB;
			baseBlend = m_blendFactor;
			if (m_blendFactor >= 1.0f)
			{
				m_currentClip = m_nextClip;
				m_currentTime = m_nextTime;
				baseA = m_clips[m_currentClip].get();
				baseB = baseA;
				ticksA = ticksB;
				baseBlend = 1.0f;
			}
		}
		else
		{
			baseA = m_clips[m_currentClip].get();
			baseB = baseA;
			ticksA = PlaybackTicks(m_currentTime, baseA, m_looping);
			ticksB = ticksA;
			FireEvents(m_currentClip, m_prevTicks, ticksA, baseA->Duration());
			m_prevTicks = ticksA;
		}
	}

	Animation* sourcePartition = nullptr;
	float sourcePartitionTicks = 0.0f;
	Animation* targetPartition = nullptr;
	float targetPartitionTicks = 0.0f;
	if (m_partitionClip >= 0 && m_partitionClip < static_cast<int>(m_clips.size()))
	{
		targetPartition = m_clips[m_partitionClip].get();
		m_partitionTime += dt;
		targetPartitionTicks = PlaybackTicks(m_partitionTime, targetPartition, m_partitionLooping);
		FireEvents(m_partitionClip, m_partitionPrevTicks, targetPartitionTicks, targetPartition->Duration());
		m_partitionPrevTicks = targetPartitionTicks;
		if (m_partitionSourceClip >= 0 && m_partitionSourceClip < static_cast<int>(m_clips.size()))
		{
			sourcePartition = m_clips[m_partitionSourceClip].get();
			m_partitionSourceTime += dt;
			sourcePartitionTicks = PlaybackTicks(m_partitionSourceTime, sourcePartition,
				m_partitionSourceLooping);
			m_partitionClipBlend = std::min(1.0f, m_partitionClipBlend
				+ dt * m_partitionClipBlendSpeed);
			if (m_partitionClipBlend >= 1.0f)
			{
				m_partitionSourceClip = -1;
				sourcePartition = nullptr;
				m_partitionSourceBoneName.clear();
				m_partitionSourceAncestors.clear();
			}
		}
		if (m_partitionBlend < m_partitionTargetBlend)
			m_partitionBlend = std::min(m_partitionTargetBlend,
				m_partitionBlend + dt * m_partitionBlendSpeed);
		else if (m_partitionBlend > m_partitionTargetBlend)
			m_partitionBlend = std::max(m_partitionTargetBlend,
				m_partitionBlend - dt * m_partitionBlendSpeed);
		if (m_partitionTargetBlend == 0.0f && m_partitionBlend <= 0.0f)
		{
			m_partitionClip = -1;
			targetPartition = nullptr;
			sourcePartition = nullptr;
			m_partitionSourceClip = -1;
			m_partitionSourceBoneName.clear();
			m_partitionSourceAncestors.clear();
			m_partitionBoneName.clear();
			m_partitionAncestors.clear();
		}
	}

	if (targetPartition)
		TraversePartition(ticksA, ticksB, baseBlend, sourcePartitionTicks,
			targetPartitionTicks, m_partitionClipBlend, m_partitionBlend,
			m_rootNode, aiMatrix4x4(), baseA, baseB, sourcePartition, targetPartition,
			false, false, m_partitionSourceBoneName, m_partitionSourceAncestors,
			m_partitionSourceBelow, m_partitionBelow);
	else if (baseA && baseB && baseBlend < 1.0f)
		TraverseBlend(ticksA, ticksB, baseBlend, m_rootNode, aiMatrix4x4(), baseA, baseB);
	else if (baseA)
		Traverse(ticksA, m_rootNode, aiMatrix4x4(), baseA);
}

void Animator::EvaluateClipAt(int clipIndex, float seconds, bool loop)
{
	if (clipIndex < 0 || clipIndex >= static_cast<int>(m_clips.size()) || !m_clips[clipIndex])
	{
		return;
	}

	Animation* clip = m_clips[clipIndex].get();
	const float duration = clip->Duration();
	const float ticks = duration > 0.0f
		? (loop ? LoopTicks(seconds, clip) : std::clamp(seconds * clip->TicksPerSecond(), 0.0f, duration))
		: 0.0f;
	m_currentClip = clipIndex;
	m_nextClip = clipIndex;
	m_currentTime = seconds;
	m_nextTime = seconds;
	m_blendFactor = 1.0f;
	m_prevTicks = ticks;
	Traverse(ticks, m_rootNode, aiMatrix4x4(), clip);
}

void Animator::EvaluateBindPose()
{
	if (m_rootNode && m_skeleton)
		Traverse(0.0f, m_rootNode, aiMatrix4x4(), nullptr);
}

bool Animator::SampleClipRootTransform(int clipIndex, float seconds, bool loop,
	glm::vec3& position, glm::vec3& rotation, glm::vec3& scale) const
{
	if (clipIndex < 0 || clipIndex >= static_cast<int>(m_clips.size())
		|| !m_clips[clipIndex] || !m_rootNode)
		return false;

	Animation* clip = m_clips[clipIndex].get();
	const float ticks = PlaybackTicks(seconds, clip, loop);
	const aiNodeAnim* channel = clip->FindChannel(m_rootNode->mName.C_Str());
	// Maya object-transform exports often animate the mesh node below Assimp's
	// synthetic RootNode instead of the synthetic root itself.
	if (!channel)
		channel = clip->FirstChannel();
	if (!channel)
		return false;

	aiVector3D sampledPosition;
	aiQuaternion sampledRotation;
	aiVector3D sampledScale;
	clip->CalcPosition(sampledPosition, ticks, channel);
	clip->CalcRotation(sampledRotation, ticks, channel);
	clip->CalcScaling(sampledScale, ticks, channel);
	position = glm::vec3(sampledPosition.x, sampledPosition.y, sampledPosition.z);
	const glm::quat glmRotation(sampledRotation.w, sampledRotation.x,
		sampledRotation.y, sampledRotation.z);
	rotation = glm::eulerAngles(glmRotation);
	scale = glm::vec3(sampledScale.x, sampledScale.y, sampledScale.z);
	return true;
}

int Animator::ClipCount() const
{
	return static_cast<int>(m_clips.size());
}

float Animator::ClipDuration(int clipIndex) const
{
	if (clipIndex < 0 || clipIndex >= static_cast<int>(m_clips.size()) || !m_clips[clipIndex])
	{
		return 0.0f;
	}

	const Animation& clip = *m_clips[clipIndex];
	const float ticksPerSecond = clip.TicksPerSecond();
	return ticksPerSecond > 0.0f ? clip.Duration() / ticksPerSecond : 0.0f;
}

float Animator::ClipDurationTicks(int clipIndex) const
{
	if (clipIndex < 0 || clipIndex >= static_cast<int>(m_clips.size()) || !m_clips[clipIndex])
		return 0.0f;
	return m_clips[clipIndex]->Duration();
}

float Animator::ClipStartTicks(int clipIndex) const
{
	if (clipIndex < 0 || clipIndex >= static_cast<int>(m_clips.size()) || !m_clips[clipIndex])
		return 0.0f;
	return m_clips[clipIndex]->StartTime();
}

float Animator::ClipTicksPerSecond(int clipIndex) const
{
	if (clipIndex < 0 || clipIndex >= static_cast<int>(m_clips.size()) || !m_clips[clipIndex])
		return 0.0f;
	return m_clips[clipIndex]->TicksPerSecond();
}

int Animator::ClipFrameCount(int clipIndex) const
{
	if (clipIndex < 0 || clipIndex >= static_cast<int>(m_clips.size()) || !m_clips[clipIndex])
		return 0;
	return m_clips[clipIndex]->FrameCount();
}

int Animator::CurrentClipIndex() const
{
	return m_partitionTargetBlend > 0.0f ? m_partitionClip : m_currentClip;
}

float Animator::CurrentTimeTicks() const
{
	const bool usePartition = m_partitionTargetBlend > 0.0f;
	const int clipIndex = usePartition ? m_partitionClip : m_currentClip;
	if (clipIndex < 0 || clipIndex >= static_cast<int>(m_clips.size()) || !m_clips[clipIndex])
	{
		return 0.0f;
	}
	return usePartition
		? PlaybackTicks(m_partitionTime, m_clips[clipIndex].get(), m_partitionLooping)
		: PlaybackTicks(m_currentTime, m_clips[clipIndex].get(), m_looping);
}

float Animator::BaseTimeTicks() const
{
	if (m_currentClip < 0 || m_currentClip >= static_cast<int>(m_clips.size()) || !m_clips[m_currentClip])
		return 0.0f;
	return PlaybackTicks(m_currentTime, m_clips[m_currentClip].get(), m_looping);
}

float Animator::PartitionTimeTicks() const
{
	if (m_partitionClip < 0 || m_partitionClip >= static_cast<int>(m_clips.size()) || !m_clips[m_partitionClip])
		return 0.0f;
	return PlaybackTicks(m_partitionTime, m_clips[m_partitionClip].get(), m_partitionLooping);
}

float Animator::CurrentClipTicksPerSecond() const
{
	const int clipIndex = m_partitionTargetBlend > 0.0f ? m_partitionClip : m_currentClip;
	if (clipIndex < 0 || clipIndex >= static_cast<int>(m_clips.size()) || !m_clips[clipIndex])
		return 0.0f;
	return m_clips[clipIndex]->TicksPerSecond();
}

float Animator::CurrentClipStartTicks() const
{
	const int clipIndex = m_partitionTargetBlend > 0.0f ? m_partitionClip : m_currentClip;
	if (clipIndex < 0 || clipIndex >= static_cast<int>(m_clips.size()) || !m_clips[clipIndex])
		return 0.0f;
	return m_clips[clipIndex]->StartTime();
}

float Animator::CurrentClipDurationTicks() const
{
	const int clipIndex = m_partitionTargetBlend > 0.0f ? m_partitionClip : m_currentClip;
	if (clipIndex < 0 || clipIndex >= static_cast<int>(m_clips.size()) || !m_clips[clipIndex])
	{
		return 0.0f;
	}
	return m_clips[clipIndex]->Duration();
}

int Animator::CurrentClipFrameCount() const
{
	const int clipIndex = m_partitionTargetBlend > 0.0f ? m_partitionClip : m_currentClip;
	if (clipIndex < 0 || clipIndex >= static_cast<int>(m_clips.size()) || !m_clips[clipIndex])
	{
		return 0;
	}
	return m_clips[clipIndex]->FrameCount();
}

void Animator::Traverse(float timeTicks, const aiNode* node, const aiMatrix4x4& parent, Animation* anim)
{
	const std::string name = node->mName.C_Str();
	aiMatrix4x4 nodeTransform(node->mTransformation);

	if (name.find("$AssimpFbx$") != std::string::npos)
		nodeTransform = aiMatrix4x4();

	const aiNodeAnim* ch = anim ? anim->FindChannel(name) : nullptr;
	if (ch)
	{
		aiVector3D   s; anim->CalcScaling(s, timeTicks, ch);
		aiQuaternion r; anim->CalcRotation(r, timeTicks, ch);
		aiVector3D   t; anim->CalcPosition(t, timeTicks, ch);
		nodeTransform = MakeTranslation(t) * aiMatrix4x4(r.GetMatrix()) * MakeScaling(s);
	}

	aiMatrix4x4 global = parent * nodeTransform;

	auto it = m_skeleton->boneMapping.find(name);
	if (it != m_skeleton->boneMapping.end())
	{
		int idx = it->second;
		m_skeleton->finalTransformations[idx] = global * m_skeleton->boneOffsetMatrices[idx];
		m_skeleton->animatedBoneTransforms[idx] = global;
	}

	for (unsigned int i = 0; i < node->mNumChildren; i++)
		Traverse(timeTicks, node->mChildren[i], global, anim);
}

void Animator::TraverseBlend(float ticksA, float ticksB, float blend,
	const aiNode* node, const aiMatrix4x4& parent, Animation* animA, Animation* animB)
{
	const std::string name = node->mName.C_Str();
	aiMatrix4x4 nodeTransform(node->mTransformation);

	if (name.find("$AssimpFbx$") != std::string::npos)
		nodeTransform = aiMatrix4x4();

	const aiNodeAnim* chA = animA->FindChannel(name);
	const aiNodeAnim* chB = animB->FindChannel(name);

	if (chA && chB)
	{
		aiVector3D   sA, sB; animA->CalcScaling(sA, ticksA, chA);  animB->CalcScaling(sB, ticksB, chB);
		aiQuaternion rA, rB; animA->CalcRotation(rA, ticksA, chA); animB->CalcRotation(rB, ticksB, chB);
		aiVector3D   tA, tB; animA->CalcPosition(tA, ticksA, chA); animB->CalcPosition(tB, ticksB, chB);

		aiVector3D   blendS = (1.0f - blend) * sA + blend * sB;
		aiQuaternion blendR; aiQuaternion::Interpolate(blendR, rA, rB, blend); blendR.Normalize();
		aiVector3D   blendT = (1.0f - blend) * tA + blend * tB;

		nodeTransform = MakeTranslation(blendT) * aiMatrix4x4(blendR.GetMatrix()) * MakeScaling(blendS);
	}
	else if (chA || chB)
	{
		// Some clips omit channels for bones that do not move in that clip.
		// Preserve the available animated channel during the transition instead
		// of replacing it with the bind pose for the whole blend.
		Animation* sourceAnimation = chA ? animA : animB;
		const aiNodeAnim* sourceChannel = chA ? chA : chB;
		aiVector3D scale;
		aiVector3D translation;
		aiQuaternion rotation;
		const float sourceTicks = chA ? ticksA : ticksB;
		sourceAnimation->CalcScaling(scale, sourceTicks, sourceChannel);
		sourceAnimation->CalcRotation(rotation, sourceTicks, sourceChannel);
		sourceAnimation->CalcPosition(translation, sourceTicks, sourceChannel);
		nodeTransform = MakeTranslation(translation) * aiMatrix4x4(rotation.GetMatrix()) * MakeScaling(scale);
	}

	aiMatrix4x4 global = parent * nodeTransform;

	auto it = m_skeleton->boneMapping.find(name);
	if (it != m_skeleton->boneMapping.end())
	{
		int idx = it->second;
		m_skeleton->finalTransformations[idx] = global * m_skeleton->boneOffsetMatrices[idx];
		m_skeleton->animatedBoneTransforms[idx] = global;
	}

	for (unsigned int i = 0; i < node->mNumChildren; i++)
		TraverseBlend(ticksA, ticksB, blend, node->mChildren[i], global, animA, animB);
}

void Animator::TraversePartition(float baseTicksA, float baseTicksB, float baseBlend,
	float sourcePartitionTicks, float targetPartitionTicks,
	float partitionClipBlend, float partitionBlend, const aiNode* node,
	const aiMatrix4x4& parent, Animation* baseA, Animation* baseB,
	Animation* sourcePartition, Animation* targetPartition,
	bool inSourceSubtree, bool inTargetSubtree,
	const std::string& sourceBoneName,
	const std::unordered_set<std::string>& sourceAncestors,
	bool sourceBelow, bool targetBelow)
{
	const std::string name = node->mName.C_Str();
	LocalAnimationTransform baseTransform = SampleLocalTransform(node, baseA, baseTicksA);
	bool hasAnimatedTransform = baseTransform.hasChannel;
	if (baseB && baseB != baseA)
	{
		const LocalAnimationTransform targetTransform = SampleLocalTransform(node, baseB, baseTicksB);
		if (baseTransform.hasChannel && targetTransform.hasChannel)
		{
			baseTransform.scale = (1.0f - baseBlend) * baseTransform.scale + baseBlend * targetTransform.scale;
			aiQuaternion::Interpolate(baseTransform.rotation, baseTransform.rotation,
				targetTransform.rotation, baseBlend);
			baseTransform.rotation.Normalize();
			baseTransform.translation = (1.0f - baseBlend) * baseTransform.translation
				+ baseBlend * targetTransform.translation;
		}
		else if (targetTransform.hasChannel)
			baseTransform = targetTransform;
		hasAnimatedTransform = baseTransform.hasChannel || targetTransform.hasChannel;
	}

	const bool inSourceBranch = inSourceSubtree || name == sourceBoneName;
	const bool inTargetBranch = inTargetSubtree || name == m_partitionBoneName;
	const bool inSourcePartition = sourceBelow
		? inSourceBranch : sourceAncestors.find(name) != sourceAncestors.end();
	const bool inTargetPartition = targetBelow
		? inTargetBranch : m_partitionAncestors.find(name) != m_partitionAncestors.end();
	const LocalAnimationTransform sourceTransform = SampleLocalTransform(node,
		sourcePartition, sourcePartitionTicks);
	const LocalAnimationTransform targetTransform = SampleLocalTransform(node,
		targetPartition, targetPartitionTicks);
	const float sourceWeight = inSourcePartition && sourceTransform.hasChannel
		? 1.0f - partitionClipBlend : 0.0f;
	const float targetWeight = inTargetPartition && targetTransform.hasChannel
		? partitionClipBlend : 0.0f;
	const float combinedWeight = sourceWeight + targetWeight;
	if (combinedWeight > 0.0f)
	{
		LocalAnimationTransform overlayTransform = sourceWeight > 0.0f
			? sourceTransform : targetTransform;
		if (sourceWeight > 0.0f && targetWeight > 0.0f)
		{
			const float targetContribution = targetWeight / combinedWeight;
			overlayTransform.scale = (1.0f - targetContribution) * sourceTransform.scale
				+ targetContribution * targetTransform.scale;
			aiQuaternion::Interpolate(overlayTransform.rotation,
				sourceTransform.rotation, targetTransform.rotation, targetContribution);
			overlayTransform.rotation.Normalize();
			overlayTransform.translation = (1.0f - targetContribution) * sourceTransform.translation
				+ targetContribution * targetTransform.translation;
		}
		const float overlayWeight = std::min(1.0f, combinedWeight) * partitionBlend;
		if (overlayWeight > 0.0f)
		{
			baseTransform.scale = (1.0f - overlayWeight) * baseTransform.scale
				+ overlayWeight * overlayTransform.scale;
			aiQuaternion::Interpolate(baseTransform.rotation, baseTransform.rotation,
				overlayTransform.rotation, overlayWeight);
			baseTransform.rotation.Normalize();
			baseTransform.translation = (1.0f - overlayWeight) * baseTransform.translation
				+ overlayWeight * overlayTransform.translation;
			hasAnimatedTransform = true;
		}
	}

	aiMatrix4x4 localTransform(node->mTransformation);
	if (name.find("$AssimpFbx$") != std::string::npos)
		localTransform = aiMatrix4x4();
	if (hasAnimatedTransform)
		localTransform = ComposeLocalTransform(baseTransform);
	const aiMatrix4x4 global = parent * localTransform;
	const auto bone = m_skeleton->boneMapping.find(name);
	if (bone != m_skeleton->boneMapping.end())
	{
		const int index = bone->second;
		m_skeleton->finalTransformations[index] = global * m_skeleton->boneOffsetMatrices[index];
		m_skeleton->animatedBoneTransforms[index] = global;
	}
	for (unsigned int index = 0; index < node->mNumChildren; ++index)
		TraversePartition(baseTicksA, baseTicksB, baseBlend, sourcePartitionTicks,
			targetPartitionTicks, partitionClipBlend, partitionBlend,
			node->mChildren[index], global, baseA, baseB, sourcePartition, targetPartition,
			inSourceBranch, inTargetBranch, sourceBoneName, sourceAncestors,
			sourceBelow, targetBelow);
}

